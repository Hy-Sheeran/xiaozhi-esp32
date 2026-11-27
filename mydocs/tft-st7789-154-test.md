# 1.54" TFT 240×240（ST7789 + SPI）点亮测试

> 记录日期：2026-11-22
> 硬件：芯路城 ESP32-S3-WROOM-1-N16R8 + 1.54 寸 8 针 240×240 TFT
> 结果：**点亮成功**，颜色、图案、坐标全部正确
> 代码：`C:\workspace\esp32\hello_world\main\screen_test.c`（独立于音频代码）

---

## 一、硬件与接线

屏幕为 8 针 SPI 模块，典型丝印：`VCC / GND / SCL / SDA / RES / DC / CS / BL`。

| 屏幕引脚 | 接到 ESP32-S3 | 说明 |
| --- | --- | --- |
| VCC | 3V3 | 不要接 5V0（该板 5V0 默认不输出，见板级文档） |
| GND | GND | 必须共地 |
| SCL / SCK / CLK | GPIO39 | SPI 时钟 |
| SDA / MOSI / SDI | GPIO40 | SPI 数据 |
| RES / RST | GPIO1 | 复位 |
| DC / RS | GPIO21 | 命令/数据选择 |
| CS | GPIO47 | 片选 |
| BL / BLK / LED | GPIO2 | 背光，高电平点亮 |

**引脚选择理由（避开所有冲突）：**

| 占用 | GPIO |
| --- | --- |
| 音频 I2S（duplex） | 4 / 5 / 6 / 7 |
| Octal PSRAM | 33 ~ 37 |
| 板载 RGB | 48 |
| USB-JTAG | 19 / 20 |
| UART0 | 43 / 44 |
| Strapping | 0 / 45 / 46 |
| **屏幕（本次）** | **39 / 40 / 47 / 21 / 1 / 2** |

所以屏幕测试时音频线不用拔，两者互不影响。

---

## 二、软件配置

| 项 | 值 | 备注 |
| --- | --- | --- |
| 驱动 | `esp_lcd_new_panel_st7789` | IDF 内置组件 `esp_lcd` |
| 总线 | `SPI2_HOST` | 避开 PSRAM 用的 SPI0/1 |
| 时钟 | 40 MHz | 飞线先保守，稳定后可试 80 MHz |
| SPI 模式 | mode 0 | ST7789 支持 mode 0 / 3 |
| 色深 | RGB565，16 bpp | |
| `data_endian` | `LCD_RGB_DATA_ENDIAN_LITTLE` | **关键**，见下 |
| 反色 | `esp_lcd_panel_invert_color(true)` | 1.54" IPS 需要 |
| 背光 | GPIO2 输出高电平 | |

### 2.1 为什么选 `LCD_RGB_DATA_ENDIAN_LITTLE`

- ESP-IDF 的 ST7789 驱动默认发送 `RAMCTRL(0xB0)` 为大端模式（`0xf0`）。
- 但 `uint16_t` 在 ESP32 内存里是**小端**存放（0xF800 存成字节 `00 F8`），SPI 按内存顺序先发 `00` 再发 `F8`。
- 如果屏按大端解析，红色 0xF800 会变成 0x00F8（绿）。
- 因此配置 `data_endian = LCD_RGB_DATA_ENDIAN_LITTLE`，让屏按小端接收，`uint16_t` 数据可直接送入，无需手动交换字节。

> 官方 LVGL 示例走的是相反路线：保持大端，在送屏前手动 `lv_draw_sw_rgb565_swap()`。两种做法等价，任选一种。

### 2.2 颜色 / 镜像的排查开关

代码顶部留了两个宏，出问题时改一个数字重新编译即可：

| 现象 | 改法 |
| --- | --- |
| 颜色明显不对（红变绿等） | `LCD_DATA_LITTLE_ENDIAN` 1 ↔ 0 |
| 黑白颠倒 | `LCD_INVERT_COLOR` 1 ↔ 0 |
| 图像上下/左右反 | 加 `esp_lcd_panel_mirror()` |
| 图像转 90° | `esp_lcd_panel_swap_xy()` |
| 有偏移/黑边 | `esp_lcd_panel_set_gap()` |

---

## 三、测试程序做了什么

`screen_test()`：

