# 上位机源码与资源

- resources 来自桌宠制作 b2d931d，仅含默认角色卡、图标和表情。用户配置、聊天记录和密钥不参与打包。
- voice 基于 YuesheFeiTTS/cpu_lite d6ccf67，授权见 voice/LICENSE。适配 MSVC x64，保留运行时 CPU 探测和按种子生成的噪声。
- licenses/Qt 随动态链接的 Qt 库分发。

语音数据单独提供。当前引擎使用 Style-Bert-VITS2 JP-Extra，日文 DeBERTa 词表和音素顺序必须匹配。推理读取 emb_g.weight 的第 0 行及 256 维 style。更换声音需要按相同网络结构、分块布局和精度重新导出 model.bin 和 index.txt，并配套风格向量。不能直接改名使用训练得到的 safetensors。更换模型后应验证张量形状、语音质量，再更新资源包校验值。
