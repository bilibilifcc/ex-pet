# Wi-Fi 与 WebSocket 联网

电脑与歌词屏接入同一路由器。P4 通过板载 C5 的 ESP-Hosted SDIO 链路联网，并提供 `ws://开发板IP/ws`；Windows 同步助手主动连接这个地址。USB Serial/JTAG 保留烧录与诊断，独立 USB OTG 仍可共享 SD 卡。

## 配置网络

1. 本版本要求 C5 已运行与主机匹配的 ESP-Hosted-MCU 固件；工程按板级 `origin/main` 固定使用 Hosted 2.12.9 和 WiFi Remote 1.6.1，不自动重刷 C5。
2. 推荐在应用首页进入“设置”，点击搜寻，选择网络并输入密码。获得 IP 后自动保存，下次开机自动连接；开放网络可直接连接。也可将 `sdcard/wifi.example.json` 复制到内存卡根目录并改名为 **`wifi.json`**，作为没有已保存网络时的初始配置：

   ```json
   {
     "ssid": "你的路由器名称",
     "password": "你的无线密码"
   }
   ```

3. 字体仍放在内存卡根目录 `fonts/`。`prepare-sd.cmd` 复制字体和时钟素材，不覆盖 Wi-Fi 配置；通过触屏配网时无需准备 `wifi.json`。
4. 通过 OTG 复制后安全弹出内存卡，再重启开发板。网络配置与字体都在开机时读取，USB 共享期间不会重新挂载本地 FAT。
5. 连接成功后，设置左侧选择“Wi-Fi 设置”，点击对应网络进入详情后显示本机 IP；首页只显示连接图标，连接地址为 `ws://该IP/ws`。路由器的 DHCP 客户端列表也可查询 IP，建议在路由器上保留固定租约。

SSID 按 UTF-8 字节计最多32字节；密码为空表示开放网络，否则支持8～63字节密码或64位十六进制 PSK。本版使用普通个人网络配置，不提供企业认证或网页登录认证。连接并获得 IP 后，凭据作为一个完整记录写入 P4 NVS（未加密）；输错密码或连接超时不会覆盖原记录。启动时优先使用 NVS，缺少有效记录才读取 SD 卡配置；SD 配置首次连接成功也会保存到 NVS。密码默认隐藏，不写入日志或通过 WebSocket 返回；`sdcard/wifi.json` 已加入 Git 忽略规则，文件中的明文密码应保存在自己的内存卡／本机中。

## 连接上位机

升级后先关闭旧版同步助手，再双击 `scripts/启动歌词同步.cmd`。在地址输入框填写设置中 Wi-Fi 网络详情显示的 IP 对应的地址，例如 `ws://192.168.1.80/ws`，点击连接。也可只填 IP，程序自动补充协议和 `/ws`。地址与自动连接选项保存到 QSettings；旧版本保存的 COM 号不会当成 WebSocket 地址使用。

命令行方式：

```bat
scripts\run-host.cmd --url ws://192.168.1.80/ws
scripts\run-host.cmd --url ws://192.168.1.80/ws --once
```

`--once` 同步一轮后退出。原 `--port`、`--list` 串口参数已移除，烧录脚本的 `COM7` 参数保持原用途。GUI 与 CLI 均使用 WebSocket，不再打开数据串口。

设备诊断入口为 `http://开发板IP/health`，返回服务名、传输方式和字体状态。当前设备提供明文 `ws://`，没有部署 HTTPS/TLS 或身份认证，应在可信的同一局域网使用；上位机虽然接受 `wss://` 地址，设备自身没有启用 TLS。

## 链路与恢复

- 数据路径：电脑媒体服务 → GUI／CLI → WebSocket → P4 HTTP 服务 → 共用 LVGL 界面；无线数据经 P4 Slot 1 的 SDIO 到板载 C5，再到路由器。
- 每个 WebSocket 二进制消息携带一帧完整 LYR1，保留原 JSON、CRC、序号确认和能力协商。整曲正文上限256 KiB，WebSocket 帧上限256 KiB + 12字节。封面仍使用 begin/chunk/commit 校验后原子切换。
- TCP/WebSocket 负责网络流控，不再使用旧 USB 的1024字节／4ms写入节奏。歌词变化才重发整曲，播放进度约200ms一次；重连后重新握手并确认时间轴。
- 明确的 `ui_busy` 只重试当前操作，不断开网络；超过3秒没有有效同步则冻结画面、显示离线。防回退、双语、偏移和封面功能继续保留。
- 同时只允许一个同步客户端。新 WebSocket 连接接管并关闭旧连接，避免两台电脑交错更新同一屏幕。
- 无线关联断开后每5秒尝试重连；关联成功、正在等待 DHCP 时不重复发起关联，IP 丢失时交给 DHCP 恢复。C5/SDIO 初始化失败不会启动自动重刷或整机重启；检查 C5 固件、BOOT、EN 和 SDIO 后重新上电。

## 当前板级配置

| 功能 | 配置 |
| --- | --- |
| C5 Hosted | ESP-Hosted 2.12.9；C5 已刷机，P4 不执行首次烧录 |
| P4 ↔ C5 | SDMMC Slot 1，40MHz、4位，D0～D3=GPIO14～17、CLK=18、CMD=19 |
| C5 控制 | P4 GPIO53 释放 BOOT，GPIO54 由 Hosted 控制复位 |
| SD 卡 | Slot 0，GPIO43/44/39～42，LDO4，20MHz；失败清理仅释放 Slot 0 |

Hosted 显式初始化并建立 Slot 1，之后挂载 SD 卡 Slot 0；读取字体和网络配置后只卸载 FAT，保留两路 Slot，MSC 原始块访问不调用全局 Host 反初始化。网络配置缺失时仍启动 MSC 以便补齐文件；没有字体但网络就绪时仍允许 WebSocket 握手并报告 `fonts_ready=false`。

板级基线仍为 `esp32-p4-c5-aibox` 的 `origin/main`。用户提供的[板卡资料页](https://www.wanglinfeng.fun/products/esp32p4.html)与本地 P4X 原理图用于核对器件和网络标号，不替代当前 P4 v1.3 的基线配置。

## 排查连接

- 没有 IP：在设置中重新搜寻并输入密码，检查路由器和 C5 固件是否匹配。使用 SD 首次配网时另检查 `wifi.json` 文件名和位置，安全弹出后重启；已有 NVS 配置时请通过设置更换网络。
- 已有 IP 但连接失败：确认电脑和屏幕处于同一局域网，关闭路由器 AP 隔离／访客隔离，先访问 `/health`；IP 可能随 DHCP 租约变化。
- 字体未就绪：通过 OTG 补齐 `fonts/` 并重启；网络连接成功不代表字体已经加载。
- 串口只有启动日志是正常的：新版不再通过 USB 接收 LYR1 歌词数据。旧上位机和旧固件不能混用新连接方式。

更多模块、并发和依赖见 [架构设计](ARCHITECTURE.md)，常规使用见 [使用指南](USAGE.md)。
