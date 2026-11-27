# CLAUDE.md

本文件为 Claude Code（claude.ai/code）在本仓库中工作时提供指引。

`AGENTS.md` 包含必须遵守的项目规则；本文件侧重常用命令与跨文件架构。两者都需要阅读。

## 项目概述

XiaoZhi 是基于 ESP-IDF 的 C/C++ 语音助手固件，支持 ESP32、C3、C5、C6、S3、P4 和 S31。每次构建只选择一个板级实现。最低 SDK 为 ESP-IDF v6.0.1；推荐使用 v6.1（CI 也使用 v6.1）。不支持 ESP-IDF 5.x。

## 常用命令

先加载目标 ESP-IDF 环境，否则构建会失败：

```sh
source /path/to/esp-idf/export.sh
idf.py --version
```

查询与构建（在仓库根目录执行；`build.py` 自身会切换到根目录）：

```sh
python3 scripts/build.py --list-boards          # 板级目录与变体名称
python3 scripts/build.py --list-boards --json   # 含解析后的 CONFIG_*、构建选项、唤醒词支持情况
python3 scripts/build.py --list-languages
python3 scripts/build.py --list-wake-words

# 标准变体构建（name 即 OTA 上报的变体名；CI/非交互环境必须指定）
python3 scripts/build.py <board-directory> --name <variant-name>
python3 scripts/build.py xmini/c3 --name xmini-c3 --language zh-CN --wake-word nihaoxiaozhi
python3 scripts/build.py <board> --name <variant> --build-options-json '{"network_type":"ethernet"}'
python3 scripts/build.py <board> --name <variant> --zip   # 同时生成 releases/v<PROJECT_VER>_<name>.zip
```

`build.py` 会重写 `sdkconfig`（保留 `sdkconfig.old`），写出 `build/xiaozhi-build.sdkconfig.defaults`，在一次 `idf.py reconfigure` 中配置目标芯片、板名与默认项，然后执行 `idf.py build` 和 `merge-bin`。仅当切换到不同目标芯片时才执行 fullclean。不要假设现有 `build/` 或 `sdkconfig` 仍对应当前要构建的变体。

也支持手动 `idf.py` 构建（`idf.py set-target <target>`，`idf.py menuconfig` → Xiaozhi Assistant → Board Type，然后 `idf.py build flash monitor`），但这种方式不会应用 `config.json` 的 `sdkconfig_append`，默认英文且唤醒词检测关闭。优先使用 `build.py`。

宿主机测试（无需 ESP-IDF）：

```sh
python3 -m unittest discover -s scripts/tests -v
# 单个文件 / 单个用例
python3 -m unittest discover -s scripts/tests -p test_build.py -v
python3 -m unittest discover -s scripts/tests -p test_build.py -k <TestClassOrMethod> -v
```

只对改动过的文件使用仓库根目录的 `.clang-format` 格式化：

```sh
clang-format -i <files>
clang-format --dry-run -Werror <files>
```

CI（`.github/workflows/build.yml`）先运行宿主机测试，再用 `python3 scripts/build.py --select-changed < changed-files` 选出受影响的变体（核心代码改动会选用 `scripts/ci/representative-variants.json` 中评审过的列表），随后在 `espressif/idf:release-v6.1` 中构建各变体并上传 `build/merged-binary.bin`。`docker/firmware-builder/` 中提供了带 manifest 的单变体容器化构建器。

## 架构

### 启动与主循环

`main/main.cc` 初始化 NVS，然后调用 `Application::GetInstance().Initialize()` 和 `Application::Run()`。`Run()` 是唯一的主任务事件循环，阻塞在事件组上；事件位（`main/application.h` 中的 `MAIN_EVENT_*`）分别表示调度回调、唤醒词、VAD、网络状态、状态变化等。

