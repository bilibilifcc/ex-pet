# 使用与开发指南

独立的 ESP32-P4 v1.x 固件工程，目标为原有 **P4 v1.3、16 MiB Flash、32 MiB PSRAM、AXS15260 6.2 寸** 开发板。使用已安装的 ESP-IDF 5.5.4，LVGL 9.5.0 和 esp_lvgl_port 2.7.2 已锁定版本。不是 P4X v3.x 固件。

电脑通过 Windows 系统媒体会话获取歌名、歌手、播放位置，直接从 QQ 音乐本地缓存解密歌词。电脑通过局域网 WebSocket 把时间轴和播放状态传给 P4（板载 C5 提供 Wi-Fi）；P4 使用 LVGL 本地绘制，支持逐字填色、长句移动、暂停、拖动和倍速。缓存只有整行时间时显示整行高亮。识别范围取决于播放器是否提供 Windows 系统媒体会话。

> 下列命令均从工程根目录执行。返回 [项目介绍](../README.md)，或阅读 [架构设计](ARCHITECTURE.md)。

## 准备内存卡

开机后的两个应用入口及触屏 Wi-Fi 配网见 [应用操作](APPS.md)。设置中可搜寻、选择网络并输入密码，成功后自动保存，无需先编辑 SD 卡配置。

没有读卡器时，可以使用板子的 **USB OTG 口**。本固件将 SD 卡作为 USB Mass Storage Device 暴露给电脑，设备名 `LyricsP4 SD Card`。原 COM7 的 USB Serial/JTAG 继续负责烧录和诊断，两者是不同的 USB 接口。

1. 烧入当前固件，将内存卡插在板上，并将 OTG 口连接电脑。
2. Windows 出现内存卡盘符后，把本工程 `sdcard` 里面的 `fonts` 文件夹复制到该盘根目录。
3. 等复制完成，在 Windows 中安全弹出该盘，然后按开发板复位键重启。
4. P4 从卡里加载字体和 wifi.json；联网后在首页或设置查看 IP，通过 `ws://该IP/ws` 同步歌词。

为避免电脑与固件同时访问文件系统，固件只在开机时挂载 FAT 并读取字体，关闭文件并卸载本地 FAT 后才启动 USB 块设备共享。字体之后一直使用 PSRAM 中的数据；电脑弹出 U 盘后，固件也不会自动重新挂载卡，需要重启才能加载更新的文件。固件不自动格式化、不自动复制文件。USB 暴露整张卡，请在文件复制完成后弹出再重启。

将 `sdcard/fonts` 复制到 FAT32 内存卡根目录，并按 [联网指南](NETWORK.md) 将 `wifi.example.json` 改名为 `wifi.json`、填写路由器信息，最终应为：

```text
内存卡根目录/
  wifi.json
  fonts/
    lyrics_regular.ttf
    lyrics_medium.ttf
    OFL.txt
    NOTICE.txt
    manifest.json
```

也可在本工程目录运行（把 G: 换成实际内存卡盘符）：

```bat
scripts\prepare-sd.cmd G:\
```

复制工具逐文件校验 SHA-256，不格式化、不删除卡内其他文件。字体支持中文、日文、拉丁字符和俄语全部字母（含 Ё/ё、№）。更新字体请重新复制 SD 卡 fonts 目录，安全弹出后重启，无需重新烧录。两份字体共 15,137,896 字节，约 14.44 MiB。字体保存在内存卡上，启动时读入 PSRAM，三个字号共用两份字体数据，避免渲染期间随机读卡。字体、帧缓冲和缓存均使用现有 32 MiB PSRAM；实际剩余空间以启动日志为准。

内存卡缺失或字体无法读取时，网络就绪时仍保留 WebSocket 握手并报告 `fonts_ready=false`，屏幕显示英文缺卡提示（此时没有可用中文字库）。只要卡能初始化，缺少字体也可以通过 OTG 复制资源；没有插卡则 MSC 报告无介质，插好后重启。本版不做运行中的卡热插拔管理。

## 构建和烧录

双击 `scripts/build.cmd`，或从工程根目录运行：

```bat
scripts\build.cmd
```

环境入口为本机已有的 `D:\Environments\ESP32P4Env\activate.bat`。固件输出 `build\lyrics_p4.bin`。`sdkconfig.defaults` 固定旧版 P4、200MHz PSRAM 和 16 MiB Flash；factory 分区为 3 MiB。修改默认配置后应核对实际生成的 `sdkconfig`，不要删除既有配置文件。

确认内存卡准备完成后，可执行：

```bat
scripts\flash.cmd COM7
```

