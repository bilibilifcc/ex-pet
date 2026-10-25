# Lyrics Sans 歌词屏字体

由 Noto Sans SC 提取为两档静态 TTF，采用随附的 SIL OFL 1.1 许可证。上游：https://github.com/notofonts/noto-cjk 。生成后的资源以 Lyrics Sans 命名，未修改本机安装字体。

| 文件 | 字重 | 用途 |
| --- | --- | --- |
| lyrics_regular.ttf | 400 | 18px 辅助信息、24px 歌名与上下文 |
| lyrics_medium.ttf | 500 | 36px 当前歌词 |

字符集覆盖源字体支持的基本汉字区 U+4E00–U+9FFF、平假名/片假名、常用标点、拉丁字符，以及俄语全部33个大写和33个小写字母（含 Ё/ё）与 №。不含罕见扩展汉字区和 Emoji，也不声明覆盖整个西里尔字母扩展区。源字体 SHA256、生成工具版本、文件体积和校验值见 manifest.json。

P4 和预览程序通过 TinyTTF 创建三个字号，每档缓存 256 个字形；仅文字变化时更新控件。五行中心间距为 64px，当前行通过字号和字重突出。P4 启动时从 SD 卡读取两份字体到 PSRAM，字体资源不嵌入固件。

复制本目录至 SD 卡根目录的 `fonts`，或在新工程根目录运行：

```bat
scripts\prepare-sd.cmd G:\
```

更新俄语支持只需替换 SD 卡上的两份 TTF，无需重新烧录固件。通过 USB OTG 复制时，等待完成后安全弹出内存卡，再重启开发板；字体在开机时读入 PSRAM，复制后不会立即刷新。新字体合计15,137,896字节，比旧版增加27,752字节。

生成工具现已保存在本工程 `tools/build_fonts.py`，依赖固定为 `tools/requirements-fonts.txt`。使用匹配 `manifest.json` 所记 SHA-256 的原始 Noto Sans SC 可变 TTF：

```bat
.venv\Scripts\python.exe -m pip install -r tools\requirements-fonts.txt
.venv\Scripts\python.exe tools\build_fonts.py --source C:\Windows\Fonts\NotoSansSC-VF.ttf
.venv\Scripts\python.exe -m unittest discover -s tests -p test_fonts.py -v
```

生成器不修改源字体，派生字体族名为 Lyrics Sans。运行歌词屏不需要 Windows 字体目录，也不需要安装 fonttools。
