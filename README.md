一句话定位：单击 Windows 桌面上的文件夹，原地展开文件夹面板，同时软件轻量化且具有极低占用。

# DeskFold — 给 Windows 桌面加上类似安卓的交互文件夹快捷面板

![DeskFold 预览](assets/preview.png)

## 特性

- **跟随 Windows 主题**：浅色/深色与 Accent 强调色实时同步
- **单文件零依赖**：C++20 + Win32 + Direct2D，静态 CRT，exe 约 300 KB
- **极致性能**：常驻 Working Set 18.4 MB / Private 3.8 MB / 8 线程，空闲 CPU 0.00%

## 快速开始

下载并运行 `deskfold.exe`。

## 技术

- **`ID2D1DCRenderTarget` 软件渲染 + DIB 后备缓冲 + BitBlt** 取代硬件 `ID2D1HwndRenderTarget`：跳过 D3D11/DXGI 设备创建，也消除了显存驱动的 24 个线程与 ~50 MB 占用
- 纯事件驱动：WinEvent 钩子 + 低级鼠标钩子，零轮询，面板跨隐藏持久保留、启动即预热
- 悬停预取 + 3 线程 MTA 图标池（`ICONONLY`）+ 枚举/图标位图双缓存
- 桌面图标矩形用 MSAA 缓存，点击命中 O(n) 无现场 COM 调用

## 使用

直接运行 `build\deskfold.exe`（常驻托盘，右键托盘图标 → 退出）。

操作方式：

| 操作 | 效果 |
|---|---|
| 左键单击桌面上的文件夹图标 | 在图标下方（放不下时自动翻到上方）弹出内容面板；文件夹为空时显示“此文件夹为空” |
| 单击面板内的图标 | 打开该项（等价于双击桌面/资源管理器里的它），面板关闭 |
| 单击另一个文件夹图标 | 面板原地切换内容 |
| 单击空白桌面 / 右键 / 点其它窗口 / 窗口切到前台 | 面板关闭 |
| `Esc` | 关闭面板 |
| 方向键 / `Enter` / `Space` | 面板内移动选择 / 打开选中项 |
| 滚轮 | 超过 4 行时翻页滚动 |
| 左键单击普通文件图标（非文件夹） | 保持系统原生行为（选中） |

**开机自启（可选）**：`Win+R` → `shell:startup` → 把 `deskfold.exe` 的快捷方式放进去。

## 视觉与动画

所有动画均为**纯时间插值、无重绘开销或极低开销**：窗口级动画只改 `WS_EX_LAYERED` 的整窗 alpha 与 `SetWindowPos` 坐标（由 DWM 合成，不触发重新绘制）；仅在动画进行时挂 15 ms 的 `SetTimer`，动画结束立即 `KillTimer` → 空闲回到 0 定时器 / 0% CPU。

| 动画 | 时长 | 表现 |
|---|---|---|
| 面板打开 | 150 ms | 整窗 alpha 0→255 淡入 + 自下而上 6 dip 轻微上滑（缓出 `ease-out cubic`） |
| 已可见时切换文件夹 | 90 ms | alpha 150→255 轻微脉冲，位置不动 |
| 面板关闭（Esc / 点外 / 右键 / 切换窗口） | 90 ms | alpha 当前→0 淡出 + 下移 3 dip；动画结束后才 `SW_HIDE` 并释放内容 |
| 悬停 | 110 ms | 项高亮在单元格之间交叉淡入淡出（旧项淡出、新项淡入） |
| 图标到位 | 120 ms | 异步取回的图标以 0.88→1.0 轻微缩放 + 淡入出现（缓存命中的图标直接显示） |

视觉打磨：窗口圆角 8 dip（`DWMWCP_ROUND`）、单元格高亮圆角 6 dip、1 px 主题描边（浅色 8% 黑 / 深色 8% 白）、键盘选中项 1.5 dip 强调色焦点环（取自系统 Accent，深色下自动提亮 35% / 浅色下压暗 10% 保证对比度）。

## 实测性能（本机，1920x1080 @96DPI）

| 指标 | 数值 |
|---|---|
| 常驻内存（启动后、未展开过面板） | Working Set **18.4 MB**，Private **3.8 MB**，8 线程 |
| 使用过面板后（打开过若干文件夹） | Working Set 33–46 MB，Private 10–15 MB（多为 Shell 图标提取与字体缓存） |
| 空闲 CPU | **0.00%**（3 秒采样 0ms CPU 时间） |
| 启动预热（面板 + 字体 + RT 初始化） | ~25 ms |
| 点击 → 面板可见（首次、冷缓存） | ~43–59 ms（其中枚举 ~32 ms、首帧绘制 ~4 ms） |
| 点击 → 面板可见（已悬停预取 / 二次打开） | **~10–17 ms** |
| 背景图标加载（并行 3 线程，`ICONONLY`） | 首次面板先出骨架占位，图标 50–100 ms 内陆续到位 |
| 动画期间 | 15 ms 定时器（~60 fps），软件重绘一帧 332×234 <1 ms；结束后 0% CPU |
| 关闭动画（Esc / 点外） | 实测 ~75–91 ms 内完全隐藏 |

> 关键取舍：`ID2D1HwndRenderTarget`（D3D11/DXGI 硬件加速）单是创建就要 ~283 ms，并让常驻占用变成
> Working Set 40 MB / Private 51 MB / 24 线程（显存驱动线程）。本实现改用 **`ID2D1DCRenderTarget`
> （Direct2D 软件光栅化）+ 32bpp DIB 后备缓冲 + `BitBlt` 呈现**：绘制 332×234 的区域耗时 <1 ms，
> 常驻占用回到 18.5 MB / 3.8 MB，且面板**跨隐藏持久保留**，无首次创建延迟。

