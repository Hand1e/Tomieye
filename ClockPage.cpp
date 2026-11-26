#include "ClockPage.h"
#include <Arduino.h>
#include <string.h>

LV_FONT_DECLARE(nf_time);
LV_FONT_DECLARE(nf_tag);
LV_FONT_DECLARE(nf_date);
LV_FONT_DECLARE(nf_mono18);
LV_FONT_DECLARE(nf_mono15);
LV_FONT_DECLARE(nf_mono13);

#define BG_HEX   0x06040C
#define INK_HEX  0x0A0A0A
#define WH_HEX   0xE6F0FF

#define TIME_CY      212          // 时间中心
#define TIME_Y0      140          // 时间区域（含错位 / 噪点）上下界
#define TIME_Y1      292
#define BAND_Y0      108          // 警示条
#define BAND_Y1      134
#define GLITCH_MS    300

static lv_obj_t *page;
static ClockInfo info;
static lv_draw_ctx_t *ctx;

// 故障抖动
struct Slice { int16_t y, h, dx; };
static const Slice STATIC_SLICES[] = {{178, 7, 14}, {205, 4, -10}, {236, 6, 8}};
static Slice gSlices[6];
static int gSliceN = 0;
static struct { int16_t x, y, w; uint32_t col; } gNoise[3];
static bool glitching = false;
static uint32_t glitchEnd = 0, nextGlitch = 0, nextShuffle = 0;
static bool wasVisible = false;

static inline lv_color_t C(uint32_t hex) { return lv_color_hex(hex); }
static uint32_t dimHex(uint32_t c, float k) {
  uint32_t r = ((c >> 16) & 0xFF) * k, g = ((c >> 8) & 0xFF) * k, b = (c & 0xFF) * k;
  return (r << 16) | (g << 8) | b;
}

/* ---------------- 绘制小工具 ---------------- */
static void fill(int x1, int y1, int x2, int y2, uint32_t col, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = C(col);
  d.bg_opa = opa;
  lv_area_t a = {(lv_coord_t)x1, (lv_coord_t)y1, (lv_coord_t)x2, (lv_coord_t)y2};
  lv_draw_rect(ctx, &d, &a);
}

