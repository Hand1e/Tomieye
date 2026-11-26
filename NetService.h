#pragma once
/*
 * NetService — WiFi 配网 / NTP 校时 / IP 定位 + 天气 / HTTP 接口
 * 全部跑在独立的 FreeRTOS 任务里（核心 0），网络卡住也不会影响眼睛动画。
 * 主循环只通过下面这几个函数取结果，不直接碰网络。
 */
#include <Arduino.h>
#include <time.h>

struct NetStatus {
  bool wifiOk;          // 已连上路由器
  bool apMode;          // 处于配网热点模式
  char apName[24];      // 配网热点名
  char ip[16];
  bool timeSynced;      // NTP 已校时
  bool geoOk;           // 已拿到位置
  char city[32];
  bool weatherOk;
  float temp, tmin, tmax;
  int code;             // WMO 天气代码
  int rainProb;         // 今日最大降水概率 %
  uint32_t weatherSeq;  // 每更新一次天气 +1
};

// 天气大类
enum WeatherKind { WK_CLEAR, WK_CLOUDY, WK_FOG, WK_RAIN, WK_SNOW, WK_THUNDER };

void Net_Begin();
NetStatus Net_Get();
bool Net_TakeTime(struct tm *out);            // 有新的网络时间要写进 RTC 时返回 true
bool Net_TakeExpr(int *expr, uint32_t *ms);   // HTTP /expr 收到的表情请求（expr 从 0 开始）
WeatherKind Net_Kind(int code);
const char *Net_KindText(WeatherKind k);
