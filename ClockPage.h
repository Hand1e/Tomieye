#pragma once
/*
 * 时钟 / 天气页 —— "C1 霓虹故障" 风格（见 design/clock_C1_states.png）
 * 整页用一个对象自己画；内容没变化时完全不重画，
 * 只有每 20~40 秒一次、持续 0.3 秒的"故障抖动"会重画时间那一条。
 */
#include <lvgl.h>

// 常用颜色（0xRRGGBB）
#define CP_CY      0x00F0FF
#define CP_CY_DIM  0x00A8B2
#define CP_MG      0xFF2BD6
#define CP_MG_DIM  0x80156B
#define CP_YL      0xFCEE0A
#define CP_YL_DIM  0x716B05

struct ClockInfo {          // 用前请 memset 为 0（页面用 memcmp 判断是否需要重画）
  char top[28];             // 顶部状态行  "// NET LINK OK"
  uint32_t topCol;
  bool bandOn;              // 警示条亮 / 暗
  char date[16];            // "WED 11.25"
  char time[6];             // "16:24"
  uint8_t barN;             // 横条点亮格数 0..30
  uint32_t barCol;
  char barLbl[8];           // "P20%"
  char tag[8];              // 黄色标签里的字 "12°C"
  uint32_t tagCol;
  char l1[24];              // 标签右侧第一行 "CLOUDY"
  uint32_t l1Col;
  char l2[24];              // 第二行 "SHANGHAI"
  char bottom[32];          // 最下面一行 "LOW 09° · HIGH 15°"
};

lv_obj_t *ClockPage_Create(lv_obj_t *parent);
void ClockPage_Set(const ClockInfo &ci);
void ClockPage_Tick(uint32_t now, bool visible);
