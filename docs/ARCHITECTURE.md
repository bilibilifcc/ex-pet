# 架构设计

实时歌词模式将 Windows 媒体读取、歌词解码和图片处理放在电脑端，ESP32-P4 负责本地绘制与播放时间补间。本地音乐模式由 P4 直接读取 SD 卡、解码音频并输出到 ES8389，同时计算频谱。两端通过同一局域网的 WebSocket 传递结构化数据，避免持续传输整屏像素；字体存放于 SD 卡，启动时加载到 PSRAM。

返回 [项目介绍](../README.md) · [使用与开发指南](USAGE.md) · [驱动与代码来源](SOURCE_NOTES.md)

## 模块与职责

| 目录／模块 | 职责 |
| --- | --- |
| `scripts/` | 构建、烧录、桌面同步、仿真和 SD 卡准备的 CMD 入口；从脚本位置定位工程根目录 |
| `tools/lyrics_host/` | 读取 Windows 系统媒体会话、匹配 QQ 音乐本地缓存、解码 QRC、对齐翻译，提供本地 HTTP API |
| `tools/gui.py`、`gui_worker.py` | PySide6 桌面助手；设备 WebSocket 地址输入、连接管理、语言／偏移设置和歌词预览 |
| `tools/bridge.py`、`wire_protocol.py`、`websocket_transport.py` | 状态裁剪、时间轴标识、LYR1 编解码、二进制消息发送与响应确认；CLI 与 GUI 共用 |
| `tools/board_artwork.py` | 下载本地封面，生成 P4 使用的封面、模糊背景与主题色 |
| `main/` | 固件入口、AXS15260 显示与触摸适配、C5/Wi-Fi、WebSocket 歌词通信、封面接收、SD 卡与 MSC |
| `common/` | 固件和仿真共用的 LVGL 界面、逐字时间计算、防回退、图像与块读写辅助逻辑 |
| `components/esp_lcd_axs15260/` | 随仓库保存的屏幕和触摸底层驱动 |
| `simulator/` | Windows 原生 LVGL 预览程序、WIC 图片解码和桌面显示适配 |
| `sdcard/fonts/` | 两档静态 TTF、SHA-256 清单、字体许可和使用说明 |
| `common/app_ui.cpp`、`app_manager.*` | 注册表生成的应用首页、按需创建、统一导航与页面生命周期 |
| `common/apps/`、`app_services.h`、`app_theme.h` | 内置应用注册与装配、独立设置应用、服务回调及共用主题组件 |
| `main/network.cpp` | C5 网络初始化、扫描与连接队列、状态快照和 NVS 凭据保存 |
| `main/battery.cpp`、`common/battery_state.h` | 复用触摸 I²C 总线读取 AXP2101；快照供电池管理页与首页使用，队列调整充电恒流档位并读回确认、保存NVS |
| `main/clock_service.cpp`、`common/clock_ui.cpp` | SNTP 自动校时、时钟风格持久化与可扩展的渲染注册表 |
| `main/clock_assets.cpp`、`sdcard/clocks/nixie/` | 启动时校验并加载辉光管 RGB565 包到 PSRAM，运行期不访问 SD |
| `sdcard/wifi.example.json` | 首次配网模板；没有有效 NVS 配置时读取卡根目录 `wifi.json`，连接成功后保存 |
| `tests/` | Python 上位机测试与 C++ 核心算法测试 |
| `docs/` | 使用指南、架构、来源说明和历史验证记录 |

`build/`、`managed_components/`、`.venv/`、`.cache/` 和 `simulator/build/` 为本机生成目录，不纳入版本管理。根目录保留 ESP-IDF 构建入口、配置、分区表、依赖锁、README 和 AGENTS。

背光、空闲策略和低开销显示详见 [功耗与显示](POWER.md)：`main/display_power.cpp` 负责PWM及NVS后台合并保存，通过显示活动状态调用应用生命周期；`display_power_state.h` 提供独立回调与快照。

## 数据流

