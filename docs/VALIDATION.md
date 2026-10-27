# 验证记录

本文保留各阶段的历史结果，命令和缓存文件名对应当时的目录结构。当前脚本入口位于 `scripts/`，实际使用方法见 [使用指南](USAGE.md)。`.cache/` 中的本机日志不随仓库分发。

## 多风格时钟烧录（2026-10-27）

- 新增首页第三个“时钟”入口，先提供极简数字和数码管，均支持长按约0.8秒返回。设置新增“时钟风格”页，选择立即生效，独立任务保存到 NVS，保存失败回退原风格。风格由注册表组织，与校时和存储服务分离。
- SNTP 在获得网络地址后启动，使用 UTC+8、24小时制；首次校时前显示等待提示，同次启动已校时后断网继续走时。极简大字复用 SD 字体，数码管用图形绘制，无需新增 SD 文件。
- ESP-IDF 5.5.4 构建成功，应用大小 `0x14e880`，factory 分区剩余56%。COM7 烧录成功，bootloader、应用、分区表的哈希校验通过，脚本正常退出并复位；日志 `.cache/clock-build.log`、`.cache/clock-flash.log`。
- 按用户要求未执行任何仿真或自动功能测试，未读取实机时间状态或验证真实 NTP 可达性。第三个入口、两款风格布局、设置切换/重启记忆、联网校时/断网走时、触摸和长按返回均由用户手动验收。使用与架构见 [时钟应用](CLOCK.md)。

## 电量显示模块烧录（2026-10-27）

- 根据板卡资料中的 P4 原理图核对 AXP2101 地址0x34及 GPIO28/29 共用触摸总线；使用现有 IDF I2C_NUM_0。新增独立电量任务，读取百分比、电压、电池在位、外接电源和充电状态，仅使能检测、VBAT ADC 与电量计，不更改供电轨或充电参数。
- 应用首页右上角显示电池图标、百分比和状态，低电量使用暖黄色；无电池与读取失败分别显示对应提示，歌词页保持原样。使用说明与来源见 [电量显示](BATTERY.md)。
- ESP-IDF 5.5.4 构建成功，应用大小 `0x14a250`。COM7 烧录成功，bootloader、分区表和应用哈希校验通过，脚本正常退出并复位。日志 `.cache/battery-build.log`、`.cache/battery-flash.log`。
- 按用户要求未执行任何仿真或自动功能测试，也未读取实机 PMIC 状态或执行插拔电池测试。写入完成不代表电池识别、百分比准确度、充电状态或触摸兼容性验收通过，由用户手动检查。用户随后确认效果可以并授权提交；未执行电池容量标定。

## 应用首页与触屏配网烧录（2026-10-27）

- 后续界面调整：移除返回首页按钮，设置与歌词页长按约0.8秒返回首页；滑动不触发，密码页保留键盘操作。歌词页移除 Wi-Fi、IP、WebSocket 信息，联网状态在首页和设置查看。最终构建并经 COM7 烧录成功，应用1,349,280字节，bootloader、分区表和应用哈希验证通过；日志 `.cache/lyrics-clean-ui-flash.log`。本次同样未执行仿真或功能验收，等待用户手动检查。

- 新增设置、歌词两个入口，设置支持搜寻、选择 Wi-Fi、屏幕键盘输入密码，取得 IP 后保存到 NVS。沿用歌词的深色、圆角、绿色主题；收到歌词数据不切换当前应用。
- ESP-IDF 5.5.4 构建成功，应用大小1,350,352字节（`0x149ad0`）。经 COM7 烧录到 ESP32-P4，bootloader、分区表和应用哈希均验证通过，烧录脚本成功退出并复位。日志 `.cache/app-launcher-flash.log`。
- 按用户要求，没有执行任何仿真或自动功能测试，也没有进行实机网络、键盘与界面功能验收。烧录成功仅确认写入完成，交互、联网及重启保存效果等待用户手动验收，步骤见 [应用操作](APPS.md)。未重刷 C5，未操作 SD 文件。

## WebSocket 实机烧录与回归（2026-10-26）

