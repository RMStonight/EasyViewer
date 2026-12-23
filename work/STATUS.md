# 开发状态与续做记录

**当前版本**　2026-12-23，EasyViewer 0.1.10 本机内测。Mac 独立应用位于 `build/internal-0.1.10/EasyViewer.app`，本轮未重新打包。见[构建与启动](../RUN.md)、[内测验收](../release/验收摘要.md)和 [Windows 11 开发交接](../docs/11-windows.md)。按 D20 增加 Windows 源码适配，实机未测。Windows 下一项 W01，Mac 下一项 T24 跨机验证，之后 T25。历史条目中的旧构建路径和测试过程文件仅作记录。

**初始交接基线**　2026-12-22 交接时已有文档、合成样件、预检和验收比较器，尚未创建应用。

| 阶段 | 任务 | 当前状态 | 通过证据或阻塞 |
|---|---|---|---|
| M0 环境 | T01–T02 | 通过 | QA01–02，两个独立目录的 Debug 构建、CTest 2/2 |
| M1 视图 | T03–T05 | 已实现，人工部分未测 | 两块 2× 屏实测，模拟 DPR 1 通过。实体鼠标与触控板交替操作、物理 1× 和唤醒未测 |
| M2 导入 | T06–T08 | 已实现 | M2 7/7，多文件事件、视口拖放、内存不足、保留旧文档和取消通过 |
| M3 装配 | T09–T11 | 已实现 | M3 19/19，F02、F09 原生交互回归通过 |
| M4 测量 | T12–T15 | 已实现 | M4 34/34，F01–04 原生拾取、直线段中点、圆心、曲线极点、顶部七种工具、曲面辅助几何及来源高亮回归通过 |
| M5 评审 | T16–T18 | 已实现，本机内测 | 固定标注、剖切、PNG 原生回归通过，见 RUN.md |
| M6 交换 | T19–T21 | 已实现，限定格式 | 50/50，五类输入可转存 GLB，X_T 仅限指定文本布局，F02 独立核对 3 个叶及颜色正确 |
| M7 验收 | T22–T25 | 受限内测 | 本机 Release 及隔离副本已生成。44 项中 29 项通过，15 项未完整验证。正式发布条件未满足 |

## 决策记录

| 编号 | 决策 | 状态 | 重审条件 |
|---|---|---|---|
| D01 | 从零搭建 C++、Qt6、OCCT 应用，首版只做 macOS，排除 X_T | 初始范围 | X_T 以 D11 为准 |
| D02 | C++20、Widgets、CMake，单文档，默认 mm，中文界面 | 建议基线 | 真机验证或使用反馈 |
| D03 | 优先 STEP，M5 内测，M6 补充交换格式 | 建议基线 | 用户调整范围 |
| D04 | 先试原生 NSView 宿主，必要时切换 FBO 桥 | 保留 NSView 路线 | 两块 2× 屏可见且回点一致 |
| D05 | STEP 可核验的局部几何允许测量，异常文档不提供整模外形、剖切或 GLB。距离类结果实时绘制 D、ΔX、ΔY、ΔZ | 按用户反馈调整 T06–T08、T12–T16 | 增加新的异常类型或扩展其他格式时重新核实 |
| D06 | 标准相机以世界 +Y 向上，前视从 +Z 观察。保留原始 CAD 几何坐标、测量分量及既有 GLB 交换映射 | 按用户指示替代原先 Z 向上的视图定义，T04、T05 | 自定义标准视图时重审 |
| D07 | 本机仅保留最新验证通过的内测包及同版本的 dev、release 构建。核验新包版本、签名和 SHA256SUMS 后，将已确认的旧编译目录、旧内测包和多余暂存副本移至废纸篓 | 2026-12-23 用户明确授权，取代保留两版的约定 | 后续每次 T24 打包沿用 |
| D08 | 文件按独立窗口打开，串行加载并做两次内存检查。顶部图示测量，整面着色，显示各轴间距绝对值和无箭头辅助线。允许导出已读入几何，部分模型经确认后带缺失标记 | 按用户反馈调整 D02 的单文档限制和 D05 的导出限制，T08、T12–T16、T19–T21 | 真实大装配复测内存预算、显示与导出上限 |
| D09 | 外接鼠标滚轮缩放、中键旋转、右键平移，沿用触控板手势。普通选择与测量都对悬停及选中的面整体着色。点选增加有限直边中点，用空心三角形区分顶点 | 按用户反馈调整 T04–T05、T10、T12、T14–T16 | 实体鼠标、第三方滚轮驱动和触控板交替操作时复核 |
| D10 | 普通选择只保留实体或最细可用结构。选后右键隐藏或切换 65% 透明，拖动平移。进入 CAD 测量默认两点距离，按可见几何捕捉 | 2026-12-23 用户追加，调整 D09 中的普通面选，T05、T09–T10、T12–T15 | 透明件自身需先恢复再量。对照依据见 09 |
| D11 | 扩展 X_T 文本离线导入，单独标出未还原及近似部分，确认源单位后仅测量可核验的原始几何。X_B 和原生 SolidWorks 文件仍排除 | 2026-12-23 用户明确要求，调整 D01，T08、T19、T21、T23–T25 | 其他布局、封闭体及更多导出器样本需另验 |
| D12 | 未来名称拟用 EasyViewer。本轮为快速预览和测量设计 10 款 macOS 应用图标，保留当前工程名、应用名和打包资源 | 2026-12-23 用户提出，T24 设计选型 | 选定图标后再接入，工程改名单独处理 |
| D13 | G01、G05 共用「取点」。默认顶点与直线段中点，另可显式切换圆心或曲线极点。保留专用圆心距和九种测量工具 | 2026-12-23 用户追加，T12–T16 | 曲线极点限定在已核验的圆、椭圆及其修剪弧，按世界轴求解 |
| D14 | X_T 打开按米读入，按窗口更改为米、毫米或英寸后从原文件重读。普通重载沿用，独立再开默认米 | 2026-12-23 用户追加，调整 D11 的确认步骤，T08 | 导出器有明确的单位声明时另行验证。STL 仍须确认 |
| D15 | 区分完整裁剪面、能核验支撑曲面但边界近似的面、纯预览面与缺面。后两类没有可用的面测量。保留原始解析平面或圆柱面时限用平面或直径工具 | 2026-12-23 用户追加，T19、T21、T23–T25 | 跨导出器的精度与封闭性未测，不承诺完整装配 |
| D16 | 默认自动取点，保留 D13 的三个手动筛选。选中后呈现原边及圆径。十一种测量工具共用当前窗口的辅助点、线、切平面 | 2026-12-23 用户追加，T05、T12–T16 | G10 用无限直线，G11 用含修剪边界的有限面。依 D15 限制辅助来源 |
| D17 | 精简为八项测量，保留点至有限曲面。辅助几何平铺。世界包围盒保留所选结构，局部测量文档另设显式显示估算。采用用户提供的 Cube 10 Loupe 图标，工程与目录未改名 | 2026-12-23 用户追加，调整 D13、D15、D16，T05、T12–T16、T23–T24 | G03、G04、G06 仅保留底层数值契约。按 D07 只保留本机最新内测版 |
| D18 | 工程和产品统一为 EasyViewer，内测应用标识为 `com.easyviewer.app`。主按钮略大于测量子按钮。沿用 D08 的独立窗口与后台读取，不新增标签页或全局阻塞 | 2026-12-23 用户确定名称和工具栏调整，T02、T08、T12–T15、T21、T24 | 旧 GLB 缺失标记继续可读。保留内部 rcv 入口。正式签名前复查应用标识和打开方式 |
| D19 | 移除 G11 点至曲面，保留指定曲面点和 G01。完成本轮最后一次 X_T 还原优化。建立本地 Git，清理旧版构建与测试过程文件。Windows 11 仅评估 | 2026-12-23 用户要求，调整 D16–D17，T12–T15、T23–T24 | 原始样件、测试代码、QA 基线和设计资料保留。仍按 D07 先验证最新包。未经授权不提交或推送 |
| D20 | 保持 macOS 现有功能和独立包，在共享工程内增加 Windows 11 x64 适配，实机验证交给 Windows 环境。取消追踪可再生成的图标预览与设计导出，保留源文件。README 使用无品牌合成装配的实际窗口截图 | 2026-12-23 用户要求，调整 D01、D19，W01–W04、T24 | Windows 编译、交互与独立包需分别验收。历史清理和对外发布另行决定 |

## 每轮追加一条

复制下列字段。实际日志、内部截图、客户模型放在被忽略的 work/local/ 或 local-data/。

- 日期、阶段、任务、状态（进行中 / 已通过 / 未测 / 受阻）
- 系统、架构、SDK、Qt、OCCT、构建类型、版本标识
- 修改点、关键决定与原因、影响的接口
- 运行命令、结果、验收 ID、证据相对路径
- 未通过或未测项、最小复现步骤
- 下一任务与第一条命令

## 2026-12-22 · M0 · T01–T02

- 初始 `git status --short --branch` 报非 Git 目录，无可比较的索引。未初始化仓库。交接资料和输入保留，操作记录在忽略目录 `work/local/`，不含客户模型。
- QA01 已做。macOS 26.3 (25D125)，Apple M2，arm64，`sysctl -n sysctl.proc_translated` 为 0（沙箱内预检为 unknown），CLT，macOS SDK 26.2，Apple Clang 17.0.0 (1700.6.3.2)，CMake 4.2.3，Ninja 1.12.1，Python 3.14.3，Git 2.50.1。运行 `bash tools/doctor_macos.sh` 和 `python3 tools/check.py`，9 个哈希、44 个用例、50 个指标定义通过输入检查。
- 初始仅有 qt@5 5.15.18，缺 qtbase 和 opencascade。关闭 Homebrew 自动更新、清理、升级及反向依赖重装后预演并安装这两项。首次安装在 dbus 后处理报 `unknown install step: run`。改为显式列出其余缺项并用 `brew install --ignore-dependencies --skip-post-install`，未运行 dbus 服务或后处理，未执行全局升级。原 Cellar 版本全部保留。详见 `work/local/{doctor-before.txt,install.log,install-missing.log,brew-before.txt,brew-after.txt,doctor-after.txt}`。保留原环境指向 Qt 5 的设置，按 CMake 包显式选 Qt 6。
- 实装 Homebrew qtbase 6.12.0_2、opencascade 7.9.3_1。两者配置在各自前缀的 lib/cmake/{Qt6,opencascade}。lipo 验证 QtCore/Gui/Widgets/Test、qcocoa 和 TKernel/TKOpenGl/TKXCAF/TKDESTEP 为 arm64。实际导出 Qt6::Widgets 等和无命名空间 TK*，见 `cmake/OCCT.cmake`。Qt 提示缺可选 Vulkan 头，本工程用 OpenGL。未验证其他 SDK、架构和发布系统下限。
- QA02 已做。工程入口 `cmake --preset dev -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase);$(brew --prefix opencascade)"`、`cmake --build --preset dev`、`ctest --preset dev -V`。另在空目录运行 `cmake -S . -B build/m0-fresh -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON`、`cmake --build build/m0-fresh --parallel 4`、`ctest --test-dir build/m0-fresh --output-on-failure`。两次均产出当版应用包，2/2 通过。OCCT 实测 12 条边分三组 7.125、13.625、27 mm，体积 2621.109375 mm³；另含相机方向和像素映射测试。证据 `work/local/M0-*.log`。M0 只验证构建和计算，下一项 T03 原生视图。

## 2026-12-22 · M1 · T03–T05

- 沿用 M0 的 arm64 Debug。Qt 原生 QWidget 保有 NSView，Cocoa_Window 包装现有视图，唯一 Objective-C++ 桥查询 backing。OCCT 创建上下文并交换缓冲。最低部署版本未测；SDK 对用于 Retina 的 wantsBestResolutionOpenGLSurface 给出自 10.14 起废弃的警告，未关闭系统保护。测试块六面采用三轴色与不同明度，角落三轴独立于 FitAll。所有绘图、拾取与释放在主线程。
- 运行 `cmake --build --preset dev`、`ctest --preset dev`（3/3，含提前独立验证的队列），单独启动当版 Debug 应用。原生窗口可见彩色实体与 XYZ，实际点击三色交点读回 (40.00, 0.00, 20.00) mm。按 ⌘−、边线按钮、⌘W。未用截图代替模型。
- `RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests` 通过。QA03–06 自动部分包括最小化恢复、十次调整、七方向、边线差异、滚轮锚点、模拟中键及 ⌥ 左键、20 次原生开关。首帧 RGB 采样均非空。观察到最小化时系统 IMK 消息，未导致测试失败。见 `work/local/M1-gui.log`、`work/local/M1.png`（OCCT 帧）。
- 增补跨屏后 `./build/dev/rcv_gui_tests nativeView` 两块实际 2× 屏上往返并最大化，窗口 937×620、OCCT 与 backing 1874×1240。3 个缩放级别 × 中心与四象限 × 3 个位置共 45 次真实投影、悬停、点击同一顶点，最大回差 0.707107 逻辑像素。见 `work/local/M1-screens.log`。
- `QT_SCALE_FACTOR=0.5 ./build/dev/rcv_gui_tests nativeView` 模拟 Qt DPR 1。首轮假定逻辑尺寸乘 DPR 必等于 backing，第二屏出现 Qt 高 621、实际 backing 622。测试改为直接比对原生 backing 和 OCCT 域，保持命中身份及 2 像素门限，复跑 45 次最大 0.749196。证据 `work/local/M1-scaled{,-first}.log`。未测物理 1×、异倍率跨屏、硬件触控板和睡眠唤醒，手工用例未全部签收。加载中关窗在 T08 补测。
- 下一项 T06–T08，执行 `cmake --build --preset dev` 后跑 STEP 集成及 M2 比较器。