1. 初始化 SPI2 → 面板 IO → ST7789 → 复位 → 初始化 → 反色 → 开显示 → 开背光
2. 全屏依次刷 **红 → 绿 → 蓝 → 白 → 黑**，每色 1.5 秒（串口同步打印）
3. 最后显示测试图案并停住：
   - 白色边框
   - 两条白色对角线
   - 青色中心十字
   - 四角 40×40 彩块：左上红、右上绿、左下蓝、右下黄

**判据：** 颜色顺序一致、四角位置一致、图案无多余线条。

---

## 四、遇到的问题：分块刷屏出现一条多余白线

### 4.1 现象

第一版测试中，整体颜色和图案都正确，但**右下黄块的上边多出一条白线**，一直延伸到屏幕中部。

### 4.2 根因：`draw_bitmap` 是异步的，缓冲区被提前改写

刷屏按 40 行一块、共 6 块发送。`esp_lcd_panel_draw_bitmap()` 的调用链是：

```
esp_lcd_panel_draw_bitmap()
  -> esp_lcd_panel_io_tx_color()
    -> spi_device_queue_trans()      // 只把事务排进队列就返回
```

也就是说**函数返回时，数据可能还在 DMA 传输中**，而 SPI 驱动直接拿用户传入的 buffer 当 DMA 源。

原来的代码每块都复用同一块缓冲区：

```c
for (y0 = 0; y0 < 240; y0 += 40) {
    fill(buf);                                   // ① 改写缓冲区
    draw_bitmap(..., buf);                       // ② 排队发送（异步）
}
// 下一轮 ① 发生在 ② 还没发完的时候 → 接缝处的行被下一块内容污染
```

因为 `trans_queue_depth = 1`，**阻塞发生在 draw 调用时**（队列满才等），而 buffer 的改写发生在 draw **之前** —— 正好卡在上一块还在传输的窗口里。表现为分块边界上偶尔出现一行错数据。

### 4.3 解决：双缓冲

分配两块缓冲区交替使用：

```c
static uint16_t *s_blk[2];
static int s_buf_idx = 0;

static uint16_t *take_buf(void)
{
    s_buf_idx ^= 1;
    return s_blk[s_buf_idx];
}
```

安全性论证：

- 第 N 块写 buffer A，draw 排队；
- 第 N+1 块写 buffer B，draw 排队 —— 此时若 A 还在传输，`queue_trans` 会阻塞直到 A 完成；
- 第 N+2 块再写 A 时，A 必然早已发完。

重烧后白线消失，验证通过。

### 4.4 通用结论

> **ESP-IDF 的 `esp_lcd_panel_draw_bitmap()` 返回 ≠ 数据已发完。**
> 只要在连续发送期间改写同一块缓冲区，就可能在屏幕上出现接缝、错行、撕裂。
> 处理办法三选一：
> 1. **双缓冲**（最简单，本次采用）
> 2. 注册 `on_color_trans_done` 回调，用信号量等待传输完成
> 3. 每次只画一整帧，帧间留足时间且不复用 buffer

这个坑只在**分块刷屏**时明显；整屏单块发送时即使复用 buffer 也不容易看出来，但本质上同样不安全。

---

## 五、验证结果

| 项 | 结果 |
| --- | --- |
| 背光点亮 | ✅ |
| SPI 通信 / ST7789 初始化 | ✅ 所有 esp_lcd API 返回 ESP_OK |
| 红 / 绿 / 蓝 / 白 / 黑 全屏 | ✅ 顺序正确 |
| 白边框 + 对角线 + 中心十字 | ✅ |
| 四角彩块位置 | ✅ 左上红、右上绿、左下蓝、右下黄 |
| 分块接缝 | ✅ 双缓冲后无多余线条 |

---

## 六、相关文件

| 文件 | 说明 |
| --- | --- |
| `C:\workspace\esp32\hello_world\main\screen_test.c` | 屏幕测试实现 |
| `C:\workspace\esp32\hello_world\main\hello_world_main.c` | `app_main` 调用 `screen_test()`；音频 duplex 代码保留为注释 |
| `mydocs\board-xinlucity-s3-n16r8.md` §5.7 | 屏幕章节与引脚建议 |

---

## 七、下一步

1. 屏幕接入小智：新增板级，配置 `CONFIG_LCD_ST7789_240X240`（SPI 模式不对时试 `_7PIN`）。
2. 接上 LVGL 显示层（`main/display/lcd_display.cc`），验证文字/表情。
3. 若要用触摸，需确认这块屏是否带触摸 IC（8 针通常不带）。
