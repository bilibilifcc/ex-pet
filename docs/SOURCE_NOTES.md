# 来源与移植范围

当前桌面版本使用 [C++ Qt 实现](../tools/native)和[原生语音引擎](../desktop/voice)。下文的 Python 和 USB MSC 条目仅记录历史版本，现行文件管理走 Wi-Fi。

## C5 / WebSocket 接入（2026-10-25）

- 板卡[产品资料页](https://www.wanglinfeng.fun/products/esp32p4.html)和用户提供的本地 `SCH_P4X_2026-10-13.pdf` 用于核对 P4/C5、SDIO、U14 与 USB 分工。网页和原理图含较新板型信息，不能替代当前工程指定的 P4 v1.3 基线。
- `main/network.cpp`、`common/wifi_settings.h` 为本工程新增实现；Hosted 显式初始化、C5 BOOT GPIO53、Slot 1 40MHz四线与 SD Slot 0 共存方式依据 `origin/main` 提交 `4cf793282843f5cb3d2eeb4f69572b2d35ac38fc` 的配置和启动流程。根 CMake 同样移除 Hosted 默认构造入口，改由应用控制初始化顺序。
- ESP-Hosted 2.12.9 和 WiFi Remote 1.6.1 通过官方组件管理器获取，由 `dependencies.lock` 固定；WebSocket 服务使用本机 ESP-IDF 5.5.4 的 HTTP Server。未复制 C5 固件镜像，不启动 ROM SDIO 首刷或自动 OTA。
- 上位机新增 `tools/websocket_transport.py`，使用 websocket-client 1.8.0；本地端到端测试使用 websockets 15.0.1，二者的许可证随依赖包保留。LYR1、逐字界面与封面逻辑沿用工程已有实现，外层数据链路由 USB 改为 WebSocket。

## 当前硬件的权威参考

- 用户于2026-10-18明确：当前P4 v1.3开发板驱动以 [Gitee esp32-p4-c5-aibox 的 main 分支](https://gitee.com/Ergou-/esp32-p4-c5-aibox/tree/main) 为准，本地对应 `D:\Codes\LyricsScreen\esp32-p4-c5-aibox` 的 `origin/main`。核对提交：`4cf793282843f5cb3d2eeb4f69572b2d35ac38fc`。
- 当天远程HEAD和本地检出均为 `mipi_lcd`；硬件基线应显式读取 `origin/main`，不能用默认HEAD代替。
- 主分支描述当前板的方案A：U14 UART首刷C5、40MHz四线SDIO运行、Hosted Slave OTA升级；Slot 1接C5、Slot 0接SD卡并共享SDMMC Host。P4X v3.x参考工程中的一线SDIO与自动SDIO首刷不适用于直接迁入本板。

## 现有代码的历史来源

以下保留实际复制和移植来源；指定新的硬件参考基线不等于已替换或重新验证全部驱动。

- `main/axs15260_6_2in_lcd.c/.h`、`main/lcd_panel.h`、`components/esp_lcd_axs15260`：从用户原有 `D:\Codes\LyricsScreen\esp32-p4-c5-aibox` 复制，保留原驱动和许可头，不修改原工程。
- `main/storage.c`：根据 `D:\Codes\LyricsScreen\esp32-p4xc5-aibox-drivers\main\sd_scanner.c/.h` 和 README 中已经确认的 SDMMC Slot 0 引脚、LDO4 供电重新组织；不包含原有全盘扫描、Hosted 控制器 workaround 或 C5 首刷行为。
- `common/lyrics_ui.cpp`、`common/karaoke_timing.h`、`sdcard/fonts`：从之前的 `esp32-p4-c5-aibox/simulator` 移植。UI 移除 Windows 专用线程与文件路径，向固件开放数据接入；字体资源不嵌入固件。
- `tools/lyrics_host`：复制已有 Windows 媒体会话和 QQ 缓存服务，实现仍在本地运行。QRC 解码模块源自 MIT 授权的 LRC-GET，具体来源、版本和 LICENSE 保留在 `tools/lyrics_host/vendor/qrc`。
- `simulator/third_party`：原有 cJSON 副本，许可证保留在该目录。固件直接使用 ESP-IDF 自带 cJSON。
- LVGL 和 esp_lvgl_port 通过组件管理器获取，版本和校验由 `dependencies.lock` 固定。
- USB MSC 使用与板级驱动相同的 TinyUSB 0.21.0~1。HS PHY 初始化参考原驱动 `main/usb_screen/app_usb.c`；标准 MSC 描述符参考本机 ESP-IDF 5.5.4 的 `examples/peripherals/usb/device/tusb_msc`。块设备读写及独占交接为本工程实现，未复用原驱动的 Flash assets 分区或向卡写入预置内容。

原有两个参考工程均保持原状态，本工程不依赖其源文件路径。电脑预览构建自动获取锁定的 LVGL 源码，也可通过 CMake 的 `LVGL_SOURCE_DIR` 指定本地目录。

## IconPark 界面图标（2026-11-01）

首页、Wi-Fi状态及设置侧栏使用 [ByteDance IconPark](https://github.com/bytedance/IconPark) 的outline图标，固定 `@icon-park/svg 1.4.2`。上游导出的SVG和完整Apache-2.0许可保存在 `assets/icons/iconpark/`，本工程调整描边宽度和颜色，未手工重画图形路径。`tools/build_ui_icons.mjs` 通过构建时依赖 `@resvg/resvg-js 2.6.2`（MIT）生成A8掩码；该工具不链接进固件。依赖版本与完整性由 `tools/icon_assets/package-lock.json` 固定。