## 2026-12-22 · M2 · T06–T08

- 延用 M0 工具链及 Debug。生产入口 `src/cad/StepImport.cpp` 独立 XDE、STEPCAF 内部毫米、保留长度上下文证据、名称、实例颜色与位置，定义在独占期间三角化。G08 取原始几何世界轴向包围盒。暂只收自包含、有可验证长度单位的 STEP B-Rep，拒绝外链、含未知单位或仅有网格面的输入。多种来源单位在测试输入外的兼容性未测。曾发现 OCCT 接受伪造的长度类型或标签与因子不符，已加显式检查及合成反例。
- `src/core/OpenQueue.cpp` 将读入串行化。新请求淘汰旧任务，取消不强杀，关窗先等待工作线程。菜单、拖放、命令行和 QFileOpenEvent 走同一入口。进度只报实际阶段，打开失败保留旧模型。标题和界面只显示文件名。
- QA07、08。运行 `cmake --build --preset dev`、`ctest --preset dev -R 'step_import|M2'`、`./build/dev/rcv_probe --fixtures fixtures --through M2 --out work/local/M2.json && python3 tools/check.py --report work/local/M2.json --through M2`。7/7 实测，F01 为 1 实体，120×60×8 mm，F03 源 inch，50.8×25.4×12.7 mm。完整 CTest 8/8，含 M3 两项。见 `work/local/M2-headless.log`、`work/local/M2.json`。
- QA09–12、QA06 加载关窗。运行 `RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests transactions slowOpen`。F01 后 F08、空文件均未切换文档，F03 后 F08 验证文档地址、标题、相机投影、选择及帧均一致，仍可旋转。真实 F09 在交付前模拟阻塞，依次取消、快速连开 F01 和 F03、加载中关闭，迟到结果均未提交。自动拖放大写中文空格路径副本成功，字节未变。未知后缀和内容伪装的 STEP 拒绝。见 `work/local/M2-gui.log`、`work/local/{F01,F03}.png`。
- 实机用当版 Debug 应用独立打开 `fixtures/F03_inch.step`，标题及 50.80、25.40、12.70 mm 可见。⌘O 打开 F08 后仍为 F03，提示当前模型已保留；再次 ⌘O 打开 `work/local/中文 目录/安装 板.STEP` 成功，cmp 同 F01 一致。物理 Finder 拖入未测，系统默认文件关联留至 M7。
- 下一项 T09–T11。已跑 `./build/dev/rcv_probe --fixtures fixtures --through M3 --out work/local/M3.json && python3 tools/check.py --report work/local/M3.json --through M3`，19/19。F02 两块的位置、F09 的 400 叶均符合预期。

## 2026-12-22 · M3 · T09–T11

- 已按 T09 验证后接入树和显示操作。XDE 逐层累计位置并保存定义、实例路径，叶的 world shape 直接用于 AIS，不二次施加位置。F02 原始上下层累乘后低 Y 块最小点 (90,10,16)、高 Y 块最大点 (110,85,28)，3 叶两种定义，第二块世界 +Y 45 mm。F09 共 400 叶，跨度 2590×1390×8 mm，数值见 `work/local/M3.json`。
- `src/app/AssemblyPanel.cpp` 为按需创建索引的树模型、搜索及选择同步，`src/core/Visibility.h` 保存叶显隐、父三态、首次隔离快照及透明集合。主视口以 AIS 对象查实例，支持聚焦、隐藏、临时透明、恢复和显示全部。
- QA13–17。沿用 Debug，运行 `cmake --build --preset dev`、`ctest --preset dev -R 'M3|visibility'` 3/3，`RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests transactions assembly` 通过。俯视点选两块分别命中节点 3、4（内部索引）；核验树回选、搜索不改变可见性、65% 透明只作用于目标、隐藏后的父三态、隔离快照及恢复、聚焦。换文件后清状态，F09 实际显示 400 件且能点到最远一件。见 `work/local/M3-gui.log`、`work/local/{F02,F02-top,F09}.png`。测试中的单次等待并非 Release 性能基准。真实整车和复杂供应商样式未测。
- 下一项 T12–T15，先进行生成几何和 M4 累计报告验证。

## 2026-12-22 · M4 · T12–T15

- `src/cad/Measure.cpp` 与 `src/app/MeasurePanel.cpp` 分离九类生产测量和交互，探针、面板共用未舍入数值。结果含来源、说明和世界锚点。测量时彩色 A/B 提示独立于普通选择，不参与拾取。覆盖过期引用、交换、回退、隐藏、精度和复制。
- QA18–26。沿用 M0 环境，`bash tools/verify_macos.sh dev` 配置构建并通过 CTest 13/13，M2、M3、M4 分别 7/7、19/19、34/34。见 `work/local/M4-dev.log`、`work/local/dev-20261222-190611/`。独立 Release 的 `ctest --test-dir build/measure-check --output-on-failure -R '^measure$|^probe_M4$|^compare_M4$'` 3/3，生成几何单测另由子任务用 ASan、UBSan 验证。含改变尺寸、粗细剖分、反向法向、非圆、退化、相切、包含和无效输入。剪贴板在 Qt offscreen 检查，跨应用手工粘贴未测。
- `RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests measurement` 在真机 OCCT 窗口中用 QtTest 从世界点投影后鼠标点选。F01 直径 6.50 mm、中心距 80.00 mm、两圆边最小距离 73.50 mm，跨高度 80.40 mm 且换序改变 ΔZ 正负，顶点至底面 8 mm。F02 两实例实体间隙 15 mm，F03 边长 50.80 mm，F04 夹角 45.00°。见 `work/local/{M4-gui.log,F01-pitch.png,M4.json}`。数值通过不代替全部人工签收。
- 下一项 T16–T18，先验证两项标注的锚点、隐藏与清理，再做剖切、PNG 及内测说明。

## 2026-12-22 · M5 · T16–T18

- 沿用 M0 环境。测量会话保存带编号的未舍入结果，`src/view/PinLayer.cpp` 在当前相机下投影世界锚点，标注层排除选择与 FitAll。隐藏关联件时暂停标注。替换确认放在新模型成功读取后，取消、解析失败保留原状态。关闭或换模可先截图。
- `src/app/ClipPanel.cpp` 按世界轴驱动一个无盖板的 OCCT 裁剪面。依 02 章剖切时禁用新增视口拾取，避免背面误选。PNG 以当前物理像素抓取，去除悬停，保留标注和透明状态。`src/app/PngExport.cpp` 校验临时输出后同目录重命名，确认后才覆盖。内测入口见 [RUN.md](../RUN.md)。
- QA27–30。运行 `ctest --preset dev -R 'png|measure_panel'` 2/2，`RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests review section` 通过。首次自动保存未能在指定位置读回，测试改为在可见对话框中输入文件名并核对实际目标。随后验证文件取消、拒绝替换、允许替换、只读目录和失败清理。F01 固定两项、换视角、恢复关联、删除和清空。截图 1324×1434 与去悬停的标注帧逐像素一致。F02 在 Z=12 以底板和两块位置取样验证保留侧、临时透明和翻转，关闭后仍为 15 mm。见 `work/local/M5-gui-{first,2}.log`、`work/local/F01-two-pins.png`、`work/local/F02-clip-transparent.png`。用图像查看工具检查真实渲染，系统「预览」手工打开未测。
- `bash tools/verify_macos.sh dev --gui` 一轮 30.079 秒，CTest 14/14、M4 34/34。首次全量 GUI 发现调灯后测试块绿色采样只有 54 个超过色差门限。调高绿色与蓝色的差异并补充正向光，保留原测试门限。重编后 `RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests` 全通过（8 个交互用例及初始化和清理，12.553 秒），RGB 采样数 3455、4642、7132。见 `work/local/M5-verify.log`、`work/local/M5-lights.log`。本轮时长不可外推到供应商模型，未覆盖多种显卡与系统版本。
- 下一项 T19–T21。三种辅助格式按真实输入分别验证，GLB 导出需另用独立读取器核对世界坐标。

## 2026-12-22 · M6 · T19–T21

- T19。沿用 M0 环境，补入实装 TKDEIGES。IGESControl 在本机用流读取 F05 返回 3，经打开的本地文件描述符交给 ReadFile 成功。8 个面、0 实体，避免自动缝合。接受有明确单位的 1∶1 IGES。STL 按用户本次确认的毫米、英寸或米读取，支持二进制和 ASCII，至多 500 万个三角形。取消不切换模型。
- T20。自包含 GLB 2.0 静态三角形预览，Qt 解析 JSON，OCCT 显示三角网格面。变换累计后把文件的 (X,Y,Z) 米转为 (X,−Z,Y) × 1000 毫米。验证索引和预算，拒绝外链、不支持的必需扩展、循环和损坏输入。基础色预览，无纹理。STL、GLB 界面和计算层都只允许网格近似包围盒。F07 实测 8 顶点、12 三角，内部范围 (0,0,0) 至约 (120,60,8) mm。
- T21。原始完整 CAD 文档的现有三角化只读导出，忽略视口临时效果，复用定义、按层级放置，仅经确认后替换已有文件。导出暂停界面操作，验证同目录临时文件才提交。大文件的响应性和非样件复杂材质未测。
- QA31–35。Debug `cmake --build --preset dev`、`ctest --preset dev -R 'other_import|glb|M6'` 6/6，`./build/dev/rcv_probe --fixtures fixtures --through M6 --out work/local/M6.json && python3 tools/check.py --through M6 --report work/local/M6.json` 50/50。F05 跨度 120×60×8.0000002，F06 为 120×60×8。另有独立 ASan/UBSan 运行 IGES/STL 和 GLB 导入测试。见 `work/local/M6-b2.log`。
- `RCV_TEST_IMAGES=work/local ./build/dev/rcv_gui_tests exchange review` 通过。从真实视口对 F02 低 Y 块临时透明，隐藏高 Y 块并剖切，使用文件对话框导出，关闭临时状态回读 3 叶，160×100×28 mm。`python3 tools/check_glb.py work/local/F02-ui.glb` 独立解析米制世界范围 (0,0,−0.1) 至 (0.16,0.028,0)，块中心 (0.1,0.022,−0.025) 和 (0.1,0.022,−0.07)，底板和块颜色及不透明度正确。见 `work/local/M6-exchange.log` 和 `work/local/F02-{before-export,reloaded}.png`。
- 下一项 T22。执行 `bash tools/verify_macos.sh release`，单独在图形会话测 F09。真实车辆模型未提供，保持未测。

## 2026-12-22 · M7 · T22–T23

- 环境沿用 M0，16 GiB M2、接电、Release、Qt 6.12.0、OCCT 7.9.3、着色带边、正交。新增 `./build/release/rcv_bench fixtures`，从真实 UI 打开到首帧返回和末端实例点选分别计时。readParse 包含文件预检、读入、语法与单位核验。首次启动单列，未清系统缓存。初版 `work/local/T22.jsonl` 记录 F01 热开至选中中位数 37.34 ms，F09 为 188.12 ms，F09 连续旋转 30.002 秒的 1771 帧间隔 P95 为 20.96 ms。QA37 无真实整车，未测。
- QA38 反复开窗和换模分开排查。最初 20 轮后文档和 XDE 弱引用已过期，但 RSS 有增长。增加 `./build/release/rcv_bench fixtures --cycles-only` 和 `--isolate`；同窗口 21 次换模时每三轮在 F09 对比，RSS 第 3 次约 263 MiB、第 21 次约 260 MiB。独立反复建窗仍有增长。补测 Cocoa 自动释放池和上下文计数，20 轮中每次关窗后文档、XDE、上下文、图形驱动、Qt 窗口和控件均回到零。未人为让用户设备睡眠。见 `work/local/T23-{cycles,isolate,pool-isolate,pool-cycles}.jsonl`。
- `MallocStackLogging=1 /usr/bin/leaks --noContent --groupByType --atExit -- ./build/release/rcv_gui_tests closeWindows` 对 20 轮建窗报 40 处共 51200 字节，分配栈在 OCCT 的 OpenGl_FrameBuffer。未绑定窗口且不绘制的独立 OCCT 程序 0，单纯显式销毁 viewer/driver 仍报相同 40 处。使用 Cocoa 系统后缓冲、禁止直接在前缓冲绘制立即层后，同命令为 0 处，视口、标注与导出复测通过。见 `work/local/T23-{leaks,occt-only,explicit-cleanup,native-buffer,native-gui}.log`。这里只覆盖指定操作和本机，不能证明长期无泄漏。
- 修复树显隐变化误当作新测量输入、实体模式接受仅含一个面的组合体两处问题。GLB 导出拒绝混合自由点线和显著丢失精度的坐标。每顶点量化位移限 0.05 mm，控制两端差异，不作为任意三角化曲面精度保证。球面、远原点、窄面压扁等负例复测。见 `work/local/T23-{selection,b2}.log`。
- QA39 用系统 sandbox-exec 只对 Release 测试子进程禁用网络，运行 `rcv_gui_tests transactions measurement review section exchange` 共 5 个实窗用例通过，见 `work/local/T23-offline.log`。没有修改系统网络或安全设置。此处在后缓冲调整前验证。整机断网、系统最近文件和全部日志的独立审计未测。
- 切换系统后缓冲后复跑 `./build/release/rcv_bench fixtures`，见 `work/local/final-bench.jsonl`。启动至测试块 902.07 ms。5 次热开到首帧及点选的中位数，F01 为 29.55 和 44.41 ms，F09 为 206.21 和 210.99 ms。F09 共 400 叶、168000 个展开三角形，1898 × 1434 物理像素，旋转 30.017 秒共 1792 帧，P95 为 22.24 ms，6 帧超过 33.3 ms，最长 77.06 ms。QA36 通过。20 轮后每次检查的 7 类对象均为零。第 3 至第 20 轮关窗后 RSS 从 182.33 到 179.97 MiB，分配器在用内存从 18.24 到 21.14 MiB。仍需分析循环中持续增加的分配并复测长时使用。

