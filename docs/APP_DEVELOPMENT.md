# 应用开发

新增应用按“界面模块 → 注册表 → 构建清单”接入。首页、双侧边缘向内滑动返回和页面生命周期由框架统一处理，无需在首页追加按钮或维护退出页面名单。

## 分层与调用

```mermaid
flowchart TD
    Main[main.cpp：硬件与后台服务启动] --> Services[AppServices：服务回调与资源引用]
    Services --> Registry[apps/app_registry.cpp：内置应用装配]
    Registry --> Home[app_ui.cpp：按注册表生成首页]
    Home -->|应用 ID| Manager[app_manager：导航与生命周期]
    Manager -->|首次 create| App[应用界面模块]
    Manager -->|enter / leave| Refresh[恢复 / 暂停界面刷新]
    App -->|非阻塞命令| Worker[Wi-Fi / 语音 / 时钟后台服务]
    Worker -->|状态快照或持锁通知| App
```

| 文件 | 责任 |
| --- | --- |
| `common/app_manager.h/.cpp` | 根据稳定 ID 打开应用，缓存首次创建的 screen，绑定子页面，统一双侧边缘向内滑动返回 |
| `common/apps/app_registry.cpp` | 名称、IconPark图标、说明、工厂及生命周期回调；适配各应用所需服务 |
| `common/app_services.h` | Wi-Fi 命令、电源／电池命令与快照、显示设置、时钟配置及启动资源引用 |
| `common/monochrome_theme.h`、`app_icons.*` | 首页与设置的黑白灰主题、IconPark掩码图标；`device_palette.h` 还供 Qt 上位机使用 |
| `common/app_ui.cpp` | 启动器、电量及网络摘要；不再包含设置业务 |
| `common/apps/settings_app.cpp` | Wi-Fi、密码键盘、时钟风格和 Wi-Fi 文件管理 |
| `common/lyrics_ui.cpp`、`pet_ui.cpp`、`clock_ui.cpp` | 各自界面与显示状态；语音输出等后台任务仍在 `main/` |

## 生命周期约定

- `create()` 只在首次打开时执行，创建并返回顶层 screen，**不要自行加载页面**。新建界面定时器后先暂停。
- `enter()` 在 `SCREEN_LOADED` 时执行，恢复定时器并立即刷新。`leave()` 在旧页 `SCREEN_UNLOAD_START` 时执行，先暂停界面工作；这一顺序避免同应用换页时，新页面刚恢复的定时器又被旧页面暂停。
- 应用切换统一调用 `app_manager_open("id")`；返回首页调用 `app_manager_home()`。同一应用已在主页面时再次打开不会重复创建或进入。
- 子页面创建后调用 `app_manager_bind_page("id", page)`，再用 `lv_screen_load(page)` 切换。每个绑定页面都会收到所属应用的进入／离开回调；应用可检查当前页面来决定刷新哪些内容。默认双侧边缘向内滑动返回首页。子页面可用 `app_manager_bind_page("id", page, true, back_callback)` 指定返回动作；第三参数 `false` 禁用边缘返回。密码页使用返回回调清空密码并回到Wi-Fi设置，键盘普通区域不受影响。
- 所有管理器和界面调用必须持有 LVGL 锁；LVGL 事件和定时器回调已在显示任务中。网络／音频工作通过非阻塞命令交给后台任务，禁止在界面回调里扫描、连接 Wi-Fi 或读取大文件。
- `leave()` 只处理界面工作。桌宠离开后语音继续播放，实时歌词继续接收；这些后台服务的生命周期由固件入口管理。
- 当前采用**首次创建、常驻复用**。离开不删除 screen、不释放其字体和素材；这能延后首次内存分配，并暂停时钟、设置页的隐藏刷新，但不是退出后回收全部内存。歌词界面仍启动时创建以接收实时数据，通过应用生命周期暂停／恢复绘制定时器。

注册表及其字符串必须保持到重启，不可传入栈上临时数组。当前最多16个应用、32个页面，超限／重复 ID 会拒绝初始化或绑定；新增到上限时再调整容量。所有 screen 由应用保留，当前不支持动态卸载或热插拔。

## 新增一个应用

