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

- 需要 Visual Studio 2022 Build Tools（脚本会自动查找 `vcvars64.bat`，否则用 `vswhere`）与 Windows SDK 10.0.26100。
- 产物：`build\deskfold.exe`（约 300 KB，静态 CRT，单文件）。
