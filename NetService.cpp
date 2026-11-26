#include "NetService.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>

#define NET_HOSTNAME        "nomieyes"            // 局域网访问：http://nomieyes.local
#define WEATHER_PERIOD_MS   (30UL * 60 * 1000)    // 天气 30 分钟更新一次
#define GEO_PERIOD_MS       (12UL * 3600 * 1000)  // IP 定位 12 小时一次
#define NTP_PERIOD_MS       (6UL * 3600 * 1000)   // 6 小时重新写一次 RTC
#define STA_TIMEOUT_MS      15000
#define AP_RETRY_MS         60000                 // 配网模式下每分钟再试一次已保存的 WiFi

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static NetStatus st;                       // 受 mux 保护
static bool timePending = false;
static struct tm timeOut;
static bool exprPending = false;
static int exprReq = 0;
static uint32_t exprMs = 0;

static WebServer server(80);
static DNSServer dns;
static Preferences prefs;
static String savedSsid, savedPass;
static float manLat = NAN, manLon = NAN;   // 网页里手动设置的位置（可选）
static float lat = NAN, lon = NAN;
static long utcOffset = 8 * 3600;
static bool ntpStarted = false;

#define LOCKED(code) do { portENTER_CRITICAL(&mux); code; portEXIT_CRITICAL(&mux); } while (0)

/* ---------------- 对外接口 ---------------- */
NetStatus Net_Get() { NetStatus s; LOCKED(s = st); return s; }

bool Net_TakeTime(struct tm *out) {
  bool r = false;
  LOCKED(if (timePending) { *out = timeOut; timePending = false; r = true; });
  return r;
}
bool Net_TakeExpr(int *expr, uint32_t *ms) {
  bool r = false;
  LOCKED(if (exprPending) { *expr = exprReq; *ms = exprMs; exprPending = false; r = true; });
  return r;
}
WeatherKind Net_Kind(int c) {
  if (c <= 1) return WK_CLEAR;
  if (c <= 3) return WK_CLOUDY;
  if (c == 45 || c == 48) return WK_FOG;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return WK_SNOW;
  if (c >= 95) return WK_THUNDER;
  return WK_RAIN;   // 51-67, 80-82
}
const char *Net_KindText(WeatherKind k) {
  static const char *t[] = {"Clear", "Cloudy", "Fog", "Rain", "Snow", "Storm"};
  return t[k];
}

/* ---------------- 简易 JSON 取值（只取几个字段，不引入第三方库） ---------------- */
static bool jNum(const String &s, const char *key, float *out, int from = 0) {
  String k = String("\"") + key + "\":";
  int i = s.indexOf(k, from);
  if (i < 0) return false;
  i += k.length();
  while (i < (int)s.length() && (s[i] == ' ' || s[i] == '[')) i++;
  const char *p = s.c_str() + i;
  char *end;
  float v = strtof(p, &end);
  if (end == p) return false;
  *out = v;
  return true;
}
static bool jStr(const String &s, const char *key, char *out, size_t n) {
  String k = String("\"") + key + "\":\"";
  int i = s.indexOf(k);
  if (i < 0) return false;
  i += k.length();
  int j = s.indexOf('"', i);
  if (j < 0) return false;
  String v = s.substring(i, j);
  strlcpy(out, v.c_str(), n);
  return true;
}

static bool httpGet(const String &url, String &body) {
  HTTPClient http;
  NetworkClient plain;
  NetworkClientSecure tls;
  bool ok;
  if (url.startsWith("https")) { tls.setInsecure(); ok = http.begin(tls, url); }
  else ok = http.begin(plain, url);
  if (!ok) return false;
  http.setTimeout(8000);
  int code = http.GET();
  if (code == 200) body = http.getString();
  http.end();
  if (code != 200) printf("[net] GET %s -> %d\r\n", url.c_str(), code);
  return code == 200;
}

