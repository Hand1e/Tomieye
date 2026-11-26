/*****************************************************************************
  | File        :   LVGL_Driver.c
  
  | help        : 
    The provided LVGL library file must be installed first
******************************************************************************/
#include "LVGL_Driver.h"

lv_disp_drv_t disp_drv;

static lv_disp_draw_buf_t draw_buf;
void* buf1 = NULL;
void* buf2 = NULL;
// static lv_color_t buf1[ LVGL_BUF_LEN ];
// static lv_color_t buf2[ LVGL_BUF_LEN ];
// static lv_color_t* buf1 = (lv_color_t*) heap_caps_malloc(LVGL_BUF_LEN, MALLOC_CAP_SPIRAM);
// static lv_color_t* buf2 = (lv_color_t*) heap_caps_malloc(LVGL_BUF_LEN, MALLOC_CAP_SPIRAM);
    


/* Serial debugging */
void Lvgl_print(const char * buf)
{
    // Serial.printf(buf);
    // Serial.flush();
}

/*  Display flushing 
    Displays LVGL content on the LCD
    This function implements associating LVGL data to the LCD screen
*/
void Lvgl_Display_LCD( lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_p )
{
  // [NomiEyes] direct_mode：LVGL 只重画变化的区域，直接画在显存里。
  // 一帧的最后一块画完后，等屏幕 VSYNC 再把整块显存切过去（只换指针，不拷贝），避免撕裂。
  // 注意顺序：先切换，再等 VSYNC。切换要到下一帧开始才真正生效，
  // 等到 VSYNC 后屏幕才确实不再读旧显存，LVGL 才能安全地在旧显存上画下一帧。
  if (lv_disp_flush_is_last(disp_drv)) {
    LCD_addWindow(0, 0, ESP_PANEL_LCD_WIDTH - 1, ESP_PANEL_LCD_HEIGHT - 1, (uint8_t *)&color_p->full);
    if (sem_gui_ready && sem_vsync_end) {
      xSemaphoreTake(sem_vsync_end, 0);          // 清掉残留的旧信号
      xSemaphoreGive(sem_gui_ready);
      xSemaphoreTake(sem_vsync_end, pdMS_TO_TICKS(50));
    }
  }
  lv_disp_flush_ready( disp_drv );
}
// [NomiEyes] 渲染耗时统计（不含等 VSYNC），供串口打印
volatile uint32_t lvRenderMsSum = 0, lvRenderCnt = 0;
static void Lvgl_Monitor(lv_disp_drv_t *drv, uint32_t time_ms, uint32_t px) {
  lvRenderMsSum += time_ms; lvRenderCnt++;
}
/*Read the touchpad*/
void Lvgl_Touchpad_Read( lv_indev_drv_t * indev_drv, lv_indev_data_t * data )
{
  Touch_Read_Data();
  if (touch_data.points != 0x00) {
    data->point.x = touch_data.x;
    data->point.y = touch_data.y;
    data->state = LV_INDEV_STATE_PR;
  } else {
    data->state = LV_INDEV_STATE_REL;
  }
  if (touch_data.gesture != NONE ) {    
  }
  touch_data.x = 0;
  touch_data.y = 0;
  touch_data.points = 0;
  touch_data.gesture = NONE;
}
void example_increase_lvgl_tick(void *arg)
{
    /* Tell LVGL how many milliseconds has elapsed */
    lv_tick_inc(EXAMPLE_LVGL_TICK_PERIOD_MS);
}
void Lvgl_Init(void)
{
  lv_init();
  esp_lcd_rgb_panel_get_frame_buffer(panel_handle, 2, &buf1, &buf2);                                          
  lv_disp_draw_buf_init( &draw_buf, buf1, buf2, ESP_PANEL_LCD_WIDTH * ESP_PANEL_LCD_HEIGHT);           

  /*Initialize the display*/
  lv_disp_drv_init( &disp_drv );
  /*Change the following line to your display resolution*/
  disp_drv.hor_res = LCD_HEIGHT;
  disp_drv.ver_res = LCD_WIDTH;
  disp_drv.flush_cb = Lvgl_Display_LCD;
  disp_drv.full_refresh = 0;                    // [NomiEyes] 不再每帧整屏重画
  disp_drv.direct_mode = 1;                     // [NomiEyes] 直接画进显存，只画变化区域
  disp_drv.monitor_cb = Lvgl_Monitor;
  disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register( &disp_drv );

  /*Initialize the (dummy) input device driver*/
  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init( &indev_drv );
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = Lvgl_Touchpad_Read;
  lv_indev_drv_register( &indev_drv );

  const esp_timer_create_args_t lvgl_tick_timer_args = {
    .callback = &example_increase_lvgl_tick,
    .name = "lvgl_tick"
  };
  esp_timer_handle_t lvgl_tick_timer = NULL;
  esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer);
  esp_timer_start_periodic(lvgl_tick_timer, EXAMPLE_LVGL_TICK_PERIOD_MS * 1000);

}
void Lvgl_Loop(void)
{
  lv_timer_handler(); /* let the GUI do its work */
  // vTaskDelay(pdMS_TO_TICKS(5));
}