回调可能来自音频、网络、定时器或板级任务。它们不得直接修改应用状态：应使用 `Application::Schedule()`（把一个 lambda 排入主任务）或设置事件位。`Application` 持有 `Protocol`、`Ota`、`AudioService`、`NotifyPlayer` 和 `DeviceStateMachine`。

所有运行时状态切换都必须经过 `Application::SetDeviceState()`，它委托给 `DeviceStateMachine::TransitionTo()`。合法转移表位于 `main/device_state_machine.cc`；非法转移会被记录并拒绝，因此新增状态切换可能需要同步更新该表。状态变化监听器由 `TransitionTo()` 的调用方同步通知。

启动流程：网络连接 → `ActivationTask` 执行 OTA/资产检查与 `InitializeProtocol()` → `MAIN_EVENT_ACTIVATION_DONE` → idle。传输协议由 OTA 响应决定：`HasMqttConfig()` 时用 MQTT/UDP，`HasWebsocketConfig()` 时用 WebSocket，否则回退 MQTT（`Application::InitializeProtocol()`）。

### 板级层与选板链

`Board`（`main/boards/common/board.h`）是核心代码唯一认识的硬件接口：`GetAudioCodec()`、`GetNetwork()`、`StartNetwork()`，可选的 `GetDisplay()`、`GetCamera()`、`GetBacklight()`、`GetLed()`，电池/温度/系统信息 JSON，以及省电等级。可选能力默认返回 `nullptr`/false，核心代码必须处理这种情况。单例由自由函数 `create_board()` 产生，每个板级源文件只导出一个 `DECLARE_BOARD(ClassName)`。

板级复用通过 `main/boards/common/` 中的公共基类实现：`WifiBoard`、`Ml307Board`/`Nt26Board`、`DualNetworkBoard`、`EthernetBoard`、`RndisBoard`，以及编解码器/显示/PMIC/按键等辅助类。

选板链各环节相互耦合。新增板级或变体时，必须同时更新每一环：

1. `main/boards/<board>/config.json` — `type`（上报的板级家族）、`target`、可选的 `manufacturer`，以及 `builds[]`（含 `name`、`sdkconfig_append`，可选的 `idf_version` 和 `build_options`）。
2. `scripts/build.py` — 校验身份、根据 `BOARD_DIR` 解析 `CONFIG_BOARD_TYPE_*`、推导构建选项并生成 sdkconfig 片段。
3. `main/Kconfig.projbuild` — 板型选择项与功能符号（网络、显示、AEC、配网等）。
4. `main/CMakeLists.txt` — 把每个 `CONFIG_BOARD_TYPE_*` 映射到 `BOARD_DIR`、字体、emoji 集合、表情分辨率与额外源文件；若缺少 `BOARD_DIR` 会直接报错。
5. `main/boards/<board>/` — `config.h` 引脚定义、`DECLARE_BOARD` 实现以及板级 README。

`type` 与构建 `name` 是 OTA 兼容性身份，必须匹配 `^[a-z0-9.-]+$` 且全局唯一。`scripts/build.py` 把变体 `name` 作为 `BOARD_NAME` 传入；`main/CMakeLists.txt` 读取 `config.json` 的 `type` 和 `manufacturer`。三者都会被编译进固件。绝不为了不同硬件而改动现有板级的引脚或身份——应新增板级或构建变体。不要在板级 `config.json` 中设置语言或唤醒词。

### 协议

`main/protocols/protocol.h` 定义与传输无关的契约：音频通道生命周期、收到的音频/JSON 回调，以及 `SendAudio`/`SendWakeWordDetected`/`SendStartListening`/`SendStopListening`/`SendAbortSpeaking`/`SendMcpMessage`。`WebsocketProtocol` 通过 WebSocket 传输 JSON 与 Opus；`MqttProtocol` 用 MQTT 承载控制消息，并用 UDP 通道传输音频。共享语义应放在 `Protocol` 中；修改契约时必须同时验证两种传输。协议文档：`docs/websocket.md`、`docs/mqtt-udp.md`。

