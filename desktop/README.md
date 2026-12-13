# 上位机源码与资源

- resources 来自桌宠制作 b2d931d，仅含默认角色卡、图标和表情。用户配置、聊天记录和密钥不参与打包。
- voice 基于 YuesheFeiTTS/cpu_lite d6ccf67，授权见 voice/LICENSE。适配 MSVC x64，保留运行时 CPU 探测和按种子生成的噪声。
- licenses/Qt 随动态链接的 Qt 库分发。

语音数据单独提供。当前引擎使用 Style-Bert-VITS2 JP-Extra，日文 DeBERTa 词表和音素顺序必须匹配。推理读取 emb_g.weight 的第 0 行及 256 维 style。更换声音需要按相同网络结构、分块布局和精度重新导出 model.bin 和 index.txt，并配套风格向量。不能直接改名使用训练得到的 safetensors。更换模型后应验证张量形状、语音质量，再更新资源包校验值。

## 更换声音

离线归档采用 `jp-extra-v1` 格式，默认文件名是仓库上一级的 `LyricsScreen-voice.zip`。仅使用可信来源的包。包内的 `voice.sha256` 检查模型、索引、词表和运行所需词典数据的完整性。若同目录存在同名追加 `.sha256` 的文件，还会在解压前校验整个 ZIP。更换 ZIP 时一起更换对应校验文件。清单校验不能证明来源可信。

有导出的模型后，准备一个目录，包含 `model.bin`、`index.txt`、`vocab.txt` 和完整的 `dict/`，结构可参考已安装完整版的 `voice/`。在仓库根目录运行以下命令，路径用绝对路径。输出 ZIP 不能已存在。

```bat
cmake "-DINPUT=C:/models/new-voice" "-DOUTPUT=C:/packs/new-voice.zip" -P cmake/PackVoice.cmake
build.cmd "-DLYRICS_VOICE_PACK=C:/packs/new-voice.zip"
```

打包脚本只收集数据并生成新校验清单，不负责从训练检查点转换权重。构建时检查张量索引范围、说话人、风格投影和文本编码器的关键维度，不能代替完整的模型兼容性与试听测试。不同架构需要相应推理代码。

## 更换角色

复制本仓库的 `desktop/resources` 作为模板。修改 UTF-8 的 `name.txt` 第一行和 `CHARACTER_CARD.md`，替换 `assets/icon.png` 与 `assets/character_chibi/neutral/*.png`。可选的表情目录为 angry、happy、sad、shy、smug、surprised。缺少表情时使用 neutral。用下列命令从自定义目录构建。

```bat
build.cmd "-DLYRICS_CHARACTER_DIR=C:/packs/character"
```

角色与语音可以独立选择。切换角色仍沿用当前 Windows 用户的聊天记录和设置。增量安装不会删除旧文件。更换立绘文件名或删减表情时，将旧产物目录另存后再构建，或用 CPack 生成全新的 ZIP。已安装程序也可以在退出后整体换掉 `resources` 目录。

## 构建开关

- `build.cmd -DLYRICS_WITH_VOICE=ON` 强制要求语音包，缺失时报错。
- `build.cmd -DLYRICS_WITH_VOICE=OFF` 强制构建基础版。
- `build.cmd --fresh` 恢复预设默认值和自动识别模式。自定义参数会被 CMake 缓存，环境变量仍会生效。
