# ESP32-S3 I2S 双控制器（simplex）互斥问题

> 记录日期：2026-11-21
> 涉及硬件：芯路城 ESP32-S3-WROOM-1-N16R8 + 鹿小班 ICS-43434 + MAX98357A 音频模块
> 现象：喇叭只响一声（或完全没声），麦克风工作正常

---

## 一、问题现象

`hello_world` 测试工程中：

- 麦克风录音正常（dBFS 读数合理，说话时约 -50 dBFS）
- 喇叭只在**上电瞬间"噗/嘟"一声**，之后完全静音
- 串口无任何报错，`i2s_channel_write` 返回成功

**判据：写入成功 ≠ 出声。** 必须靠耳朵或示波器确认。

---

## 二、硬件与软件环境

| 项 | 值 |
| --- | --- |
| 主控 | ESP32-S3-WROOM-1-N16R8（16MB Flash Quad + 8MB Octal PSRAM） |
| 音频模块 | 鹿小班 ICS-43434（MEMS 麦克风）+ MAX98357A（D 类功放）一体化板 |
| 麦克风接线 | WS=GPIO4，SCK=GPIO5，SD=GPIO6 |
| 功放接线 | BCLK=GPIO15，LRCK=GPIO16，DIN=GPIO7 |
| 供电 | 模块 VCC=5V（外部电源板），共地 |
| ESP-IDF | v6.1 |

---

## 三、根因

### 3.1 现象层面的结论

**ESP32-S3 的两个 I2S 控制器（I2S0 / I2S1）在 simplex 模式（各自独立的通道）下互斥：**

1. **不能同时 `i2s_channel_enable()`** —— 后启用的会把先启用的压掉
2. **其中一个的 enable/disable 还会破坏另一个的工作状态** —— 即使不同时运行

### 3.2 已确认的证据（ESP-IDF 源码）

`components/esp_driver_i2s/i2s_std.c` 的 `i2s_std_set_clock()`：

```c
ESP_RETURN_ON_ERROR(esp_clk_tree_enable_src((soc_module_clk_t)clk_src, true), TAG, "clock source enable failed");

portENTER_CRITICAL(&g_i2s.spinlock);      // ← 全局自旋锁，保护所有 I2S 控制器
PERIPH_RCC_ATOMIC() {                     // ← 全局时钟门控原子区
    if (handle->dir == I2S_DIR_TX) {
        i2s_hal_set_tx_clock(&handle->controller->hal, &clk_info, clk_cfg->clk_src, &ret_mclk_div);
    } else {
        i2s_hal_set_rx_clock(&handle->controller->hal, &clk_info, clk_cfg->clk_src, &ret_mclk_div);
    }
}
portEXIT_CRITICAL(&g_i2s.spinlock);
```

**两条关键事实：**

1. `g_i2s.spinlock` 是**全局**锁，不是每个控制器一个 —— 说明 ESP-IDF 认为所有 I2S 控制器的时钟配置共享临界资源
2. 时钟源使能是**全局**的：`esp_clk_tree_enable_src()` 作用于整个时钟树，不是单个外设

**结论：官方驱动的设计本身就承认两个 I2S 控制器的时钟配置不能并发操作。**

### 3.3 未确认的部分（推测，需实测）

**具体是哪条硬件通路被干扰，目前没有确凿证据。** 两个最可能的方向：

| 推测 | 说明 |
| --- | --- |
| **共享时钟源被重新配置** | 一个控制器 disable 时改变时钟源引用计数，导致另一个控制器的时钟被停掉 |
| **DMA / 中断状态踩踏** | 两个控制器共享 GDMA 通道池，描述符或中断状态可能互相覆盖 |

**验证实验（固件已写好，尚未实测）：**

三阶段诊断固件，每阶段 15 秒：

| 阶段 | 操作 |
| --- | --- |
| 1 | 只开 TX，后台循环播放正弦波 |
| 2 | 再开 RX |
| 3 | 关掉 RX |

每阶段用万用表量 **GPIO15（TX BCLK）** 和 **GPIO5（RX SCK）** 对 GND：

| 阶段 2 的 GPIO15 读数 | 结论 |
| --- | --- |
| 从 1.6V **掉到 0V** | ✅ 确认是 TX 时钟被停 |
| 仍为 1.6V | 时钟没停 → 问题在数据通路（DMA/中断） |
| 阶段 3 恢复 1.6V | disable RX 能救回来 |
| 阶段 3 仍为 0V | 一次性损坏，必须重新 init |

