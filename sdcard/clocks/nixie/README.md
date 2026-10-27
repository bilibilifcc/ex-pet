# 辉光管素材

`nixie.bin` 为固件开机读取的 RGB565 素材包，10个数字管和一个完整小数点管，需放在卡根目录 `clocks/nixie/`，不要嵌入固件。小数点位于该管右下角，数字和点管统一为138×400。`source/` 保留上游 PNG，供复现转换及注明来源，不在运行中读取。

## 来源和权利说明

- PNG 来自 [obgnail/divergence_meter_clock](https://github.com/obgnail/divergence_meter_clock)，提交 `6500a84f46b4a01cde9bbe11f23cb68301f8ecd9`，`img/0.png`～`9.png` 及 `img/..png`（本地改名为 `source/dot.png`）。上游许可证原文保存在 `LICENSE-upstream.txt`。
- 这些图像呈现《STEINS;GATE》的世界线变动率探测仪。游戏图像权利属于原权利人（5pb. / Nitroplus）；上游代码的 MIT 许可不应被当作原作美术的独立授权。图片来源与原作权利信息保留在此，未将原作素材改标为本项目原创或本项目许可。
- 图像来源的交叉说明可见 [TriggersTools.SteinsGate](https://github.com/trigger-segfault/TriggersTools.SteinsGate)，其 README 明确说明辉光管与数字图像取自原作视觉小说。本项目不依赖该库的运行代码。
- 本地处理仅把数字管和完整小数点管缩放至138×400，转为小端 RGB565；不使用 AI 生成、重绘或补造数字。

## 复现

使用已安装 Pillow 的 Python 运行 `tools/build_nixie_assets.py`，重新生成 `nixie.bin` 和 `SHA256SUMS`。文件结构：20字节小端头（`NXI2`、宽高、10帧、点管宽高、保留字段、payload CRC32），之后依次为数字0～9和完整小数点管的 RGB565 像素。共1,214,420字节。旧 `NXI1` 小圆点包与此版本不兼容，更新固件时须一并复制新素材。

复制后安全弹出并重启。固件校验完整格式、长度及 CRC 后加载到 PSRAM，随后卸载 FAT 并交给 USB MSC，运行时不会从卡上逐秒读图。包缺失或损坏时显示资源提示，另外两款时钟继续可用。