// align: 0 = x 为左边，1 = x 为中心；cy = 字形（以数字 0 为准）的垂直中心
static void text(const char *s, int x, int cy, const lv_font_t *f, uint32_t col, int align,
                 lv_blend_mode_t bm = LV_BLEND_MODE_NORMAL) {
  if (!s || !*s) return;
  lv_point_t sz;
  lv_txt_get_size(&sz, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_font_glyph_dsc_t g;
  lv_font_get_glyph_dsc(f, &g, '0', 0);
  int y1 = cy - ((f->line_height - f->base_line) - g.ofs_y - g.box_h / 2);
  int x1 = align ? x - sz.x / 2 : x;
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.font = f;
  d.color = C(col);
  d.blend_mode = bm;
  lv_area_t a = {(lv_coord_t)x1, (lv_coord_t)y1, (lv_coord_t)(x1 + sz.x + 2), (lv_coord_t)(y1 + f->line_height)};
  lv_draw_label(ctx, &d, &a, s, NULL);
}

// 发光框：本体 + 两圈半透明外框，模拟霓虹光晕（不做真模糊，太耗性能）
static void glowBox(int x1, int y1, int x2, int y2, uint32_t col) {
  fill(x1 - 6, y1 - 6, x2 + 6, y2 + 6, col, 22);
  fill(x1 - 3, y1 - 3, x2 + 3, y2 + 3, col, 50);
  fill(x1, y1, x2, y2, col);
}

static bool clipHits(int y0, int y1) { return !(ctx->clip_area->y2 < y0 || ctx->clip_area->y1 > y1); }

/* ---------------- 各部分 ---------------- */
static void drawBand() {
  if (!clipHits(BAND_Y0 - 8, BAND_Y1 + 8)) return;
  uint32_t bc = info.bandOn ? CP_YL : dimHex(CP_YL, 0.35f);
  fill(0, BAND_Y0, 479, BAND_Y1, bc);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = C(INK_HEX);
  for (int k = 0; k < 23; k++) {
    int x = k * 22 - 26;
    lv_point_t p[4] = {{(lv_coord_t)x, BAND_Y1}, {(lv_coord_t)(x + 11), BAND_Y1},
                       {(lv_coord_t)(x + 37), BAND_Y0}, {(lv_coord_t)(x + 26), BAND_Y0}};
    lv_draw_polygon(ctx, &d, p, 4);
  }
  if (info.bandOn) glowBox(170, 104, 310, 138, bc);
  else fill(170, 104, 310, 138, bc);
  text(info.date, 240, 121, &nf_date, INK_HEX, 1);
}

static void drawTimeSeg(int y0, int y1, int dx, int off) {
  lv_area_t band = {0, (lv_coord_t)y0, 479, (lv_coord_t)y1};
  lv_area_t clip;
  const lv_area_t *orig = ctx->clip_area;
  if (!_lv_area_intersect(&clip, orig, &band)) return;
  ctx->clip_area = &clip;
  text(info.time, 240 - off + dx, TIME_CY, &nf_time, CP_MG, 1, LV_BLEND_MODE_ADDITIVE);
  text(info.time, 240 + off + dx, TIME_CY, &nf_time, CP_CY, 1, LV_BLEND_MODE_ADDITIVE);
  text(info.time, 240 + dx, TIME_CY, &nf_time, WH_HEX, 1);
  ctx->clip_area = orig;
}

static void drawTime() {
  if (!clipHits(TIME_Y0, TIME_Y1)) return;
  const Slice *sl = glitching ? gSlices : STATIC_SLICES;
  int n = glitching ? gSliceN : (int)(sizeof(STATIC_SLICES) / sizeof(STATIC_SLICES[0]));
  int off = glitching ? 9 : 5;
  // 切片之间的普通区域 + 错位的切片（切片按 y 升序、不重叠）
  int y = TIME_Y0;
  for (int i = 0; i < n; i++) {
    if (sl[i].y > y) drawTimeSeg(y, sl[i].y - 1, 0, off);
    drawTimeSeg(sl[i].y, sl[i].y + sl[i].h - 1, sl[i].dx, off);
    y = sl[i].y + sl[i].h;
  }
  drawTimeSeg(y, TIME_Y1, 0, off);
  if (glitching)
    for (auto &z : gNoise) fill(z.x, z.y, z.x + z.w, z.y + 2, z.col);
}

static void drawBar() {
  if (!clipHits(280, 296)) return;
  for (int i = 0; i < 30; i++) {
    int x = 120 + i * 8;
    fill(x, 284, x + 4, 292, i < info.barN ? info.barCol : dimHex(info.barCol, 0.18f));
  }
  text(info.barLbl, 386, 288, &nf_mono13, info.barCol, 1);
}

static void drawWeather() {
  if (!clipHits(300, 400)) return;
  bool lit = info.tagCol == CP_YL || info.tagCol == CP_CY;
  if (lit) glowBox(132, 312, 222, 360, info.tagCol);
  else fill(132, 312, 222, 360, info.tagCol);
  text(info.tag, 177, 336, strlen(info.tag) <= 5 ? &nf_tag : &nf_date, INK_HEX, 1);
  text(info.l1, 236, 324, &nf_mono18, info.l1Col, 0);
  text(info.l2, 236, 348, &nf_mono15, dimHex(CP_CY, 0.65f), 0);
  text(info.bottom, 240, 386, &nf_mono15, dimHex(WH_HEX, 0.65f), 1);
}

static void drawScanlines() {
  const lv_area_t *c = ctx->clip_area;
  int y = c->y1 + (3 - c->y1 % 3) % 3;
  for (; y <= c->y2; y += 3) fill(c->x1, y, c->x2, y, 0x000000, 84);
}

static void drawCb(lv_event_t *e) {
  ctx = lv_event_get_draw_ctx(e);
  if (clipHits(60, 88)) text(info.top, 240, 74, &nf_mono13, info.topCol, 1);
  drawBand();
  drawTime();
  drawBar();
  drawWeather();
  drawScanlines();
}

/* ---------------- 对外接口 ---------------- */
lv_obj_t *ClockPage_Create(lv_obj_t *parent) {
  memset(&info, 0, sizeof(info));
  page = lv_obj_create(parent);
  lv_obj_remove_style_all(page);
  lv_obj_set_size(page, 480, 480);
  lv_obj_set_pos(page, 0, 0);
  lv_obj_set_style_bg_color(page, C(BG_HEX), 0);
  lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
  lv_obj_clear_flag(page, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(page, drawCb, LV_EVENT_DRAW_MAIN, NULL);
  return page;
}

void ClockPage_Set(const ClockInfo &ci) {
  if (memcmp(&ci, &info, sizeof(info)) == 0) return;
  bool onlyTime = memcmp(&ci, &info, offsetof(ClockInfo, time)) == 0 &&
                  memcmp((const char *)&ci + offsetof(ClockInfo, barN), (const char *)&info + offsetof(ClockInfo, barN),
                         sizeof(info) - offsetof(ClockInfo, barN)) == 0;
  info = ci;
  if (onlyTime) {
    lv_area_t a = {0, TIME_Y0, 479, TIME_Y1};
    lv_obj_invalidate_area(page, &a);
  } else lv_obj_invalidate(page);
}

static void shuffleGlitch() {
  // 随机生成 3~5 条不重叠的错位切片（按 y 升序）
  gSliceN = 3 + random(3);
  int y = 158;
  for (int i = 0; i < gSliceN; i++) {
    int h = 3 + random(12);
    y += random(4, 18);
    if (y + h > 266) { gSliceN = i; break; }
    int dx = random(10, 34) * (random(2) ? 1 : -1);
    gSlices[i] = {(int16_t)y, (int16_t)h, (int16_t)dx};
    y += h;
  }
  for (auto &z : gNoise) {
    z.x = random(80, 340); z.y = random(160, 262); z.w = random(30, 90);
    z.col = random(2) ? CP_CY : CP_MG;
  }
}

void ClockPage_Tick(uint32_t now, bool visible) {
  if (!visible) { wasVisible = false; glitching = false; return; }
  if (!wasVisible) { wasVisible = true; nextGlitch = now + random(4000, 9000); }   // 进页面后不久先抖一次
  lv_area_t a = {0, TIME_Y0, 479, TIME_Y1};
  if (!glitching && now >= nextGlitch) {
    glitching = true;
    glitchEnd = now + GLITCH_MS;
    nextShuffle = 0;
  }
  if (!glitching) return;
  if (now >= glitchEnd) {
    glitching = false;
    nextGlitch = now + random(20000, 40000);
    lv_obj_invalidate_area(page, &a);
    return;
  }
  if (now >= nextShuffle) {
    shuffleGlitch();
    nextShuffle = now + 60;
    lv_obj_invalidate_area(page, &a);
  }
}