## 2026-12-22 · M7 · T24–T25

- 本机 0.1.0，环境沿用 M0。用实际二进制依赖的最低系统版本 26.0 设置构建预设和 Info.plist。只在 macOS 26.3 验证。保留非对称测试块、独立图标、备用 Viewer 类型声明，不修改用户默认文件关联。
- 执行 `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release`，两种配置 CTest 各 22/22，M2、M3、M4、M6、M7 累计指标各为 7/7、19/19、34/34、50/50、50/50。日志见 `work/local/final-{dev,release}.log`。另运行 `RCV_TEST_IMAGES=work/local/release-20261222-203748 ./build/release/rcv_gui_tests`，实窗用例 9/9，含初始化与清理共 11 项。用 `python3 tools/check_glb.py work/local/release-20261222-203748/F02-ui.glb` 独立复核导出通过。最终 `python3 tools/check.py` 输入基线通过，原始 fixtures 及 qa 未替换。
- 模拟 1× 复跑曾在移动后停在屏幕匹配检查，两块 Qt 虚拟屏幕矩形有重叠。仅在测试中先明确选择目标屏再移至中心，重编 dev、release 的 rcv_gui_tests。分别用 `QT_SCALE_FACTOR=0.5 ./build/release/rcv_gui_tests nativeView` 和 `./build/release/rcv_gui_tests nativeView` 复测。跨屏返回共各 45 次，投影、悬停和选中一致，最大回差分别为 0.748333 和 0.707107 个逻辑像素，原门槛 2 不变。见 `work/local/final-{1x,2x}-retry.log`。真实 1× 或物理混合倍率未测。
- `bash tools/package_macos.sh build/internal-0.1.0 --document release/README_使用说明.md --document release/CHANGELOG.md --document release/验收摘要.md`，随后用 `tools/audit_bundle.py` 审计当版应用，再运行 `(cd build/internal-0.1.0 && shasum -a 256 -c SHA256SUMS)`。54 个 arm64 Mach-O，17 个组件，24 个许可文件，依赖、资源、ad hoc 深度签名与 173 项校验通过。见 `work/local/final-{package,sums}.log` 和副本旁的 audit.json、dependencies.json、THIRD_PARTY_NOTICES.md。未取得 qtbase 许可正文，第三方材料未审完。未进行 Developer ID 签名、公证或外发。
- QA43–44 受限内测决定见 `release/验收摘要.md`。逐项记录写在 `work/local/release-20261222-203748/acceptance.csv`，29 项通过，15 项未测或部分验证，保留实际说明。未完成项包括 QA03–04、06、10、14–16、27–29 的人工操作和 QA37–40、42 的授权整车、睡眠唤醒、离线审查、Finder 与第二台无开发环境的同架构 Mac。当前目录无 Git 索引，未初始化、提交或推送。
- 从工程根目录用 0.1.0 内测副本单独打开 `fixtures/F01_mount.step`。已目视核对内测副本，标题为 F01_mount.step，视口为带两孔的安装板，右下有 XYZ，左侧可见 1 件，状态栏显示 STEP、源 mm、120.00 × 60.00 × 8.00 mm。未改动样件。
- 下一项 T23 继续定位分配器增长。首条命令 `./build/release/rcv_bench fixtures --isolate`。T24–T25 在第二台 Mac、授权模型和发布材料就绪时补测。完整回归入口 `bash tools/verify_macos.sh release --gui`，快速启动与测量步骤见 RUN.md。

## 2026-12-22 · 0.1.1 · STEP 导入、局部测量与三轴标注

- T06–T08、T12–T16、T23–T24，本机内测。M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0、OCCT 7.9.3，原 dev 和 release 分离构建。按 D05 调整范围。保留旧副本、原始 fixtures 和 qa/expected.json。全程只读本地实际模型，未上传、未将文件名或实际模型截图写入项目记录。
- 复现与原因。递归检查获准目录中的 49 份自包含 STP/STEP。旧版导入 29 份正常、4 份仅预览、16 份失败。失败中 9 份被统一报为记录损坏。逐条核对 OCCT 记录，8 份为度单位的量纲引用缺失，换算可独立核验，1 份有 2 条边缺少曲线定义。另外 7 份因局部面无法生成显示网格而整份失败。见本机 `work/local/compat/{before,diagnose,experiment}.log`。
- 修复。StepImport 只对已验证的角度换算以及端点有效、仅缺曲线的记录区别处理。后者强制标为部分模型。其余错误、无效坐标、未知单位和外链仍拒绝。逐面重试更细的边界和备用三角化器，保留有效面的原始位置、颜色和选取身份，缺面实体拆为可用几何。失败面和空实例均计数提示，树上标出已知有缺失的分支。4 份文件通过重试恢复了 5 个面，7 份仍有 18 个面未显示（按各文件零件定义计），4 份跳过 6 个空实例。类别有重叠。
- 局部测量。旧版直接用完整性标记禁用整栏。现在由 STEP 导入器在单位和几何范围确认后开放局部测量，Measure 按所选原始 B-Rep 校验归属、拓扑及计算条件。禁用整模包围盒、缺失范围包围盒、剖切和 GLB。预览的保守包围盒仅用于定位，G08 仍按原始几何计算。两份复杂异常装配的单次导入从约 42.3、43.7 秒降到 10.9、11.8 秒，仅为本机观察值。见 `work/local/compat/{after-2,final-all}.log`。
- 结果。35 份通过导入完整性检查，14 份明确提示仅局部可测，失败 0。旧版 16 份失败中有 6 份通过完整性检查、10 份局部可测。49 份均经 importModel 校验有限范围、可见面三角化、两原始顶点间距和 B−A 分量。在本机原生窗口逐份打开并检查非空视口、测量入口、向面板传入一对模型顶点后的结果与标注帧变化。批测未逐件模拟鼠标或与其他 CAD 软件逐面比对。记录仅用序号，见 `work/local/compat/{final-all,native-all}.log`。批测后补充装配树提示与同对见证点交换，由合成样件覆盖。
- MeasurePanel、PinLayer、Viewport 在当前和固定的距离类标注中共享三轴色和右栏显示精度。沿世界 X、Y、Z 投影折线并显示带符号分量及间距。单轴重合时平移 D 线，零分量保留文字。A/B、旋转、隐藏和截图保持同步。首次回归在换模确认对话框的嵌套事件循环中等待，改为在对话框显示事件后排队应答，完整实窗回归通过。
- `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui` 各通过 CTest 22/22，M2 7/7、M3 19/19、M4 34/34、M6 与 M7 50/50。Release 10 个交互用例和 F02 独立 GLB 检查通过。F01 临时缺边副本仍能点选孔边得到 80.00 mm，完整件对角为 134.40238093129153 mm。测试在投影位置检查三种颜色及精度切换、反向见证点。复跑 `QT_SCALE_FACTOR=0.5 ./build/release/rcv_gui_tests partialMeasurement measurement review` 通过。证据在 `work/local/dev-20261222-211513`、`work/local/release-20261222-211526` 和 `work/local/compat/one-x`。保留原 CocoaBridge 的 OpenGL 接口弃用警告。
- `bash tools/package_macos.sh build/internal-0.1.1 --document release/README_使用说明.md --document release/CHANGELOG.md --document release/验收摘要.md` 生成独立副本。audit_bundle.py 与 shasum 复核通过，含 54 个 arm64 Mach-O、17 个组件，173 项校验。按 RUN.md 启动副本，实际按 M 点选 F01 两圆孔，视口和侧栏同时显示 D 80.00 mm、ΔX +80.00 mm、ΔY 0.00 mm、ΔZ 0.00 mm。仅本机 ad hoc，qtbase 许可材料未齐。未测实物对照、整车、物理异倍率、第二台 Mac 和正式签名公证，未外发。
- 下一项 T23 继续跟踪大装配与长期内存变化，以 `./build/release/rcv_bench fixtures --isolate` 为入口。T24–T25 待具备独立设备和发布材料后复核。

## 2026-12-22 · 0.1.2 · 标准视图、大装配性能和版本保留