### 3.4 Simplex（单工）与 Duplex（全双工）对比

| 项 | Simplex（单工） | Duplex（全双工） |
| --- | --- | --- |
| 结构 | **两个独立控制器**：I2S0 发、I2S1 收 | **一个控制器**同时收发 |
| 时钟 | 两套独立的 BCLK/WS | 一套 BCLK/WS 共用 |
| 接线 | 麦克风时钟、功放时钟分别引出 | 模块的 `WS+LRCLK` 并联、`SCK+BCLK` 并联 |
| 引脚占用 | 6 根（3 收 + 3 发） | 4 根（WS/BCLK/DIN/DOUT） |
| **控制器冲突** | ❌ **本章的问题** | ✅ 不存在（只有一个控制器） |
| 收发同步 | ❌ 不同步 | ✅ 严格同步 |
| AEC（回声消除） | ❌ 做不了 | ✅ 前提条件 |
| 现成模块兼容 | ✅ 直接可用 | ⚠️ 需要并联时钟线 |

**小智 `bread-compact-wifi` 的默认配置：**

```c
// main/boards/bread-compact-wifi/config.h
#define AUDIO_I2S_METHOD_SIMPLEX   // ← 注释掉这一行就切到 duplex
```

**默认选 simplex** 是为了兼容现成的面包板模块（麦克风和功放的时钟分开引出，接线最省事）。它通过"从不同时启用两个控制器"绕开了冲突，代价是做不了 AEC —— 这也是小智面包板方案只能"说完再听"、无法随时打断的原因之一。

---

## 四、定位过程（二分法）

### 第 1 步：只建喇叭，不建麦克风

```c
speaker_init();            // TX = I2S0
// mic_init();             // 不建
i2s_channel_enable(s_spk);
```

**结果：✅ 喇叭持续出声（16bit / 32bit 都能响）**

### 第 2 步：加上麦克风通道，先 enable RX 再 enable TX

```c
speaker_init();            // TX = I2S0
mic_init();                // RX = I2S1
i2s_channel_enable(s_mic);
i2s_channel_enable(s_spk);
```

**结果：❌ 喇叭完全没声**

### 第 3 步：只建麦克风通道（完全不碰 TX）

```c
// speaker_init();         // 不建
mic_init();                // RX = I2S1
i2s_channel_enable(s_mic);
mic_test();
```

**结果：✅ 麦克风正常**

```
MIC: n=1024 rms=296411312 peak=1368825856  -17.2 dBFS
```

### 第 4 步：先 enable/disable TX，再 enable RX

```c
i2s_channel_enable(s_spk);
i2s_channel_disable(s_spk);
i2s_channel_enable(s_mic);
mic_test();
```

**结果：❌ 麦克风读回全 0**

```
MIC: n=1024 rms=0 peak=0  -180.0 dBFS
```

### 对照实验结论

| 操作 | 喇叭 | 麦克风 |
| --- | --- | --- |
| 只 enable TX | ✅ | — |
| 只 enable RX | — | ✅ |
| 同时 enable TX + RX | ❌ | — |
| enable→disable TX，再 enable RX | — | ❌（读全 0） |

**→ 两个控制器不能共存，也不能安全切换。**

---

## 五、过程中排除过的假设（都不是根因）

| 假设 | 验证方式 | 结论 |
| --- | --- | --- |
| 喇叭/模块硬件坏 | 厂家固件能出声 | ❌ 排除 |
| 供电不足 | 万用表量 VCC=5.1V | ❌ 排除 |
| 喇叭阻抗不匹配 | 万用表量 3.4Ω | ❌ 排除 |
| 电源板带载能力 | 播放时指示灯不闪 | ❌ 排除 |
| I2S 引脚接错 | 模块焊盘电压 BCLK/LRCLK/DIN 全对 | ❌ 排除 |
| 32bit slot 不兼容 | 只开 TX 时 32bit 也能响 | ❌ 排除 |
| 16bit slot 是解法 | 双控制器时 16bit 同样不响 | ❌ 排除 |
| 块太小导致 DMA 欠载 | 8ms / 60ms 块结果一样 | ❌ 排除 |
| `auto_clear_after_cb` 设置 | true/false 都不解决 | ❌ 排除 |
| 只写部分数据丢帧 | 用 offset 续写修复后仍不响 | ❌ 排除 |
| 端口分配（I2S0 vs I2S1） | 对调后仍不响 | ❌ 排除 |
| enable 时机（立即 vs 延时） | 都试过，不解决 | ❌ 排除 |