- 用户已将 `wifi.json` 放入内存卡并授权烧录测试。通过 COM7 确认目标 ESP32-P4 v1.3，最终应用大小1,315,952字节（`0x141470`）；bootloader、分区表和应用的烧录哈希均通过。未重刷 C5、未格式化或修改 SD 文件。记录 `.cache/websocket-fixed-flash.log`。
- 实机成功加载两份字体和 Wi-Fi 配置，C5 联网后经 DHCP 获得地址；`/health` 和 WebSocket `hello` 确认 `fonts_ready=true`、`sd_usb_ready=true`、`transport=websocket`。启动日志 `.cache/websocket-hardware-boot.log`。
- 修复等待 DHCP 时每5秒重复调用 connect 的问题：分别跟踪无线关联与 IP 状态，关联成功后等待 DHCP。最新启动日志只出现一次连接请求，之后正常获取 IP。
- 实机发现旧固件解码器仍限制单次输入最多512字节，完整 WebSocket 大帧被静默丢弃，首次封面传输因此超时。CRC 诊断确认数据已完整接收；现改为解码器内部按512字节切分，保留缓存上限。新增同一份 C++ 固件解码器回归，覆盖513字节、封面分块大小、160KB、256KiB、多个大帧粘包及损坏大帧恢复；CTest七组全部通过。
- 修复后，2000行、143,113字节时间轴在0.578秒获确认；165,632字节封面在1.094秒完成传输并确认图片ID，同图不重传。连续60次同步全部确认，包含本地 API 读取时间的单次最大耗时250ms，无忙重试。
- 三种显示模式的选择确认、新客户端关闭旧客户端的单控制者接管、独立断线重连与重发时间轴均通过。测试结束恢复当前媒体状态和封面状态，关闭测试连接。完整报告 `.cache/websocket-hardware-validation.json`。
- 当时没有检测到当前 Windows 播放会话，时间轴与封面使用原创测试数据；未验证真实 QQ 播放下的声画误差或长时间运行。MSC 就绪状态通过，但未通过电脑对真实 SD 卡执行读写压力测试。实际屏幕的色彩和逐字观感仍由用户现场确认。

## WebSocket 与 C5 接入验证（2026-10-25）

- 基于 P4 v1.3 的 `origin/main` 启动流程，新增 Hosted 2.12.9 / WiFi Remote 1.6.1；运行态 Slot 1、40MHz四位，C5 BOOT=53、EN=54，SD 卡失败清理仅释放 Slot 0。用户确认 C5 已刷 ESP-Hosted，但本轮未读取实机版本或烧录。
- ESP-IDF 5.5.4 最终构建通过，应用大小1,315,568字节（`0x1412f0`），factory 分区仍为3 MiB。配置核对目标 esp32p4 v1.x、16 MiB Flash、SDIO Slot 1及GPIO14～19、WebSocket支持和USB诊断控制台；未启用传输故障整机自动重启。日志 `.cache/websocket-build.log`。
- Python上位机／字体／WebSocket共26项测试通过，本地媒体服务27项通过。新增真实本地 TCP/WebSocket 握手、大时间轴单消息传输、165,632字节封面校验与去重、标准分片响应、断开重连后重发时间轴、忙状态保留连接、超大响应及旧 COM 配置迁移等检查。日志 `.cache/websocket-tests.log`。
- CTest七组通过，新增 Wi-Fi 配置校验：开放网络、密码长度、64位PSK、SSID字节数和无效JSON类型。仿真构建与固定状态截图成功，日志 `.cache/websocket-preview.log`，截图 `.cache/websocket-preview.bmp`。
- Qt离屏检查新版地址输入框与布局，截图 `.cache/websocket-gui.png`；测试使用临时QSettings及模拟后台，不改变用户保存的配置、不连接开发板。CLI新入口 `scripts/run-host.cmd --help` 验证通过。
- 本轮未向真实 SD 卡写入 Wi-Fi 密码、未重刷 C5、未烧录 P4。实际路由器接入、C5版本匹配、SD/MSC并发及无线持续同步仍需完成配网和上板验收；本地协议测试不能代替硬件验证。

## 目录整理验证（2026-10-25）

