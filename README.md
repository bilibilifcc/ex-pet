# Tick桌搭

---

桌子上的显示器有点大，不方便移动，并且它只能插电脑运行，离开电脑就用不了了。为了给自己提供情绪价值，我开发了这款Tick桌搭。

## 项目进度

---

| 功能     | 进度   | 详情                                                       |
| -------- | ------ | ---------------------------------------------------------- |
| 桌面歌词 | 开发中 | 已实现功能，目前只支持QQ音乐的歌词、专辑封面接口，仍在维护 |
| 钟表桌搭 | 开发中 | 极简数字、数码管、辉光管三款风格，设置切换，联网自动校时 |
| 本地音乐 | 开发中 | SD 卡 MP3 / PCM WAV、歌词、频谱与 QRC 转换导入 |
| 桌宠     | 已接入 | [月社妃桌宠](docs/PET.md)与歌词助手共用设置、主题和托盘，支持板端立绘、台词与语音 |

目标是最终全部无线。桌面歌词已接入板载 C5 的 Wi-Fi，使用 WebSocket 同步数据，已通过实机传输验证。

## 效果展示

---

### 桌面歌词功能

![1](./assets/1.jpg)

## 硬件与环境

目标硬件：**ESP32-P4 v1.3、AXS15260 6.2 寸屏、16 MiB Flash、32 MiB PSRAM**，横屏 1280×452。

固件使用 ESP-IDF 5.5.4。Windows 上位机使用 C++17、Qt 5.15.2 和 CMake。识别范围取决于播放器是否提供系统媒体会话，以及本地是否存在匹配歌词。

## 快速开始

以下命令从工程根目录运行，脚本也可在 `scripts/` 中双击。

```bat
scripts\build.cmd
scripts\flash.cmd COM7
scripts\prepare-sd.cmd G:\
scripts\run-gui.cmd
```

将 `COM7`、`G:\` 换成实际串口和内存卡盘符。烧录前关闭占用串口的监视器。字体应位于内存卡根目录的 `fonts/`；首次使用读卡器复制完成后，**安全弹出内存卡，再重启开发板**加载字体。

开机进入四列图标首页，提供“设置”“歌词”“音乐”“时钟”，更多应用向下滚动；首页、设置和实时歌词采用黑白灰暗色，音乐和时钟保留原样。从屏幕最右缘向左滑动返回首页。设置支持 Wi-Fi 配网、时钟风格与 Wi-Fi 文件管理；时钟联网校时。音乐读取 SD 卡 `musics/`，支持 MP3、16位 PCM WAV 和同名歌词，单击歌词切换频谱。电脑连接同一路由器，在同步助手填写 `ws://开发板IP/ws`，可同步实时歌词或导入音乐。详见 [应用操作](docs/APPS.md)、[音乐播放器](docs/MUSIC.md) 和 [联网指南](docs/NETWORK.md)。

在屏幕“设置 → 文件管理”开启 10 分钟远程管理。在新上位机填入设备 IP，点击“Wi-Fi 文件”，输入六位连接码并刷新。支持管理音乐、字体、桌宠和时钟资源目录。请在可信局域网使用，WebSocket 不加密。传输结束可立即在屏幕关闭授权。

日常使用可双击 `scripts/启动歌词同步.cmd`。独立仿真使用 `scripts/启动歌词仿真.cmd`，命令行同步使用 `scripts/run-host.cmd`。

点击同步助手右上角的“设置 → 歌词与同步 → 歌词目录”，通过“浏览”选择存放 QQ 音乐 `*_qm.qrc` 的文件夹。歌词按歌手或专辑分目录存放时，开启“搜索子目录”。点击“自动查找”可恢复默认路径。扫描间隔默认 2 秒，可设为 1 至 300 秒。

设置即时生效。点击主界面“帮助”查看使用方法和版本记录。

## Windows 便携包