**关键教训：这些假设之所以反复折腾了一周，是因为没有先把"只开 TX"和"只开 RX"分别验证，直接拿完整配置去调。**

---

## 六、为什么厂家固件（小智 bread-compact-wifi）没暴露这个问题

小智的 `NoAudioCodecSimplex` 也是 TX=I2S0、RX=I2S1，配置同样互斥。但它的运行流程天然避开了：

```
启动：两个通道都 init，都不 enable
播放：EnableOutput(true)   → 只 enable TX
录音：EnableInput(true)    → 只 enable RX
```

**它从不"同时"启用两个控制器**，而且出厂只播放开机音效就进入配网，没有长时间收发交替。

> 注意：小智完整的"录音→播放→录音"对话流程没有在当前硬件上实测过，理论上存在同样的互斥风险。

---

## 七、解决方案

### 方案 A：duplex 模式（推荐，根本解决）

**单个 I2S 控制器同时收发**，只占一套时钟。

接线（把两对时钟并联）：

```
模块 WS    ──┐
模块 LRCLK ──┴── 开发板 GPIO4   （WS / LRCK 共用）
模块 SCK   ──┐
模块 BCLK  ──┴── 开发板 GPIO5   （SCK / BCLK 共用）
模块 SD        ─── 开发板 GPIO6  （麦克风数据 → DIN）
模块 DIN       ─── 开发板 GPIO7  （功放数据 ← DOUT）
```

代码：

```c
i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
i2s_new_channel(&chan_cfg, &tx_handle, &rx_handle);   // 同一控制器同时建 TX + RX
i2s_channel_init_std_mode(tx_handle, &tx_std_cfg);
i2s_channel_init_std_mode(rx_handle, &rx_std_cfg);
i2s_channel_enable(tx_handle);
i2s_channel_enable(rx_handle);
```

**额外收益：duplex 下收发时钟严格同步，是做 AEC（回声消除、随时打断）的前提。**

### 方案 B：分开用（不改硬件）

录音时只 enable RX，播放时只 enable TX，且**每次切换后重新 init 通道**。

缺点：代码复杂、可能有爆音，且实测"切换后另一个会失效"，需要每次完整 init/disable 循环。

---

## 七点五、Duplex 实测验证（2026-11-22）

### 7.5.1 接线（并联时钟线）

```
模块 WS    ──┐
模块 LRCLK ──┴──── GPIO4     （两个焊盘都接到同一个 GPIO）
模块 SCK   ──┐
模块 BCLK  ──┴──── GPIO5     （两个焊盘都接到同一个 GPIO）
模块 SD         ─── GPIO6    （麦克风数据 → DIN）
模块 DIN        ─── GPIO7    （功放数据 ← DOUT）
```

**没有面包板时的接法**：杜邦线母头"叠套"在同一根排针上（两个母头一上一下夹住同一根针）。**缺陷：接触不可靠，是整个实验里最容易出问题的一环。**

### 7.5.2 代码要点

```c
i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
chan_cfg.dma_desc_num = 6;
chan_cfg.dma_frame_num = 240;

i2s_new_channel(&chan_cfg, &s_tx, &s_rx);        // 同一控制器同时建 TX + RX

i2s_std_config_t std_cfg = {
    .clk_cfg  = { .sample_rate_hz = 24000, .clk_src = I2S_CLK_SRC_DEFAULT,
                  .mclk_multiple = I2S_MCLK_MULTIPLE_256, .bclk_div = 0 },
    .slot_cfg = { .data_bit_width = I2S_DATA_BIT_WIDTH_32BIT,
                  .slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO,
                  .slot_mode = I2S_SLOT_MODE_MONO,
                  .slot_mask = I2S_STD_SLOT_LEFT,
                  .ws_width = I2S_DATA_BIT_WIDTH_32BIT,
                  .ws_pol = false, .bit_shift = true, .left_align = true,
                  .big_endian = false, .bit_order_lsb = false },
    .gpio_cfg = { .mclk = I2S_GPIO_UNUSED,
                  .bclk = GPIO_NUM_5, .ws = GPIO_NUM_4,
                  .dout = GPIO_NUM_7, .din = GPIO_NUM_6 },
};
i2s_channel_init_std_mode(s_tx, &std_cfg);
i2s_channel_init_std_mode(s_rx, &std_cfg);
i2s_channel_enable(s_tx);
i2s_channel_enable(s_rx);       // 同时启用，无冲突
```

