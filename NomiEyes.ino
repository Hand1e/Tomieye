/*
 * NomiEyes v2.0 — 桌面小伙伴（线稿表情版）
 * 板子：Waveshare ESP32-S3-Touch-LCD-2.1 / 2.1B
 *
 * 画风：黑底 + 白色细线条，眼睛是"圆环 + 高光点"，表情靠换眼睛符号；
 *       嘴/腮红/小道具（天气、闹钟、电脑）放在眼睛下方。共 20 个表情，见 design/faces_v1.png。
 *
 * 交互：
 *   - 待机：眨眼（偶尔连眨）、四处张望；偶尔眨单眼 / 满足 / 好奇 / 思考 / 笑一下
 *   - 轻点：惊讶；连点 4 下：> < 挤眼
 *   - 长按（摸摸头）：开心 ⌒⌒；摸 3 秒以上：爱心眼；松手：害羞
 *   - 拿起来摇：晕（波浪眼）          （眼睛暂时不跟随 IMU 倾斜）
 *   - 晚上 / 长时间没人理：犯困 -> 睡着；点一下叫醒
 *   - 上滑：大时钟页；下滑或轻点：返回
 *   - 左/右滑：逐个预览全部 20 个表情（每个停 8 秒）
 *   - 串口发送 1~20：直接显示对应表情；发送 0：回到自动
 *
 * 联网（NetService.cpp）：
 *   - 第一次开机：手机连热点 NomiEyes-XXXX，自动弹出配网页，填 WiFi 密码
 *   - 连上后：NTP 校时写入 RTC；IP 定位 + Open-Meteo 天气（30 分钟一次）
 *   - 开机拿到天气后用 晴/下雨 表情 + 温度播报一次；上滑时钟页可看天气
 *   - 局域网接口（给树莓派用）：http://nomieyes.local/expr?n=1..20&ms=5000 ，/status
 *
 * 切换动画：眼睛符号改变时，旧符号缩小 -> 新符号弹出（带回弹）；
 *           同为圆环时只是大小用弹簧过渡（例如 默认 -> 惊讶）。
 */

#include "I2C_Driver.h"
#include "TCA9554PWR.h"
#include "Gyro_QMI8658.h"
#include "RTC_PCF85063.h"
#include "LVGL_Driver.h"
#include "NetService.h"
#include "ClockPage.h"

/* ======================= 可调参数 ======================= */
#define ENABLE_BUZZER      0        // 蜂鸣器音效：1=开，0=关
#define BACKLIGHT_LEVEL    70       // 背光亮度 0~100
#define ENABLE_SHAKE_DIZZY 1        // 摇晃板子 -> 晕

#define NIGHT_START_HOUR   23
#define NIGHT_END_HOUR     7
#define NIGHT_SLEEP_MS     (60UL * 1000)
#define DAY_DROWSY_MS      (5UL * 60 * 1000)
#define DAY_SLEEP_MS       (10UL * 60 * 1000)
#define CLOCK_PAGE_MS      (15UL * 1000)
#define PREVIEW_MS         8000     // 滑动/串口预览时每个表情停留时间

#define COL_LINE           lv_color_hex(0xF5F8FF)   // 线条颜色
#define COL_BLUSH          lv_color_hex(0xFF7A9A)   // 腮红
#define LINE_W             7                         // 线条粗细(px)
#define RING_W             8                         // 默认圆环眼的线宽
/* ======================================================== */

#define SCR_W   480
#define SCR_H   480
#define EYE_Y   212          // 眼睛中心高度
#define EYE_DX  60           // 眼睛中心到中线距离
#define LX      (240 - EYE_DX)
#define RX      (240 + EYE_DX)

/* ----------------------- 表情定义 ----------------------- */
enum Expr : uint8_t {
  E_IDLE, E_HAPPY, E_LAUGH, E_SHY, E_WINK, E_SQUEEZE, E_SURPRISED, E_CURIOUS, E_LISTEN, E_THINK,
  E_LOADING, E_DROWSY, E_ASLEEP, E_DIZZY, E_LOVE, E_CONTENT, E_SUNNY, E_RAINY, E_ALARM, E_PC,
  E_COUNT
};
// 眼睛符号
enum Glyph : uint8_t { G_RING, G_HAPPY, G_CONTENT, G_CHEVRON, G_LINE, G_DROWSY, G_WAVE, G_HEART, G_LOADING };
// 眼睛下方 / 旁边的附加元素
enum Extra : uint8_t { X_NONE, X_SMILE, X_O, X_BLUSH, X_QUESTION, X_SOUND, X_DOTS, X_Z, X_ZZ,
                       X_SUN, X_RAIN, X_BELL, X_PC };

struct ExprDef {
  const char *name;
  uint8_t gL, gR;        // 左右眼符号
  float rL, rR;          // 圆环眼半径（仅 G_RING 用）
  uint8_t extra;
  bool freeLook;         // 是否随机张望
  float lookX, lookY;    // 不张望时的视线偏移
};

