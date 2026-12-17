# 上位机源码与资源

- resources 来自桌宠制作 b2d931d，仅含默认角色卡、图标和表情。用户配置、聊天记录和密钥不参与打包。
- voice 基于 YuesheFeiTTS/cpu_lite d6ccf67，授权见 voice/LICENSE。适配 MSVC x64，保留运行时 CPU 探测和按种子生成的噪声。
- licenses/Qt 随动态链接的 Qt 库分发。

语音数据单独提供。语音引擎移植自 [JP-Lite 7a236b8](https://github.com/bilibilifcc/JP-Lite/tree/7a236b8/engine/src)，保留 AGPL-3.0 许可。内置月社妃及使用「共用语音」的角色读取安装目录下的 `voice/`。独立的旧 JP-Extra 角色卡继续使用各自的完整模型。可以在「设置 → 语音 → 语音模型」确认实际使用的格式。

## 更换声音

默认优先使用仓库上一级的 `LyricsScreen-voice-jp-lite.zip`，缺失时兼容 `LyricsScreen-voice.zip`。显式传入 `LYRICS_VOICE_PACK` 时以指定包为准。没有包时仍可构建基础版。只使用可信的语音包，包内 `voice.sha256` 校验资源完整性，旁边的同名 `.sha256` 校验整份 ZIP。替换语音包时请同时更换校验文件。

### JP-Lite

准备 JP-Lite 的 `runtime/`（model.bin、index.txt、vocab.txt 和 dict/）及同一底座训练出的 `voice.safetensors`。在仓库根目录运行，输出 ZIP 必须使用新文件名。

```bat
cmake "-DINPUT=C:/JP-Lite/runtime" "-DROLE=C:/JP-Lite/voices/Haru/voice.safetensors" "-DOUTPUT=C:/packs/LyricsScreen-voice-jp-lite.zip" -P cmake/PackVoice.cmake
build.cmd "-DLYRICS_VOICE_PACK=C:/packs/LyricsScreen-voice-jp-lite.zip"
```

打包时只收集数据，校验角色文件与底座、索引和词表的 SHA-256。桌宠从所选语音目录读取角色权重，不依赖环境变量、外部 Python 或训练工程。电脑播放 44.1 kHz 单声道 PCM，屏幕沿用 24 kHz 音频协议。若另用 JP-Lite 重建共享底座，`VOICE_HOME` 仍需指向原版 JP-Extra 完整安装目录。

### 原版 JP-Extra

有导出的模型后，准备一个目录，包含 `model.bin`、`index.txt`、`vocab.txt` 和完整的 `dict/`，结构可参考已安装完整版的 `voice/`。在仓库根目录运行以下命令，路径用绝对路径。输出 ZIP 不能已存在。

```bat
cmake "-DINPUT=C:/models/new-voice" "-DOUTPUT=C:/packs/new-voice.zip" -P cmake/PackVoice.cmake
build.cmd "-DLYRICS_VOICE_PACK=C:/packs/new-voice.zip"
```

打包脚本只收集数据并生成新校验清单，不负责从训练检查点转换权重。构建时检查张量索引范围、说话人、风格投影和文本编码器的关键维度，不能代替完整的模型兼容性与试听测试。不同架构需要相应推理代码。

## 更换角色

内置月社妃的设定和立绘随上位机编译，保留为固定只读角色。使用 `ex-pet-card-maker.exe` 制作或导入自定义卡，在「设置 → 角色」中管理。每个角色独立保存聊天记录。详见[角色卡制作指南](../docs/CHARACTER_CARDS.md)。

## 构建开关

- `build.cmd -DLYRICS_WITH_VOICE=ON` 强制要求语音包，缺失时报错。
- `build.cmd -DLYRICS_WITH_VOICE=OFF` 强制构建基础版。
- `build.cmd --fresh` 恢复预设默认值和自动识别模式。自定义参数会被 CMake 缓存，环境变量仍会生效。