1. 在 `common/apps/` 创建 `example_app.h/.cpp`，提供工厂及进入／离开接口。复用 `monochrome` 和现有字体，避免每个应用重复加载字体。
2. 在 `apps/app_registry.cpp` 添加一项定义，在适配工厂里注入需要的服务。`available` 可选，用于资源或能力未就绪时禁用入口；当前首页只在启动时计算禁用状态，打开时管理器再次检查。
3. 在 `main/CMakeLists.txt` 的 `SRCS` 加入源文件。`common/launcher.cpp` 按注册顺序在同一行排布图标。四个图标正好填满可视区域，额外图标向右延伸，直接滚动查看。
4. 运行 `scripts\build.cmd`。在仓库根目录运行 `ctest --preset simulator -R navigation` 验证连续滚动、边界和两侧返回。用户授权烧录后手动验收进入、双侧边缘向内滑动返回、再次进入、后台任务及 Wi-Fi 文件管理。

下面是界面模块的最小实现示例，头文件声明对应的三个函数即可：

```cpp
#include "example_app.h"
#include "monochrome_theme.h"
#include "lyrics_ui.h"

namespace {
lv_obj_t *root;
lv_timer_t *timer;
void update(lv_timer_t *) {
    // 读取后台状态快照，更新已有控件；不阻塞、不读大文件。
}
}

lv_obj_t *example_app_create() {
    auto *font = lyrics_ui_body_font();
    if (!font) font = LV_FONT_DEFAULT;
    root = monochrome::screen(font);
    monochrome::text(root, "Example", 32, 24, 600, font);
    timer = lv_timer_create(update, 200, nullptr);
    lv_timer_pause(timer);
    return root;
}
void example_app_enter() { lv_timer_resume(timer); update(nullptr); }
void example_app_leave() { lv_timer_pause(timer); }
```

注册项：

```cpp
{"example", "示例", "Example", AppIcon::Settings, "新应用", "New application",
    example_app_create, example_app_enter, example_app_leave},
```

现有 SD 字体未必包含新标题中的汉字；确认字库覆盖后再使用。应用需要 SD 读写时，使用 `storage_acquire()`／`storage_release()`，覆盖打开文件到关闭文件的整个区间。系统停止时获取租约会失败，应显示不可用，禁止绕过租约直接读卡。字体及辉光管素材继续沿用启动加载到 PSRAM 的方式，本轮未更改资源格式。

时钟设置通过装配层更新时钟配置：未打开时钟时只保存待用风格；已经创建时才更新界面。保存失败会恢复已确认风格，避免按需创建后丢失设置。

图标以 `AppIcon` 枚举登记，首页不再使用单字图标或卡片说明。现有图标与重建方式见 [IconPark素材](../assets/icons/iconpark/README.md)。增加图标时在 `tools/build_ui_icons.mjs` 登记上游导出名和尺寸、更新 `app_icons.h` 枚举并运行构建工具；提交SVG、许可证及生成掩码，无需在板端增加SVG渲染器。

显示服务通过 `AppServices::display` 注入。熄背光时管理器暂停当前页的界面工作，唤醒时重新调用进入回调，因此进入／离开必须可重复调用，不应无条件重置播放状态。输入设备的唤醒事件会在送达控件前消费首次触摸。

边缘返回的捕获条占页面左右各24像素，使用PRESS_LOCK追踪滑动，控件不要把必须操作的区域只放在边缘中。该对象不参与布局、不可滚动、不向父对象冒泡，不改变页面的视觉设计。长按退出注册已移除，按住普通控件不会触发应用退出。

同一screen内有列表／详情层时，可在工厂返回前用 `app_manager_bind_page("id", root, true, back_callback)` 提前绑定根页回调。管理器之后遇到同一归属的已绑定screen会复用，不覆盖返回回调；回调先处理内部返回栈，一级再调用 `app_manager_home()`。每个详情入口应提供显式返回按钮，并与手势共用同一层级逻辑。

## 产品界面文案

界面只展示用户需要的信息、操作及必要的异常反馈。不要把实现细节、算法限制、开发说明、调试状态或教学小字放成常驻文案；这些内容写入开发文档或日志。不要显示“设置已保存”等正常成功提示。字段名称应准确且简短，例如用“目标电流”区分充电档位与实际测量，避免另加解释性页脚。与数据安全直接相关的操作确认仍须保留。

系统电源动作使用 `AppServices.power`，共用类型位于 `common/system_power_state.h`；页面只能请求动作和读取快照，不能直接调用 `esp_restart` 或写 PMIC。音频工作任务串行停止播放、检查 SD 租约后执行。失败由快照返回，UI不等待I2C或重启完成。