static const ExprDef EXPR[E_COUNT] = {
  //  名字           左眼       右眼       rL  rR  附加        张望   lookX lookY
  {"1 默认",        G_RING,    G_RING,    27, 27, X_NONE,     true,    0,   0},
  {"2 开心",        G_HAPPY,   G_HAPPY,   27, 27, X_NONE,     false,   0,  -4},
  {"3 大笑",        G_HAPPY,   G_HAPPY,   27, 27, X_SMILE,    false,   0,  -6},
  {"4 害羞",        G_HAPPY,   G_HAPPY,   27, 27, X_BLUSH,    false,   0,   0},
  {"5 眨眼",        G_RING,    G_HAPPY,   27, 27, X_NONE,     false,   0,   0},
  {"6 挤眼",        G_CHEVRON, G_CHEVRON, 27, 27, X_NONE,     false,   0,   0},
  {"7 惊讶",        G_RING,    G_RING,    34, 34, X_O,        false,   0,  -6},
  {"8 好奇",        G_RING,    G_RING,    31, 20, X_QUESTION, false,   0,   0},
  {"9 倾听",        G_RING,    G_RING,    29, 29, X_SOUND,    false,   0,   0},
  {"10 思考",       G_RING,    G_RING,    27, 27, X_DOTS,     false,  14, -14},
  {"11 处理中",     G_LOADING, G_LOADING, 27, 27, X_NONE,     false,   0,   0},
  {"12 犯困",       G_DROWSY,  G_DROWSY,  27, 27, X_Z,        false,   0,   4},
  {"13 睡着",       G_LINE,    G_LINE,    27, 27, X_ZZ,       false,   0,  10},
  {"14 晕",         G_WAVE,    G_WAVE,    27, 27, X_NONE,     false,   0,   0},
  {"15 爱心眼",     G_HEART,   G_HEART,   27, 27, X_NONE,     false,   0,   0},
  {"16 满足",       G_CONTENT, G_CONTENT, 27, 27, X_NONE,     false,   0,   0},
  {"17 天气-晴",    G_HAPPY,   G_HAPPY,   27, 27, X_SUN,      false,   0, -20},
  {"18 天气-下雨",  G_RING,    G_RING,    27, 27, X_RAIN,     false,   0, -16},
  {"19 闹钟提醒",   G_RING,    G_RING,    30, 30, X_BELL,     false,   0, -16},
  {"20 电脑消息",   G_RING,    G_RING,    27, 27, X_PC,       false,   0, -16},
};

// 二阶弹簧：比简单插值更像"有重量"的运动，zeta<1 时有轻微回弹
struct Spring {
  float x = 0, v = 0;
  void step(float target, float dt, float freq, float zeta) {
    const float w = 2.0f * PI * freq;
    while (dt > 0) {
      float h = dt > 0.004f ? 0.004f : dt;
      float a = w * w * (target - x) - 2.0f * zeta * w * v;
      v += a * h;
      x += v * h;
      dt -= h;
    }
  }
  bool moving(float target) const { return fabsf(x - target) > 0.2f || fabsf(v) > 0.5f; }
};

static lv_obj_t *face, *lblTime;
static lv_obj_t *clockPage;
static lv_obj_t *lblNote;              // 脸下方的小字：配网提示 / 温度
static uint32_t noteUntil = 0;

static Expr mood = E_IDLE;
static uint32_t moodUntil = 0;
static uint32_t lastInteract = 0;
static bool petting = false, gestureThisTouch = false;
static uint32_t petStart = 0;
static bool clockShown = false;
static uint32_t clockShownAt = 0;
static int tapCount = 0;
static uint32_t firstTapAt = 0;
static int previewIdx = 0;

// 动画状态
static Spring spLookX, spLookY, spExtra;
static Spring spPop[2], spR[2];
static uint8_t eyeG[2] = {G_RING, G_RING};    // 当前正在显示的符号
static bool shrinking[2] = {false, false};
static uint32_t shrinkAt[2] = {0, 0};
static uint8_t shownExtra = X_NONE;
static float lookTX = 0, lookTY = 0;
static uint32_t nextLookAt = 0, nextEmoteAt = 20000;
static uint32_t blinkStart = 0, nextBlinkAt = 2500;
static bool doubleBlink = false;

// 交给绘制回调的每帧参数
static float eyeX[2], eyeY[2], eyeS[2] = {1, 1}, blinkNow = 0, animT = 0;

// IMU（只用于摇晃检测）
static float shakeEnergy = 0;

/* ----------------------- 蜂鸣器 ----------------------- */
static const uint16_t *beepSeq = nullptr;
static int beepIdx = 0, beepLen = 0;
static uint32_t beepNext = 0;
static const uint16_t BEEP_TAP[]   = {30};
static const uint16_t BEEP_HAPPY[] = {30, 60, 30};
static const uint16_t BEEP_DIZZY[] = {30, 40, 30, 40, 30};

static void buzzer(bool on) {
#if ENABLE_BUZZER
  Set_EXIO(EXIO_PIN8, on ? High : Low);
#endif
}
static void playBeep(const uint16_t *seq, int len) {
  beepSeq = seq; beepLen = len; beepIdx = 0; beepNext = 0;
}
static void beepUpdate(uint32_t now) {
  if (!beepSeq || now < beepNext) return;
  if (beepIdx >= beepLen) { buzzer(false); beepSeq = nullptr; return; }
  buzzer(beepIdx % 2 == 0);
  beepNext = now + beepSeq[beepIdx++];
}
#define PLAY(seq) playBeep(seq, sizeof(seq) / sizeof(seq[0]))