- 根 README 精简为50行，详细使用说明转入 `docs/USAGE.md`，新增 `docs/ARCHITECTURE.md`；来源与历史验证文档归入 `docs/`。8个 CMD 入口统一放入 `scripts/`，Python 工具仍在 `tools/`。
- 从工程外的上一级目录运行新构建入口，ESP-IDF 5.5.4 构建成功；新仿真入口完成构建并输出固定状态截图。日志 `.cache/reorg-build.log`、`.cache/reorg-preview.log`，截图 `.cache/reorg-preview.bmp`。
- 新 CLI 入口 `scripts/run-host.cmd --list` 成功枚举端口。字体准备入口向 `.cache/reorg sd check/` 模拟卡目录复制并校验成功，覆盖含空格路径；未向真实 SD 卡写入。
- Python 17项上位机／字体测试与27项媒体服务测试通过，CTest六项目标通过。文档本地链接、8个脚本位置及工作区两份中文快捷入口的目标路径检查通过。
- 本次调整文档与入口路径，未修改固件功能或重新烧录。

## 初始移植验证（2026-10-18）

2026-10-18，在当前 Windows 电脑验证：

- ESP-IDF 5.5.4、目标 esp32p4 v1.x 的 `idf.py build` 成功，输出 `Project build complete`；factory 分区 3 MiB。
- 固件与新预览程序共用 `common/lyrics_ui.cpp`。预览编译成功，已检查原创逐字示例和当前真实媒体状态的画面。
- CTest 两个测试目标通过：逐字时间轴13项检查，以及协议 CRC、分包、损坏恢复、超长帧和重置检查。
- Python 同步桥接5项测试通过，包括歌词变化才重传、暂停/拖动同步、开发板重启后重传时间轴、UTF-8 分包与 CRC。
- 复制的 QQ 缓存及本地 API 服务18项测试通过。
- 独立启动本工程服务读取真实 Windows 媒体会话：状态为 playing，缓存歌词为 synced，34行、320个词段，整曲传输帧17,214字节。
- 字体大小和 SHA-256 与原有 manifest 一致；复制工具在项目缓存目录模拟目标卡完成复制和校验。没有向真实内存卡写入。
- `run-host.cmd --list`、`prepare-sd.cmd` 和 `build.cmd` 入口验证通过；已枚举 COM7，VID/PID 303A:1001。未打开 COM7，未向原固件发送协议数据。
- 原有屏幕工程的 Git 状态保持任务开始时的已有改动，板级驱动工程保持干净。

## USB 内存卡共享更新

同日加入独立 HS OTG MSC，使用 TinyUSB 0.21.0~1。固件再次构建成功，三个 CTest 目标通过；新测试对未对齐、跨扇区、跨4KiB批次、卡尾越界、读写失败进行检查，并对整张模拟卡校验相邻字节未被误改。

已通过 COM7 将新固件烧入 P4 v1.3，bootloader、应用和分区表均完成 Hash 校验。没有执行擦除整片 Flash、格式化或文件复制。烧录记录见 `.cache/msc-flash.log`，构建记录见 `.cache/msc-build.log`。

烧录后通过真实 COM7 执行只读 `hello` 握手，设备返回服务 `LyricsP4`、`fonts_ready=false`、`sd_usb_ready=true`、`sd_sectors=983040`，即内存卡约480 MiB，初始化和交接已完成。结果保存在 `.cache/msc-device-hello.json`。当时 Windows 只枚举到303A:1001串口设备，未枚举到303A:4002 MSC，OTG 接线及盘符由用户稍后手动测试。

内存卡文件拷贝、Windows 安全弹出、重启后字体加载和实际屏幕显示待用户手动验收；USB 同步延迟、触摸与持续运行也未做硬件实测。未代替用户复制字体。

用户随后手动完成复制并重启。COM7 只读握手确认 `fonts_ready=true`、`sd_usb_ready=true`，两份字体已成功加载；无需再次复位。已在后台启动本工程 `run_host.py --port COM7`，日志确认连接成功，持续同步未报告错误。本地媒体 API 实测为 playing/synced，57行、559个逐字片段。同步日志位于 `.cache/live-sync.log` 和 `.cache/live-sync-error.log`。屏幕实际观感仍由用户检查。

## 桌面同步助手

加入 PySide6 GUI，依赖在项目 `.venv` 安装，未修改板上固件。Python 测试共8项通过，新增覆盖真实后台线程的连接/时间轴同步/断开/关闭释放、字体缺失时不发时间轴，以及复用已有媒体服务。两个8秒 GUI 实际运行均连接 COM7 成功并显示字体就绪和歌词状态，正常退出无异常。已检查窗口截图 `.cache/gui-preview.png`；日志 `.cache/gui-test.log` 无错误。旧后台 CLI 已停止，改由 GUI 管理同步。