完整解压到可写目录，退出旧版托盘程序后，双击根目录的 `LyricsScreen.exe`。启动器调用 `bin/Assistant.exe`。Qt 插件和 DLL 在 bin 内，角色卡和立绘在 resources 内，语音模型、词典和推理程序在 voice 内。首次在其他 Windows 用户下运行需要自行设置 API Key。语音引擎自动检测 AVX-512、AVX2 或 SSE2，当前档位在「设置 → 语音」显示。

## CMake 构建

本机从工程根目录运行 `scripts/build-host.cmd` 可配置、构建、测试和安装桌面端。也可以分步运行以下命令。

```powershell
cmake --preset desktop
cmake --build --preset desktop-release --parallel 6
ctest --preset desktop
cmake --install build-host/cmake --config Release
cmake --build --preset package
```

安装目录为 `dist/LyricsScreen-native-win-x64`。CPack 另生成同名 ZIP。首次配置需联网获取校验过 SHA-256 的 Open JTalk 源码，也可以传入 `-DFETCHCONTENT_SOURCE_DIR_JTALK=已解压的源码根目录`。开发机使用 CMake 3.24+、VS 2019 Build Tools、Windows SDK 和 MinGW GCC 14。桌面、模拟器和固件各自使用独立构建目录。

| CMake 参数 | 本机构建依赖 |
|---|---|
| QT_ROOT | Anaconda Qt 5.15.2 的 Library 目录，使用带 _conda 后缀的库 |
| GCC_DIR | MinGW 的 bin 目录，只编译独立的 CPU 推理引擎 |
| PET | 同级桌宠制作工程，读取角色卡和立绘 |
| TTS | YuesheFeiTTS/cpu_lite 源码、模型和索引，配套词表在同级 Style-Bert-VITS2 下 |
| DICT | Open JTalk 1.11 UTF-8 词典目录，直接复制数据 |

桌面程序和仿真媒体服务运行时均不需要 Python 或 Node.js。ESP-IDF 工具、离线资源生成、旧版参照测试和可选内存采样另有开发依赖。旧实现保存在 [回归基线](tests/reference/README.md)。便携包未签名，公开分发前须核对模型、素材和依赖授权。

使用 `cmake --preset simulator`、`cmake --build --preset simulator --parallel 6` 和 `ctest --preset simulator` 构建测试模拟器。使用 `scripts/preview.cmd` 启动实时预览。固件可在 ESP-IDF 5.5.4 环境中运行 `cmake --preset firmware` 和 `cmake --build --preset firmware`，原有 `scripts/build.cmd` 继续可用。

## 工程与文档

| 目录 | 内容 |
| --- | --- |
| `main/`、`components/` | P4 固件与屏幕驱动 |
| `common/`、`simulator/` | 共用歌词界面与电脑仿真 |
| `tools/`、`scripts/` | 上位机、资源工具与启动脚本 |
| `sdcard/`、`tests/` | 内存卡资源与测试 |
| `docs/` | 使用、设计与验证文档 |

- [应用开发](docs/APP_DEVELOPMENT.md)：应用注册、生命周期、共用主题与新增示例。
- [Wi-Fi 与 WebSocket](docs/NETWORK.md)：配网、连接地址、链路和故障排查。
- [电量显示](docs/BATTERY.md)：AXP2101 采样、首页状态和板级连线。
- [功耗优化方向](docs/POWER.md)：亮度与自动暗屏、后台工作控制及后续省电计划。
- [时钟应用](docs/CLOCK.md)：风格切换、自动校时、持久化与扩展架构。
- [音乐播放器](docs/MUSIC.md)：本地播放、歌词、频谱、导入与SD卡独占切换。
- [使用与开发指南](docs/USAGE.md)：安装、字体、烧录、同步、仿真、接线与通信协议。
- [架构设计](docs/ARCHITECTURE.md)：模块职责、数据流、并发、内存、依赖与设计取舍。
- [驱动与代码来源](docs/SOURCE_NOTES.md)：P4 v1.3 板级基线、移植范围和第三方来源。
- [历史验证记录](docs/VALIDATION.md)：各阶段测试和实机验证结果。

第三方代码保留原许可证，字体采用 SIL OFL 1.1，详见各资源目录及来源说明。