/* ----------------------- 工具 ----------------------- */
static float frand(float a, float b) { return a + (b - a) * random(10000) / 10000.0f; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static bool isNight() {
  int h = datetime.hour;
  return NIGHT_START_HOUR > NIGHT_END_HOUR ? (h >= NIGHT_START_HOUR || h < NIGHT_END_HOUR)
                                           : (h >= NIGHT_START_HOUR && h < NIGHT_END_HOUR);
}
static void setMood(Expr m, uint32_t durMs) {
  mood = m;
  moodUntil = durMs ? millis() + durMs : 0;
}
static void previewExpr(int i) {
  previewIdx = (i % E_COUNT + E_COUNT) % E_COUNT;
  setMood((Expr)previewIdx, PREVIEW_MS);
  lastInteract = millis();
  printf("expr: %s\r\n", EXPR[previewIdx].name);
}

/* --------------- RTC：没设过时间就用编译时间 --------------- */
static int dayOfWeek(int y, int m, int d) {
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y--;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}
static void rtcSyncFromBuildTime() {
  PCF85063_Read_Time(&datetime);
  if (datetime.year >= 2025 && datetime.year < 2069 && datetime.month >= 1 && datetime.month <= 12) return;
  const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char mon[4] = {0};
  int d, y, hh, mm, ss;
  sscanf(__DATE__, "%3s %d %d", mon, &d, &y);
  sscanf(__TIME__, "%d:%d:%d", &hh, &mm, &ss);
  int m = (strstr(months, mon) - months) / 3 + 1;
  datetime_t t;
  t.year = y; t.month = m; t.day = d; t.dotw = dayOfWeek(y, m, d);
  t.hour = hh; t.minute = mm; t.second = ss;
  PCF85063_Set_All(t);
  printf("RTC set from build time: %d-%02d-%02d %02d:%02d:%02d\r\n", y, m, d, hh, mm, ss);
}

/* ----------------------- 绘图小工具（坐标都是屏幕像素） ----------------------- */
static lv_draw_ctx_t *gCtx;
static inline lv_coord_t R(float v) { return (lv_coord_t)lroundf(v); }

static void dLine(float x1, float y1, float x2, float y2, float w, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = COL_LINE; d.width = R(w); d.opa = opa;
  d.round_start = 1; d.round_end = 1;
  lv_point_t a = {R(x1), R(y1)}, b = {R(x2), R(y2)};
  lv_draw_line(gCtx, &d, &a, &b);
}
// 圆弧：r 是线条中心的半径；角度 0=右，90=下（顺时针）
static void dArc(float cx, float cy, float r, float a0, float a1, float w, lv_opa_t opa = LV_OPA_COVER) {
  if (r < 2 || opa < 4) return;
  lv_draw_arc_dsc_t d;
  lv_draw_arc_dsc_init(&d);
  d.color = COL_LINE; d.width = R(w); d.opa = opa; d.rounded = 1;
  int s = ((int)lroundf(a0) % 360 + 360) % 360;
  int e = ((int)lroundf(a1) % 360 + 360) % 360;
  if (s == e) e = s + 360;
  lv_point_t c = {R(cx), R(cy)};
  lv_draw_arc(gCtx, &d, &c, (uint16_t)R(r + w / 2), (uint16_t)s, (uint16_t)e);
}
// 空心圆角框：w/h 是线条中心的尺寸
static void dRing(float cx, float cy, float w, float h, float st, lv_coord_t radius = LV_RADIUS_CIRCLE,
                  lv_opa_t opa = LV_OPA_COVER) {
  if (opa < 4) return;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_opa = LV_OPA_TRANSP;
  d.border_color = COL_LINE; d.border_width = R(st); d.border_opa = opa;
  d.radius = radius;
  lv_area_t a;
  a.x1 = R(cx - (w + st) / 2); a.x2 = R(cx + (w + st) / 2) - 1;
  a.y1 = R(cy - (h + st) / 2); a.y2 = R(cy + (h + st) / 2) - 1;
  if (a.y2 <= a.y1) a.y2 = a.y1 + 1;
  lv_draw_rect(gCtx, &d, &a);
}
static void dBlob(float cx, float cy, float w, float h, lv_color_t col, lv_opa_t opa = LV_OPA_COVER) {
  if (opa < 4) return;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = col; d.bg_opa = opa; d.radius = LV_RADIUS_CIRCLE;
  lv_area_t a;
  a.x1 = R(cx - w / 2); a.x2 = R(cx + w / 2) - 1;
  a.y1 = R(cy - h / 2); a.y2 = R(cy + h / 2) - 1;
  lv_draw_rect(gCtx, &d, &a);
}
static void dDot(float cx, float cy, float r, lv_opa_t opa = LV_OPA_COVER) { dBlob(cx, cy, 2 * r, 2 * r, COL_LINE, opa); }
static void dText(const char *txt, float cx, float cy, const lv_font_t *font, lv_opa_t opa = LV_OPA_COVER) {
  if (opa < 4) return;
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.color = COL_LINE; d.font = font; d.opa = opa; d.align = LV_TEXT_ALIGN_CENTER;
  lv_coord_t lh = font->line_height;
  lv_area_t a;
  a.x1 = R(cx) - 30; a.x2 = R(cx) + 30;
  a.y1 = R(cy) - lh / 2; a.y2 = a.y1 + lh;
  lv_draw_label(gCtx, &d, &a, txt, NULL);
}
static void dHeart(float cx, float cy, float r, float st) {
  cy -= 0.7f * r;
  dArc(cx - r, cy, r, 135, 360, st);
  dArc(cx + r, cy, r, 180, 45, st);
  float by = cy + 2.414f * r;
  dLine(cx - 1.707f * r, cy + 0.707f * r, cx, by, st);
  dLine(cx + 1.707f * r, cy + 0.707f * r, cx, by, st);
}

/* ----------------------- 眼睛符号 ----------------------- */
static void drawGlyph(int i) {
  const int side = i == 0 ? -1 : 1;
  const float cx = eyeX[i], cy = eyeY[i], s = clampf(eyeS[i], 0.05f, 1.5f), t = animT;
  const float st = max(3.0f, LINE_W * min(s, 1.0f));
  switch (eyeG[i]) {
    case G_RING: {   // 默认：圆环 + 右上高光点；眨眼时压扁成胶囊
      float r = spR[i].x * s, b = blinkNow;
      float w = 2 * r * (1 + 0.08f * b), h = max(2.0f, 2 * r * (1 - 0.92f * b));
      float y = cy + r * 0.25f * b;
      dRing(cx, y, w, h, max(3.0f, RING_W * min(s, 1.0f)));
      if (b < 0.3f && s > 0.5f)
        dDot(cx + r * 0.36f + spLookX.x * 0.06f, y - r * 0.36f + spLookY.x * 0.06f, r * 0.22f);
    } break;
    case G_HAPPY:   dArc(cx, cy + 8 * s, 23 * s, 180, 360, st); break;          // ⌒
    case G_CONTENT: dArc(cx, cy - 14 * s, 22 * s, 20, 160, st); break;          // ‿
    case G_CHEVRON: {                                                           // >  <
      float d = side < 0 ? 1 : -1;
      dLine(cx - d * 15 * s, cy - 18 * s, cx + d * 15 * s, cy, st);
      dLine(cx + d * 15 * s, cy, cx - d * 15 * s, cy + 18 * s, st);
    } break;
    case G_LINE: dLine(cx - 22 * s, cy, cx + 22 * s, cy, st); break;            // —
    case G_DROWSY:                                                              // 半闭眼
      dArc(cx, cy - 4 * s, 23 * s, 0, 180, st);
      dLine(cx - 25 * s, cy - 4 * s, cx + 25 * s, cy - 4 * s, st);
      break;
    case G_WAVE: {                                                              // ~ 晕
      const int N = 10;
      float w = 48 * s, amp = 6 * s, ph = t * 7 + (side > 0 ? PI : 0);
      float px = cx - w / 2, py = cy + amp * sinf(ph);
      for (int k = 1; k <= N; k++) {
        float u = (float)k / N;
        float x = cx - w / 2 + w * u, y = cy + amp * sinf(ph + u * 3 * PI);
        dLine(px, py, x, y, st - 1);
        px = x; py = y;
      }
    } break;
    case G_HEART: {
      float k = 1.0f + 0.10f * fabsf(sinf(t * 4.0f));
      dHeart(cx, cy, 10.5f * s * k, st - 1);
    } break;
    case G_LOADING: {
      float rot = fmodf(t * 300.0f, 360.0f);
      dArc(cx, cy, 23 * s, rot, rot + 260, st);
    } break;
  }
}

/* ----------------------- 附加元素（嘴/腮红/道具） ----------------------- */
static void drawExtra() {
  const float t = animT;
  const lv_opa_t a = (lv_opa_t)(255 * clampf(spExtra.x, 0, 1));
  const float yo = (1 - clampf(spExtra.x, 0, 1)) * 14;     // 出现时从下往上浮出来
  auto fade = [&](float k) { return (lv_opa_t)(a * clampf(k, 0, 1)); };
  const lv_font_t *f24 = &lv_font_montserrat_24, *f28 = &lv_font_montserrat_28;

  switch (shownExtra) {
    case X_SMILE: dArc(240, 254 + yo, 15, 20, 160, 6, a); break;
    case X_O: {
      float k = 1 + 0.06f * sinf(t * 6);
      dRing(240, 286 + yo, 18 * k, 22 * k, 6, LV_RADIUS_CIRCLE, a);
    } break;
    case X_BLUSH:
      dBlob(eyeX[0] - 8, EYE_Y + 40, 34, 14, COL_BLUSH, fade(0.55f));
      dBlob(eyeX[1] + 8, EYE_Y + 40, 34, 14, COL_BLUSH, fade(0.55f));
      break;
    case X_QUESTION: dText("?", 348, 152 + yo + 4 * sinf(t * 3), f28, a); break;
    case X_SOUND:
      for (int k = 0; k < 2; k++) {
        lv_opa_t o = fade(0.3f + 0.7f * max(0.0f, sinf(t * 6 - k * 1.3f)));
        float r = 46 + 15 * k;
        dArc(eyeX[0], eyeY[0], r, 155, 205, 5, o);
        dArc(eyeX[1], eyeY[1], r, 335, 25, 5, o);
      }
      break;
    case X_DOTS:
      for (int k = 0; k < 3; k++) {
        float p = max(0.0f, sinf(t * 4 - k * 0.9f));
        dDot(212 + 28 * k, 290 + yo - 4 * p, 6, fade(0.35f + 0.65f * p));
      }
      break;
    case X_Z: dText("z", 330, 160 - 5 * sinf(t * 1.5f), f24, fade(0.6f + 0.4f * sinf(t * 1.5f))); break;
    case X_ZZ:
      dText("z", 318, 170 - 5 * sinf(t * 1.3f), f24, fade(0.55f + 0.45f * sinf(t * 1.3f)));
      dText("Z", 346, 136 - 6 * sinf(t * 1.3f + 1.2f), f28, fade(0.55f + 0.45f * sinf(t * 1.3f + 1.2f)));
      break;
    case X_SUN: {
      float y = 300 + yo, rot = t * 25 * DEG_TO_RAD;
      dRing(240, y, 26, 26, 5, LV_RADIUS_CIRCLE, a);
      for (int k = 0; k < 8; k++) {
        float an = rot + k * PI / 4;
        dLine(240 + 21 * cosf(an), y + 21 * sinf(an), 240 + 29 * cosf(an), y + 29 * sinf(an), 5, a);
      }
    } break;
    case X_RAIN: {
      float y = 290 + yo;
      dArc(240, y, 32, 180, 360, 5, a);
      dLine(208, y, 272, y, 5, a);
      dLine(240, y, 240, y + 28, 5, a);
      dArc(233, y + 28, 7, 0, 180, 5, a);
      for (int k = 0; k < 2; k++) {
        float p = fmodf(t * 1.2f + k * 0.5f, 1.0f);
        float x = k ? 284 : 196, yy = 262 + p * 58;
        dLine(x, yy, x - 3, yy + 9, 4, fade(1 - p));
      }
    } break;
    case X_BELL: {
      float ring = fmodf(t, 2.0f) < 0.7f ? 1 : 0;
      float bx = 240 + ring * 3 * sinf(t * 40), y = 292 + yo;
      dArc(bx, y, 18, 180, 360, 5, a);
      dLine(bx - 18, y, bx - 21, y + 16, 5, a);
      dLine(bx + 18, y, bx + 21, y + 16, 5, a);
      dLine(bx - 25, y + 17, bx + 25, y + 17, 5, a);
      dDot(bx, y + 26, 5, a);
      dLine(bx, y - 19, bx, y - 24, 5, a);
      if (ring > 0) {
        dArc(240, y, 37, 198, 228, 4, a);
        dArc(240, y, 37, 312, 342, 4, a);
      }
    } break;
    case X_PC: {
      float y = 300 + yo;
      dRing(240, y, 62, 40, 5, 6, a);
      dLine(240, y + 22, 240, y + 30, 5, a);
      dLine(226, y + 31, 254, y + 31, 5, a);
      dDot(262, y - 21, 6, fade(0.5f + 0.5f * sinf(t * 5)));
    } break;
    default: break;
  }
}

static void faceDrawCb(lv_event_t *ev) {
  gCtx = lv_event_get_draw_ctx(ev);
  drawGlyph(0);
  drawGlyph(1);
  drawExtra();
}

/* ----------------------- 界面创建 ----------------------- */
static lv_obj_t *makeLabel(lv_obj_t *parent, const lv_font_t *font, lv_color_t c) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
  return l;
}