- T04–T05、T06–T08、T22–T24。按 D06、D07 调整范围。三名子智能体分别承担方向图标、标准相机及投影验收、大场景显示和拾取。主线程继续独占 AIS 与 Qt，后台串行打开。运行环境为 Apple M2、16 GiB、arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0 和 OCCT 7.9.3。
- 七个标准视图使用自绘立方体观察面，⌘1–7 对应前、后、左、右、俯、底、等轴测。宽窗图文，中窗图标，窄窗菜单。修复缩窄时首帧仍按旧控件排列造成的裁剪。右手系前视从 +Z 看向目标，+X 向右、+Y 向上。俯视从 +Y 看，−Z 向上。切换仅改变相机，保留世界几何、尺寸、剖切及 GLB 映射。实测入口 `./build/release/rcv_gui_tests orientationControls largeNavigation`。
- 对本地已下载的 149,699,490 字节 STEP，0.1.1 首帧 101.54 秒，其中 OCCT 转换 44.76 秒、剖分 34.87 秒、提取 9.55 秒、AIS 提交 3.74 秒。原相对剖分在密集小圆角上生成过多三角形，同色重复绘制和一次性选择准备加重主线程开销。保留单位、几何修复、名称、颜色和 SHUO，跳过不用的元数据。按定义复用样式及统计，较复杂零件内部并行检查与剖分。20 万记录以上用 0.08 mm 及 0.40 rad 参数生成网格，仍进行逐面检查和重试。保留 CAD 原始几何。显示与 GLB 使用网格。
- 0.1.2 首帧 53.79 秒，转换 35.95 秒、剖分 5.33 秒、提取 4.95 秒、AIS 提交 1.24 秒。首帧时进程 RSS 2.98 → 1.43 GiB（单点，非峰值）。均为 388 个叶实例、172 个定义、73,905 个可显示面，显示三角形从 15,012,032 降至 3,817,534。文件存在 2 条缺曲线的边及拓扑异常，按定义有 28 个面剖分失败，局部测量可用，禁止整模尺寸、剖切及 GLB。未逐件与源 CAD 对照。
- 同一窗口最多复用一个符合限制的 STEP 快照，入缓存前后和再次读取时核对文件内容。只读共享几何，刷新代次，不在磁盘留模型缓存。5 次同窗重开至首帧中位数 1.09 秒。自动化覆盖等长替换且单位改变时不命中、取消、重复定义的实例计数。
- 初次打包后实测发现静止仍持续占用渲染线程。Cocoa 窗口显示通知触发 MustBeResized，又产生新的显示通知。将普通 Expose 与尺寸变更分开，真实尺寸、倍率和屏幕改变仍更新像素域。合成 F09 以大装配模式静置 1.3 秒从 67 次重绘降至 0，原生 2× 及模拟 1× 的 F02 回归在 500 ms 均记录 1 次。见 work/local/v012 下 idle-before.log、idle-expose.log。
- 大型显示合并同色资源。旋转、平移或连续缩放时临时减少边线和细小件，停止、失焦及截图恢复。按视线和保守边界筛选可能拾取的候选，再用 OCCT 实际命中。首版延迟启用选择时只 Activate 导致首次拾取失败，补 Load 注册后 F02 在大场景调度下验证首次悬停、隐藏、选中和分离的重复件，实体间距 15 mm。真实模型从大投影三角形得到屏幕点击点，首次和重开后的实际选择分别耗时 38.38 和 37.67 ms。
- `./build/release/rcv_bench --model "$STEP_FILE" --repeat` 仅记录匿名统计。静止重绘修复前，两版使用相同文件，电池供电、正交带边、1898 × 1434 物理像素。大模型旋转 30 秒，6.8 → 32.5 帧/秒，P95 178.35 → 44.36 ms，最长 197.22 → 52.46 ms，超过 100 ms 的帧 183 → 0。见本地 work/local/v012 下 before.jsonl、surface.jsonl。新进程首次打开仍有约 36 秒在几何转换中，不能把会话缓存耗时当作首次启动。
- `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui`。9 个输入散列一致，两类 CTest 各 22/22，M2 7/7、M3 19/19、M4 34/34、M6 与 M7 各 50/50。原生 2× 交互 12/12 和独立 F02 GLB 检查通过，模拟 1× 另测五项，检查工具栏三档宽度和分量标注截图。见 work/local/dev-20261222-221156、release-20261222-221236 和 v012/one-x-final。已知缺可选 Vulkan 头，Cocoa 高分辨率 OpenGL 接口有弃用告警。
- 最终版按相同命令复测同一大型 STEP，已转为接电。首次打开 52.15 秒，几何转换 34.75 秒，首帧时进程 RSS 1.51 GiB。5 次重开中位数 1.06 秒。两次表面点选均命中，分别 38.18、38.67 ms。静止 1.30 秒无重绘。30.01 秒旋转 1745 帧，平均 58.1 帧/秒，P95 22.81 ms，最长 35.44 ms，超过 100 ms 的帧为 0。见 work/local/v012/final.jsonl。供电条件不同，不将帧率差全部归因于代码变化。
- `./build/release/rcv_bench fixtures` 的 F01、F09 热开到选取中位数为 34.55 和 172.35 ms，F09 旋转 P95 22.31 ms（接电）。20 轮关闭后文档、显示对象、窗口和驱动计数均为 0。第 3 和第 20 轮分配器在用内存约 18.74 和 23.13 MiB，需继续长期观察，见 work/local/v012/fixtures-final.jsonl。
- 回归上轮的 49 份本地 STEP/STP，35 份完整、14 份局部，逐份结果与 0.1.1 一致。全部在原生窗口确认非空显示、至少一组真实顶点距离和三轴分量及标注刷新。见 work/local/v012/components.log。原文件未修改，报告不含模型名、路径或模型图像。
- 以 `bash tools/package_macos.sh build/internal-0.1.2 --document release/README_使用说明.md --document release/CHANGELOG.md --document release/验收摘要.md` 打包。audit_bundle.py 通过，54 个 arm64 Mach-O、17 个依赖组件，本机 ad hoc 签名。0.1.2 与 0.1.1 各 173 项清单复核通过。用户指定大模型已传给新启动的独立 0.1.2 进程。
- 按 D07 清理 0.1.0 内测包、旧暂存包、临时编译目录、旧生成日志与本轮诊断程序。删除前 du 合计 836,292 KiB，约 816.7 MiB，实际可用空间会受 APFS 共享块影响。build 下仅余 internal-0.1.2、internal-0.1.1 和当前 0.1.2 的 dev、release。历史记录中的旧副本路径和部分旧实验日志已失效，源文档及 fixtures、qa 基线保留。清理后 tools/check.py 再次通过。
- 静止重绘修复后从重新构建的 Release 生成临时 stage-0.1.2，审核通过后替换本轮测试副本并清理暂存。最终两版均复核 173 项，见 work/local/v012 下 audit-final.log、sums-final.log、previous-sums.log。使用最终独立包重新打开指定模型，启动后第 63 秒和第 67 秒的进程 CPU 均为 0.0%，累计 CPU 时间未变化。此为短时静止采样。
- 未测物理 1×、真实触控板、睡眠唤醒、整车源尺寸对照、第二台 Mac 和正式签名公证。qtbase 许可正文未齐，仅本机受限内测。下一项 T23 继续跟踪大文件首次转换和长期内存，T24–T25 待独立设备及发布材料齐备后复核。

## 2026-12-22 · 0.1.3 · 测量工具栏、独立模型窗口与 GLB 转存

- T08、T12–T16、T19–T21、T23–T24。按 D08 调整范围。三名子智能体分别完成测量工具栏、整面高亮与辅助线、GLB 导出。主线负责多文件与内存检查、格式回读、窗口集成与验收。Apple M2、16 GiB、arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0、OCCT 7.9.3，实际 QtCore 与 TKernel 均为 arm64。dev、release 分离构建。可选 Vulkan 头文件未找到，使用现有 Cocoa OpenGL 路径。
- 原先拖放只接受一个 URL，启动参数和连续打开请求会覆盖前一份。main.cpp、MainWindow 和 ModelWindows 统一收集启动参数、Finder 事件、文件多选和原生视口拖放。应用内共用一个串行导入队列，首份成功文件复用未固定结果的演示窗口，此后每份独立开窗。仅明确重新载入会替换当前模型，关闭首窗后仍可操作其他窗口。取消撤回当前和等待项，失败单独列出。STEP 内容复用改为弱引用，避免被拒或已关闭的文档滞留。
- ImportBudget、platform/macos/Memory.cpp 在逐份读取前采样 macOS 空闲页、非活跃页和进程实际占用，按格式与文件大小估算。按解析后的三角形、面与节点数二次检查，留出系统余量。超预算跳过并显示原因，规则见 docs/03-architecture.md。测试向视口连续投递 F01、损坏的 F08、F03、中文带空格的 F07，三窗成功，另开 F04 后仍保留首窗固定值。模拟低内存分别在解析前和提交前拦截，核对实际调用次数及下一份继续打开。未人为耗尽物理内存，估算无法保证内核峰值。
- MeasureTools、MeasurePanel 提供直尺入口和九种几何图示，测量从侧边栏迁到顶部。「详情与标注」保留路径、结果来源、坐标和固定列表。F01 实窗 1200、900、670、470 逻辑像素宽度复核，测量栏 83 逻辑像素高。显示、固定、复制使用各轴间距绝对值，原始世界位置和数值报告的 B 减 A 有向量不变。PinLayer 去除箭头。Viewport 对已选面使用受深度限制的半透明着色。最初在显示前设无限对象导致只显示线框，改为先着色显示再排除适应范围。F01 两侧分别呈蓝橙填充，孔洞保留，背面不透出。
- GlbExport 支持 STEP、IGES、STL 和 GLB 的三角形、独立线段和点。CAD 复用定义与样式，已烘焙变换的网格不重复放置。网格局部原点平移以保护远坐标细节。部分文档经确认后写入当时的缺失标记，GlbImport 回读缺失状态并保持整模限制。导出含隐藏件，拒绝覆盖任一打开或排队的源文件。按块暂存并校验，顶点偏差超过 0.05 mm、不可表示的退化几何或达到 4 GiB 时拒绝。输出可能超过本程序的预览预算。独立导出回归含三种 STL 单位、纯曲线 IGES、自由点、缺件二次导出、远原点薄壁和 540 万三角形的重复装配。
- 首次独立副本用 macOS open 同时打开 F01 和 F03，确认两个窗口，但系统菜单栏隐藏了初始为空的「窗口」菜单。原测试手动触发展开才检查菜单项，未覆盖此问题。改为窗口创建时就加入菜单项，改名和关窗同步更新，并在展开前检查文件名和数量。构建期还修复了 Qt 拖放事件构造重载歧义和 OCCT 边完整类型头文件缺失。复现日志仅在 work/local/v013。
- 最终执行 bash tools/verify_macos.sh dev 与 bash tools/verify_macos.sh release --gui。两者 CTest 各 23/23，M2 7/7、M3 19/19、M4 34/34、M6 和 M7 各 50/50。Release 原生 2× 交互 16/16，独立解析 F02 的 GLB 世界范围、方向、三实例位置和颜色通过。原 9 份 fixtures 散列及 qa/expected.json 保持不变。见 work/local/dev-20261222-230514 和 work/local/release-20261222-230513。
- ./build/release/rcv_bench fixtures --cycles-only 20 轮每轮关窗后文档、XDE、显示对象、上下文、驱动、窗口和控件存活数均回零。第 3 至第 20 轮分配器在用量 17.75 → 22.48 MiB，RSS 173.91 → 199.17 MiB，不能据此排除长期增长。采样在菜单调整前执行，见 work/local/v013/cycles.jsonl。菜单调整后原生 closeWindows 再次通过 20 轮。
- 模拟 1× 复测 measureToolbar、multipleFiles、memoryGuard、faceHighlight、partialMeasurement、measurement、review、exchange 共 8/8，见 work/local/v013/one-x/gui-final.log。手动切换重叠窗口后的自动化坐标曾漏点，关掉原目标后控制工具报窗口不存在。补强 multipleFiles，按实际渲染像素与生产投影逐点核对两个孔上下左右共八处，再向原生窗口发送点击。最终测试程序在 2× 和模拟 1× 都通过，见 work/local/v013/edges-2x.log 和 edges-1x.log。该追加操作只改测试，未改交付二进制。
- 按 RUN.md 打包 `build/internal-0.1.3/` 下的应用，核验 Info.plist 版本 0.1.3。独立审核 54 个 arm64 Mach-O 和本机 ad hoc 深度签名通过，依赖 17 项。菜单修正版实际同时打开 F01、F03，「窗口」菜单在两者间切换成功。新建独立测试进程，用直尺选中两孔上缘，同一组坐标从右向左实测两次均为 80.00 mm，孔径各 6.50 mm。前后视图点选平行面得到 8.00 mm。已目视复核三轴间距非负、无箭头、测量栏位于顶部。保留 F01 等轴测孔距示例。
- 0.1.3 与 0.1.2 两版各 173 项 SHA256SUMS 通过，见 work/local/v013/{audit-final.log,0.1.3-recheck.log,0.1.2-recheck.log}。按 D07 尝试将内测 0.1.1、首轮暂存 pre-menu-0.1.3 和三个子任务临时构建目录移入废纸篓。自动审批以仓库禁止批量清理且本轮未授权具体目录为由拒绝，未移除任何目录。使用 internal-0.1.3 中的最终包。
- 未测真实 Finder 跨应用手拖、实体触控板、物理 1×、浅色外观、整车尺寸对照、多份真实大型供应商模型同时打开、接近 4 GiB 的 GLB、第二台 Mac 和正式签名公证。qtbase 许可正文未齐，仅本机受限内测，未外发。下一项 T23 按 ./build/release/rcv_bench fixtures --isolate 继续跟踪长期内存和大装配资源预算，T24–T25 在独立设备和发布材料齐备后复核。

## 2026-12-23 · 0.1.4 · 鼠标导航、整面高亮与直边中点

