# Tomieye

基于 **Waveshare ESP32-S3-Touch-LCD-2.1**（480×480 圆屏）的桌面小伙伴：线稿风格的眼睛表情、触摸互动、WiFi 校时，还有一页赛博朋克风格的时钟 / 天气。

> 本地 sketch 文件夹叫 `NomiEyes`（Arduino 要求 `.ino` 文件和文件夹同名）。

## 功能

- 20 个线稿表情。默认表情是圆环加高光点，带眨眼和随机小动作
- 触摸屏幕切换表情、打开时钟页
- WiFi 配网（AP 热点 + 网页配置）、NTP 校时（写入板载 PCF85063 RTC）、按 IP 定位获取天气（Open-Meteo）
- 「C1 霓虹故障」时钟 / 天气页：带色散的大号时间、警示条纹日期、降水概率条、不定时的故障抖动效果
- HTTP 接口：`/expr?n=1..20&ms=`、`/status`、`/forget`（访问 `http://nomieyes.local`）
- 串口命令：发送 `1`–`20` 切换表情，`0` 恢复自动

## 硬件

- Waveshare ESP32-S3-Touch-LCD-2.1（ESP32-S3R8、ST7701S RGB 屏、CST820 触摸、QMI8658 IMU、PCF85063 RTC、TCA9554 IO 扩展）

## 编译

- Arduino IDE 2.x，ESP32 核心 3.0.x
- 开发板：`ESP32S3 Dev Module`，Flash 16MB，PSRAM **OPI**，分区 `16M Flash (3MB APP/9.9MB FATFS)`
- 库：**LVGL 8.3.10**。把 `extras/lv_conf.h` 复制到 `libraries/lvgl/src/lv_conf.h`
  - 建议把 `lvgl/src/demos` 和 `lvgl/src/examples` 移出库目录，可以大幅缩短编译时间

命令行编译：

```sh
arduino-cli compile --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB" NomiEyes
```

## 目录

| 路径 | 内容 |
|---|---|
| `NomiEyes.ino` | 主程序：表情、动画、触摸、页面切换 |
| `ClockPage.*` | 霓虹故障时钟 / 天气页 |
| `NetService.*` | WiFi、配网、NTP、定位、天气、HTTP 接口 |
| `Display_ST7701.*`、`LVGL_Driver.*`、`Touch_CST820.*`、`RTC_PCF85063.*`、`Gyro_QMI8658.*`、`TCA9554PWR.*`、`I2C_Driver.*` | 硬件驱动（基于 Waveshare 示例代码修改） |
| `font_nf_*.c` | 由 `tools/mkfont.py` 生成的 LVGL 字体 |
| `design/` | 设计图；`design/fonts_OFL/` 是字体许可证 |
| `tools/` | 字体生成、字体检查、设计图绘制脚本（Python + Pillow） |
| `extras/lv_conf.h` | 本项目使用的 LVGL 配置 |

## 字体

- [Tektur](https://github.com/hyvyys/Tektur)
- [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono)

两款字体都采用 SIL Open Font License 1.1，许可证文本见 `design/fonts_OFL/`。

## 路线图

- [x] v1 眼睛、触摸、时钟
- [x] v2 线稿表情、WiFi / NTP / 天气、C1 时钟页
- [ ] v3 通过 USB 串口连接树莓派语音助手：用 `state` / `emo` / `lvl` / `ping` 命令驱动表情，说话时眼睛随音量动