/* ---------------- 时区 / NTP ---------------- */
static void applyTz() {
  long o = utcOffset;
  char tz[24];
  char sign = o >= 0 ? '-' : '+';     // POSIX TZ 的符号和 UTC 偏移相反
  o = labs(o);
  snprintf(tz, sizeof(tz), "UTC%c%ld:%02ld", sign, o / 3600, (o % 3600) / 60);
  setenv("TZ", tz, 1);
  tzset();
}
static void startNtp() {
  configTime(0, 0, "ntp.aliyun.com", "cn.pool.ntp.org", "pool.ntp.org");
  applyTz();
  ntpStarted = true;
}
static void checkNtp() {
  static uint32_t lastPush = 0;
  time_t now = time(nullptr);
  if (now < 1700000000) return;       // 还没同步上
  bool first = false;
  LOCKED(first = !st.timeSynced; st.timeSynced = true);
  if (first || millis() - lastPush > NTP_PERIOD_MS) {
    struct tm t;
    localtime_r(&now, &t);
    LOCKED(timeOut = t; timePending = true);
    lastPush = millis();
    printf("[net] NTP ok: %04d-%02d-%02d %02d:%02d:%02d\r\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
           t.tm_hour, t.tm_min, t.tm_sec);
  }
}

/* ---------------- IP 定位 + 天气 ---------------- */
static bool fetchGeo() {
  if (!isnan(manLat)) {
    lat = manLat; lon = manLon;
    LOCKED(st.geoOk = true; strlcpy(st.city, "Manual", sizeof(st.city)));
  }
  String b;
  // 免费接口，无需注册；只支持 http
  if (!httpGet("http://ip-api.com/json/?fields=status,city,lat,lon,offset", b)) return !isnan(lat);
  if (b.indexOf("\"success\"") < 0) return !isnan(lat);
  float la, lo, off;
  char city[32] = "";
  if (jNum(b, "offset", &off)) { utcOffset = (long)off; applyTz(); }
  if (isnan(manLat) && jNum(b, "lat", &la) && jNum(b, "lon", &lo)) {
    lat = la; lon = lo;
    jStr(b, "city", city, sizeof(city));
    LOCKED(st.geoOk = true; strlcpy(st.city, city, sizeof(st.city)));
  }
  printf("[net] geo: %s %.3f,%.3f utc%+ld\r\n", city, lat, lon, utcOffset / 3600);
  return !isnan(lat);
}

static bool fetchWeather() {
  if (isnan(lat)) return false;
  char q[256];
  snprintf(q, sizeof(q),
           "://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f"
           "&current=temperature_2m,weather_code"
           "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max"
           "&timezone=auto&forecast_days=1", lat, lon);
  String b;
  if (!httpGet(String("http") + q, b) && !httpGet(String("https") + q, b)) return false;
  int ic = b.indexOf("\"current\":{"), id = b.indexOf("\"daily\":{");
  float t, c, mx = NAN, mn = NAN, rp = -1;
  if (ic < 0 || !jNum(b, "temperature_2m", &t, ic) || !jNum(b, "weather_code", &c, ic)) return false;
  if (id >= 0) {
    jNum(b, "temperature_2m_max", &mx, id);
    jNum(b, "temperature_2m_min", &mn, id);
    jNum(b, "precipitation_probability_max", &rp, id);
  }
  LOCKED(st.weatherOk = true; st.temp = t; st.code = (int)c; st.tmax = mx; st.tmin = mn;
         st.rainProb = (int)rp; st.weatherSeq++);
  printf("[net] weather: %.1fC code %d  %.0f~%.0f  rain %d%%\r\n", t, (int)c, mn, mx, (int)rp);
  return true;
}

/* ---------------- 网页 ---------------- */
static const char *PAGE_HEAD =
  "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
  "<title>NomiEyes</title><style>body{font-family:sans-serif;background:#111;color:#eee;max-width:420px;margin:auto;padding:16px}"
  "input,select,button{width:100%;padding:10px;margin:6px 0;font-size:16px;box-sizing:border-box}"
  "button{background:#3a7afe;color:#fff;border:0;border-radius:6px}a{color:#8cf}.c{background:#222;padding:10px;border-radius:8px;margin:10px 0}</style>"
  "</head><body><h2>NomiEyes</h2>";

static String wifiForm() {
  String h = "<div class='c'><b>连接 WiFi</b><form method='post' action='/save'>";
  int n = WiFi.scanNetworks();
  h += "<select onchange=\"document.getElementById('s').value=this.value\"><option value=''>-- 选择附近的 WiFi --</option>";
  for (int i = 0; i < n && i < 20; i++) {
    String s = WiFi.SSID(i);
    s.replace("'", "");
    h += "<option value='" + s + "'>" + s + " (" + WiFi.RSSI(i) + "dBm)</option>";
  }
  WiFi.scanDelete();
  h += "</select><input id='s' name='ssid' placeholder='WiFi 名称' value='" + savedSsid + "'>"
       "<input name='pass' type='password' placeholder='密码'><button>保存并连接</button></form>"
       "<small>只支持 2.4GHz WiFi</small></div>";
  return h;
}