**关键约束：收发采样率必须相同**（共用一套时钟）。原来 simplex 是麦克风 16000 / 喇叭 24000，duplex 下统一到 **24000**（ICS-43434 支持 8k~48k）。

### 7.5.3 验证结果

| 项 | 结果 |
| --- | --- |
| duplex 初始化 | ✅ `i2s_new_channel(&cfg, &tx, &rx)` 成功，两个通道同时 enable 无冲突 |
| 麦克风数据 | ✅ 说话时 rms -39 ~ -55 dBFS |
| 喇叭输出 | ✅ 能实时播放麦克风信号 |
| 边录边放 | ✅ **可行** |

### 7.5.4 遇到的问题一：声反馈（啸叫）

**现象**：增益稍大就出现极刺耳的啸叫，rms 冲到 -4 dBFS、峰值长期顶在 -0.0 dBFS（满量程）。

**原因**：麦克风（ICS-43434）在 13×24mm 的模块板上，喇叭经喇叭线引出，**距模块板约 10cm**：

```
麦克风拾音 → 放大 → 喇叭播放 → 再次被麦克风拾取 → 再放大 → 正反馈 → 饱和
```

**增益与现象对照（实测）：**

| gain | 现象 |
| --- | --- |
| 30 | 削顶 + 啸叫，非常刺耳 |
| 20 | 削顶破音 |
| 3 | 啸叫（声反馈饱和到满量程） |
| **1** | **正常，无啸叫，但声音偏小** |

**结论：增益不能靠软件单方面调大，必须配合物理隔离。实测 10cm 距离仍然会啸叫，建议把喇叭拉到 30cm 以上再调大增益。**

### 7.5.5 遇到的问题二：模块 I2S 状态锁死

**现象**：每次烧录（开发板复位）后，麦克风读回全 0（-180 dBFS），喇叭有杂音。

**解决**：**给音频模块单独断电重启**（拔掉模块 VCC 等 3 秒再插回），立即恢复。

**规律：**

| 操作 | 结果 |
| --- | --- |
| 只复位开发板 | ❌ 模块 I2S 接口锁死 |
| 模块断电重启 | ✅ 恢复正常 |

**推测**：开发板快速复位时，I2S 时钟突然中断，ICS-43434 / MAX98357A 的 I2S 接口状态机卡住。**每次烧录后必须给模块断电。**

### 7.5.6 物理隔离的可行做法

| 做法 | 效果 | 成本 |
| --- | --- | --- |
| **延长喇叭线**（PH1.25 转接线 / 自己焊），喇叭放到 30~50cm 外 | 最有效 | 几元 |
| 改变朝向：麦克风朝上，喇叭朝下/侧 | 明显减弱 | 0 |
| 纸板 / 海绵隔在麦克风和喇叭之间 | 临时有效 | 0 |
| 半双工（播放时不录音） | 彻底避免 | 软件改动 |
| AEC 回声消除（esp-sr AFE） | 彻底避免且可随时打断 | 需要 duplex（已具备） |

---

## 八、可复用的排查方法

1. **先做最小可复现**：只留一个功能（只喇叭 / 只麦克风），确认硬件基线正常
2. **二分法加回变量**：一次只加回一个模块，直到现象出现
3. **不要相信"写入成功"**：`i2s_channel_write` 返回 OK 只代表数据进了 DMA
4. **区分"创建通道"和"启用通道"**：`i2s_new_channel` / `i2s_channel_init_std_mode` / `i2s_channel_enable` 是三件事
5. **有官方固件时，先烧官方固件验证硬件**，能快速排除硬件问题

---

## 九、相关文件

| 文件 | 说明 |
| --- | --- |
| `C:\workspace\esp32\hello_world` | 本次测试工程 |
| `C:\Users\18209\WorkBuddy\2026-11-21-17-01-12\esp32s3_speaker_test` | 独立的 16bit 喇叭测试工程（无麦克风，一次成功） |
| `main/boards/bread-compact-wifi/config.h` | 小智面包板引脚定义（含 duplex 引脚） |
| `main/audio/codecs/no_audio_codec.cc` | 小智 `NoAudioCodecSimplex` 实现 |