设备端 MCP 位于 `main/mcp_server.*`：工具会被注册（通常由板级在初始化时完成），JSON-RPC 消息通过 `Application::SendMcpMessage` 在主任务上派发。参见 `docs/mcp-protocol.md` 与 `docs/mcp-usage.md`。

### 音频

`AudioService`（`main/audio/`）每次构建只持有一个 `AudioEngine`，并把编解码器 I/O、Opus 编解码和固定容量队列相互隔离：

- ESP32-S3 / P4 / S31：`AfeAudioEngine`（AFE 内的 WakeNet，或经 `CustomWakeWord` 使用 MultiNet），启用时提供设备端 AEC/VAD。
- ESP32 / C3 / C5 / C6：`LiteAudioEngine`，独立 WakeNet，上行原始单声道 PCM。

上行：codec → `AudioInputTask` → engine → `audio_encode_queue_` → `OpusCodecTask` → `audio_send_queue_`。下行：网络 → `audio_decode_queue_` → `OpusCodecTask` → `audio_playback_queue_` → `AudioOutputTask` → codec。音频任务不得阻塞、无界分配或频繁申请大缓冲区。唤醒词可用性取决于目标芯片、PSRAM 以及板级的 `CONFIG_WAKE_WORD_DISABLED` 关闭项；`build.py` 负责选择模型并校验。参见 `main/audio/README.md`。

### 显示、LED、资产与本地化

`main/display/` 提供 OLED、LCD/LVGL、表情与墨水屏实现；`main/led/` 提供灯带/单灯实现。核心代码将它们都视为可选。`main/assets/` 保存各语言的 `language.json`/OGG 提示音，以及打包进 `assets` 分区的字体与 emoji 资源。`main/assets/lang_config.h` 由 `scripts/gen_lang.py` 在构建时生成，`scripts/build_default_assets.py` 负责打包资产镜像——绝不手动修改生成产物。

## 必须遵守的规则（摘要；以 AGENTS.md 为准）

- 保持补丁聚焦；保留工作区中无关的改动。
- 核心模块只依赖 `Board` 接口，绝不依赖具体板级类或板级 `config.h`。
- 用 Kconfig/CMake 隔离目标芯片相关功能；不要假设一定有 PSRAM 或 S3/P4 级资源。
- 不得阻塞主循环或音频任务；回调中应使用 `Schedule()`/事件位。
- 校验网络输入，并保持 `cJSON` 的所有权语义。
- NVS 键是持久化 API；修改时必须提供迁移。
- 绝不修改生成/第三方产物：`build/`、`releases/`、`managed_components/`、`components/`、`sdkconfig*`、`main/assets/lang_config.h`、生成的 mmap 头文件。
- 使用 C++23，禁用异常与 RTTI：不得使用 `throw`/`try`/`catch`、`dynamic_cast` 或 `typeid`。用 RAII 管理资源，可恢复错误用 `std::expected<T, E>`；违反程序不变式时用断言。

## 验证要求

- 仅板级改动：构建受影响变体，并对改动的硬件做冒烟测试。
- 核心、公共板级、音频、协议、显示、依赖、Kconfig 或 CMake 改动：运行宿主机测试，并构建代表性目标芯片/网络路径。
- 协议契约改动：同时验证 WebSocket 与 MQTT/UDP。
- 音频改动：验证采集、播放、唤醒/VAD、打断、重连以及适用的 AEC 模式。
- UI/资产改动：验证无屏/OLED/LVGL 路径与分区容量。
- 始终说明已测试的内容以及仍需实机验证的部分；构建成功不等于硬件验证通过。

## 权威文档

`README.md`（总览、SDK 政策）· `docs/custom-board.md`（板级指南）· `main/audio/README.md` · `docs/code_style.md` · `docs/websocket.md` · `docs/mqtt-udp.md` · `docs/mcp-protocol.md` · `docs/releasing.md` · `.github/workflows/build.yml`