static void handleRoot() {
  NetStatus s = Net_Get();
  String h = PAGE_HEAD;
  if (s.apMode) {
    h += "<p>配网模式。填好后设备会重启并连接。</p>";
  } else {
    char buf[200];
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    snprintf(buf, sizeof(buf), "<div class='c'>IP：%s<br>时间：%04d-%02d-%02d %02d:%02d %s<br>", s.ip,
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, s.timeSynced ? "(已校时)" : "(未校时)");
    h += buf;
    if (s.weatherOk) {
      snprintf(buf, sizeof(buf), "位置：%s<br>天气：%s %.1f°C（%.0f~%.0f°C，降水 %d%%）</div>", s.city,
               Net_KindText(Net_Kind(s.code)), s.temp, s.tmin, s.tmax, s.rainProb);
      h += buf;
    } else h += "天气：暂未获取</div>";
    h += "<div class='c'><b>表情测试</b><br>";
    for (int i = 1; i <= 20; i++) h += "<a href='/expr?n=" + String(i) + "'>" + String(i) + "</a> ";
    h += "<br><small>接口：GET /expr?n=1..20&amp;ms=5000　·　GET /status</small></div>";
    h += "<div class='c'><b>手动位置（可选，IP 定位不准时用）</b><form method='post' action='/loc'>"
         "<input name='lat' placeholder='纬度，如 31.23' value='" + (isnan(manLat) ? String("") : String(manLat, 3)) + "'>"
         "<input name='lon' placeholder='经度，如 121.47' value='" + (isnan(manLon) ? String("") : String(manLon, 3)) + "'>"
         "<button>保存（留空=用 IP 定位）</button></form></div>";
  }
  h += wifiForm();
  h += "</body></html>";
  server.send(200, "text/html; charset=utf-8", h);
}

static void handleSave() {
  String s = server.arg("ssid"), p = server.arg("pass");
  s.trim();
  if (s.length() == 0) { server.send(400, "text/plain; charset=utf-8", "WiFi 名称为空"); return; }
  prefs.putString("ssid", s);
  prefs.putString("pass", p);
  server.send(200, "text/html; charset=utf-8",
              String(PAGE_HEAD) + "<p>已保存，正在重启并连接 <b>" + s + "</b> …</p><p>连上后可访问 http://" NET_HOSTNAME ".local</p></body></html>");
  delay(1500);
  ESP.restart();
}

static void handleLoc() {
  String a = server.arg("lat"), b = server.arg("lon");
  a.trim(); b.trim();
  if (a.length() && b.length()) {
    manLat = a.toFloat(); manLon = b.toFloat();
    prefs.putFloat("lat", manLat); prefs.putFloat("lon", manLon);
  } else {
    manLat = manLon = NAN;
    prefs.remove("lat"); prefs.remove("lon");
  }
  lat = lon = NAN;
  fetchGeo();
  fetchWeather();
  server.sendHeader("Location", "/");
  server.send(302);
}