## 仿真封面、滚动与专辑主题色

- 本地媒体服务测试21项通过，同步与 GUI 测试8项通过。新增封面接口、指纹稳定、切歌清除、迟到结果拒绝、过期ID与格式/尺寸限制检查。
- CTest六个目标通过，新增高斯卷积、真实WIC解码裁切与色序、专辑主色及亮度/中性色回退检查。
- 真实播放预览确认清晰封面、模糊背景、逐字高亮和歌曲色调。5秒内32次状态刷新只下载处理一张封面；截图在 `.cache/artwork-theme.bmp`，摘要在 `.cache/artwork-theme-report.json`。
- 固定暂停时间轴对比100ms和4000ms截图，确认艺术家、上下文长歌词、无逐字时间的当前长句均产生横向滚动；结果在 `.cache/scroll-check.json`。
- 模拟红封面→蓝封面→损坏图片→无封面→红封面的实际仿真运行通过，4次封面请求、4次显示切换、1次清除，主题色随图片更新；结果在 `.cache/artwork-switch.json`。
- ESP-IDF 5.5.4 固件兼容构建成功。此处为先前仅仿真阶段的记录；后续上板结果见下节。
- 仿真卡片后续收窄至260像素，216像素封面上、左、右留白均22像素，歌词区宽898像素；真实播放截图 `.cache/narrow-card.bmp` 已检查，文字和进度条布局正常。

构建与检查日志保存在 `.cache/firmware-build.log`、`.cache/build-entry-check.log`、`.cache/preview-check.log`，媒体读取摘要保存在 `.cache/live-api-result.json`。预览截图为 `.cache/preview-state.bmp` 和 `.cache/live-state.bmp`。

## P4 封面移植与实机验证（2026-10-18）

- ESP-IDF 5.5.4 构建成功，固件879,216字节；COM7烧录三个分区的哈希均验证通过，目标保持 P4 v1.3。日志 `.cache/artwork-port-build.log`、`.cache/artwork-port-flash.log`。
- 封面、暗化模糊背景、专辑主色、260像素侧栏及长文本滚动使用共用界面。电脑预处理 RGB565，小图背景在 P4 放大，未改 SD 卡内容。
- 实机字体/SD就绪；真实 QQ 音乐封面与背景共165,632字节，传输1.062秒，提交与后续20次歌词同步均获确认。加载后 PSRAM 空闲12,598,820字节，报告 `.cache/artwork-device-report.json`。实际屏幕的色彩、滚动观感仍需用户现场验收。
- 实机拒绝错误歌曲、错误总长度、乱序偏移、无效Base64、未完整提交和CRC不符；恢复有效图片后连续清除/重传5次，PSRAM空闲保持12,594,956字节，未持续下降。报告 `.cache/artwork-device-validation.json`。
- Python共32项（11项同步/GUI/图片处理与21项本地媒体服务）通过；CTest六项目标通过，日志 `.cache/artwork-port-native.log`。
- 新 GUI 实际连接 COM7 运行9秒，34次状态更新中33次确认图片ID，字体与SD就绪，无重连。报告 `.cache/artwork-gui-report.json`，截图 `.cache/artwork-gui.png`；验证后已重新打开正常同步助手。

## 上位机歌词时间调整（2026-10-18）

- GUI 新增前移、滞后、归零与步长选择（100/500/1000毫秒），全局范围±60秒，QSettings自动保存，预览即时更新。
- 后台线程将手动偏移叠加到媒体源偏移后发送；不改变原始歌词、播放进度和时间轴ID，调整不触发整曲或封面重传。固件无需变更。
- Python同步/GUI测试12项通过，覆盖前移/滞后方向、归零、步长、上下限、保存恢复、预览行切换及后台发送状态。
- 实际 GUI 连接 COM7 验证0、+100、-500毫秒的同步帧均获开发板确认，窗口1020×730布局正常。报告 `.cache/offset-gui-report.json`，截图 `.cache/offset-gui.png`。

## 中外双语仿真（2026-10-18）

