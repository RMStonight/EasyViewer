# 04　macOS 工程搭建与视口验证

## T01　先确认当前机器

首选 Apple Silicon 原生构建。如果实际 Mac 是 Intel，先检查同架构 Qt 与 OCCT 是否可得，不强行构建 arm64。禁止在 Rosetta 下误混 x86_64 和 arm64 依赖。网络只用于开发依赖获取。以下命令从解压根目录运行。

```sh
bash tools/doctor_macos.sh
python3 tools/check.py
```

探测脚本只打印环境线索，不进行安装、升级或系统设置。把 macOS、芯片、Rosetta、Xcode / CLT、SDK、Apple Clang、CMake、Ninja、Qt、OCCT、路径和来源写入本机记录。共享给他人时脱敏。版本以本机编译及运行日志为准。

| 项目 | 初始选择 | 验证要点 |
|---|---|---|
| 工具链 | Apple Clang，C++20，CMake 3.24+，Ninja | 编译最小程序并运行 CTest，CMake 能识别 OBJCXX |
| Qt | Qt6 Core、Gui、Widgets、Test；备用桥才加 OpenGL、OpenGLWidgets | Qt 配置和部署工具来自同一安装 |
| OCCT | 优先试用现有稳定 8.0.x；已有 7.9.x 可单独建目录验证 | 读取实际包配置、头文件、导出目标、资源、glTF 支持和架构 |
| macOS | 先在本机运行，分发下限由依赖共同决定 | 不以 CMake 一个变量宣称降级支持；核验所有库的最低系统与第二台 Mac |
| 版本控制 | Git 可选；独立 build/ 和本地 CMakeUserPresets.json | 不将用户绝对路径写进共享配置 |

调研时 Homebrew 页面列出 qtbase 6.12.1、opencascade 8.0.2。Qt 6.12 的 macOS 支持表列出 Xcode 16（macOS 15 SDK）或以上、macOS 14.4 或以上。实际 Homebrew 预编译包可能有更高系统下限。**这是候选组合，尚未在目标 Mac 编译验证。** 依赖更新时重新查看 09 章链接，记录真正跑通的一组并固定 CI 与文档。

## 缺依赖时

1. 先找 Xcode、Qt 官方 SDK、现有 Homebrew 前缀或本地自编译 OCCT。后续依赖尽量使用同一架构、同一 C++ 运行库、兼容的最低部署版本。
2. 若已有 Homebrew 且这几项都缺失，可按下列示例安装。按实际缺项删减，不执行全局升级。缺 Apple 开发工具时先按 Qt 当前支持表补齐匹配版本的 Xcode 和 SDK。
3. 若 OCCT 包缺少可视化、数据交换或 GLB 能力，单独安装到自有前缀，核对版本对应的构建选项、第三方依赖和资源目录。不要改系统全局搜索路径去掩盖打包问题。

```sh
brew install cmake ninja qtbase opencascade
```

## T02　发现包并建立工程

以下为 Homebrew 示例。Qt 官方 SDK 用户将 qt_root 改为包含 lib/cmake/Qt6 的实际前缀。自编译 OCCT 用户将 occ_root 改为其安装前缀。若搜索结果有多项，检查其版本和架构再选定，不直接取第一项。

```sh
qt_root="$(brew --prefix qtbase)"
occ_root="$(brew --prefix opencascade)"
find -L "$qt_root" -name Qt6Config.cmake -print
find -L "$occ_root" -name OpenCASCADEConfig.cmake -print
```

- CMake 项目用 LANGUAGES CXX OBJCXX，CMAKE_CXX_STANDARD 20、CMAKE_CXX_STANDARD_REQUIRED ON。用 find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test) 与 find_package(OpenCASCADE CONFIG REQUIRED) 做第一轮探测。只有需要 FBO 桥时才增加相应组件。
- 初次输出包变量、CMake 导入目标清单和 include 目录。先链接能创建长方体的几何子集，再按阶段加入视图、XDE、STEP、IGES、网格模块。不要假定存在单个 OpenCASCADE::OpenCASCADE。不同大版本的句柄、库名与头文件布局应按本机导出核对。
- 将真实目标封装成本项目的 INTERFACE 目标，例如 rcv_occt_geometry、rcv_occt_exchange、rcv_occt_view。在 cmake/ 下集中维护。不要无差别链接 DRAW、测试工具或全部可选库。
- 使用 qt_standard_project_setup 或等效自动 MOC 设置。qt_add_executable 配合 MACOSX_BUNDLE；指定输出名 EasyViewer，建议让 bundle 放在构建目录顶层。启用 CTest，至少包含一个非 GUI 几何测试。
- 生成共享预设时只写通用生成器和相对路径。换架构、SDK 来源或 OCCT 大版本时用新目录，不复用旧 CMakeCache。