```mermaid
flowchart TD
    Media[Windows 系统媒体会话] --> Host[本地媒体服务]
    Cache[QQ 音乐本地 QRC 缓存] --> Decode[Node.js QRC 解码]
    Decode --> Host
    Host -->|HTTP 8765：状态和封面| Desktop[GUI 或 CLI 同步器]
    Desktop -->|Wi-Fi / WebSocket 二进制 LYR1| Radio[C5 Hosted SDIO Slot 1]
    Radio --> Transport[P4 HTTP WebSocket 服务]
    Transport -->|校验并持有 LVGL 锁| UI[共用歌词界面]
    UI --> LVGL[esp_lvgl_port / LVGL / PPA]
    LVGL --> LCD[AXS15260 屏幕]
    Transport -->|同序号确认、状态、错误| Desktop
    PreviewHost[独立媒体服务 8766] --> Preview[Windows LVGL 仿真]
    Preview --> UI
    Desktop -.语言和偏移设置.-> PreviewHost
```

图中的共用界面指同一份 `common/lyrics_ui.cpp`，实机和仿真各自在自己的进程／内存中运行。

1. 媒体服务读取播放器提供的歌名、歌手、位置、状态、倍速与缩略图。歌词从本地缓存获取，不请求在线歌词服务；匹配不到时可由本地 API 搜索或导入 LRC。
2. QRC 原文保留逐字时间；翻译按行时间对齐。上位机根据“外语／中文／同时”选择生成目标时间轴，叠加用户的歌词偏移。
3. 同一歌曲的时间轴内容不变时，仅约每 200ms 发送进度；歌词变化或 WebSocket 重连时重新发送时间轴。歌曲身份与时间轴身份分开，切换语言可保留同曲封面。
4. 封面在电脑端转换为 216×216 RGB565；模糊背景为 320×113，在 P4 放大显示。两张图共 165,632 字节，通过单独的分块提交流程传输。
5. P4 每 20ms 更新本地高亮，最多向最近的进度样本外推 1 秒。3 秒无有效同步时冻结并显示离线。

GUI 中的五行文字预览由 Qt 绘制；独立仿真运行原生 LVGL，可验证与 P4 共用的逐字填色、双语布局和主题效果。仿真启动独立的 8766 服务，不占用板载串口；GUI／CLI 默认使用 8765。

## 应用导航与触屏配网

应用开发接口、接入示例与资源边界见 [应用开发](APP_DEVELOPMENT.md)。应用通过稳定 ID、名称、IconPark图标、说明及 `create/enter/leave` 注册，首页自动生成入口，首页为四列图标网格，更多应用自动换行并向下滚动。设置、音乐和时钟在首次打开时创建并缓存；页面加载恢复刷新，卸载开始时先暂停刷新，统一处理多页应用的进入／离开顺序。离开不销毁页面，音乐播放与实时歌词接收由后台服务继续运行。歌词因实时同步需求仍在启动时创建，隐藏／熄背光时暂停绘制定时器，字体与辉光管素材仍在启动时加载。

设置已拆到 `common/apps/settings_app.cpp`，首页只负责启动器和全局状态。`AppServices` 提供非阻塞服务动作及共享资源引用，注册表负责装配；管理器不依赖 Wi-Fi、音乐或具体应用 ID。新增应用无需维护退出页面名单；绑定页面会自动添加右缘返回捕获条，子页面可指定自己的返回回调。

开机显示首页，提供设置、歌词、音乐和时钟四个入口；设置、歌词、音乐与时钟页从最右缘向左滑动返回首页，不显示返回按钮。管理器为页面添加透明的24像素边缘捕获条，锁定该次按压，不将手势变成底层控件拖动；仅在RELEASED事件按最终净左移判定，阈值为逻辑屏幕宽度的1/10（向上取整，1280像素时为128像素），不限制竖向位移、运动角度或按住时长。拖动途中不触发，回滑后最终不足阈值则取消；已抬手不再设置wait_release，避免吞掉下一次触摸。设置根页提供分层返回回调：详情先返回列表，一级再退出；密码页使用专属回调清空输入并返回网络详情，普通区域仍支持键盘长按操作。首页、设置侧栏、网络列表和密码键盘使用独立 `monochrome_theme` 黑白灰主题及SD字体；歌词高亮也采用灰阶。音乐和时钟继续使用原 `app_theme`，不受新主题影响。设置左侧切换选项，右侧统一外框内显示列表或详情；Wi-Fi网络详情显示本机IP，风格在详情中确认使用。详情左上角显式返回，保存成功不再作为常驻文字；首页仅显示Wi-Fi状态图标及紧凑电量。歌词继续接收最新状态，切到设置或熄背光时暂停歌词绘制定时器，收到数据不会切换当前页面。