static void onTouch(lv_event_t *ev);

static void buildUI() {
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(scr, onTouch, LV_EVENT_ALL, NULL);

  face = lv_obj_create(scr);
  lv_obj_remove_style_all(face);
  lv_obj_set_size(face, SCR_W, SCR_H);
  lv_obj_set_pos(face, 0, 0);
  lv_obj_clear_flag(face, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(face, faceDrawCb, LV_EVENT_DRAW_MAIN, NULL);

  lblTime = makeLabel(scr, &lv_font_montserrat_28, lv_color_hex(0x1C7F91));   // 首页不显示时间，保留备用
  lv_obj_add_flag(lblTime, LV_OBJ_FLAG_HIDDEN);

  clockPage = ClockPage_Create(scr);   // 霓虹故障风时钟/天气页（ClockPage.cpp）
  lv_obj_add_flag(clockPage, LV_OBJ_FLAG_HIDDEN);

  // 脸下方的小字（配网提示 / 温度），放在时钟页下层
  lblNote = makeLabel(scr, &lv_font_montserrat_24, lv_color_hex(0xC8D0DC));
  lv_obj_set_style_text_align(lblNote, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(lblNote, LV_ALIGN_CENTER, 0, 150);
  lv_obj_add_flag(lblNote, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(clockPage);

  // 初值
  for (int i = 0; i < 2; i++) { spPop[i].x = 1; spR[i].x = 27; }
  spExtra.x = 1;
}

/* ----------------------- 触摸交互 ----------------------- */
static void showClock(bool show) {
  clockShown = show;
  clockShownAt = millis();
  if (show) lv_obj_clear_flag(clockPage, LV_OBJ_FLAG_HIDDEN);
  else      lv_obj_add_flag(clockPage, LV_OBJ_FLAG_HIDDEN);
}

static void onTouch(lv_event_t *ev) {
  lv_event_code_t code = lv_event_get_code(ev);
  uint32_t now = millis();

  switch (code) {
    case LV_EVENT_PRESSED:
      gestureThisTouch = false;
      break;

    case LV_EVENT_GESTURE: {
      gestureThisTouch = true;
      lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
      if (dir == LV_DIR_TOP) showClock(true);
      else if (dir == LV_DIR_BOTTOM) showClock(false);
      else if (!clockShown && dir == LV_DIR_LEFT)  previewExpr(previewIdx + 1);
      else if (!clockShown && dir == LV_DIR_RIGHT) previewExpr(previewIdx - 1);
      lastInteract = now;
      break;
    }

    case LV_EVENT_SHORT_CLICKED:
      if (gestureThisTouch) break;
      lastInteract = now;
      if (clockShown) { showClock(false); break; }
      if (now - firstTapAt > 2500) { firstTapAt = now; tapCount = 0; }
      tapCount++;
      PLAY(BEEP_TAP);
      if (tapCount >= 4) { tapCount = 0; setMood(E_SQUEEZE, 1500); }
      else setMood(E_SURPRISED, 1000);
      break;

    case LV_EVENT_LONG_PRESSED:
      if (gestureThisTouch || clockShown) break;
      petting = true;
      petStart = now;
      lastInteract = now;
      PLAY(BEEP_HAPPY);
      setMood(E_HAPPY, 1500);
      break;

    case LV_EVENT_PRESSING:
      if (petting) {
        lastInteract = now;
        setMood(now - petStart > 3000 ? E_LOVE : E_HAPPY, 1500);
      }
      break;

    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
      if (petting) setMood(E_SHY, 1600);
      petting = false;
      break;

    default: break;
  }
}

/* ----------------------- 串口：发数字直接看表情 ----------------------- */
static void serialCommand() {
  static int num = -1;
  while (Serial.available()) {
    int c = Serial.read();
    if (c >= '0' && c <= '9') num = (num < 0 ? 0 : num * 10) + (c - '0');
    else if (c == '\n' || c == '\r') {
      if (num >= 1 && num <= E_COUNT) previewExpr(num - 1);
      else if (num == 0) { moodUntil = 0; printf("expr: auto\r\n"); }
      num = -1;
    }
  }
}

/* ----------------------- 传感器：只检测摇晃 ----------------------- */
static void updateImu() {
#if ENABLE_SHAKE_DIZZY
  QMI8658_Loop();
  float mag = sqrtf(Accel.x * Accel.x + Accel.y * Accel.y + Accel.z * Accel.z);
  float jolt = fabsf(mag - 1.0f);
  if (jolt > 0.6f) shakeEnergy += jolt;
  shakeEnergy *= 0.94f;
  if (shakeEnergy > 7.0f && mood != E_DIZZY) {
    shakeEnergy = 0;
    lastInteract = millis();
    PLAY(BEEP_DIZZY);
    setMood(E_DIZZY, 3000);
  }
#endif
}

/* ----------------------- 情绪与行为 ----------------------- */
static void updateMood(uint32_t now) {
  if (moodUntil && now < moodUntil) return;
  uint32_t idle = now - lastInteract;
  Expr base;
  if (isNight()) base = idle > NIGHT_SLEEP_MS ? E_ASLEEP : E_DROWSY;
  else           base = idle > DAY_SLEEP_MS ? E_ASLEEP : (idle > DAY_DROWSY_MS ? E_DROWSY : E_IDLE);
  mood = base;
  moodUntil = 0;
}

static void updateBehaviors(uint32_t now) {
  // 随机张望
  if (now >= nextLookAt) {
    float nx, ny;
    if (random(3) == 0) { nx = 0; ny = 0; }
    else { nx = frand(-36, 36); ny = frand(-20, 16); }
    // 大幅度转眼时有时顺便眨眼，更自然
    if (fabsf(nx - lookTX) > 30 && random(3) == 0 && blinkStart == 0) nextBlinkAt = now;
    lookTX = nx; lookTY = ny;
    nextLookAt = now + (uint32_t)frand(1200, 3800);
  }
  // 待机时偶尔做个小表情
  if (mood == E_IDLE && now >= nextEmoteAt) {
    switch (random(6)) {
      case 0: setMood(E_WINK, 900); break;
      case 1: setMood(E_CONTENT, 2500); break;
      case 2: setMood(E_CURIOUS, 2200); break;
      case 3: setMood(E_THINK, 2600); break;
      case 4: setMood(E_LAUGH, 1600); break;
      default: lookTX = -34; lookTY = 0; nextLookAt = now + 600; break;   // 左右看一圈
    }
    nextEmoteAt = now + (uint32_t)frand(15000, 35000);
  }
}

// 返回闭眼程度 0(睁) ~ 1(闭)；只作用在圆环眼上
static float blinkAmount(uint32_t now) {
  bool ringShown = (eyeG[0] == G_RING && !shrinking[0]) || (eyeG[1] == G_RING && !shrinking[1]);
  if (!ringShown || mood == E_SURPRISED) { blinkStart = 0; return 0; }
  if (blinkStart == 0 && now >= nextBlinkAt) blinkStart = now;
  if (blinkStart == 0) return 0;

  const uint32_t tClose = 70, tHold = 30, tOpen = 140;
  uint32_t t = now - blinkStart;
  if (t < tClose) { float p = (float)t / tClose; return p * p; }               // 加速闭合
  t -= tClose;
  if (t < tHold) return 1.0f;
  t -= tHold;
  if (t < tOpen) { float p = (float)t / tOpen; return (1 - p) * (1 - p); }     // 减速睁开

  blinkStart = 0;
  if (doubleBlink) { doubleBlink = false; nextBlinkAt = now + 90; }
  else {
    doubleBlink = (random(5) == 0);
    nextBlinkAt = now + (uint32_t)frand(2000, 5500);
  }
  return 0;
}

// 这些表情/元素一直在动，需要每帧重画
static bool continuouslyAnimated() {
  for (int i = 0; i < 2; i++)
    if (eyeG[i] == G_WAVE || eyeG[i] == G_HEART || eyeG[i] == G_LOADING) return true;
  if (mood == E_HAPPY || mood == E_ASLEEP) return true;
  switch (shownExtra) {
    case X_O: case X_QUESTION: case X_SOUND: case X_DOTS: case X_Z: case X_ZZ:
    case X_SUN: case X_RAIN: case X_BELL: case X_PC: return true;
    default: return false;
  }
}

/* ----------------------- 联网结果 ----------------------- */
#define DEG "\xC2\xB0"   // ° 的 UTF-8
#define DOT "\xC2\xB7"   // ·

static void showNote(const char *txt, uint32_t ms) {
  lv_label_set_text(lblNote, txt);
  lv_obj_clear_flag(lblNote, LV_OBJ_FLAG_HIDDEN);
  noteUntil = ms ? millis() + ms : 0;
}

static int lastWxH = -1, lastWxM = 0;
static bool everOnline = false;

static void upperCopy(char *dst, const char *src, size_t n) {
  size_t i = 0;
  for (; src[i] && i < n - 1; i++) dst[i] = toupper((unsigned char)src[i]);
  dst[i] = 0;
}

// 根据网络 / 天气状态拼出时钟页要显示的内容（页面自己判断有没有变化，没变就不重画）
static void updateClockInfo() {
  static const char *wd[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  NetStatus s = Net_Get();
  if (s.wifiOk) everOnline = true;
  ClockInfo ci;
  memset(&ci, 0, sizeof(ci));
  snprintf(ci.date, sizeof(ci.date), "%s %02d.%02d", wd[datetime.dotw % 7], datetime.month, datetime.day);
  snprintf(ci.time, sizeof(ci.time), "%02d:%02d", datetime.hour, datetime.minute);
  ci.bandOn = s.wifiOk;

  bool have = s.weatherOk;
  WeatherKind k = Net_Kind(s.code);
  bool wet = have && (k == WK_RAIN || k == WK_THUNDER || k == WK_SNOW || s.rainProb >= 60);
  if (have && s.rainProb >= 0) {
    ci.barN = (s.rainProb * 30 + 50) / 100;
    ci.barCol = s.rainProb >= 60 ? CP_YL : CP_MG;
    snprintf(ci.barLbl, sizeof(ci.barLbl), "P%d%%", s.rainProb);
  } else {
    ci.barCol = CP_MG_DIM;
    strcpy(ci.barLbl, "P--");
  }
  if (have) { snprintf(ci.tag, sizeof(ci.tag), "%ld" DEG "C", lroundf(s.temp)); ci.tagCol = CP_YL; }
  else      { strcpy(ci.tag, "--" DEG "C"); ci.tagCol = CP_YL_DIM; }
  const char *noRange = "LOW --" DEG "  " DOT "  HIGH --" DEG;

  if (s.apMode) {                       // 配网模式
    strcpy(ci.top, "// SETUP MODE"); ci.topCol = CP_YL; ci.bandOn = false;
    strcpy(ci.tag, "WIFI"); ci.tagCol = CP_CY;
    strlcpy(ci.l1, s.apName, sizeof(ci.l1)); ci.l1Col = CP_CY;
    strcpy(ci.l2, "-> 192.168.4.1");
    strcpy(ci.bottom, "CONNECT PHONE TO HOTSPOT");
    ci.barN = 0; ci.barCol = CP_CY; strcpy(ci.barLbl, "----");
  } else if (s.wifiOk) {                // 在线
    strcpy(ci.top, "// NET LINK OK"); ci.topCol = CP_CY_DIM;
    if (have) {
      upperCopy(ci.l1, Net_KindText(k), sizeof(ci.l1));
      ci.l1Col = wet ? CP_YL : CP_CY;
      upperCopy(ci.l2, s.city, sizeof(ci.l2));
      if (!isnan(s.tmin) && !isnan(s.tmax))
        snprintf(ci.bottom, sizeof(ci.bottom), "LOW %02ld" DEG "  " DOT "  HIGH %02ld" DEG, lroundf(s.tmin), lroundf(s.tmax));
    } else {
      strcpy(ci.l1, "SYNCING"); ci.l1Col = CP_CY;
      if (s.geoOk) upperCopy(ci.l2, s.city, sizeof(ci.l2));
      else strcpy(ci.l2, "LOCATING ...");
      strcpy(ci.bottom, noRange);
    }
  } else if (everOnline) {              // 断网：时间走 RTC，天气保留上次
    strcpy(ci.top, "// NET LINK LOST"); ci.topCol = CP_MG;
    strcpy(ci.l1, "OFFLINE"); ci.l1Col = CP_MG;
    if (have && lastWxH >= 0) snprintf(ci.l2, sizeof(ci.l2), "LAST %02d:%02d", lastWxH, lastWxM);
    else strcpy(ci.l2, "NO DATA");
    strcpy(ci.bottom, "RECONNECTING ...");
    ci.tagCol = CP_YL_DIM;
    ci.barCol = CP_MG_DIM;
  } else {                              // 开机后正在连接
    strcpy(ci.top, "// NET LINKING ..."); ci.topCol = CP_CY_DIM;
    strcpy(ci.l1, "SYNCING"); ci.l1Col = CP_CY;
    strcpy(ci.l2, "CONNECTING ...");
    strcpy(ci.bottom, noRange);
  }
  ClockPage_Set(ci);
}

static void updateNet(uint32_t now) {
  // 网络时间 -> RTC
  struct tm t;
  if (Net_TakeTime(&t)) {
    datetime_t d;
    d.year = t.tm_year + 1900; d.month = t.tm_mon + 1; d.day = t.tm_mday; d.dotw = t.tm_wday;
    d.hour = t.tm_hour; d.minute = t.tm_min; d.second = t.tm_sec;
    PCF85063_Set_All(d);
    RTC_Loop();
  }
  // 树莓派 / 网页发来的表情
  int ex; uint32_t ms;
  if (Net_TakeExpr(&ex, &ms) && ex >= 0 && ex < E_COUNT) {
    setMood((Expr)ex, ms);
    lastInteract = now;
  }

  static uint32_t lastPoll = 0, seenSeq = 0;
  static bool apShown = false;
  if (now - lastPoll < 500) return;
  lastPoll = now;
  NetStatus s = Net_Get();

  // 配网模式：脸下方常驻提示热点名
  if (s.apMode) {
    if (!apShown) {
      char b[64];
      snprintf(b, sizeof(b), LV_SYMBOL_WIFI " %s", s.apName);
      showNote(b, 0);
      apShown = true;
    }
  } else if (apShown) {
    apShown = false;
    showNote(LV_SYMBOL_WIFI " OK", 3000);
  }

  if (s.weatherOk && s.weatherSeq != seenSeq) {
    WeatherKind k = Net_Kind(s.code);
    lastWxH = datetime.hour; lastWxM = datetime.minute;   // 断网时显示 "LAST hh:mm"

    // 开机后第一次拿到天气：用表情播报一次
    if (seenSeq == 0 && mood != E_ASLEEP) {
      bool wet = (k == WK_RAIN || k == WK_THUNDER || k == WK_SNOW || s.rainProb >= 60);
      if (wet) setMood(E_RAINY, 5000);
      else if (k == WK_CLEAR) setMood(E_SUNNY, 5000);
      char n[24];
      snprintf(n, sizeof(n), "%.0f" DEG, s.temp);
      if (!s.apMode) showNote(n, 5000);
    }
    seenSeq = s.weatherSeq;
  }
  if (noteUntil && now > noteUntil) { lv_obj_add_flag(lblNote, LV_OBJ_FLAG_HIDDEN); noteUntil = 0; }
}

/* ----------------------- 每帧更新 ----------------------- */
static void frameTimer(lv_timer_t *) {
  static uint32_t last = millis();
  static uint32_t lastRtc = 0;
  static bool wasActive = true;
  uint32_t now = millis();
  float dt = clampf((now - last) / 1000.0f, 0.005f, 0.1f);
  last = now;

  // 每 2 秒在串口打印一次帧率（静止不动时不重画，fps 会显示偏低，属正常）
  static uint32_t fpsT = 0, fpsN = 0;
  if (now - fpsT >= 2000) {
    extern volatile uint32_t lvRenderMsSum, lvRenderCnt;
    printf("redraw: %.1f fps  render: %lu ms/frame\r\n", lvRenderCnt * 1000.0f / (now - fpsT),
           lvRenderCnt ? (unsigned long)(lvRenderMsSum / lvRenderCnt) : 0UL);
    lvRenderMsSum = lvRenderCnt = 0;
    fpsT = now; fpsN = 0;
  }

  serialCommand();
  updateNet(now);
  updateImu();
  beepUpdate(now);
  updateMood(now);
  updateBehaviors(now);

  if (now - lastRtc >= 1000 || lastRtc == 0) {
    lastRtc = now;
    RTC_Loop();
    updateClockInfo();
  }
  if (clockShown && now - clockShownAt > CLOCK_PAGE_MS) showClock(false);
  ClockPage_Tick(now, clockShown);

  const float t = now / 1000.0f;
  animT = t;
  const ExprDef &d = EXPR[mood];

  // 视线
  float lx = d.freeLook ? lookTX : d.lookX;
  float ly = d.freeLook ? lookTY : d.lookY;
  bool sleepy = (mood == E_DROWSY || mood == E_ASLEEP);
  spLookX.step(lx, dt, sleepy ? 1.6f : 4.2f, 0.6f);
  spLookY.step(ly, dt, sleepy ? 1.6f : 4.2f, 0.6f);

  // 一直在动的小动作（叠加在弹簧之后，不被弹簧抹平）
  float bx = 0, by = 0;
  if (mood == E_HAPPY)  by = -fabsf(4.0f * sinf(t * 8.0f));
  if (mood == E_DIZZY)  { bx = 7 * sinf(t * 5); by = 4 * cosf(t * 5); }
  if (mood == E_ASLEEP) by = 2.5f * sinf(t * 1.1f);

  // 每只眼睛：符号变了就"缩小 -> 换符号 -> 弹出"
  bool active = false;
  for (int i = 0; i < 2; i++) {
    uint8_t want = i ? d.gR : d.gL;
    if (want != eyeG[i] && !shrinking[i]) { shrinking[i] = true; shrinkAt[i] = now; }
    if (shrinking[i]) {
      float p = (now - shrinkAt[i]) / 80.0f;
      if (p >= 1) {
        eyeG[i] = i ? EXPR[mood].gR : EXPR[mood].gL;
        shrinking[i] = false;
        spPop[i].x = 0.2f; spPop[i].v = 0;
        eyeS[i] = 0.2f;
      } else eyeS[i] = 1 - 0.8f * p * p;
      active = true;
    } else {
      spPop[i].step(1.0f, dt, 5.5f, 0.42f);
      eyeS[i] = spPop[i].x;
      active |= spPop[i].moving(1.0f) || fabsf(spPop[i].x - 1) > 0.004f;
    }
    float rT = (eyeG[i] == G_RING) ? (i ? d.rR : d.rL) : 27;
    spR[i].step(rT, dt, 5.0f, 0.45f);
    active |= spR[i].moving(rT);

    int side = i == 0 ? -1 : 1;
    eyeX[i] = 240 + side * EYE_DX + spLookX.x + bx;
    eyeY[i] = EYE_Y + spLookY.x + by;
  }

  // 附加元素换了就重新浮现
  if (d.extra != shownExtra) { shownExtra = d.extra; spExtra.x = 0; spExtra.v = 0; }
  spExtra.step(1.0f, dt, 3.5f, 0.7f);

  blinkNow = blinkAmount(now);

  active |= blinkNow > 0 || blinkStart != 0;
  active |= spLookX.moving(lx) || spLookY.moving(ly);
  active |= spExtra.x < 0.995f;
  active |= continuouslyAnimated();

  // 只重画真正有东西的小块区域（两只眼睛 + 附加元素），新旧位置都要重画才能擦掉旧图；
  // 画面静止时完全不重画。重画面积越小，CPU 写显存越少，越不容易干扰屏幕读显存。
  static lv_area_t prevBox[4];
  static int prevN = 0;
  lv_area_t cur[4];
  int n = 0;
  auto add = [&](float x1, float y1, float x2, float y2) {
    cur[n].x1 = (lv_coord_t)x1; cur[n].y1 = (lv_coord_t)y1;
    cur[n].x2 = (lv_coord_t)x2; cur[n].y2 = (lv_coord_t)y2; n++;
  };
  for (int i = 0; i < 2; i++) {
    float h = max(spR[i].x, 28.0f) * max(eyeS[i], 1.0f) + 12;
    add(eyeX[i] - h, eyeY[i] - h, eyeX[i] + h, eyeY[i] + h);
  }
  switch (shownExtra) {     // 各元素的范围（y2 已含浮出时的 14px 偏移）
    case X_SMILE:    add(218, 238, 262, 284); break;
    case X_O:        add(220, 264, 260, 314); break;
    case X_BLUSH:    add(eyeX[0] - 30, EYE_Y + 28, eyeX[1] + 30, EYE_Y + 52); break;
    case X_QUESTION: add(322, 118, 374, 200); break;
    case X_SOUND:
      add(eyeX[0] - 68, eyeY[0] - 32, eyeX[0] - 36, eyeY[0] + 32);
      add(eyeX[1] + 36, eyeY[1] - 32, eyeX[1] + 68, eyeY[1] + 32);
      break;
    case X_DOTS:     add(198, 276, 282, 314); break;
    case X_Z:        add(308, 132, 352, 188); break;
    case X_ZZ:       add(296, 108, 372, 192); break;
    case X_SUN:      add(204, 264, 276, 350); break;
    case X_RAIN:     add(184, 254, 292, 342); break;
    case X_BELL:     add(194, 262, 286, 342); break;
    case X_PC:       add(200, 270, 276, 348); break;
    default: break;
  }
  if (!clockShown && (active || wasActive)) {
    for (int k = 0; k < prevN; k++) lv_obj_invalidate_area(face, &prevBox[k]);
    for (int k = 0; k < n; k++) lv_obj_invalidate_area(face, &cur[k]);
  }
  for (int k = 0; k < n; k++) prevBox[k] = cur[k];
  prevN = n;
  wasActive = active;
}

/* ----------------------- 入口 ----------------------- */
void setup() {
  Serial.begin(115200);

  I2C_Init();
  TCA9554PWR_Init(0x00);
  Set_EXIO(EXIO_PIN8, Low);           // 关蜂鸣器
  PCF85063_Init();
  rtcSyncFromBuildTime();
  QMI8658_Init();
  setAccODR(acc_odr_norm_250);

  LCD_Init();
  Set_Backlight(BACKLIGHT_LEVEL);
  Lvgl_Init();

  buildUI();
  lastInteract = millis();
  lv_timer_create(frameTimer, 16, NULL);
  Net_Begin();
}

void loop() {
  Lvgl_Loop();
  vTaskDelay(pdMS_TO_TICKS(2));
}