- 增加中文、外语原文、同时三种模式；QQ缓存中的原文/翻译按时间戳对齐，音译未接入。翻译缓存增删与修改会使解码缓存失效；损坏的翻译不会阻止原文显示。
- 双语版式最终为上方较小原文、下方较大中文，保留原文逐字高亮。当前36px中文/24px原文、相邻24px中文/18px原文，显示三组。原创固定状态截图 `.cache/bilingual-final-layout.bmp` 已检查，无重叠，进度条正常。
- 真实 QQ 音乐39行原文、36行可对齐翻译。实际运行上位机切换原文→中文→同时，独立仿真接口均返回预期模式；截图 `.cache/bilingual-live-original.bmp`、`.cache/bilingual-live-chinese.bmp`、`.cache/bilingual-live-both.bmp`，报告 `.cache/bilingual-live-report.json`；上位机截图 `.cache/bilingual-gui.png` 确认原文在上/中文较大。
- Python共40项通过（本地媒体27、上位机13），新增缺译/占位/时间不符、翻译更新与损坏、三模式/回退、GUI保存恢复及后台模式控制检查。CTest六项通过。
- ESP-IDF 5.5.4 兼容构建通过，日志 `.cache/bilingual-final-firmware-check.log`；本次未烧录。双语原生排版受 `LYRICS_SIM_BILINGUAL` 仿真开关控制，串口仍发送原文，切换语言不触发开发板时间轴重传。

## 双语移植 P4（2026-10-18）

- 共用双语开关统一为 `LYRICS_BILINGUAL`，在 P4 与仿真同时启用；界面维持日语/原文在上、较大中文在下，原文逐字高亮。上位机传输选择后的中文/外语/双语时间轴，保留全局偏移和保存恢复。
- ESP-IDF 5.5.4 构建成功，固件881,472字节；COM7目标P4 v1.3烧录成功，三个分区校验通过。日志 `.cache/bilingual-port-build.log`、`.cache/bilingual-port-flash.log`。未改动 SD 文件。
- 实际 QQ 音乐42行原文、40行翻译，6轮共18次三模式切换均收到正确确认，热切换约0.125–0.187秒；同曲封面始终保持，切换不重传图片。各模式PSRAM在暖机后保持稳定，双语约12,571,040字节。报告 `.cache/bilingual-port-device-report.json`。
- 实机拒绝非字符串/超长翻译、错误布尔类型及未知模式；无翻译时显示原文，恢复双语后封面ID仍正确。字体与SD状态保持就绪。
- 实际 GUI 连接 COM7，通过下拉框完成外语→中文→同时，逐项取得开发板模式确认，无掉线；报告 `.cache/bilingual-port-gui-report.json`、截图 `.cache/bilingual-port-gui.png`。验证后重开正常同步助手，保留同时模式。
- Python共42项（15项同步/GUI、27项媒体服务）通过，CTest六项通过，日志 `.cache/bilingual-port-native.log`。实际板上画面的色彩与滚动观感由用户现场确认。

## USB 大时间轴超时修复（2026-10-18）

- 用户报告画面冻结、COM7 Write timeout/未确认。握手可成功而43,221字节整曲时间轴持续无法确认。关闭重开上位机不代表板子重启；检查 ESP-IDF 5.5.4 驱动发现ISR向16KiB接收环写入失败时不会为主机保留数据。
- 同一消息对照复现：原先单次写入超时，改为1024字节写入、间隔4ms即获确认。生产上位机统一对歌词、封面等所有LYR1帧限速分块，保持字节流/校验/序号协议不变，不更改固件。
- 实机重复发送6次43,221字节失败样本全部成功，每次约0.437–0.438秒；2000行、241,270字节大包约1.766秒获确认，随后恢复真实歌词。报告 `.cache/usb-paced-hardware.json`。
- 新增有限接收缓冲回归测试：模拟16KiB容量与512字节/ms消费速率，旧突发发送丢数据，修复后整包无损确认。Python上位机测试16项通过。本次无需重新烧录或修改SD卡。
- 持续测试发现偶发 `ui_busy` 被原上位机误判为断线；新增可重试忙状态，保留连接与确认ID，GUI和CLI稍后重试。后台线程测试已验证忙响应后串口不关闭、时间轴不重复发送。
- 最终真实GUI连续约64秒运行并循环切换三种语言，无Write timeout、确认超时、忙错误或断线重连。日志 `.cache/usb-final-diagnostic.jsonl`，摘要 `.cache/usb-final-summary.json`。验证后恢复用户先前语言选择并重新打开正常同步助手。
