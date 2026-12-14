# 工程协作要求

- 使用简体中文沟通，文本使用 UTF-8，无 BOM，保留原有换行风格。
- 修改前检查 Git 状态，保留用户已有改动；拿不准的硬件事项先询问用户。
- 目标是 ESP32-P4 v1.3、AXS15260 6.2 寸屏，不能直接改成 P4X v3.x 配置。
- 当前板级驱动基线为 `D:\Codes\LyricsScreen\esp32-p4-c5-aibox` 的远程 `origin/main`（Gitee Ergou-/esp32-p4-c5-aibox）。本地检出的 `mipi_lcd`、远程 `origin/HEAD` 与 P4X 参考仓库均不代替该基线；查看远程分支文件可用 `git show origin/main:路径`，保留本地改动。
- 后续 C5/Wi-Fi 接入参考该主分支的方案A：C5 UART首刷、运行态SDIO 40MHz四线、Hosted Slave OTA升级；C5 Slot 1与SD卡Slot 0共享SDMMC Host，不能套用P4X的一线SDIO或自动SDIO首刷配置。
- 字体等大资源保存在 SD 卡；歌词通信使用 C5/Wi-Fi WebSocket，USB Serial/JTAG 仅用于烧录与诊断，独立 USB HS OTG 用于 MSC。
- SD 卡交给电脑前必须关闭文件并卸载本地 FAT，禁止双方同时挂载文件系统，禁止自动格式化。
- 固件修改后使用本机已有 ESP-IDF 5.5.4 构建并确认成功；Python 修改执行相关测试。
- 不删除 sdkconfig，不覆盖用户文件。提交和推送须有用户授权。测试时确认目标为当前 ESP32-P4 开发板后可直接烧录。
- 构建产物、虚拟环境、媒体缓存和运行日志不纳入 Git；资源和第三方代码保留许可证。
