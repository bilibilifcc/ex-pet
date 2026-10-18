# P4 逐字歌词屏

独立的 ESP32-P4 v1.x 固件工程，目标为原有 **P4 v1.3、16 MiB Flash、32 MiB PSRAM、AXS15260 6.2 寸** 开发板。使用已安装的 ESP-IDF 5.5.4，LVGL 9.5.0 和 esp_lvgl_port 2.7.2 已锁定版本。不是 P4X v3.x 固件。

电脑通过 Windows 系统媒体会话获取歌名、歌手、播放位置，直接从 QQ 音乐本地缓存解密歌词。板载 USB Serial/JTAG 把时间轴和播放状态传给 P4；P4 使用 LVGL 本地绘制，支持逐字填色、长句移动、暂停、拖动和倍速。缓存只有整行时间时显示整行高亮。识别范围取决于播放器是否提供 Windows 系统媒体会话。

## 准备内存卡

没有读卡器时，可以使用板子的 **USB OTG 口**。本固件将 SD 卡作为 USB Mass Storage Device 暴露给电脑，设备名 `LyricsP4 SD Card`。原 COM7 的 USB Serial/JTAG 继续负责烧录和歌词通信，两者是不同的 USB 接口。

1. 烧入当前固件，将内存卡插在板上，并将 OTG 口连接电脑。
2. Windows 出现内存卡盘符后，把本工程 `sdcard` 里面的 `fonts` 文件夹复制到该盘根目录。
3. 等复制完成，在 Windows 中安全弹出该盘，然后按开发板复位键重启。
4. P4 从卡里加载新字体；歌词同步仍使用原来的 COM7。

为避免电脑与固件同时访问文件系统，固件只在开机时挂载 FAT 并读取字体，关闭文件并卸载本地 FAT 后才启动 USB 块设备共享。字体之后一直使用 PSRAM 中的数据；电脑弹出 U 盘后，固件也不会自动重新挂载卡，需要重启才能加载更新的文件。固件不自动格式化、不自动复制文件。USB 暴露整张卡，请在文件复制完成后弹出再重启。

将本工程 `sdcard` **里面的内容**复制到 FAT32 内存卡根目录，最终应为：

```text
内存卡根目录/
  fonts/
    lyrics_regular.ttf
    lyrics_medium.ttf
    OFL.txt
    NOTICE.txt
    manifest.json
```

也可在本工程目录运行（把 G: 换成实际内存卡盘符）：

```bat
prepare-sd.cmd G:\
```

复制工具逐文件校验 SHA-256，不格式化、不删除卡内其他文件。两份字体共 15,110,144 字节，约 14.41 MiB。字体保存在内存卡上，启动时读入 PSRAM，三个字号共用两份字体数据，避免渲染期间随机读卡。字体、帧缓冲和缓存均使用现有 32 MiB PSRAM；实际剩余空间以启动日志为准。

内存卡缺失或字体无法读取时，固件保留 USB 握手并报告 `fonts_ready=false`，屏幕显示英文缺卡提示（此时没有可用中文字库）。只要卡能初始化，缺少字体也可以通过 OTG 复制资源；没有插卡则 MSC 报告无介质，插好后重启。本版不做运行中的卡热插拔管理。

## 构建和烧录

在本工程目录双击 `build.cmd` 或运行：

```bat
build.cmd
```

环境入口为本机已有的 `D:\Environments\ESP32P4Env\activate.bat`。固件输出 `build\lyrics_p4.bin`。`sdkconfig.defaults` 固定旧版 P4、200MHz PSRAM 和 16 MiB Flash；factory 分区为 3 MiB。修改默认配置后应核对实际生成的 `sdkconfig`，不要删除既有配置文件。

确认内存卡准备完成后，可执行：

```bat
flash.cmd COM7
```

烧录前关闭正在占用同一 COM 口的同步器或监视器。脚本会覆盖设备上的现有固件。工程创建和编译本身不会烧录。日志已改走 UART0；板载 USB 专用于歌词协议，避免日志混入数据。启动时检查内存卡挂载、两份字体载入和空闲 PSRAM 日志，实际画面、SD 卡和触摸还需上板验收。

## 启动上位机

电脑需要 Node.js（用于本地 QRC 解码）；原有 QQ 音乐缓存目录通过 QQ 配置自动发现，也可使用 `QQMUSIC_LYRIC_DIR` 指定。不会访问在线歌词服务。

推荐双击本工程内的 `启动歌词同步.cmd`（上一级工作文件夹也有转发入口），或运行 `run-gui.cmd`。图形界面支持串口选择与刷新、连接/断开、启动时自动连接、掉线重连、歌曲信息、五行歌词预览、播放进度、屏幕字体/SD状态，以及可展开的日志。预览突出当前整行，P4 屏幕继续执行逐字填色。