触摸回调 → 无阻塞命令队列 → `wifi_settings` 网络任务 → ESP WiFi Remote → C5 Hosted → 路由器。扫描结果按信号排序并按 SSID 去重；选择个人网络后用 LVGL 键盘输入密码。事件回调只记录关联、DHCP、扫描完成和断开原因，网络任务处理远程调用、重试及 NVS，再持有 LVGL 锁发布界面快照，避免网络操作阻塞触屏。

IconPark来源SVG与Apache-2.0许可保存在 `assets/icons/iconpark/`，构建工具由锁文件固定依赖。SVG离线转为A8掩码，20816字节图像编入固件；运行期只做LVGL掩码染色，无需SVG库或SD素材更新。歌词仍接收和持有封面／背景资源以保留协议兼容，但只显示封面原图，停用彩色背景及动态取色。

凭据在连接目标 SSID 并取得 IP 后才作为单个 NVS blob 保存；认证失败或25秒连接超时保留原保存记录，等待用户重新选择。启动优先读取有效 NVS，否则使用 SD `wifi.json`，两者通过相同规则校验。扫描超时为20秒，断线重连间隔5秒，正在扫描或等待 DHCP 时不重复发起连接。更改网络无需重新挂载 SD，保持 FAT 与 MSC 的独占边界。

## 本地音乐数据流

```mermaid
flowchart LR
    Desktop[上位机 GUI / CLI] -->|独立 WebSocket /music：LYR1 分块与 SHA-256| Upload[HTTP 上传任务]
    Upload -->|校验后重命名| SD[SD musics 目录]
    SD --> Player[音乐任务：MP3 解码 / WAV PCM 读取]
    SD --> Lyrics[LRC / 逐字 JSON]
    Player --> PCM[16位 PCM 缓冲]
    PCM --> I2S[I²S / ES8389 / 功放]
    PCM --> FFT[1024点滑动 FFT / 32独立频带]
    Player --> Snapshot[互斥快照]
    Lyrics --> Snapshot
    FFT --> Snapshot
    Snapshot --> UI[LVGL 音乐页]
```

音乐任务独占解码器与播放文件，触摸通过非阻塞队列控制。HTTP 上传使用自己的临时文件与存储租约，独立 `/music` 连接不会替换 `/ws` 实时歌词客户端。UI 控制／歌词每60ms读取完整快照，频谱每33ms读取轻量快照；频谱显示时跳过隐藏歌词计算，隐藏页面停止绘制；返回首页继续播放。仅在可见频谱模式下，FFT以40ms步进处理实际解码PCM，界面在分析结果间平滑过渡，并使用单绘图区减少失效区域和布局开销，不上传额外频谱文件。支持范围、时长估算和定位取舍见 [音乐播放器](MUSIC.md)。

## 为什么在 P4 本地绘制

歌词时间轴和控制状态比连续帧图像小，逐字动画可以按设备自己的时钟连续绘制。较重的 Windows 媒体接口、缓存解密、封面缩放和模糊处理放在电脑端，P4 只保留渲染必需的数据。代价是精确同步仍受媒体样本和 网络延迟影响，目前没有往返时延补偿。

防回退机制保存同曲已显示的最远播放位置，抵消滞后样本造成的高亮缩回。切歌重置；同曲语言切换和暂停／恢复保留进度，歌词偏移在播放位置之后单独应用。现有协议没有明确的用户拖动事件，因此以“后退至少 1.5 秒且连续 600ms 数据相符”推断回拖；较小回退等待实际进度追上。持续错误的位置仍可能被当作回拖，这不是对播放器事件的精确识别。

## 通信边界与异常恢复