static void handleExpr() {
  int n = server.arg("n").toInt();
  long ms = server.hasArg("ms") ? server.arg("ms").toInt() : 5000;
  if (n < 1 || n > 20) { server.send(400, "application/json", "{\"ok\":false,\"err\":\"n must be 1..20\"}"); return; }
  LOCKED(exprReq = n - 1; exprMs = (uint32_t)constrain(ms, 300, 600000); exprPending = true);
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handleStatus() {
  NetStatus s = Net_Get();
  char buf[300];
  snprintf(buf, sizeof(buf),
           "{\"ip\":\"%s\",\"time_synced\":%s,\"city\":\"%s\",\"weather_ok\":%s,\"temp\":%.1f,"
           "\"tmin\":%.1f,\"tmax\":%.1f,\"code\":%d,\"rain_prob\":%d}",
           s.ip, s.timeSynced ? "true" : "false", s.city, s.weatherOk ? "true" : "false", s.temp, s.tmin, s.tmax,
           s.code, s.rainProb);
  server.send(200, "application/json", buf);
}

static void handleForget() {
  prefs.remove("ssid"); prefs.remove("pass");
  server.send(200, "text/plain; charset=utf-8", "已清除 WiFi，重启进入配网模式");
  delay(1000);
  ESP.restart();
}

static void setupRoutes() {
  server.on("/", handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/loc", HTTP_POST, handleLoc);
  server.on("/expr", handleExpr);
  server.on("/status", handleStatus);
  server.on("/forget", handleForget);
  server.onNotFound([]() {   // 配网模式下把所有网址都引到配网页（手机会自动弹出）
    if (Net_Get().apMode) { server.sendHeader("Location", "http://192.168.4.1/"); server.send(302); }
    else server.send(404, "text/plain", "not found");
  });
}

/* ---------------- WiFi 连接 ---------------- */
static bool connectSta(uint32_t timeoutMs) {
  if (savedSsid.length() == 0) return false;
  WiFi.begin(savedSsid.c_str(), savedPass.c_str());
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
    if (WiFi.getMode() & WIFI_AP) { dns.processNextRequest(); server.handleClient(); }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  return WiFi.status() == WL_CONNECTED;
}

static void onConnected() {
  String ip = WiFi.localIP().toString();
  LOCKED(st.wifiOk = true; st.apMode = false; strlcpy(st.ip, ip.c_str(), sizeof(st.ip)));
  printf("[net] WiFi connected: %s  ip %s  (http://%s.local)\r\n", savedSsid.c_str(), ip.c_str(), NET_HOSTNAME);
  MDNS.end();
  if (MDNS.begin(NET_HOSTNAME)) MDNS.addService("http", "tcp", 80);
  if (!ntpStarted) startNtp();
}

static void startPortal() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char name[24];
  snprintf(name, sizeof(name), "NomiEyes-%02X%02X", mac[4], mac[5]);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(name);
  dns.start(53, "*", WiFi.softAPIP());
  LOCKED(st.apMode = true; st.wifiOk = false; strlcpy(st.apName, name, sizeof(st.apName));
         strlcpy(st.ip, "192.168.4.1", sizeof(st.ip)));
  printf("[net] setup AP: %s  -> http://192.168.4.1\r\n", name);
}

static void stopPortal() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
}

/* ---------------- 网络任务 ---------------- */
static void netTask(void *) {
  prefs.begin("net", false);
  savedSsid = prefs.getString("ssid", "");
  savedPass = prefs.getString("pass", "");
  manLat = prefs.getFloat("lat", NAN);
  manLon = prefs.getFloat("lon", NAN);

  WiFi.persistent(false);
  WiFi.setHostname(NET_HOSTNAME);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  setupRoutes();

  if (connectSta(STA_TIMEOUT_MS)) onConnected();
  else startPortal();
  server.begin();

  uint32_t nextGeo = 0, nextWeather = 0, nextApRetry = millis() + AP_RETRY_MS;
  bool wasConnected = WiFi.status() == WL_CONNECTED;

  for (;;) {
    bool apMode;
    LOCKED(apMode = st.apMode);
    if (apMode) dns.processNextRequest();
    server.handleClient();

    bool conn = WiFi.status() == WL_CONNECTED;
    if (conn && !wasConnected) {
      if (apMode) stopPortal();
      onConnected();
    }
    if (!conn && wasConnected) { LOCKED(st.wifiOk = false); printf("[net] WiFi lost, reconnecting...\r\n"); }
    wasConnected = conn;

    uint32_t now = millis();
    if (conn) {
      checkNtp();
      if (now >= nextGeo) nextGeo = now + (fetchGeo() ? GEO_PERIOD_MS : 60000);
      if (now >= nextWeather && !isnan(lat)) nextWeather = now + (fetchWeather() ? WEATHER_PERIOD_MS : 120000);
    } else if (apMode && savedSsid.length() && now >= nextApRetry) {
      // 配网模式下仍定期尝试已保存的 WiFi（路由器晚开机的情况）
      WiFi.begin(savedSsid.c_str(), savedPass.c_str());
      nextApRetry = now + AP_RETRY_MS;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void Net_Begin() {
  memset(&st, 0, sizeof(st));
  st.rainProb = -1;
  xTaskCreatePinnedToCore(netTask, "net", 12288, NULL, 1, NULL, 0);
}