## 性能设计要点

1. **仅一层枚举**：`IShellFolder` + `BHID_EnumItems` 只枚举目标文件夹一层，跳过隐藏项，最多 300 项，按“文件夹优先 + 自然排序”。
2. **悬停预取**：低级鼠标钩子节流 ≥25 ms 上报坐标；鼠标移到桌面文件夹图标上即后台 `EnumerateDeskItems` + 并行取图标，点下去时枚举/图标已就绪（trace 中 `enum cached=1`）。
3. **图标 worker 池**：3 个 MTA 线程（高/低两个优先级队列 + inflight 去重），`IShellItemImageFactory::GetImage(ICONONLY)` 并行提取，结果 `PostMessage` 回 UI 线程转 `ID2D1Bitmap`；图标位图按 `parsing|px|i` 缓存（上限 1024）。
4. **HICON → D2D 位图零 WIC**：`GetIconInfo` → `CreateDIBSection(32bpp)` → `DrawIconEx(DI_NORMAL)` → `ID2D1RenderTarget::CreateBitmap`。
5. **桌面矩形缓存**：启动时 / 桌面对象变化后（`SetWinEventHook(EVENT_OBJECT_*, OUTOFCONTEXT)` 300 ms 节流 + 350 ms 定时器）用 MSAA `IAccessible` 缓存全部桌面项的屏幕矩形 + 对应文件夹路径；点击时 O(n) 命中，不再现场调 MSAA（省掉 ~15 ms `accHitTest`）；缓存未命中时回退 `accHitTest` 慢路径并触发刷新。
6. **枚举缓存**：`folderPath → (tick, items, text layouts)`，TTL 5 s，最多 64 个文件夹；文本布局跨显示复用，切换文件夹时只重排变化的项。
7. **不抢焦点**：面板 `WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST` + `WM_MOUSEACTIVATE → MA_NOACTIVATE`，桌面始终是前台，选中高亮不闪；键盘输入由低级键盘钩子仅在面板可见时接管 `Esc/Enter/Space/方向键`。
8. **MSAA 坐标归一化**：`accLocation` 在桌面 ListView 窗口原点偏离虚拟屏原点时会返回窗口相对坐标；统一减去 `(lv.rect.left - SM_XVIRTUALSCREEN, lv.rect.top - SM_YVIRTUALSCREEN)` 修正。

## 源码结构

```
src/
  main.cpp          入口：托盘、单实例、低级鼠标/键盘钩子线程、前景/桌面变化 WinEvent 钩子、
                    桌面矩形缓存与悬停预取、单击分派（快/慢路径）
  popup.h/.cpp      弹窗：Direct2D 软件渲染目标 + DIB 后备缓冲、布局与命中测试、
                    主题色、图标/文件夹缓存、键盘与滚轮、点击激活
  shell_util.h/.cpp 桌面 ListView 查找、MSAA 枚举/命中测试、文件夹枚举（IShellFolder）、
                    图标提取（IShellItemImageFactory）、路径解析、主题读取
  icon_worker.h/.cpp 3 线程图标/预取枚举 worker 池
  trace.h           可选打点：设环境变量 DESKFOLD_TRACE=1 时写 %TEMP%\deskfold_trace.log
res/
  app.ico / app.manifest / app.rc / make_icon.py
tools/
  test_e2e.py       单击桌面文件夹 → 面板可见 的端到端测速（MSAA 定位 + SendInput 点击 + 截图）
  test_flow.py      交互全流程：Esc / 点外关闭 / 切换文件夹（A→B→A）/ 点项打开
  test_hover.py     悬停预取验证（真实鼠标移动 → 点击 → trace 中 enum cached=1）
  probe_env.py      桌面环境探针（显示器、DPI、桌面项坐标）
  enum_test*.cpp / bench_icon.cpp  开发期枚举与图标提取基准
build.bat           一键编译（自动使用 D:\VS2022BT 的 MSVC 与 Windows SDK 10.0.26100）
```

## 构建

```bat
build.bat
```

- 需要 Visual Studio 2022 Build Tools（本机在 `D:\VS2022BT`，脚本会自动查找 `vcvars64.bat`，否则用 `vswhere`）与 Windows SDK 10.0.26100。
- 产物：`build\deskfold.exe`（约 300 KB，静态 CRT，单文件可拷走）。
- 重新编译前如程序在运行，先 `taskkill /F /IM deskfold.exe`。

## 已知限制

- 物品项采用**图标模式**（`ICONONLY`）而非缩略图：更快更省内存，对快捷方式/文件夹无差别；图片/视频文件显示类型图标而非内容缩略图。
- 面板最多 4 列 × 4 行可见，超出用滚轮；空文件夹高度收紧。
- 跨屏 DPI 不同（多显示器不同缩放）时，落到另一块屏会重建渲染目标并重新请求该 DPI 的图标（正常路径，代价一次异步加载）。
- 此测试机的虚拟显示布局偶尔会把 Explorer 桌面 ListView 窗口放到异常位置（`Progman` 原点非 0），已通过第 8 条归一化处理；若桌面图标在测试脚本里位置飘移，等待布局稳定即可。
- 低级钩子为全局（仅本进程存活期间），极少数安全软件可能提示；不注入任何其它进程。
