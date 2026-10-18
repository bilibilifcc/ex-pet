# Lyrics Sans 歌词屏字体

由 Noto Sans SC 提取为两档静态 TTF，采用随附的 SIL OFL 1.1 许可证。上游：https://github.com/notofonts/noto-cjk 。生成后的资源以 Lyrics Sans 命名，未修改本机安装字体。

| 文件 | 字重 | 用途 |
| --- | --- | --- |
| lyrics_regular.ttf | 400 | 18px 辅助信息、24px 歌名与上下文 |
| lyrics_medium.ttf | 500 | 36px 当前歌词 |

字符集覆盖基本汉字区 U+4E00–U+9FFF、平假名/片假名、常用标点和拉丁字符；不含罕见扩展汉字区和 Emoji。源字体 SHA256、生成工具版本、文件体积和校验值见 manifest.json。

P4 和预览程序通过 TinyTTF 创建三个字号，每档缓存 256 个字形；仅文字变化时更新控件。五行中心间距为 64px，当前行通过字号和字重突出。P4 启动时从 SD 卡读取两份字体到 PSRAM，字体资源不嵌入固件。

复制本目录至 SD 卡根目录的 `fonts`，或在新工程根目录运行：

```bat
prepare-sd.cmd G:\
```

生成记录保留在 `manifest.json`；原始字体生成器仍位于原电脑仿真工程的 `tools/fonts/build_fonts.py`。运行不需要 Windows 字体目录。
