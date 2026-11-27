# 芯路城 ESP32-S3 开发板（WROOM-1-N16R8）资料与迁移清单

> 用途：新板到货后，按本文档重新配置 `C:\workspace\esp32\hello_world` 并复验 P3.1 / P3.2 / 屏幕。
> 归档日期：2026-11-16。

## 一、资料位置

| 文件 | 内容 |
| --- | --- |
| `tmp/board61.txt` | 厂家介绍页正文（去标签后） |
| `tmp/board61_img/pinout.jpg` | **官方引脚定义图（8828×6259）—— 引脚以这张为准** |
| `tmp/board61_img/inout_marked.png` | 引脚图上圈出的 IN-OUT 焊盘位置 |
| `tmp/board61_img/pad_hi5.png` | IN-OUT 焊盘 8 倍放大（两块箭头形焊盘） |
| `tmp/board61_img/b.png` `c.png` | 双 Type-C 与 IN-OUT 焊盘的厂家红字注释 |
| `tmp/board61_img/doc1.pdf` | **板级原理图**（文本可提取，元件标号齐全） |
| `tmp/board61_img/doc2.pdf` | ESP32-S3 数据手册 |
| `tmp/pdftext.py` `tmp/pdfcoord.py` | 原理图文字/坐标提取脚本（无 PDF 库时可复用） |

介绍页：`https://www.xinlucity.com/?s=resourcedetail/index/id=61.html`

### 厂家资料里的已知错误（别照着抄）

1. 只写“GPIO26~GPIO32 被 Flash/PSRAM 占用”——**不完整**，Octal PSRAM 还占 GPIO33~37。
2. Arduino 例程 6 用 GPIO34~37 做 SD 卡 SPI —— 与 PSRAM 冲突，不能照抄。
3. 例程 1 说“板载 RGB 灯 = GPIO2” —— 错，实际是 **GPIO48**（引脚图上标 `GPIO48 SPICLK_N RGB_LED`）。
4. 例程 5 用 GPIO19/20 做 I2C —— 那是原生 USB。

## 二、硬件规格

| 项 | 值 |
| --- | --- |
| 模组 | ESP32-S3-WROOM-1-**N16R8** 原厂模组 |
| Flash | 16MB |
| PSRAM | 8MB **Octal**，占用 GPIO33~37 |
| Flash/PSRAM 保留 | GPIO26~34 未引出；GPIO35/36/37 引出但不可用 |
| 3V3 LDO | 约 1A，外接外设勿超载 |
| 串口 | CH340C（USB-ISP 口），UART0 = GPIO43/44 |
| 原生 USB | GPIO19(D−)/20(D+)，USB-OTG 口（做主机需短接 OTG 焊盘） |
| 板载 RGB | WS2812B，DIN = **GPIO48**（使能焊盘 `RGB` 出厂已短接） |
| 指示灯 | 电源灯 ×1、TX/RX 串口灯 ×2（不可控） |
| Strapping | GPIO0（BOOT）、GPIO45（VSPI）、GPIO46（LOG） |
| 5V0 引脚 | **默认不对外供电**；短接 `IN-OUT` 焊盘才输出 5V |
| 按键 | RST、BOOT |

## 三、引脚表（原文顺序）

**左排针（上→下，共 22）**
3V3、3V3、RST、4、5、6、7、15、16、17、18、8、3、46、9、10、11、12、13、14、5V0、GND

**右排针（上→下，共 22）**
GND、43(U0TXD)、44(U0RXD)、1、2、42、41、40、39、38、37、36、35、0、45、48、47、21、20(USB_D+)、19(USB_D−)、GND、GND

与旧 DevKitC-1（N32R16V）对比，只有两处不同：

| 项 | 旧板 | 新板 |
| --- | --- | --- |
| 板载 RGB | GPIO38 | **GPIO48** |
| 5V 引脚 | 直出 | 5V-IN，需短接焊盘才输出 |

**可自由使用（24 个）**：1、2、4~18、21、38、39、40、41、42、47

**不可用**：26~34（未引出）、35/36/37（Octal PSRAM）、48（RGB）、19/20（USB）、43/44（UART0）、0/45/46（strapping）、3（有专用焊盘，用途不明）

## 四、三个焊盘

| 丝印 | 位置 | 作用 | 出厂 |
| --- | --- | --- | --- |
| `IN-OUT` | RGB 灯左下方、GPIO10/11 内侧 | 5V 输出使能 | 断开 |
| `RGB` | RGB 灯右上方 | 彩灯使能 | 已短接 |
| `GPIO3` | 靠 R19 处 | GPIO3 用途（不明） | — |

短接 = 在两个箭头形焊盘之间的细缝上点一点锡（或焊 0603 0Ω）。见 `inout_marked.png`。

**本项目不需要短接 `IN-OUT`**：音频模块用独立 5V、屏幕用 3V3、舵机用独立电源。

## 五、到货迁移清单

### 5.1 上电前

1. 目视模组丝印是否为 `ESP32-S3-WROOM-1-N16R8`，排针焊点是否饱满。
2. 只插 **USB-ISP（CH340）口**，设备管理器应出现 CH340 的 COM 口。
3. 万用表量 3V3 对 GND ≈ 3.3V；`5V0` 对 GND ≈ 0V（= IN-OUT 未短接，正常）。
4. 摸一下 LDO 与模组温度，不应明显发热。

### 5.2 工程配置（只需改两行）

`hello_world` 的 `sdkconfig` 现状与 N16R8 **基本兼容**，重点只有两处：