LYR1 帧格式为 `LYR1` 魔数、4 字节小端正文长度、4 字节小端 CRC32、UTF-8 JSON 正文；正文最多 256 KiB。每次请求包含版本和序号，响应使用相同序号。完整字段与容量限制见 [使用指南中的协议说明](USAGE.md#通信协议-lyr1)。

| 消息 | 用途与确认 |
| --- | --- |
| `hello` | 能力协商，读取字体、SD、语言、封面和时间轴状态 |
| `timeline` | 发送整曲及播放状态；成功后保存已确认的时间轴 ID |
| `sync` | 只更新同一时间轴的播放位置、状态和偏移；不匹配时返回 `need_timeline` |
| `art_begin/chunk/commit/clear` | 检查歌曲身份、偏移、长度和 CRC 后切换封面，拒绝乱序或不完整图片 |

每帧 LYR1 封装成一个完整 WebSocket 二进制消息，使用 TCP 流控，移除 USB 写入限速。确认超时从发送完成后计算；超时或网络异常会重连并重发时间轴。明确的 `ui_busy` 只稍后重试，保留连接。CRC 错误会重新寻找帧头，接收间隔超过 2 秒会清除未完整帧。网络可用而字体缺失时保留握手，但拒绝歌词与封面更新。设备在 `/health` 提供只读诊断，同一时刻由一个同步客户端控制。

## SD 卡、内存与两路 USB

```mermaid
flowchart LR
    SD[SD 卡 FAT32 字体] -->|开机挂载并读取| RAM[PSRAM 字体数据]
    RAM --> Render[TinyTTF 动态字形渲染]
    SD --> Player[保持本地挂载：音乐读取与上传]
    Player --> Load[设置中确认 USB 文件模式]
    Load --> Stop[停止播放并等待全部文件租约释放]
    Stop --> Unmount[卸载本地 FAT]
    Unmount --> MSC[独立 USB HS OTG MSC]
    MSC <-->|独占访问 SD 块设备| PC[电脑复制字体]
    PC --> Eject[安全弹出后重启加载]
```

`app_main()` 的顺序为：初始化屏幕和 LVGL、挂接触摸 → 释放 C5 BOOT 并显式初始化 Hosted Slot 1／远程 Wi-Fi 驱动 → 读取 NVS 配网记录 → 挂载 SD Slot 0，读取两份字体及作为后备的 wifi.json → 创建歌词、设置、音乐、时钟和应用首页 → 启动无介质 MSC，保留本地 FAT 并启动音乐任务 → 启动 WebSocket HTTP 服务和 Wi-Fi STA，等待 DHCP 地址。字体缺失时自动将卡交给 USB 恢复。两份字体共 15,137,896 字节，常驻 32 MiB PSRAM；18/24/36/56/200px 字号共享字体源数据。封面和背景常驻约 162 KiB，切换时可能短暂保留两份。

USB Serial/JTAG 仅用于烧录和诊断，Windows 上当前为 COM7；歌词数据已改走 WebSocket。独立 USB HS OTG 用于 MSC，正常启动报告无介质，设置中显式切换后才把整张 SD 卡交给电脑，不能与本地 FAT 同时挂载。播放、扫描与上传通过计数租约阻止交接时仍有文件访问。电脑安全弹出后可在设置中点击“退出 USB 文件模式”；退出请求与主机装入回调通过短临界区互斥，退出获准后拒绝新的介质访问，由TinyUSB任务在同步块传输结束后断开USB并重启恢复本地FAT。未收到安全弹出则拒绝退出。更新字体或首次配网 wifi.json 也通过此重启加载（已保存网络优先，运行中可在设置更换网络）。固件不自动格式化、不管理运行中的 SD 热插拔；缺卡时 MSC 报告无介质。

## 并发与所有权

- 桌面 GUI 主线程只负责交互；`SyncWorker` 在 QThread 中读取 API、处理 WebSocket 及重试，媒体服务在独立 Python 进程中运行。启动器复用已有健康服务，仅回收自己创建的子进程。
- 媒体服务异步轮询系统会话，后台线程匹配歌词；用歌曲 generation 避免迟到的歌词结果覆盖新歌，封面也校验歌曲身份。
- P4 HTTP 服务任务接收 WebSocket、解码并检查请求，在 LVGL 锁内更新界面；LVGL 任务负责计时和渲染；离线监视任务只向 HTTP 服务任务投递检查，协议状态保持单线程访问。Wi-Fi 事件任务记录状态，独立网络任务串行处理扫描、连接、NVS 保存及重试，再持有 LVGL 锁更新设置页面。封面提交前完成长度／CRC 校验，在锁内替换后释放旧图。
- 触摸通过中断唤醒任务并缓存坐标，LVGL 读取缓存。MSC 任务在 FAT 卸载后访问块设备；字体此时已在 PSRAM，不再随机读卡。

## 依赖与构建边界

| 环境 | 依赖 | 声明／入口 |
| --- | --- | --- |
| P4 固件 | ESP-IDF 5.5.4、C/C++（C++17）、LVGL 9.5.0、esp_lvgl_port 2.7.2、TinyUSB 0.21.0~1、esp_hosted 2.12.9、esp_wifi_remote 1.6.1、esp_audio_codec 2.5.0、esp_codec_dev 1.6.2、IDF HTTP Server | `main/idf_component.yml`、`dependencies.lock`、`scripts/build.cmd` |
| 桌面同步 | Python 3.11、websocket-client 1.8.0、PySide6 Essentials 6.8.3、Pillow 11.3.0、WinRT Python 3.2.1 系列 | `tools/requirements.txt`、`tools/lyrics_host/requirements.txt` |
| QRC 解码 | PATH 中的 Node.js、随仓库保存的解码模块 | `tools/lyrics_host/decode_qrc.mjs` 及 `tools/lyrics_host/vendor/qrc/` |
| Windows 仿真 | Visual Studio C++ 工具链、CMake、Ninja、Windows SDK/WIC、已有 LVGL 9.4 源码 | `simulator/CMakeLists.txt`、`scripts/preview.cmd` |
| 字体生成／覆盖测试 | fonttools 4.67.0；指定 SHA-256 的 Noto Sans SC 源 TTF | `tools/requirements-fonts.txt`、`tools/build_fonts.py` |

CMD 入口仍使用本机 `D:\Environments\ESP32P4Env\activate.bat` 与 `D:\Programs\VS2026\VC\Auxiliary\Build\vcvars64.bat`，仿真 LVGL 默认位于 `D:\Codes\Lvglsim\lv_port_pc_visual_studio\LvglPlatform\lvgl`。迁移机器时需调整这些入口／CMake 的 `LVGL_SOURCE_DIR`；运行现有字体不需要安装 fonttools 或访问 Windows 字体目录。

目标硬件为 P4 v1.3、16 MiB Flash、32 MiB PSRAM、AXS15260 6.2 寸屏，逻辑画面为 1280×452，PPA 使用 270° 旋转。板级基线是参考仓库明确指定的 `origin/main`，不是其本地 `mipi_lcd` 或 P4X v3.x 工程。当前固件启用 C5/Wi-Fi 和 ES8389 音频输出；Hosted 固定使用 Slot 1，SD 卡使用 Slot 0，清理不得调用全局 Host 反初始化。C5 已刷 Hosted 固件，不启用自动首刷。网络配置、地址和版本要求见 [联网指南](NETWORK.md)。接线与历史来源见 [使用指南](USAGE.md#接线依据) 和 [来源说明](SOURCE_NOTES.md)。

## 验证入口

从工程根目录执行：

```bat
scripts\build.cmd
ctest --test-dir simulator\build --output-on-failure
.venv\Scripts\python.exe -m pip install -r tools\requirements-test.txt
.venv\Scripts\python.exe -m unittest discover -s tests -v
.venv\Scripts\python.exe -m unittest discover -s tools\lyrics_host -v
```

首次构建仿真可运行 `scripts\preview.cmd`。CTest 覆盖时间轴、防回退、协议、MSC 块操作、模糊与图片解码、调色板；Python 测试覆盖媒体 API、缓存与翻译、WebSocket 大包、重连和分片、GUI 生命周期与设置、字体资源。历史上板记录单独保存在 [VALIDATION.md](VALIDATION.md)，软件测试不代替实机显示和接线验收。

时钟采用独立的校时/持久化服务和风格渲染注册表，设置页选择通过队列异步保存，详见 [时钟应用](CLOCK.md)。

边缘捕获在LVGL控件层处理，显示服务的输入设备唤醒回调先运行；暗屏触摸会在到达捕获条前被消费。因此首次触摸只恢复亮度，后续完整边缘滑动才返回。顶层确认弹窗保持自己的输入边界，不穿透弹窗退出应用。

设置页的一级／详情为同一screen中的透明内容层，共享右侧外框。根页工厂提前绑定 `settings_back` 回调，随后管理器默认绑定只复用已有归属，不覆盖此回调；右缘松手判定及屏宽1/10阈值仍由管理器统一处理。左上角返回和手势均切回一级内容，侧栏切换也清除详情层级。后台配网、风格持久化与显示设置保存接口保持原有调用。