烧录前关闭正在占用同一 COM 口的同步器或监视器。脚本会覆盖设备上的现有固件。工程创建和编译本身不会烧录。日志走板载 USB Serial/JTAG，歌词数据独立走 WebSocket。启动时检查内存卡挂载、两份字体载入和空闲 PSRAM 日志，实际画面、SD 卡和触摸还需上板验收。

## 启动上位机

电脑需要 Node.js（用于本地 QRC 解码）；原有 QQ 音乐缓存目录通过 QQ 配置自动发现，也可使用 `QQMUSIC_LYRIC_DIR` 指定。不会访问在线歌词服务。

推荐双击本工程的 `scripts/启动歌词同步.cmd`（上一级工作文件夹也有转发入口），或运行 `scripts\run-gui.cmd`。图形界面支持 WebSocket 地址输入与保存、连接/断开、启动时自动连接、掉线重连、歌曲信息、五行歌词预览、播放进度、屏幕字体/SD状态，以及可展开的日志。预览突出当前整行，P4 屏幕继续执行逐字填色。

界面下方的“歌词时间”可前移、滞后或归零。每次可选0.1、0.5、1秒，范围为前后60秒；歌词比音乐慢时点“歌词前移”，歌词比音乐快时点“歌词滞后”。偏移立即作用于 GUI 预览，并随下一帧同步到 P4；该 GUI 全局设置切歌保持、重启自动恢复。调整使用已有协议，无需重新烧录。

GUI 使用 PySide6 Essentials 6.8.3。首次启动会在项目 `.venv` 内安装依赖，之后直接显示窗口。关闭窗口会停止同步并关闭 WebSocket，只关闭本次启动的媒体服务；已有媒体服务会复用并保留。重复启动会唤起已有窗口，避免两个 GUI 争用同一屏幕。不要同时运行 GUI 和下面的命令行同步器。

仍保留原命令行入口：

```bat
scripts\run-host.cmd --url ws://192.168.1.80/ws
```

首次运行自动创建项目内 `.venv` 并安装已固定的 Python 依赖。入口使用 CMD，兼容含中文和空格的工程路径，不依赖 PowerShell 脚本关联。请在首页或设置查看设备 IP，电脑和开发板需接入同一路由器 Wi-Fi：

```bat
scripts\run-host.cmd --url ws://192.168.1.80/ws
```

配网文件、C5 版本要求和故障排查见 [联网指南](NETWORK.md)。

本地 API 保持 `http://127.0.0.1:8765/api/state`，可继续供原电脑仿真界面使用。如果已有同名歌词服务，会直接复用；新启动服务的日志写入 `.cache\lyrics-host.log`，关闭同步器时只回收本次创建的服务。Ctrl+C 停止同步。

## 当前开发板驱动基线