- D09 涉及 T04–T05、T10、T12、T14–T16、T24。按要求由三个子智能体分别处理鼠标、面高亮、中点几何与测量面板。主线负责视口中点拾取、标记绘制、状态提示、模式衔接、整合回归及打包。检查了已有目录、实际 SDK 和包导出目标。环境为 M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0、OCCT 7.9.3、CMake 4.2.3 和 Ninja。项目根目录没有 Git 索引，未初始化、提交或推送。
- QA04–05。普通鼠标同时上报角度和像素增量时，旧逻辑把垂直滚轮当作平移。按 [Qt 6.12 的 Cocoa 滚动处理](https://github.com/qt/qtbase/blob/v6.12.0/src/plugins/platforms/cocoa/qnsview_mouse.mm#L585-L702) 和本机输入复现，Viewport 逐次区分滚动阶段和增量。纵向滚轮围绕指针缩放，右键拖动平移，中键拖动旋转。保留双指平移、惯性、捏合、组合键和双指缩放选项。导航开始即清除过期的悬停标记。若驱动将滚轮完全模拟为触控板手势，仍可能触发双指平移。
- 旧版 F01 普通选面和测量预选只有轮廓。现在仅对面的局部动态与已选样式使用着色，沿用模型深度和孔洞。悬停青色，普通选中橙色，测量 A 蓝、B 橙。比较所属实例和拓扑，避免鼠标移回 A/B 时叠色，清空后可重新悬停同一面。切换到相同拾取类型的测量时清除普通选择，包围盒仍可使用已有零件选择。
- G01、G05。每个 CAD 实例启用顶点选择时，对去重后的有限解析直线边增加敏感点。最初用范围遍历 OCCT 索引表未能编译，改用 1 到 Extent()。保留源边、实例和文档代号，Measure 用世界坐标下实际修剪端点计算中点，复核长度、公差和局部有效性。网格、曲线及无效边不提供该点。G01 改为「两点距离」，可混选顶点和中点。调整 PinLayer 的绘制顺序，防止尺寸引线盖住空心三角形。底栏提示点类型及世界坐标。
- 额外复现了 macOS 辅助功能从「圆心距」切到「平行面间距」只改变按钮、拾取仍为圆边的问题。先增加 measure_panel 的直接勾选回归，旧逻辑测量模式仍为 3，预期为 5。改为响应工具选中状态，确认面、点分别仅发出一次正确拾取请求。单项 ctest --preset dev -R '^measure_panel$' 通过。首轮暂存包已移到 work/local/v014/first-pass，不用于交付。
- 最终执行 `bash tools/verify_macos.sh dev` 与 `bash tools/verify_macos.sh release --gui`，两套 CTest 各 23/23，M2、M3、M4、M6、M7 各 7/7、19/19、34/34、50/50、50/50。复查输入的 9 项散列、44 条用例与 50 个指标定义，通过。未改 fixtures 或 qa 基线。编译无警告，配置提示缺少可选 Vulkan 头，当前走 Cocoa/OpenGL。证据在 work/local/dev-20261223-091712 与 work/local/release-20261223-091727，后者的 acceptance.csv 只记录本轮重点复核的 10 项，其余保留未测，不替代历史总验收。
- 最终 Release 原生 2× 和 `QT_SCALE_FACTOR=0.5 RCV_TEST_IMAGES=work/local/v014/final-1x ./build/release/rcv_gui_tests` 各 18/18 项实窗用例通过，另含初始化、清理。两种倍率各在两块屏幕间往返共 45 次投影、悬停与选中复核，最大误差分别为 1 和 1.49831 逻辑像素。mouseNavigation、faceHighlight、midpointSnap、largeNavigation 覆盖混合增量和拖动、整面像素、同件多选、孔洞与遮挡、缩放后三角形、悬停清除及旋转重复件的对应中点间距 45.00 mm。F01 两条长边中点间距 60.00 mm，中点至背面 8.00 mm。两个倍率的 F02 GLB 均另用 tools/check_glb.py 核对通过。见两份 gui.log、glb.log 和 F01-*.png。
- 按 RUN.md 生成 `build/internal-0.1.4/` 下的应用。核对版本、54 个 arm64 Mach-O、本机 ad hoc 深度签名、17 项依赖和 0.1.4、0.1.3 两版各 173 项 SHA256SUMS，见 work/local/v014/{package.log,audit-final.log,0.1.4-recheck.log,0.1.3-recheck.log}。本轮未清理旧包。独立应用打开 F01 后，桌面自动化实点并目视核对普通整面橙色且两孔未填，选上长边中点为 (60.00, 60.00, 8.00) mm。使用辅助功能切换「平行面间距」及「两点距离」，拾取类型同步，前后面为 8.00 mm，上下长边中点为 60.00 mm，保留后一示例。首轮窗口另核对了向下滚动时模型缩小且三角形仍在两端。
- 下一项 T04–T05 按 RUN.md 用实体外接鼠标、触控板交替复测 QA04。未测驱动差异、物理 1×、睡眠唤醒、真实整车及无 Homebrew 的第二台 Mac。qtbase 许可正文待补，未做 Developer ID 签名和公证，T24–T25 仍限本机内测，未外发。

## 2026-12-23 · 0.1.5 · 结构选择、遮挡与 X_T

- 环境沿用 M0 的 M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0、OCCT 7.9.3。工程目录没有 Git 索引。未改原始 fixtures 和 qa/expected.json。子任务分别核对界面交互、遮挡与样条、文本解码与 GLB。模型留在本机，测试只使用获准文件及合成件，未上传。
- T05、T09–T10、T12–T15。一个零件可有多个实体。BodySelection 在 STEP/IGES 的多实体定义下增加独立叶，保留世界位置与子形状颜色。普通选择只激活叶结构。阈值内右键释放打开隐藏或透明菜单，越过阈值按完整位移平移，拖回原位不弹菜单。隐藏和树勾选共用状态，透明沿用 65%。进入测量默认两点距离，纯网格保持近似外形。
- 遮挡复现。正视合成安装板，在板后放两层带顶点和中点的方块，原点选索引没有面，导致穿透。MeasurementVisibility 按需索引不透明显示三角形，从候选捕捉位置向观察者检测遮挡。隐藏、透明、换模时移除旧索引。可穿过孔洞或透明件，下一层不透明件及自身正面继续遮挡。普通模式保留透明件本身以便恢复。SOLIDWORKS 支持单独配置隐藏边顶点与透明穿透，eDrawings 组件菜单及选择筛选见 [09](../docs/09-sources.md)，未在两款软件实机对照。
- 测试排查。延迟拾取回归偶发预选为空但单击正确。窗口事件记录证实，Cocoa 在脚本移动与计时器触发之间发出 WindowDeactivate，按既有失焦处理取消悬停。测试窗口避免抢焦点，真实中断时才重发鼠标移动。正常命中断言未放宽，遮挡独立测试连续四轮通过。
- T08、T19、T21、T23。XtReader 校验 SCH_*_30000_13006 文本的字段布局、引用、大小和数组预算。XtImport 解析刚性装配、颜色和毫米换算。XtGeometry、XtSplines 在工作线程构造曲面和裁剪边，面校验失败时保留可读边界。选取和计算均限制在每个实例核验过的源几何上。近似交线、圆角、生成接缝和未恢复的面不提供精确量值。GLB 用定义局部中心及补偿矩阵，修复世界坐标直接写 float32 导致细三角形退化。保留原精度和完整性检查。
- 原始几何复核。两条读取路径统计一致。指定装配是片体，未找到闭合实体。旧版 [XT 格式手册](https://www.13thmonkey.org/documentation/CAD/Parasolid-XT-format-reference.pdf) 的圆锥方向对应方案仅匹配 66/198 个参数曲线端点，目标布局使用正向轴和正半角后 198/198 个端点吻合。交线按源弦误差和裁剪区间截取，容差顶点不强行等同于裁剪端点，边界不完整时不填孔。
- 指定样件按米读取。读出 304,868 个记录和 1,903 个片体，6,846 个源面中 4,989 个通过原始几何筛选，1,748 个面仅预览，109 个面未能重建，保留可用轮廓。显示 576,897 个三角形。Release 在本机从请求打开至首个适配帧约 9.76 秒，非多次中位数。原生窗口点选并核对树、默认工具、预选与点击一致及两点读数。GLB 经临时文件导出回读，逐节点层级、名称、三角数、缺失标志通过，保持部分状态。无整模外形或剖切。没有用预览框代替设计尺寸。复跑入口见 [RUN](../RUN.md)。
- 回归。执行 `bash tools/verify_macos.sh dev`、`bash tools/verify_macos.sh release --gui`。两组 CTest 各 26/26，M2、M3、M4、M6、M7 分别 7/7、19/19、34/34、50/50、50/50。9 个输入散列、44 条用例和 50 项指标定义校验通过。编译无警告，配置缺少可选 Vulkan 头，使用 Cocoa/OpenGL。原生 2× 和模拟 1× 各通过窗口测试 23/23、遮挡测试 4/4（含初始化和清理），两屏往返各 45 次回点最大偏差 0.71、1 逻辑像素。两个倍率下 F02 的 GLB 均通过独立解析。见 work/local/dev-20261223-103428、work/local/release-20261223-103431、work/local/v015/final-1x。
- 独立版复核时发现，通过 macOS 辅助功能勾选「测量」会出现「选择」「测量」同时亮起、面板没打开。新增 tests/gui.cpp 的 measureToolbar 直接勾选回归，旧实现稳定失败。仅核对 QAction 勾选值仍失败。按钮与 QAction 的状态已同步，但未触发面板显示。改由 MainWindow 监听按钮勾选与面板显隐差异，正反切换同步。最小窗口回归 measureToolbar、selectionMenu、xtImport 通过，首轮暂存包移到 work/local/v015/first-pass。
- 最终重跑上述两条验证脚本和模拟 1×，编译、CTest、各阶段数值、窗口测试、遮挡、投影误差和 F02 导出结果均同上。见 work/local/dev-20261223-104129、work/local/release-20261223-104140、work/local/v015/ax-1x。在同一指定文件复测原生窗口 xtImport 通过，至首个适配帧 9,554 ms。另跑 rcv_xt_import_tests，读入 8,713 ms、结构和三角数不变，局部量测和 GLB 回读通过。两次首帧均为单次记录，不作性能保证。
- T24 按 RUN.md 重新生成 `build/internal-0.1.5/` 下的应用，核对 X_T 文件类型声明、54 个 arm64 Mach-O、ad hoc 深度签名、17 项依赖和 0.1.5、0.1.4 各 173 项校验和。见 work/local/v015/ax-{package,audit-final,0.1.5-recheck,0.1.4-recheck}.log。独立版打开带孔的合成 X_T，确认默认源单位米，界面为 30.00 × 40.00 × 0.00 mm。辅助功能点击「测量」及 M 退出并重进均确认「选择」互斥和「两点距离」提示。桌面自动化定位原生视口返回 windowNotFoundAtPosition，独立包未手点顶点及右键。拾取、右键和拖动结果来自 Qt 实窗输入测试。
- 下一项 T23 按 [RUN](../RUN.md) 配置本地 RCV_XT_FILE 后运行 `./build/release/rcv_xt_import_tests "$RCV_XT_FILE"`，继续按曲面类型排查缺面并扩展其他导出器样本。缺面区域不能挡住后方特征。其他 X_T 布局、整车设计尺寸对照、实体鼠标和触控板交替手感、物理 1×、睡眠唤醒、无 Homebrew 的第二台 Mac 未测。T04–T05、T24–T25 保留相应实机验收。qtbase 许可正文待补，未做 Developer ID 签名或公证，仅供本机内测，未提交或外发。

## 2026-12-23 · T24 · EasyViewer 图标候选

- D12 的 10 款候选及[矢量源文件与本地导出说明](../design/EasyViewer/README.md) 位于 `design/EasyViewer/`。每款提供 SVG、透明外沿的 1024 像素 PNG 和 ICNS。16、32 像素使用独立精简图形。设计资料与应用编译隔离，未更改工程名、包标识、文件关联或原图标。原 ICNS 与独立构建中实际打包的图标散列一致。
- arm64、SDK 26.2、Qt 6.12.0、OCCT 7.9.3。用 Node.js 和 sharp 渲染矢量稿，本机可复跑 `node design/EasyViewer/export.cjs build/easyviewer-icons`（需可加载 sharp）。系统 iconutil 在沙箱内对原图标和首款均报 Invalid Iconset，在沙箱外完成打包。反向导出时发现 16、32 像素的 1× PNG 边缘变亮。改用 ImageIO 直接读原 ICNS、CoreGraphics 在相同色彩空间解码并校验，10 款各 10 张与相应源 PNG 的预乘 RGBA 像素全部一致。已目视复核总览、放大细节及深浅底 64、32、16 像素。验证记录及 ZIP 位于 `work/local/easyviewer-icons/`，见 native.log、zip-check.log。
- 独立 Debug 目录 `build/easyviewer-icons-check`。采用 dev 预设，先跑 geometry 和 measure，再执行 `ctest --test-dir build/easyviewer-icons-check -V`，26/26 通过。M2、M3、M4、M6、M7 分别 7/7、19/19、34/34、50/50、50/50。保留既有 Cocoa 高分辨率接口弃用警告和缺少可选 Vulkan 头的提示。启动方式见 [RUN](../RUN.md)。未触碰 fixtures、qa 或内测包。
- 下一项 T24 待选定后接入图标，并验证 Finder、Dock 和窗口切换器中的实机效果。本轮未替换应用图标，以上实机显示未测。T23 的 X_T 复核按上一条记录继续。

## 2026-12-23 · T24 · EasyViewer 白底线条版

- 按用户最新要求将 D12 候选重画为 10 款纯白底线条图标。深墨色描边，蓝色突出被测几何，不使用渐变或投影。见 [矢量源文件与本地导出说明](../design/EasyViewer-Line/README.md)。上轮彩色设计的文件校验和保持一致，工程名和应用资源未改。
- 使用相同 arm64、SDK 26.2、Qt 6.12.0、OCCT 7.9.3 环境。图标复跑入口为 `node design/EasyViewer-Line/export.cjs build/easyviewer-line`，需要 sharp 和 macOS iconutil。已核对 SVG 结构、纯白底板与透明外角，目视复核 64、32、16 像素浅色与深色背景。用 ImageIO 和 CoreGraphics 解码，10 份 ICNS 共 100 张图像与源 PNG 逐像素一致。见 `work/local/easyviewer-line/` 下的 native.log 和 zip-check.log。
- 增量构建 `cmake --build build/easyviewer-icons-check` 无需重编。geometry、measure 和完整 CTest 26/26 通过，M2、M3、M4、M6、M7 分别通过 7、19、34、50、50 项数值检查。下一项 T24 待选定图标后接入并验证 Dock 和 Finder，应用内实装效果未测。原应用启动方式见 [RUN](../RUN.md)。

## 2026-12-23 · T24 · EasyViewer 棱边刻度系列

- 按用户新选的方向，以首轮 01「棱边刻度」的 SVG 为基础，恢复蓝色渐变和立体色块，拓展 10 款新图标。见 [矢量源文件与本地导出说明](../design/EasyViewer-Cube/README.md)。前两轮 68 份文件的校验和保持一致。工程名、应用资源和文件关联未变。
- 预览无需编译。macOS 上可用 Node.js、sharp 和 iconutil 复跑 `node design/EasyViewer-Cube/export.cjs build/easyviewer-cube`。已核对 SVG 结构、1024 像素 PNG 透明外角和深浅背景下的 64、32、16 像素效果。ImageIO 和 CoreGraphics 回读 10 份 ICNS，100 张图像与各自的源图逐像素一致。ZIP 校验通过。记录见 `work/local/easyviewer-cube/` 下的 native.log、ctest.log 和 zip-check.log。
- 独立目录执行 `cmake --build build/easyviewer-icons-check --parallel 4`，先跑 geometry 和 measure，再执行 `ctest --test-dir build/easyviewer-icons-check -V`，28/28 通过。M2、M3、M4、M6、M7 分别通过 7、19、34、50、50 项。启动见 [RUN](../RUN.md)。下一项 T24 待选定后接入，Finder 和 Dock 实装效果未测。

## 2026-12-23 · 0.1.6 · 辅助点、源单位与 X_T 曲面复核

- 沿用 M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、CMake 4.2.3、Qt 6.12.0 和 OCCT 7.9.3。当前工作区没有 Git 索引。三项子任务分别处理叉尖与交线、源单位与交叉审核、曲面重建与源面统计。主程序负责取点与遮挡、极区重建、整体验证和内测包。模型、路径、标注及外部截图未放入交付文件。D12 设计选型保持独立。
- T12–T16，D13。保留九种工具，G01 和 G05 共享「取点」。默认顶点或直线段中点，显式切换到圆心或曲线极点后禁用其他取点候选。选完 A 可切换后取 B。G04 继续显示两圆直径。派生点携带实例和原始曲边，极点还保留参数。计算时复核文档代次、所属实例、允许测量的几何和修剪范围。同一圆的圆心和多个不同极点可混选。精确值来自世界坐标中的解析圆或椭圆，未从显示网格推算。
- 叉尖复现。在 V02 的俯视图，沿 −X 前伸的两个外轮廓有上下不同高度的原始圆弧。前端处切向量的 X 分量绝对值最大约 1.84×10⁻¹⁶，0.001 mm 内没有原始顶点。原顶点拾取没有候选。新增曲线极点即可选取两条上层圆弧前端，底栏显示世界坐标。以圆心再点同一处时曾被显示弦与解析圆弧的细微差别误挡，现将圆边的检测点还原到实际弧段后检查遮挡，未放宽穿透阈值。合成件核对遮挡件切换显隐、透明及支撑面用途。F01 前视圆心到中点 50.00 mm、两圆心 80.00 mm、同圆圆心至极点 3.25 mm、圆心至背面 8.00 mm。
- T08，D14。V02 文件头与当前能解码的属性（15 类标识、322 条文本）未发现可凭以确认原始显示单位的字段。按 [Parasolid 米制交换约定](https://ansyshelp.ansys.com/public/Views/Secured/corp/v242/en/ans_con/Hlp_CAD_CKU3.html) 默认每源单位换算 1000 mm，首次不询问。右下「源单位」或「文件 → 更改 X_T 源单位…」从原文件重读，按窗口生效。合成件 0.03 源单位分别核为 30、0.03、0.762 mm，测试覆盖普通重载、独立再开、取消、重读失败和拒绝替换固定标注。STL 路径未改。
- T19、T21、T23，D15。按定义统计源面，不把复用实例、边次数或视口三角形数量计作源面。已核验完整面、仅预览面与未重建面三列互斥。括号内为近似面中能够单独测原始平面或圆柱的子集，不计入完整面。缺面保留可读轮廓，没有表面遮挡。

| 本机输入 | 源面 | 完整面 旧 → 新 | 预览面 旧 → 新（含支撑） | 缺面 旧 → 新 | 无几何结构 旧 → 新 |
|---|---:|---:|---:|---:|---:|
| V01 | 6846 | 4989 → 6027 | 1748 → 769（380） | 109 → 50 | 0 → 0 |
| V02 | 2577 | 1905 → 2197 | 598 → 355（199） | 74 → 25 | 2 → 0 |

- 原始差异核验。V01 的 109 个缺面中，滚动球圆角 47、柱面 22、平面 15、球面 13、锥面 7、环面 3、回转面 2。1748 个预览面按首要原因分成参数曲线 855、交线采样 621、修复换边 208、端点公差 32、圆角 32。V02 的 74 个缺面按相同曲面次序为 32、15、11、5、2、3、6，598 个预览面按相同原因次序为 281、220、61、18、18。V02 的两个空结构是没有裁剪环、两个方向闭合的环面和回转面，仅在参数范围有限且双向闭合时按完整面还原。
- 恢复途径。保留原始参数曲线定义，校验参数映射、裁剪范围、结点、权重及整周期差。可解析求交的支撑面、平面与直纹样条截线、满足条件的等参线直接由源几何求出，图表采样只用于筛选分支和方向。分支不唯一、无法证明整周期或跨界的交线不升为精确。核验所有源裁剪段是否保全，避免 OCCT 修复时丢边。极区用同轴圆环构造球带，按 [XT 格式参考的 SPUN_SURF](https://www.13thmonkey.org/documentation/CAD/Parasolid-XT-format-reference.pdf#page=81) 核对退化点、参数区间及有效母线，重建有向回转面。锥顶保留源锥面和外沿曲线，仅重建轴向接缝。合成件对照面积并复核网格化前后的有效性。带孔局部回转面可在同一球面重新安排接缝，检查全部环与外环方向后仍限定为预览。
- 权限。按 1×10⁻⁵ mm 门槛检查原边保留、端点及几何公差，建面和三角化后均检查有效性。0.08 mm 是显示三角化挠度、部分修复重试的公差上限和圆角包络抽查门槛，不能作为整件误差保证。平面与圆柱单独核验原始支撑，仅开放 G05–G07 和圆柱 G03。G09 需完整有限面或核验过的边。拾取和数值计算各自校验。整体不完整时停用整模包围盒及剖切，部分 GLB 保留缺失标记。
- 逐面去向。V01 原缺面中 12 个恢复完整，47 个转为预览（20 个有解析支撑），50 个仍缺。1748 个原预览面中 1028 个恢复完整，720 个仍预览（360 个有解析支撑）。两个此前计入完整面的圆柱在三角化后未通过 BRepCheck，降到纯预览。V02 原缺面中 14 个恢复完整，35 个转为预览（21 个有解析支撑），25 个仍缺。598 个原预览面中 278 个恢复完整，320 个仍预览（178 个有解析支撑）。原完整面保留。两件均未把原有显示面降为缺面。
- 剩余。V01 的 50 个缺面为圆角 37、平面 8、柱面 3、锥面 2。主要是脊线半径包络不符、非单环圆角、偏置支撑不适用、交线方向与环路不符、自交和公差超限。两个锥顶的裁剪段有端点错位，未擅自闭合。V02 缺失均为滚动球圆角，17 个超出脊线半径包络，3 个修复后未通过拓扑或公差复核，3 个双环，2 个缺少可用支撑。其余预览面按圆角、交线、参数裁剪、端点公差、重同步或三角化复核、其他裁剪修复依次归因，V01 分别为 42、379、88、229、18、13。V02 另有 1 个在重排球面接缝后恢复预览的多环回转面，其余为 25、180、36、92、6、15。一个面可能有多个限制，消除一个原因后可能转入别类。
- 回归入口。运行 `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui`，记录在 `work/local/dev-20261223-114419`、`work/local/release-20261223-114512`。两份构建均完成，CTest 各 29/29，9 份输入散列未变。M2、M3、M4、M6、M7 依次为 7/7、19/19、34/34、50/50、50/50。不依赖可选的 Vulkan 头文件，视口走 OCCT OpenGL。
- Release 在原生 2× 和 `QT_SCALE_FACTOR=0.5` 模拟 1× 下，各通过窗口测试 25/25、遮挡测试 5/5（含初始化与清理）。每次跨两块屏幕核验 45 次投影与回点，最大回差分别约 0.71 与 1 逻辑像素，两次独立校验 F02 GLB 的三个叶实例、颜色和世界位置。另将 `RCV_XT_FILE` 设为本地测试文件，分别执行 `./build/release/rcv_xt_import_tests "$RCV_XT_FILE"`，核对上述两件的面数、可量支撑、部分导出与回读。V02 以 `RCV_TIP_FILE="$RCV_XT_FILE" ./build/release/rcv_gui_tests curveSnaps:twin-contours` 复测，原生 2×、模拟 1× 下两条弧的前端和圆心均通过悬停、选取与距离核对。原生 2× 另用 `xtImport` 实测打开、适应窗口、选择和测量。数值与结果摘要在 `work/local/v016`，外部模型未入库。
- T24。以 [RUN](../RUN.md) 的内测打包命令创建 `build/internal-0.1.6/` 下的应用，未改写旧包。Info.plist 版本为 0.1.6，独立审计 54 个 arm64 Mach-O、17 个依赖组件，最低系统 26.0，本机 ad hoc 深度严格校验通过。0.1.6 和 0.1.5 的 SHA256SUMS 分别核对 173/173 项。独立应用实机复核合成带孔片体，直接打开显示 30.00 × 40.00 mm，按 M 默认为两点距离与顶点 / 中点，依次选圆心、曲线极点时提示随之切换。点击右下源单位更改为毫米并重读，显示 0.03 × 0.04 mm。
- 未测。真实整车与原 CAD 设计尺寸的独立对照、其他 X_T 导出器和布局、物理 1× 显示器、外接鼠标和触控板手感、第二台 Mac。qtbase 许可正文待补，未正式签名、公证或外发。
- 下一项 T23，优先核验滚动球圆角的双环、隐式脊线和非解析交线，按上面的导入与叉尖回归入口复测。T24、T25 仍需第二台 Mac 与正式分发条件复核。

## 2026-12-23 · T24 · 清理历史构建

- 按 D07 删除 0.1.1 至 0.1.5 五个旧内测包、三个旧暂存包和十二个临时构建目录。此前记录中的这些路径已失效。保留的 internal-0.1.6、dev 和 release 均核对为 0.1.6。两个临时目录中的测试源码、脚本及截图共 40 份已逐字节核对，留在 `work/local/build-evidence-20261223/`。按 `du -sk build work/local` 合计占用减少约 1.64 GiB。
- 沿用上述 arm64、SDK 26.2 环境。独立包清理前后均通过深度签名检查及 173/173 项校验。dev 和 release 各执行 `cmake --build --preset` 及 `ctest --preset`，无需重编，均通过 29/29。两份 M7 报告各通过 50/50，9 个样件散列通过。本轮未测手动启动与界面交互。构建和启动见 [RUN](../RUN.md)，下一项仍为 T23。

## 2026-12-23 · 0.1.7 · T05、T12–T16 · 自动取点和曲面辅助测量

- 本次沿用 M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、CMake 4.2.3、Qt 6.12.0、OCCT 7.9.3。仍无 Git 索引。D16 变更已同步 01、02、03、05 章。未改 fixtures 与 qa/expected.json。
- 自动取点先从可见的顶点、直边中点和世界轴极点中按屏幕距离选取，重叠时沿用深度顺序。其余可见圆边可取圆心。手动切换保留当前 A。Viewport 与 PinLayer 分色标出来源。顶点可能连接多条直边，细线提示相邻直边，中点突出整条源直边，圆心突出实际圆或圆弧并显示直径、半径。保留弧段的原长度。
- 建立辅助对象时选用节点中的原始边或完整修剪面。Construction 从观察射线首个有效交点获取曲面参数，曲边只在原始范围内投影求切线。圆柱、球面可就近吸附至轴向极值，圆弧或椭圆弧可吸附至曲线极点。参数及几何归属在计算前重验。球极点采用解析法向，退化方向拒绝。完整性限制同 D15。
- 新增 G10 点至直线、G11 点至曲面。G10、G05 按无限延伸的直线、平面求垂足。G11 对含边界的原始面求最短距离。辅助点、线、面可在菜单按编号复用、沿用同一接触点、删除、清空或仅显示本次用到的对象。离开测量时收起，重新载入后清空，模型及 GLB 保持不变。
- 复现及修复。等轴测点击 F01 的凹孔壁时，显示三角形的弦会遮住真实曲面交点。仅在首个挡面为同实例、同三角化和相同位置时接受该面，并复查吸附的接触点仍在最前方。保留其他遮挡、透选及预览权限限制。修正窗口销毁时停靠栏信号访问已销毁控件的问题。在新建辅助几何期间暂时收起上一轮尺寸线，避免覆盖预览，Esc 可取消。
- 本机运行 `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui`。两种配置均通过 CTest 29/29、原始样件散列 9/9、M2 7/7、M3 19/19、M4 34/34、M6 50/50、M7 50/50。配置提示可选 Vulkan 头文件未安装，OCCT 使用 OpenGL。数值报告在 `work/local/dev-20261223-122839` 和 `work/local/release-20261223-122900`。
- Release 原生 2×、QT_SCALE_FACTOR=0.5 模拟 1× 窗口各 26/26，遮挡各 5/5，含初始化和清理。各 45 次投影、预选与点击，最大回差 1.11803 和 1.49802 逻辑像素，F02 GLB 均独立回读。V02 两个前伸圆弧在两种倍率下自动取极点、手动极点及圆心通过，按原圆的轴向极值复核。未采集外部样件图像。见 `work/local/v017/{dev,release,tip-release,tip-release1x}.log` 和 `work/local/v017/final1x/`。
- F01 安装板圆心距 80.00 mm，直径 6.50 mm，半径 3.25 mm。斜视孔壁点到轴 3.25 mm，板角到切平面 16.75 mm，板角到切线 33.25 mm。复核自动 / 手动、切线吸附、同点复用、切平面网格预览、点至曲面最近点、退出再进入测量和清空辅助几何。几何用例另覆盖移位圆柱、球极点、圆锥轴线、平行切平面间距、垂直夹角和有限边界最近点。不同倍率点击位置可略有差别，点位需要完全一致时应复用已有曲面点。
- T24。按 [RUN](../RUN.md) 生成 `build/internal-0.1.7/` 下的应用，核验 Info.plist、54 个 arm64 Mach-O、17 项依赖、最低系统版本 26.0 和本机 ad hoc 深度严格签名。0.1.7 与保留的 0.1.6 包各通过 173/173 项散列检查，三份随包文档与源文件一致。记录在 `work/local/v017/{package,audit,current,previous}.log`。
- 独立应用实机检查。打开 F01，按 M 确认为「两点距离」与「自动」。在辅助几何菜单选「曲面点」，点击可见孔壁得到 P1。添加该孔的轴线，自动进入「点至直线」，读到 3.25 mm。开始添加切平面，Esc 后恢复相同读数。前视下改回两点距离，先后点两圆边，显示 A、B 各 Ø6.50、R3.25 mm 和距离 80.00 mm。再点下边中点，底栏为 (60.00, 0.00, 8.00) mm。已关闭测试窗口。
- 未测实际整车设计尺寸、其他 X_T 来源、物理 1×、鼠标及触控板手感、第二台 Mac。仅供本机内测，缺 qtbase 许可文本，未正式签名、公证或外发。下一项 T23 继续核验不完整 X_T 的几何、精度与异常输入，其后为 T24 和 T25。

## 2026-12-23 · T24 · 刻度透镜五版

- 根据用户指定的「棱边刻度」第 10 款，保留蓝色底板和刻度配色，将镜心向中心移动并调整模型、镜框大小。见 [矢量源文件与本地导出说明](../design/EasyViewer-Loupe/README.md)。C 版镜心与底板中心重合，调整了手柄长度。缩小后白色镜框与模型顶面的分界较弱，已为 16、32 像素图形增加蓝色边缘，复核了深浅背景上的效果。
- 预览无需编译。在安装 sharp 的 macOS 上可执行 `node design/EasyViewer-Loupe/export.cjs build/easyviewer-loupe`。已检查 SVG、1024 像素 PNG、镜心位置、透明外角和 ZIP。ImageIO 与 CoreGraphics 回读 5 份 ICNS 的 50 张图像，与源图逐像素一致。既有三轮文件与应用图标共 103 项校验和未变。验证记录及 ZIP 位于 `work/local/easyviewer-loupe/`。
- 本机 arm64、SDK 26.2，0.1.7 的 `cmake --build --preset dev` 无需重编。geometry、measure 和 `ctest --preset dev -V` 29/29 通过。M2、M3、M4、M6、M7 分别通过 7、19、34、50、50 项。启动方式见 [RUN](../RUN.md)。未替换应用图标，Finder 和 Dock 实装效果未测。图标的下一步为 T24 选定后接入，主线 T23 维持原计划。

## 2026-12-23 · 0.1.8 · 取点、辅助几何、包围盒与 X_T

- 沿用 M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0、OCCT 7.9.3，CMake 4.2.3。无 Git 索引。依 D17 更新 01、02、03、05、08、RUN 和发布说明，新增 10 改名清单。输入样件和 qa/expected.json 未改。
- T05、T12–T16。原生顶点悬停标记太小，改由 PinLayer 在同一投影层画内十字圆环，收小中点三角与圆心外十字。F01 渲染像素实测顶点、中点、圆心最大跨度为 17、16、16 逻辑像素，模拟 1× 均为 16。前四项排序按 D17。取两圆心得圆径及中心距。「点至曲面」固定源点，目标限定为含裁剪边界的有限面，保留与无限平面投影、自由最小距离的差异。工具与小窗列表均移除三个旧入口。
- GuideTools 平铺五种构造，窄窗自动换行。「已有」中复用、过点建切平面/法线、仅显示本次、删除或清空。重复点工具、收起或 Esc 取消。测试覆盖构造与取消、过滤、删除、遮挡、隐藏、重新载入。
- G08。OCCT 切换拾取类型时清空选集，导致进测量后整件选择丢失。MainWindow 现在将工具切换与用户取消选择区分开。切换至包围盒恢复可见叶选择。精确整模仍要求文档完整，另设显式「显示估算」，由可见选区或全部可见叶的三角网格给出世界坐标跨度。与精确 B-Rep、纯网格三种来源分开，详情、复制、视口、固定标注都有标记。实际投影八角点与十二条边，不参与相机拟合和拾取。

### T23 · 授权片体装配逐面复核

| 定义计数 | 源面 | 通过精确面校验 | 仅预览（其中保留解析支撑） | 未重建 |
|---|---:|---:|---:|---:|
| V02 | 2577 | 2197 → 2329 | 355 → 248（112） | 25 → 0 |
| V01 | 6846 | 6027 → 6336 | 769 → 486（198） | 50 → 24 |

- V02 按源面逐一核对。原可测 2197 面全部保留，新增 132 个可测面。原预览面剩下 223 个，另有 25 个缺面恢复为预览。共 1153 个叶，314782 个三角形，允许拾取的顶点、边和面计 16422、16738 和 2329 个。完整显示不证明封闭性，仍按部分还原处理。V01 回归共 1903 个叶，628993 个三角形。两份均成功导入、局部测量、估算并回读部分 GLB，保留不完整标记。
- 容差顶点的共享坐标可偏离同一面上实际相接的边端。旧逻辑一律扩大顶点公差，降为预览。新逻辑须符合源容差，按面遍历原有向裁剪端点验证闭环，并继续核验完整区间、载体、拓扑、网格有效性及 1e-5 mm 门限。共享坐标之外的点不得冒充源顶点。合成正反例覆盖闭环、超出声明容差和开口。
- XtIntersection 由两侧载体和交线分支恢复截交曲线，检查完整区间，退化和多解拒绝。XtSplines 与 XtGeometry 复核源参数裁剪、邻面 UV 偏差、圆柱斜截椭圆及球面接缝。分段边核对区间无缺口或重叠。新增柱面接缝必须为同一母线上反向的两条参数线且相差一周，不开放人工缝线。由交线样点插值形成的曲线仍不能用于精测。
- 25 个缺面都属于滚动球圆角。双侧支撑面按符号偏置，独立恢复两条接触轨迹，校验端部、双环、裁剪条带及单层嵌套支撑。偏置求解先局部投影，失败后再尝试全局，限制迭代与递归。V02 的 50 个圆角面均通过拓扑和闭环复查，34832 个三角形。616 个边界样点到恢复边界的最大距离 0.00898634 mm，抽检不能给出整面误差界，全部只作预览。
- V02 仍有 248 个面未通过精确面校验。按主要阻塞原因分组，50 个滚动球圆角、98 个仍需按交线样点插值、34 个其他近似接触轨迹、47 个容差端点或环路待核、11 个原始裁剪覆盖或参数一致性不足、8 个超出拓扑公差。载体类型分别为圆柱 59、平面 56、圆角 50、样条 48、圆锥 14、拉伸面 7、偏置面 6、圆环面 5、回转面 3。保留解析支撑也不表示有限边界可测。

### T23–T24 · 回归和本机交付

- 本机执行 `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui`。两套构建均通过 CTest 30/30、样件散列 9/9、M2 7/7、M3 19/19、M4 34/34、M6 50/50、M7 50/50。配置时提示缺少可选 Vulkan 头文件，图形使用 OpenGL，最终编译无警告。报告见 `work/local/dev-20261223-132309`、`work/local/release-20261223-132347`。
- 首轮联调补入独立编译所需的 TopoDS_Wire 声明，将依赖旧直径入口的操作用例改为在「两点距离」选圆心。初次遮挡测试 layeredPicking(deferred) 收到额外鼠标事件触发 events.interrupted。保留断言，单独复跑通过。最终 Release 在原生 2× 和 QT_SCALE_FACTOR=0.5 模拟 1× 下窗口各 26/26、遮挡各 5/5，含初始化与清理。记录见 `work/local/v018/{dev,release}.log`、`work/local/v018/full1x`。
- V02 原生窗口载入到首帧 14937 ms，实测两点测量、包围盒恢复选件和可见范围估算。双叉尖在两种倍率下均通过自动、手动极点与圆心操作。授权文件复测入口见 [RUN](../RUN.md)。本机记录见 `work/local/v018/{final-V01,final-V02,xt-window,checktip-1,checktip-0.5,blend-result}.log`。边界抽检可在设置 RCV_XT_FILE 后执行 `B=build/release python3 work/local/v018/verify_blend.py`。
- T24。原始 SVG、ICNS 与 resources/macos 的文件逐字节一致，ICNS 展开为 10 个规格，核对 dev、release 及内测包的资源与 Info.plist。独立运行 `build/internal-0.1.8/` 下的应用 打开 F01，按 M 核对默认两点、前四项顺序、展开辅助几何的五种按钮及复用操作，点击世界包围盒得到 120.00 × 60.00 × 8.00 mm。工程与目录未改名。
- 独立包 54 个 arm64 Mach-O，17 项组件，最低 macOS 26.0。通过本机 ad hoc 深度严格签名和 SHA256SUMS 173/173。依 D07 在核对版本与散列后清除 0.1.6、0.1.7 旧包和本轮三个临时构建。复查工作区所有应用均为 0.1.8，仅保留该版 dev、release、internal-0.1.8。两次增量构建无待生成目标，再次通过独立包审计和 173 项文件校验。记录见 `work/local/v018/{package,after-audit,after-sha}.log`。
- 限制与未测。未核对 Finder 和 Dock 图标缓存，物理 1× 屏、另一台 Mac、其他供应商 X_T 布局与实车标称尺寸未测。qtbase 许可证正文待补，Developer ID 签名、公证和外发未做。下一项 T23，优先消除依赖采样的交线与圆角裁剪，按原始曲面和公差复核，再开放更多精确测量。

## 2026-12-23 · EasyViewer 0.1.9 · T02、T08、T12–T15、T21、T24

- 环境与范围。Apple M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、CMake 4.2.3、Qt 6.12.0、OCCT 7.9.3。用 `bash tools/doctor_macos.sh` 和实际 CMake 导入目标核对。目录已改名，原 dev 和 release 缓存仍指向旧路径，移至 `build/.previous-0.1.8/` 后从空目录配置。无 Git 索引，变更前的文件散列及原始工作记录留在 `work/local/v019/`，历史应用按当时的版本目录简记。原始 fixtures、qa 和设计稿未变。
- D18。CMake 目标、包与主程序、Info.plist、Qt 名称、窗口标题、数值报告、图标文件名、GLB 生成器、打包审计和使用说明均使用 EasyViewer。图标内容未改，解出 10 个规格。更改 bundle ID 后旧的默认打开方式可能需重选。新导出的部分模型在 asset 和受损节点使用 `easyViewerPartial`。读取兼容旧标记，新旧任一为真都保留不完整状态。旧客户端可能不识别新标记。
- 只设置子按钮图标尺寸时，Qt 主工具栏仍按默认尺寸绘制。同步设置工具栏和两个模式按钮为 22 × 22，测量子按钮保持 20 × 20。原生 2× 与模拟 1× 实测主栏高 35，主按钮高 33，子按钮高 31 个逻辑像素，原主栏截图高 45。验证宽窄窗口、模式切换及初始和载入后的标题。快速切换后直接抓取宽窗测试图会在布局前叠字，旧版证据也有此现象。测试现等到结果和操作提示区域互不重叠再抓图，见 `work/local/release-20261223-140230/toolbars.png`。应用加载与窗口代码未改。
- 复测入口。先运行 `ctest --preset dev -R '^(glb_.*|measure_panel)$'` 和 `./build/dev/rcv_gui_tests orientationControls measureToolbar transactions multipleFiles slowOpen`，再执行 `bash tools/verify_macos.sh dev` 及 `bash tools/verify_macos.sh release --gui`。两套配置均通过 CTest 30/30，样件 9/9，M2、M3、M4、M6、M7 分别为 7/7、19/19、34/34、50/50、50/50。M7 实测值与 0.1.8 逐项一致。数值证据见 `work/local/dev-20261223-140219` 和 `work/local/release-20261223-140230`。两份全新构建均有 CocoaBridge.mm 既有的 OpenGL 高分辨率属性弃用警告。仍缺少可选 Vulkan 头文件，使用 OpenGL。
- Release 原生 2× 和 `QT_SCALE_FACTOR=0.5` 模拟 1× 各通过窗口 26/26、遮挡 5/5（含初始化与清理）。各跨屏核对 45 次投影与选择，最大回差约为 0.71、1 个逻辑像素，F02 GLB 均独立回读。慢加载测试暂缓提交 F09，在旧 F03 上旋转、选取和测量包围盒，取消后保留原文档。见 `work/local/v019/{dev.log,release.log,full1x/}`。
- T24。按 [RUN](../RUN.md) 打包至 `build/internal-0.1.9/`。独立审计 54 个 arm64 Mach-O、17 项组件、最低系统 26.0，深度严格校验本机 ad hoc 签名，173/173 项 SHA256SUMS 通过。包内三份说明与 release 源文件一致。普通 Release 仍链接 Homebrew。实机分两次用 `open -a` 打开 F01、F03，进程号相同，运行时检查见包内 51 个框架及动态库文件、2 个插件，未见 Homebrew 加载项。通过「窗口」菜单从 F03 切到 F01，点测量和世界包围盒得到 120.00 × 60.00 × 8.00 mm。关闭 F01 后 F03 窗口仍显示 50.80 × 25.40 × 12.70 mm。已关闭测试窗口。证据见 `work/local/v019/{package,audit,sha,runtime-libs}.log`。
- 保留与未测。自动审批以未授权批量清理为由拒绝将旧编译目录与旧内测包移至废纸篓。`build/.previous-0.1.8/`、`build/internal-0.1.8/` 均保留，不用于当前启动。无开发环境的第二台 Mac、Finder 默认关联、Dock 图标缓存、物理 1×、真实设备手感及供应商模型本轮未测。qtbase 许可正文待补，未正式签名、公证或外发。
- 下一项 T23，沿用 0.1.8 的交线及圆角精度计划，入口 `ctest --preset release -R '^xt_'`。T24 待在无 Qt、Homebrew 的第二台同架构 Mac 上复验独立包。

## 2026-12-23 · T24 · 仅保留 EasyViewer 0.1.9 构建

- 用户确认 D07 适用于本轮和后续版本。核对 CMake 缓存及应用 Info.plist 后，执行 `/usr/bin/trash -v build/.previous-0.1.8 build/internal-0.1.8`。系统确认两项目录均已移至废纸篓，合计约 321 MiB，未清空废纸篓。复查 `build/` 仅余 `dev`、`release` 和 `internal-0.1.9`，三份应用均为 0.1.9。
- 本机 arm64、SDK 26.2。移动前后运行 `python3 tools/audit_bundle.py build/internal-0.1.9/EasyViewer.app` 和 `(cd build/internal-0.1.9 && shasum -a 256 -c SHA256SUMS)`，依赖、签名及 173/173 项校验均通过。移动后对 dev、release 分别执行 `cmake --build --preset` 和 `ctest --preset`，均无需重编，CTest 各 30/30，重新核对两份 M7.json 各 50/50。未改应用源码，本轮界面手测及第二台 Mac 未测。
- 下一项 T23，入口 `ctest --preset release -R '^xt_'`。


## 2026-12-23 · EasyViewer 0.1.10 · T12–T15、T23、T24

- 按 D19 删除「点至曲面」涉及的枚举、选择、计算、工具栏图标和面板路径。保留点至直线、点至无限平面、最小距离和辅助曲面点。原生窗口以构造的指定点和顶点完成两点距离，检查顺序、切换与取消。
- X_T 支撑面求交联立两侧 UV 与空间曲线，处理相切、曲率、C1 节点、多个分支和角向接缝，修面后逐段核验裁剪参数覆盖。OCCT 存储公差出现浮点末位差异时，须复查曲线、参数曲线和端点仍在 0.00001 mm 预算内。局部偏置、滚动圆角和延伸原交线得到的锥尖仅用于预览。保留无法闭合的轮廓，不跨缺口造面。
- 复现与修复。锥面自动投影在角向接缝处跳转时，改用展开并复核过的参数曲线重试。显示细分由 0.08 mm / 0.32 rad 收紧至 0.04 mm / 0.24 rad 后，V01 三个有容差缺口的预览面无法生成网格，改为仅对细分失败的预览面按原显示参数重试。另一个恢复的平面在修边时合并了原始端点。独立保留受原曲线证实、被修边容差合并的源顶点，所修的面仍为预览。合成三角形验证原点可选、偏移点不可选。
- 两份本机授权装配离线逐面对比原版和新版，按定义共 9,423 个源面。V01 保留原 6,336 个合格面，163 个预览面和 1 个原缺面转为可测，另有 17 个原缺面恢复预览。V02 保留原 2,329 个合格面，新增 65 个。两件没有面降级。完整统计见[验收摘要](../release/验收摘要.md)。网格加密会增加资源消耗，V01 三角形由 628,993 增至 1,095,077，V02 由 314,782 增至 555,910。
- 修面前取双侧参数交线的 19,937 段，每段 25 个参数点，共 498,425 次回代抽检，重复边分侧统计。两支撑面回代到三维曲线的距离和最大约 1.73×10⁻⁸ mm。滚动球圆角 V01 79 个、V02 50 个全部闭合且拓扑检查通过，原边界记录点离重建边界的最大距离分别约 3.14×10⁻⁶、9.30×10⁻⁸ mm。另抽测稀疏裁剪段内 2,484 和 784 个点，相对裁剪支撑的最大残差约为 0.00189 和 0.000248 mm。这些抽样不能代表整模误差界。圆角保持预览。
- 顶点按同一零件实例内 0.00001 mm 距离去重。V01 从 21,639 个位置增至 21,649 个，V02 从 13,026 增至 13,031 个。两件原有位置全部保留。不能直接比较 OCCT 计出的拓扑顶点总数，多个原边界端点在修面后可共用一个顶点。Release 命令行在两件上验证了可测边、平面与圆柱限制、装配和部分 GLB 回读。原生窗口验证两件的打开、选择和两点测量。
- V02 加密后超过 50 万三角形，进入大模型延迟悬停路径。原测试只等到存在一个有效悬停，有时读取前一次的极点，模拟 1× 下窗口布局变化也可清除待处理的移动事件。GUI 测试改为持续重投影同一目标，核对实际命中种类和位置，再检查点击与读数。原生 2× 和模拟 1× 下双弧极点与圆心均通过。未放宽精度或遮挡判据。
- 本机 Apple M2 arm64、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0、OCCT 7.9.3、CMake 4.2.3。Debug 与 Release 各 CTest 30/30。M2、M3、M4、M6、M7 分别 7/7、19/19、34/34、50/50、50/50。两套结果的指标值与旧版 Release 完全相同。仅有现有 Cocoa 高分辨率 OpenGL 接口弃用警告。见 work/local/dev-20261223-150837、work/local/release-20261223-151003 及 work/local/v0110。
- Release 两种倍率各通过窗口 26/26、遮挡 5/5，跨屏各 45 次投影与拾取，最大回差 0.71 与 1 逻辑像素以内，F02 GLB 均独立核对。末轮延迟遮挡用例两次被系统自发鼠标或焦点事件打断，未改判据，使用同一程序重新运行通过。中断日志独立保留，各倍率结论以 gui.log、occlusion.log 及 glb.log 为准，模拟 1× 在 work/local/v0110/verified-1x。
- T24。按 RUN.md 打包至 build/internal-0.1.10。54 个 arm64 Mach-O、17 个组件、最低 macOS 26.0，深度严格签名检查及 173 项 SHA256SUMS 均通过，随包说明与 release 一致。启动独立包，在 F01 窗口实际切到测量，核对七项工具及辅助几何入口，世界包围盒为 120.00 × 60.00 × 8.00 mm。该进程的 Qt、TKernel、Cocoa 插件均来自应用内，未见 Homebrew 文件。测试后正常关闭。
- 本地初始化 Git main，未暂存、提交、连接远程或外发。.gitignore 忽略构建、真实模型、本机记录、临时测试、凭据及打包结果。.gitattributes 保护原样件字节。git add --dry-run 列出 260 个候选文件，包含测试源码、设计、九份样件与 QA 基线。19 类本地路径检查均被忽略。
- 在验证完成后按 D07 与 D19 将 71 项已核对的旧应用、旧构建、历史验收临时目录和专项试编译产物移至废纸篓，未清空。build 仅留 0.1.10 的 dev、release、internal-0.1.10。保留当前版本验证资料及独立的图标设计工作文件，未改动原始样件、qa、设计与资源。
- 下一项 T24，使用无 Homebrew 的同架构 Mac 实测独立包，再做 T25。当前仅本机 ad hoc 签名，未公证，qtbase 许可正文仍待补齐。未测原厂尺寸全量对照、其他 X_T 布局、物理 1×、外设操作手感、第二台 Mac 与 Windows。Windows 静态评估见 [11 章](../docs/11-windows.md)。未做外部发布。

## 2026-12-23 · D20　仓库减量、Windows 11 适配与公开示例

- 仓库原先处于 main，HEAD 为 6d85ea6，与本地记录的 origin/main 一致。设计目录取消追踪 35 个候选 ICNS、35 个候选 PNG 和 8 张预览图，合计 32,328,458 字节。逐个核对仍在本机、内容与 HEAD 一致并命中忽略规则。保留 35 份 SVG、4 份导出脚本和正式应用资源。修正历史记录对本地预览的链接。新增 Windows 编译和 IDE 忽略规则。未改写历史、未提交或推送，旧提交仍占空间。
- W01–W04 在 Mac 侧完成源码准备。共享 Qt、CAD、测量和应用框架。Windows 走 VS 2022 x64 Release 预设，新增 HWND 与 WNT_Window 桥接、按客户区像素拾取、系统及进程内存采样、Unicode 长路径和锁定文件处理、快捷键、原生资源与部署脚本。Apple 平台继续选用 Objective-C++、Cocoa_Window 与既有打包路径。详见 [Windows 11 交接指令](../docs/11-windows.md)。
- Windows 辅助检查在 Mac 上进行。隔离的 CMake 小工程用已安装的 Qt 和 OCCT 导入目标检查开发启动、示例命令及 CTest 环境，两个带空格的附加路径顺序和参数均正确。核对 Python 配置目录、XML 清单和 ICO 的 32、64、128、256 像素四个 PNG 块与正式 ICNS 的对应图像一致。单独以本机只读文件替代 Windows 文件锁入口，验证 OCCT IGESFile_Read 与会话重建，F05 为 8 面、0 实体，范围 120 × 60 × 8 mm。另测英寸、CRLF、中文长路径和失败输入。上述测试不覆盖 Windows CRT、MSVC 或 Win32。
- 在本机用 OCCT 生成无品牌轴承座，使用真实主窗口及视口拍摄[装配、测量与剖切](../README.md)，只收录三张 2400 × 1472 PNG。底板前排两条沉孔外圆实测 Ø20.00 mm，中心距 184.00 mm。可用 `cmake --build --preset release --target bearing_demo` 重建示例。首次写出时系统字符分类令“珠”的末字节被当作空白，示例生成器固定 C 字符分类并检查完整 UTF-8。复查几何、装配及 15 组颜色引用与拍摄样件一致，中文输出、拒绝覆盖同名文件通过。手动打开新生成的 BearingAssembly.step，核对 39 个实例、220.00 × 143.00 × 108.50 mm，XZ 翻转至 Y ≤ 81 mm 的剖面经过轴心。
- Mac 验证环境同 D19。`bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui` 均通过 CTest 30/30。M2、M3、M4、M6、M7 分别 7/7、19/19、34/34、50/50、50/50，五份报告的 metrics 与改动前 0.1.10 Release 相同。原生 2× 与 `QT_SCALE_FACTOR=0.5` 模拟 1× 各通过窗口 26/26、遮挡 5/5、F02 GLB 独立回读和跨屏 45 次回点，最大回差分别约 0.71 和 1 逻辑像素。两轮 2× 遮挡测试曾在延迟拾取时收到自发鼠标或焦点事件，触发 tests/occlusion.cpp 的中断断言，保留首轮日志，未改判据，同一构建重跑均通过。
- 证据位于 work/local/dev-20261223-154332、work/local/release-20261223-154523、work/local/release-20261223-154617。中断记录位于 work/local/release-20261223-153540、work/local/release-20261223-154435。原 Mac 独立包未修改，复跑 tools/audit_bundle.py 和 SHA256SUMS，54 个 arm64 Mach-O、深度严格签名及 173 项校验均通过。
- 从拟保留的 196 个文件建立独立的中文和空格路径副本，不带构建缓存、设计导出和本地测试目录。全新 Release 编译、CTest 30/30、五组数值验证及 bearing_demo 生成通过，M7 与原版指标相同。仅见原有 Cocoa 高清 OpenGL 接口弃用警告。见 work/local/port/clean-snapshot.log。当前版本按文件原始字节合计约 4.16 MiB（原提交约 33.64 MiB），不含 Git 历史。
- 下一项 Windows W01。在 Windows 11 上核实 SDK，执行 `py -3 tools/verify_windows.py`。MSVC 编译、Windows 文件锁与长路径、实际 GPU 和混合 DPI、部署目录及干净 Windows 机器均未测。Mac 仍待 T24 第二台同架构机器验证及 T25。物理 1× 未测。本轮保留 0.1.10 版本号，未做外部发布。