从 EasyViewer 工程根目录执行以下命令。若默认搜索失败，另传 -DQt6_DIR 和 -DOpenCASCADE_DIR，值为配置文件所在目录。实际产物不同则同步修改运行说明。

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_PREFIX_PATH="$qt_root;$occ_root" -DBUILD_TESTING=ON
cmake --build build/dev --parallel 4
ctest --test-dir build/dev --output-on-failure
open build/dev/EasyViewer.app
```

## M1　先验证真实图形宿主

在编写完整菜单前验证一条稳定路线。将两种实现封装到同一个 ViewportHost 接口，实际只保留通过验证的主实现。

### 路线 A · OCCT 管理原生窗口

1. 独立 QWidget 作为原生子视图，设置原生窗口属性。待视图已挂接窗口、尺寸非零后，在 .mm 桥中核实 Qt 的原生句柄对应有效 NSView。由 Cocoa_Window 包装现有 NSView。Qt 保有视图生命周期；不要创建第二个顶层窗口或重复释放桥接对象。
2. 建立 OpenGl_GraphicDriver、V3d_Viewer、灯光、V3d_View、AIS_InteractiveContext 和窗口绑定。只由 OCCT 管理该绘图面的上下文。检查首次曝光、背景清屏、原生子视图与 Qt 控件遮挡关系。
3. 显示带不同面色的 40 × 30 × 20 mm 长方体和三轴，正交相机 FitAll。支持旋转、缩放、顶点拾取，单独做出可复现的视图试验。若采用原生子窗口，固定标注优先用同一个 OCCT 视图绘制，避免 Qt 叠层被挡。
4. resize、曝光、最小化恢复、屏幕变化或句柄变化后重新查询尺寸。按需 MustBeResized、重绑并排队 Redraw。关窗先停计时器、事件和回调，在原生视图仍存活时解除显示、释放视图与图形资源。

### 路线 B · Qt 管理 OpenGL 上下文

若 A 出现无法消除的黑屏、叠层或上下文问题，建立隔离试验。用 QOpenGLWidget，初始化时核对上下文支持和像素格式，OCCT 外部上下文及渲染目标桥接到 **Qt 当前的 FBO**。Qt 负责呈现，禁止双方重复交换缓冲。不能假设 FBO 为 0；尺寸、父窗口和上下文变化可改变 FBO。资源创建、重绑与销毁均需相应上下文 current。先通过同一套测试，再决定替换。

### 高 DPI 与输入

- 记录控件逻辑尺寸、窗口实际 devicePixelRatio、OCCT 拾取坐标域尺寸及 backing 像素。不要盲目乘 2。以实际拾取域宽高和控件逻辑宽高之比换算，必要时扣除边距，并约束到有效像素索引。只在统一桥中做一次 Y 轴约定转换。
- 推荐用同一 CameraAdapter 承担命中点投影、悬停、点选、框选及标注坐标。验证先投影已知顶点，再回点。可见顶点在视口中央与四个象限都要命中相同对象；投影回差目标不超过 2 个逻辑像素。
- 在 1× 与 2× 或可用的两种缩放下测试拖跨屏幕、最大化、窗口来回缩放、休眠唤醒。只有一个屏幕时记录缺项。没有图形会话时仍运行导入和几何测试，不能把 headless 测试当视图验证。

## 快速排错

| 现象 | 先收集的证据 | 下一步 |
|---|---|---|
| 找不到 CMake 包 | 配置文件实际路径、架构、缓存 | 显式指定包目录，在新 build 子目录重配 |
| 链接报未定义符号 | 第一条报错、实际链接行、库切片 | 查目标依赖与版本，不用全局链接目录兜底 |
| 启动即退出 | 从终端运行 bundle 内二进制，检查 dyld 和 Qt plugin 日志 | 比对 Qt 及 Cocoa 插件来源、RPATH 和资源 |
| 有菜单但视口黑屏 | NSView、曝光、尺寸、上下文、首帧事件 | 简化到测试几何，核实渲染面唯一所有者 |
| 鼠标偏移 | 逻辑坐标、拾取域、DPR、Y 翻转、相机 | 在四角投影回点，排除重复缩放 |
| 交互正常但截图空白 | 实际渲染目标与导出时上下文 | 用当前视图离屏输出，单测图层合成 |