| 项 | 现状 | 应改为 | 说明 |
| --- | --- | --- | --- |
| `CONFIG_ESPTOOLPY_FLASHSIZE_32MB` | 32MB（旧板） | **16MB** | 新板只有 16MB |
| `#define LED_GPIO 38` | 38（旧板 RGB） | **48** | 新板 RGB 在 GPIO48 |

**不需要改**的：

- `CONFIG_SPIRAM=y` + `CONFIG_SPIRAM_MODE_OCT=y` + `CONFIG_SPIRAM_SPEED_80M` —— 旧板 1.8V Octal 与新板一致，**已经是对的**。
- 分区表是 `CONFIG_PARTITION_TABLE_SINGLE_APP`（默认 singleapp），与 Flash 容量无关。
- `CONFIG_IDF_TARGET="esp32s3"` 不变 → **不用 `set-target`、不用 fullclean**。

操作：

```sh
source C:/esp/v6.1/esp-idf/export.sh
cd C:/workspace/esp32/hello_world
idf.py menuconfig      # Serial flasher config → Flash size → 16 MB
idf.py reconfigure
```

或直接改 `sdkconfig` 里那一行后 `idf.py reconfigure`。

### 5.3 烧录

```sh
idf.py -p COMx flash monitor     # COMx = CH340 那个口
```

插两个 Type-C 会出现两个串口，**只认 CH340**。

### 5.4 启动打印判据

| 打印 | 期望 |
| --- | --- |
| `This is esp32s3 chip with 2 CPU core(s)` | ✓ |
| `16 MB embedded flash` | ✓（若仍显示 32MB，说明 5.2 没生效） |
| `PSRAM: 8MB` | ✓（显示 0 说明 PSRAM 模式不对） |
| `WiFi STA MAC: ...` + `Found N AP(s)` | ✓ |
| 板载 RGB 依次红/绿/蓝 | ✓（不亮 = `LED_GPIO` 还是 38） |

### 5.5 P3.1 麦克风复验

- 把 `mic_test()` 的调用打开，`speaker_test()` 暂时注释。
- 判据与旧板一致：安静 ≈ −90~−75 dBFS，正常说话 ≈ −60~−45，拍手 ≈ −30~−10。
- 接口位置不变：WS=4、SCK=5、SD=6（左排针第 4~6 脚）。
- 若数据全 0：先查共地，再查 VCC=5V，再量 SCK/WS 对 GND ≈1.6V。

### 5.6 P3.2 功放复验（新模块 + 新板）

顺序不能跳：

1. **不接线先量导通**：模块 `LRCLK↔WS`、`BCLK↔SCK` 必须**不导通**（确认两组时钟独立）。
2. 量喇叭座两脚直通、喇叭阻抗 3~4Ω。
3. 先只接麦克风复现 P3.1（确认这一块板整个是好的）。
4. 再接功放三根线：BCLK=15、LRCK=16、DIN=7（左排针第 7~9 脚）。
5. 播放时量喇叭座对地直流应 ≈2.5V（5V 的一半，D 类静态偏置）。
6. 判据：1kHz 清晰单音、无破音。
7. 若无声：先对调 BCLK/LRCLK 两根线试一次（旧模块最大嫌疑）。

代码已就绪：`speaker_init()` 是双声道（`I2S_SLOT_MODE_STEREO` + `I2S_STD_SLOT_BOTH`），`speaker_test()` 按左右交织填充，16kHz、32bit slot、`left_align`。

### 5.7 屏幕（1.54" ST7789 240×240 IPS，SPI）

到货后先独立点亮，别直接塞进小智：

1. SPI2 总线 + `esp_lcd_new_panel_st7789`，整屏刷红/绿/蓝。
2. 颜色反 → `esp_lcd_panel_invert_color()`；图像颠倒 → `esp_lcd_panel_mirror()`；错位 → `gap`/偏移。
3. 接线（避开音频、I2C、板载灯）：SCLK=39、MOSI=40、CS=47、DC=21、RST=1、BL=2。
4. 小智对应 `CONFIG_LCD_ST7789_240X240`（SPI 模式不对时试 `_7PIN`）。

### 5.8 旧板怎么处理

保留作对照与备用。旧板 32MB Flash、RGB 在 GPIO38，与新板只差这两点，把 `sdkconfig` 的 Flash size 与 `LED_GPIO` 改回去就能继续用。

## 六、遗留待确认

1. **OTG 口 VBUS 是否对外供电**：原理图里有 D1(B5819W) 二极管 OR 供电，但未确认 OTG 口能否直接驱动 USB 摄像头。等做 P6 时实测；大概率仍需带供电的 OTG 线或带电源 Hub。
2. `GPIO3` 焊盘的确切用途（厂家文档只提了一句）。
3. `IN-OUT` 是否出厂已短接（量一次 5V0 即可确定）。

## 七、将来接入小智（P4）时的配置

新建 `main/boards/my-robot/config.json` 时：

```json
{
    "manufacturer": "my",
    "type": "my-robot",
    "target": "esp32s3",
    "builds": [
        {
            "name": "my-robot",
            "sdkconfig_append": [
                "CONFIG_SPIRAM_MODE_OCT=y"
            ]
        }
    ]
}
```

参考 `main/boards/dfrobot/df-k10/config.json`（同为 N16R8）。仓库默认分区就是 `partitions/v2/16m.csv`（2×4MB app + 8MB assets），与本板 16MB 正好匹配。
