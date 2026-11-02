# 月社妃桌宠

电脑端复用 `D:\Codes\桌宠制作` 的角色卡、DeepSeek 双语/情绪回复、SQLite 记忆、主动搭话和本地 Style-Bert-VITS2。设备只显示 Q 版立绘、中文台词并播放电脑合成的语音。设备输入暂不实现。

## 使用

1. 电脑端安装更新后的依赖：`python -m pip install -r D:\Codes\桌宠制作\requirements.txt`。
2. 将本工程 `sdcard/pet` 复制到 SD 卡根目录。也可运行 `python tools/copy_assets.py G:\`（将 G 替换为实际卡盘符，会同时校验字体、时钟和桌宠资源）。必须安全弹出后重启设备；资源复制与固件烧录是两项独立操作。
3. 使用新版固件，在首页打开“桌宠”。设备和电脑连接同一局域网。
4. 先退出已经运行的电脑桌宠，再运行 `scripts\start_pet.cmd 设备IP`。原程序有单实例保护，已有进程不会继承新地址。聊天和设置仍在电脑上操作，模型和 TTS 不部署到板上。

也可设置 `YUESHEFEI_DEVICE=设备IP` 后启动原桌宠。未设置该变量时保留电脑播放；设置后，生成的语音和回放仅输出到设备。错误在电脑聊天窗口显示。关闭前的“停止语音”也会停止设备音频；正常退出会尝试发送停止命令。

## 素材

以原项目月社妃立绘为人物身份参考，用户示例仅用于 Q 版比例和画风。七种情绪依次为 neutral、happy、smug、shy、angry、sad、surprised。原版立绘保留，电脑优先选择新增的 `assets/character_chibi`。

`assets/pet` 保存生成原图、提示词及 PNG 资源；`tools/build_pet_assets.py`（依赖 `tools/requirements-pet.txt`）将4列2行的透明图集拆成七张 PNG，并打包成设备的 `sdcard/pet/yueshefei.bin`。PET1 文件：4 字节 magic、32 位小端 payload 长度、CRC32；正文为七张 320×480 BGRA（对应 LVGL ARGB8888 小端）图。固件校验完整文件后载入 PSRAM，并释放 SD 租约，USB 文件共享仍沿用原有互斥机制。缺资源时显示复制提示。

## 通信

独立 `ws://设备IP/pet` 使用现有 LYR1 封装（magic、长度、CRC32、UTF-8 JSON），不会接管歌词 `/ws`。每个请求包含 `v:1`、`seq`、`type`，每条均等待同序号 `ok/error` 确认。

- `hello`：返回 `pet_capability:pet_pcm24_v1`、`assets_ready`。
- `pet_text`：`text`（UTF-8 最多8192字节）、`emotion`（0–6）。更新显示并停止上一句音频；不会自动切换当前页面。
- `pet_begin`：`bytes`、`crc`。音频固定为 24kHz、16位、小端、双声道 PCM，每句最长40秒。
- `pet_chunk`：连续 `offset` 和 Base64 `data`，电脑按8192字节分块，每块等待ACK。
- `pet_commit`：核对长度、CRC后将缓冲区交给唯一音频任务播放。ACK表示已接收并入队，不代表扬声器已经完成播放。
- `pet_abort`：释放未提交缓冲区；连接关闭也自动释放。
- `pet_stop`：释放未提交缓冲区并请求停止音频。

电脑支持整型和浮点 WAV，先重采样、转换 PCM 再传输。音频放 PSRAM，不反复写 SD 卡。新回复取代旧的待发数据；超过40秒的语音明确报错，文字保留。设备音量沿用音乐应用中的音量。音乐和语音共用同一音频任务，新语音会停止音乐，不自动续播。传输失败显示错误，不自动重放，避免一句话重复朗读；可手动点电脑端回放。

## 验证边界

运行 Python 相关单元测试和 ESP-IDF 5.5.4 构建；没有运行模拟器，没有自动调用付费模型，也没有烧录。真实 C5/Wi-Fi 传输、SD 资源显示和扬声器播放需要烧录后实机验收。