当前 P4 v1.3 板级驱动以 [esp32-p4-c5-aibox 的 main 分支](https://gitee.com/Ergou-/esp32-p4-c5-aibox/tree/main) 为准。本地路径为 `D:\Codes\LyricsScreen\esp32-p4-c5-aibox`，读取基线应指定 `origin/main`。2026-10-18 核对提交为 `4cf793282843f5cb3d2eeb4f69572b2d35ac38fc`。

该仓库本地当前检出和远程默认 HEAD 都是 `mipi_lcd`，本项目指定的板级驱动基线仍为 `origin/main`。屏幕沿用之前从该仓库复制的 AXS15260 适配；具体代码历史来源见 [来源说明](SOURCE_NOTES.md)。

板载 C5 / Wi-Fi 接入参考主分支方案A：C5经U14 UART首次烧录，运行态通过40MHz四线SDIO连接P4，后续可通过Hosted Slave OTA升级。C5使用SDMMC Slot 1，SD卡使用Slot 0，共享Host的初始化和卸载需要统一管理。

`esp32-p4xc5-aibox-drivers` 为P4X v3.x参考工程，原移植曾参考其SD卡接线；当前板级行为应以上述 `origin/main` 核对，尤其不能直接沿用P4X的一线SDIO或自动SDIO首次烧录配置。当前固件已按此基线启用 C5，固定 Hosted 2.12.9 / WiFi Remote 1.6.1，不启用自动首刷。

## 接线依据

| 功能 | 配置 |
| --- | --- |
| LCD | 原 `esp32-p4-c5-aibox/main/axs15260_6_2in_lcd.c` 和 `components/esp_lcd_axs15260` 的副本 |
| 显示 | 452×1280 RGB888、2 Lane DSI、LDO3 2500mV，PPA 旋转 270° 后逻辑 1280×452（相对原方向翻转180°） |
| LCD 复位／背光 | GPIO26／GPIO30 |
| 触摸 | I2C0 GPIO28/29、INT GPIO27、地址 0x3B；共享复位不重复触发 |
| SD 卡 | P4 v1.3驱动基线 `origin/main:main/sd_scanner.c/.h` 的Slot 0接线；现有实现最初参考P4X代码，LDO4，20MHz、4位 |
| SD CLK／CMD／D0–D3 | GPIO43／44／39–42 |
| 上位机 | 同一路由器 Wi-Fi，WebSocket `ws://开发板IP/ws`；USB Serial/JTAG 仅烧录与诊断 |
| C5 | SDMMC Slot 1，40MHz四位，GPIO14～19；BOOT=53、EN=54 |
| SD 卡 U 盘 | 独立 USB HS OTG / UTMI PHY；TinyUSB 0.21.0~1，MSC VID/PID 303A:4002 |

当前启用显示、触摸、内存卡、C5/Wi-Fi 和两路 USB。Hosted 先建立 Slot 1，SD 卡随后挂载 Slot 0；失败清理仅释放 Slot 0，不关闭仍被 Hosted 使用的 Host。显示驱动保留原工程适配 IDF 5.5.4 的 DPI 句柄获取方式；MSC 的 PHY 适配也依据此版本，升级 IDF 时应重新验证 DSI/PPA/USB。没有使用 GPIO26/27 上的 FS USB PHY，避免与屏幕复位和触摸中断冲突。

## 通信协议 LYR1

每个 WebSocket 二进制消息携带一帧完整 LYR1。每帧为 `LYR1` 四字节魔数、4字节小端正文长度、4字节小端标准 CRC32（IEEE，与 Python zlib 一致）、UTF-8 JSON 正文。正文最大 256 KiB，CRC 错误丢弃并寻找下一帧，接收间隔超过2秒重置未完整帧。协议版本字段 `v=1`，所有请求带整数 `seq`，开发板以相同序号确认，电脑未获确认会重连重发。

- `hello`：读取服务名 `LyricsP4`、`fonts_ready` 和当前时间轴 ID。
- `timeline`：包含 `id`、`state.track`、`state.lyrics.lines` 和 `state.offset_ms`。时间轴内容和歌曲信息计算 SHA-256；只在变化或重连时发送整曲。
- 语言时间轴：`lyrics.display_mode` 为 `original/chinese/both`，`lyrics.bilingual` 控制三组双语排版，双语行可带最多4096字节的 `translation`。原文逐字字段保留；中文单语使用翻译文本与空词段。响应通过 `language_capability=bilingual_v1`、`display_mode/bilingual` 确认模式。
- `sync`：包含相同 `id`、播放状态和偏移，不带歌词，每约200ms一次。所有时间单位为毫秒，逐字字段为 `text/start/end`。
- `art_begin/art_chunk/art_commit/art_clear`：仅当开发板声明 `artwork_capability=artwork_rgb565_v1` 时使用。每个请求携带已确认的 `track_id`；begin 包含处理后图片的 SHA-256 ID、固定 `bytes=165632`、整包 `crc` 与24位 `accent/dominant`。chunk 使用递增字节偏移 `offset` 与最多12 KiB原始数据的 Base64 `data`。commit 校验长度、CRC、歌曲身份后在 LVGL 锁内切换；clear 恢复默认主题。`track.media_id` 由会话、标题、歌手和专辑计算，区分歌曲身份与时间轴ID。同一歌曲切换语言保留封面，时间轴响应返回的 `artwork_id` 用于避免重传；实际切歌清除旧图，同图不重复传输，旧固件自动跳过图片。
- 响应增加 `artwork_capability/artwork_id/psram_free`；其余为 `v/seq/service/ok/fonts_ready/id/error`。时间轴不匹配返回 `need_timeline`；字体缺失返回 `fonts_missing`。最大2000行、20000个词段，时间轴行起始时间必须有序。

WebSocket 利用 TCP 流控，直接发送完整 LYR1，不再沿用 USB 的1024字节／4ms写入节奏。确认超时从整帧发送结束后计算；明确的 `ui_busy` 响应保留连接和已确认的时间轴，稍后重试。`/health` 提供只读网络诊断，新 WebSocket 连接接管并关闭旧同步连接。

P4 每20ms按绝对位置更新填色，最多在最近样本后推算1秒；3秒无有效同步时冻结并显示离线，恢复后以新样本校正。此版未做 网络往返时延补偿，精确同步误差仍需上板实测。

实机与 LVGL 仿真共用进度防回退机制：同一首歌正常播放时，进度条、歌词行和逐字填色保持已显示的最远位置，较旧的同步帧不会让画面缩回；暂停、恢复、倍速和同曲语言切换也保留此位置。切歌立即重置，调整歌词偏移仍立即生效。

现有媒体协议没有明确的“用户拖动”事件，因此向后拖动通过时间样本确认：后退至少1.5秒，并在新位置连续收到至少600ms的相符数据，才允许回退重唱。单帧异常、互相矛盾的数据和断流不累计确认。小于1.5秒的回退按抖动处理，显示停在最远位置，等真实播放进度追上后继续；持续且相符的较大错误时间也可能被识别为回拖。

## 仿真和验证

`common/lyrics_ui.cpp` 是固件和新预览程序共用的界面，保留已有精简布局和18/24/36像素字号。预览使用电脑已有 LVGL 9.4 源码；固件使用锁定的9.5.0。

上位机“歌词预览”右上角提供“中文 / 外语 / 同时”三种模式，自动保存选择。该选择同步作用于 P4 屏幕、电脑预览和已打开的独立8766端口 LVGL 仿真。双语功能已烧录至 P4 v1.3。

原文从 `_qm.qrc` 读取，中文翻译从同名 `_qmts.qrc` 读取，不读取 `_qmRoma.qrc` 音译。按时间戳匹配（允许20ms误差，兼容翻译厘秒与原文毫秒差异），忽略空翻译和 `//` 占位，缺少翻译时保留原文。翻译通常只有行时间，因此中文显示整行，不生成逐字时间。

“同时”模式显示上一组、当前组、下一组：日语/外语在上方，中文在下方且字号更大。当前中文36px、原文24px；相邻中文24px、原文18px，原文保留逐字高亮和长句滚动。单语模式使用五行布局。上位机预览同样采用原文在上、较大中文在下。语言切换通过既有时间轴协议传给 P4，偏移继续随进度帧同步。打开仿真时，后台也向 `/api/display` 同步设置；使用实机无需打开仿真窗口。

双击 `scripts/启动歌词仿真.cmd`（或 `scripts/preview.cmd`）启动实时预览。仿真会独立启动8766端口的媒体服务，不占用开发板连接，也不影响现有 GUI 与开发板的同步；关闭预览时回收本次启动的服务。

仿真与 P4 固件均启用：左侧216×216圆角专辑封面；背景将同一封面居中裁切，在320×113上进行 sigma=9 的可分离高斯卷积，放大至1280×452并压暗；从封面提取主色，自动调整当前歌词、进度条、播放状态和卡片色调，并提升强调色亮度。黑白封面使用中性色，没有封面或图片损坏时回退默认背景与主题。

左侧卡片宽260像素，封面上、左、右留白均为22像素；歌词区域相应向左扩展至898像素宽，进度条与歌词左侧对齐。

艺术家和上下文歌词过长时以28像素/秒循环滚动；无逐字时间的当前长句也自动滚动。有逐字时间的当前行继续跟随已唱区域横向移动。短文本不滚动，歌词内容不变时不重复启动动画。

封面由 Windows 媒体会话 `Thumbnail` 读取，二进制通过 `/api/cover?id=内容指纹` 提供，状态只携带图片ID与元信息。同一封面仅下载和处理一次，切歌时清除旧封面，后台线程完成解码与模糊，LVGL 主线程负责替换图像。图片压缩数据最多4 MiB。仿真像素数据常驻约2.39 MiB；P4 由电脑端 Pillow 生成216×216封面和320×113模糊背景，转换成小端 RGB565 后通过 WebSocket 发送，板上放大背景四倍，图像常驻165,632字节，切换时最多两份。共用界面开关为 `LYRICS_ALBUM_COVER`。电脑端与仿真的裁切/模糊实现不同，边缘像素允许有轻微差异。

```bat
scripts\preview.cmd
scripts\preview.cmd --state-file .cache\preview-state.json --snapshot .cache\preview.bmp
ctest --test-dir simulator\build --output-on-failure
.venv\Scripts\python.exe -m pip install -r tools\requirements-test.txt
.venv\Scripts\python.exe -m unittest discover -s tests -v
.venv\Scripts\python.exe -m unittest discover -s tools\lyrics_host -v
```

预览的 `--state-file` 接受原 `/api/state` JSON。它用于验证与固件共用的界面布局，不在预览窗口中启动串口。

固定状态还可配合 `--cover-file 路径` 测试本地封面，`--snapshot-delay 4000` 指定截图等待毫秒数。直接运行预览 EXE 时默认访问8765，可用 `--api-port` 指定其他本地媒体服务；实时封面预览推荐使用上述启动脚本，它会提供更新后的封面接口。

第三方驱动、cJSON、QRC 解码模块和字体各自保留原有许可证；字体为 SIL OFL。来源说明见 [来源说明](SOURCE_NOTES.md)。
