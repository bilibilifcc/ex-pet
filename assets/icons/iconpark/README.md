# IconPark 图标

来源：[ByteDance IconPark](https://github.com/bytedance/IconPark)，通过固定版本 `@icon-park/svg 1.4.2` 导出。许可证为 Apache-2.0，全文保存在本目录 `LICENSE`。

本工程选用 outline 风格、白色描边、圆角线端、2.5描边宽度。`Setting`、`TextMessage`、`Time`、`Stopwatch` 用于首页，`Music` 为旧版图标，`Wifi`、`CloseWifi` 用于联网状态，`Wifi`、`Time`、`Usb` 用于设置侧栏，`Lightning` 用于充电标记，`BatteryCharge` 用于电池管理，`SmilingFace` 用于桌宠。SVG路径来自上游包，未手工重画。

`tools/build_ui_icons.mjs` 使用构建工具 `@resvg/resvg-js 2.6.2` 栅格化SVG，导出 `common/generated/iconpark_masks.h` 内的A8图像；固件通过 LVGL 对掩码染成白色或灰色。图像数据总计29792字节，编入固件，不增加运行时SVG依赖，不需要更新SD卡。字体与辉光管等大素材仍在SD卡。

重建方式（从项目根目录开始）：

```bat
cd tools\icon_assets
npm ci --no-audit --no-fund
cd ..\..
node tools\build_ui_icons.mjs
```

Node依赖只用于重建图标；日常构建直接使用已生成的头文件，无需安装它们。
