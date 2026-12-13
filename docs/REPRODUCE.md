# EX桌宠硬件复刻指南

[返回项目首页](../README.md)

硬件成本约250块钱，大头在开发板和屏幕，还是有点贵的。

## 1. 核对硬件

| 准备项 | 核对方法 | 淘宝连接 |
| --- | --- | --- |
| 主板 | ESP32-P4 开发板 | [屏幕](https://item.taobao.com/item.htm?id=806840857934&mi_id=000090k8NxTWhCO82GapA_0pKma5mUMNisHOG1DHPwxkqLs&skuId=6059568048870&spm=tbpc.boughtlist.suborder_itemtitle.1.6a1c2e8dvhZEIn) |
| 触控屏 | AXS15260，6.2 英寸 MIPI，横屏 1280 × 452。连接细节见[接线与驱动](USAGE.md) | 上面包括 |
| 存储 | 128M以上内存卡/SD卡 | 任意品牌 |
| 电池   | 卖1.25黑红A序的电池，容量任意，推荐2600mAh及以上，这个耗电有点快 | [电池](https://item.taobao.com/item.htm?id=975212606952&mi_id=0000aJP97XTTWCJqpma5yCyzLj1qdTvoy6zAl-YCPvhTTKY&spm=tbpc.boughtlist.suborder_itemtitle.1.6a1c2e8dvhZEIn) |
| 扬声器 | 2727喇叭4欧3W 强磁，1.25端子，买两个                         | [扬声器](https://item.taobao.com/item.htm?id=917640515809&mi_id=00006HGJFDpg9fL_izgafw02kozRN9iML4YQnc-NzQlocWg&spm=tbpc.boughtlist.suborder_itemtitle.1.6a1c2e8dvhZEIn&sku_properties=1627207%3A40332971638) |
| 外壳   | [百度网盘](https://pan.baidu.com/s/1wF7ZaZQiWtnLRNSwyTkMiw?pwd=6657) | 自己打印或者找人代打 |

## 2. 准备内存卡

在仓库根目录打开终端。下面用 `G:` 举例，先在资源管理器确认读卡器盘符。两种方式任选一种。

- 手动将 `sdcard` 中的 `fonts`、`clocks` 和 `pet` 三个目录直接复制到卡根目录。
- 安装 Python 3.11 或更新版本，运行下列脚本。脚本校验 SHA-256，会覆盖同路径下内容不同的资源，保留其他文件和配网信息。

```bat
scripts\prepare-sd.cmd G:\
```

可以新建 `musics` 目录，放入一首自己的 MP3 和同名 LRC，方便离线验收。检查目录层级，避免多套一层 `sdcard`。

```text
G:\
├─ fonts/
│  ├─ lyrics_regular.ttf
│  └─ lyrics_medium.ttf
├─ clocks/nixie/
├─ pet/yueshefei.bin
└─ musics/
   ├─ 夜航.mp3
   └─ 夜航.lrc
```

安全弹出内存卡，断电插卡。固件和卡内资源分开更新，重新烧录不会替你写入字体。

## 3. 构建和烧录 P4

安装 [ESP-IDF 5.5.4](https://github.com/espressif/esp-idf/releases/tag/v5.5.4) 并准备 ESP32-P4 工具链。打开已激活该环境的 ESP-IDF 终端，进入仓库根目录。首次构建需联网获取 `dependencies.lock` 锁定的组件。

```bat
idf.py --version
scripts\build.cmd
```

确认输出包含 `Project build complete`，并生成 `build\lyrics_p4.bin`。根目录的 `build.cmd` 编译电脑程序，`scripts\build.cmd` 编译板端固件。已有其他板型的配置时，建议换一个干净的源码目录构建，保留原有配置。

用 USB 数据线接入 P4 的 USB Serial/JTAG，在设备管理器查看端口号。关闭占用该端口的程序。**烧录会覆盖 P4 上的现有固件**，确认端口后把下面的 `COM7` 替换成实际值。

```bat
scripts\flash.cmd COM7
idf.py -p COM7 monitor
```

观察内存卡挂载、字体加载和 Hosted 握手日志。按 `Ctrl+]` 退出监视器。开机进入 EX桌宠 首页后检查触摸，打开「音乐」播放测试曲目，点击歌词切换频谱，从屏幕最右缘左滑返回。打开「时钟」检查数字和辉光管素材。