GUI 使用 PySide6 Essentials 6.8.3。首次启动会在项目 `.venv` 内安装依赖，之后直接显示窗口。关闭窗口会停止同步并释放串口，只关闭本次启动的媒体服务；已有媒体服务会复用并保留。重复启动会唤起已有窗口，避免两个 GUI 抢占串口。不要同时运行 GUI 和下面的命令行同步器。

仍保留原命令行入口：

```bat
run-host.cmd
```

首次运行自动创建项目内 `.venv` 并安装已固定的 Python 依赖。入口使用 CMD，兼容含中文和空格的工程路径，不依赖 PowerShell 脚本关联。自动选择唯一的 Espressif 板载 USB 串口；当前只读枚举确认 COM7 的 VID/PID 为 303A:1001。多块设备时指定端口：

```bat
run-host.cmd --list
run-host.cmd --port COM7
```

本地 API 保持 `http://127.0.0.1:8765/api/state`，可继续供原电脑仿真界面使用。如果已有同名歌词服务，会直接复用；新启动服务的日志写入 `.cache\lyrics-host.log`，关闭同步器时只回收本次创建的服务。Ctrl+C 停止同步。

## 接线依据

| 功能 | 配置 |
| --- | --- |
| LCD | 原 `esp32-p4-c5-aibox/main/axs15260_6_2in_lcd.c` 和 `components/esp_lcd_axs15260` 的副本 |
| 显示 | 452×1280 RGB888、2 Lane DSI、LDO3 2500mV，PPA 旋转 90° 后逻辑 1280×452 |
| LCD 复位／背光 | GPIO26／GPIO30 |
| 触摸 | I2C0 GPIO28/29、INT GPIO27、地址 0x3B；共享复位不重复触发 |
| SD 卡 | 新板级驱动 `main/sd_scanner.c/.h` 的 Slot 0 接线，LDO4，20MHz、4位 |
| SD CLK／CMD／D0–D3 | GPIO43／44／39–42 |
| 上位机 | 片内 USB Serial/JTAG，Windows COM 口，115200 为打开端口参数，实际传输走 USB |
| SD 卡 U 盘 | 独立 USB HS OTG / UTMI PHY；TinyUSB 0.21.0~1，MSC VID/PID 303A:4002 |

本次只启用显示、触摸、内存卡和两路 USB；没有启动 C5、WiFi、音频或板级验收循环，因此 SDMMC Host 由本工程独立初始化。以后加入 C5 时必须重新接入双 Slot 的初始化与卸载顺序，不能直接并行调用两个 Host 初始化流程。显示驱动保留原工程适配 IDF 5.5.4 的 DPI 句柄获取方式；MSC 的 PHY 适配也依据此版本，升级 IDF 时应重新验证 DSI/PPA/USB。没有使用 GPIO26/27 上的 FS USB PHY，避免与屏幕复位和触摸中断冲突。

## 通信协议 LYR1

每帧为 `LYR1` 四字节魔数、4字节小端正文长度、4字节小端标准 CRC32（IEEE，与 Python zlib 一致）、UTF-8 JSON 正文。正文最大 256 KiB，CRC 错误丢弃并寻找下一帧，接收间隔超过2秒重置未完整帧。协议版本字段 `v=1`，所有请求带整数 `seq`，开发板以相同序号确认，电脑未获确认会重连重发。

- `hello`：读取服务名 `LyricsP4`、`fonts_ready` 和当前时间轴 ID。
- `timeline`：包含 `id`、`state.track`、`state.lyrics.lines` 和 `state.offset_ms`。时间轴内容和歌曲信息计算 SHA-256；只在变化或重连时发送整曲。
- `sync`：包含相同 `id`、播放状态和偏移，不带歌词，每约200ms一次。所有时间单位为毫秒，逐字字段为 `text/start/end`。
- 响应：`v/seq/service/ok/fonts_ready/id/error`。时间轴不匹配返回 `need_timeline`；字体缺失返回 `fonts_missing`。最大2000行、20000个词段，时间轴行起始时间必须有序。

P4 每20ms按绝对位置更新填色，最多在最近样本后推算1秒；3秒无有效同步时冻结并显示离线，恢复后以新样本校正。此版未做 USB 往返时延补偿，精确同步误差仍需上板实测。

## 仿真和验证

`common/lyrics_ui.cpp` 是固件和新预览程序共用的界面，保留已有精简布局和18/24/36像素字号。预览使用电脑已有 LVGL 9.4 源码；固件使用锁定的9.5.0。

```bat
preview.cmd
preview.cmd --state-file .cache\preview-state.json --snapshot .cache\preview.bmp
ctest --test-dir simulator\build --output-on-failure
.venv\Scripts\python.exe -m unittest discover -s tests -v
.venv\Scripts\python.exe -m unittest discover -s tools\lyrics_host -v
```

预览的 `--state-file` 接受原 `/api/state` JSON。它用于验证与固件共用的界面布局，不在预览窗口中启动串口。

第三方驱动、cJSON、QRC 解码模块和字体各自保留原有许可证；字体为 SIL OFL。来源说明见 `SOURCE_NOTES.md`。
