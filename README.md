<p align="center">
  <img src="desktop/resources/assets/icon.png" width="112" alt="EX桌宠应用图标">
</p>
<h1 align="center">EX桌宠 <code>ex-pet</code></h1>
<p align="center">让桌宠从 Windows 桌面走到一块 6.2 英寸的小屏上。</p>
<p align="center">
  <a href="docs/REPRODUCE.md">复刻指南</a> ·
  <a href="docs/CHARACTER_CARDS.md">角色卡制作指南</a> ·
  <a href="desktop/README.md">语音资源</a> ·
  <a href="docs/NETWORK.md">联网排查</a> ·
  <a href="LICENSE">AGPL-3.0</a>
</p>
EX桌宠由 Windows 上位机和 ESP32-P4 触控屏组成。电脑负责角色对话、日语语音合成和 QQ 音乐歌词同步。小屏通过 Wi-Fi 接收表情、中文台词和声音。断开电脑后，小屏仍可独立显示时钟。

<img src="./assets/demo/main.jpg" alt="测试窗口">

## 如何使用
- **1.准备硬件**  按照[复刻指南](docs/REPRODUCE.md)里的文件准备屏幕。
- **2.下载必要文件**  在`Release`中下载zip并解压，在百度网盘下载模型权重文件`model.bin`。
- **3.放入权重文件**`  model.bin`放入解压后目录`voice/`中。
- **4.配置参数**  打开「设置 → 对话」填写服务信息和 API Key，目前推荐使用Deepseek的官方api，其他的还没做。
- **5.连接屏幕**  确保屏幕和你的电脑在同一个局域网下，连接网络后在配置界面填写屏幕的IP地址（这个可以在屏幕上查到）。
- **6.开始使用**  不出所料的话应该可以就可以使用了，其他问题可以问AI帮你排查。

## 功能演示

### 和桌宠说话

<img src="./assets/demo/talk-test.png" alt="测试窗口">

点击桌宠发送消息，默认角色是月社妃。

可在「桌宠与外观」调整大小、位置和窗口层级。支持主动搭话，允许发送截图会将当前画面发给配置的视觉服务，按需开启。

<br clear="right">

| 桌面主窗口 | 外观与行为 |
| :---: | :---: |
| ![屏幕连接、歌词校准和桌宠入口](assets/demo/native-home.png) | ![桌宠大小、置顶、全屏隐藏和主题设置](assets/demo/native-settings.png) |

### 制作和切换角色

把[角色卡制作指南](docs/CHARACTER_CARDS.md)和自己的角色想法发给 AI，拿到成品后解压，在 `ex-pet-card-maker.exe` 中导入 JSON。也可以手工填写名称和设定，选择一张主立绘即可添加。

在「设置 → 角色」刷新、搜索或切换角色。点「详情」可查看设定、编辑或删除自定义卡。内置月社妃固定只读。已连接的屏幕会同步名称和立绘。[模型格式与角色记忆](docs/PET.md)

### 在小屏上切换应用

首页一行显示「桌宠、歌词、时钟、设置」。超过四个应用时，左右拖动可连续滚动，首尾不循环。进入应用后，从左边缘向右滑或右边缘向左滑即可返回上一层。新版已移除 SD 卡播放器，旧文件可通过「Wi-Fi 文件」管理。

电脑默认使用小屏的灰阶配色。想恢复原先的主题和强调色，可以关闭「设置 → 桌宠与外观 → 使用屏幕配色」。

### 通过 Wi-Fi 管理内存卡

在屏幕「设置 → 文件管理」开启临时授权，电脑点击「Wi-Fi 文件」，输入六位连接码后刷新。可在可信局域网内上传、下载、改名和删除资源。传输结束后可以立即关闭授权。

![Wi-Fi 文件管理](assets/demo/native-files.png)

### 跟着音乐看歌词

歌词显示依赖 Windows 系统媒体会话和本地歌词缓存。能看到歌名却没有歌词时，进入「设置 → 歌词与同步 → 歌词目录」选择存放 `*_qm.qrc` 的文件夹，按需开启子目录搜索。

在小屏打开「歌词」，用 QQ 音乐播放一首已有本地 QRC 缓存的歌曲，再试试暂停、拖动进度和切歌。

## 占用情况

一开始使用的是GPU跑的`Style-Bert-VITS2`，经过GPT的调教之后优化了很多。

| 项目                   | 原始方案   | 当前方案     |
| ---------------------- | ---------- | ------------ |
| GPU 推理显存           | 约 1.94 GB | 未检测到分配 |
| CPU 推理进程峰值       | 约 3.8 GiB | 约 30～44 MB |
| 36 字 CPU 合成耗时     | 9.64 秒    | 约 2.05 秒   |
| 整套上位机压力测试峰值 | —          | 191.52 MB    |

调优后实际空闲占用如下

<img src="./assets/demo/memory.png" alt="内存占用情况">

## 文档

| 想了解什么 | 入口 |
| --- | --- |
| 从零搭建、实机验收 | [复刻指南](docs/REPRODUCE.md) · [网络](docs/NETWORK.md) · [接线与协议](docs/USAGE.md) |
| 小屏操作 | [首页](docs/APPS.md) · [桌宠](docs/PET.md) · [时钟](docs/CLOCK.md) |
| 继续开发 | [架构](docs/ARCHITECTURE.md) · [应用开发](docs/APP_DEVELOPMENT.md) · [电量](docs/BATTERY.md) · [功耗](docs/POWER.md) · [历史验证](docs/VALIDATION.md) |

## 硬件与开源项目

| 用途 | 来源 |
| --- | --- |
| 开发板 | [FRENIX ESP32-P4 硬件资料](https://www.wanglinfeng.fun/products/esp32p4.html) · [P4 v1.3 板级驱动 main](https://gitee.com/Ergou-/esp32-p4-c5-aibox/tree/main) |
| 固件与联网 | [ESP-IDF](https://github.com/espressif/esp-idf) · [ESP-Hosted-MCU](https://github.com/espressif/esp-hosted-mcu) · [ESP Wi-Fi Remote](https://components.espressif.com/components/espressif/esp_wifi_remote) |
| 界面与资源 | [Qt](https://www.qt.io/) · [LVGL](https://github.com/lvgl/lvgl) · [IconPark](https://github.com/bytedance/IconPark) · [辉光管时钟素材来源](sdcard/clocks/nixie/README.md) |
| 语音与歌词 | [Style-Bert-VITS2](https://github.com/litagin02/Style-Bert-VITS2) · [pyopenjtalk](https://github.com/r9y9/pyopenjtalk) · [LRC-GET](https://github.com/valenbine/LRC-GET) |
| JSON 解析 | [cJSON](https://github.com/DaveGamble/cJSON) |

## 许可

本仓库原创代码采用 [GNU AGPL v3.0](LICENSE)（`AGPL-3.0-only`）。第三方源码、库和字体保留各自的许可，详见[移植与来源记录](docs/SOURCE_NOTES.md)、[第三方许可](desktop/licenses)和[字体声明](sdcard/fonts/NOTICE.txt)。

代码许可不授予角色形象、软件图标、模型权重、音乐、封面、歌词或其他第三方素材的使用权。发布自己的版本前，请核对素材及依赖授权，必要时换成有权使用的资源。
