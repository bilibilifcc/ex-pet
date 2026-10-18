# 验证记录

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

构建与检查日志保存在 `.cache/firmware-build.log`、`.cache/build-entry-check.log`、`.cache/preview-check.log`，媒体读取摘要保存在 `.cache/live-api-result.json`。预览截图为 `.cache/preview-state.bmp` 和 `.cache/live-state.bmp`。
