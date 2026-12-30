# 开发状态与续做记录

**版本**　2026-12-30。EasyViewer [v1.1.1](../release/v1.1.1.md) 修复 STEP 闭壳错引和 X_T 28101 兼容性，保留 D28 的原版 OCCT 7.9.3。两端发布包均已核验。见 [Mac 验收](../release/验收摘要.md)、[Windows 验收](../release/Windows测试摘要.md)和[发布步骤](../docs/08-release.md)。

**当前交接**　T25 使用同一提交和标签向 GitHub、Gitee 发布两份 ZIP 与合并校验清单。核验入口为 `(cd build/publish-v1.1.1 && shasum -a 256 -c SHA256SUMS)`。后续为 W04 干净机、T24 第二台 Mac 和 T23-I3 源 CAD 重导件对照。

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
| M7 验收 | T22–T25 | 1.1.1 两端源码和成品已核对 | Mac Release 44/44，Windows 构建端 44/44，M7 两端各 50/50。第二台 Mac、Windows 干净机及完整人工验收未测 |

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
| D21 | 本次 STEP 故障单独诊断。建议保持严格读取，证明错误范围后才尝试部分预览，完整几何回源修复 | 2026-12-24 用户要求分析并给出方案，T23-A6–A10，用户已要求实施，0.1.12 采用仅预览策略 | 无法追溯几何或权限时停止恢复。真实完整件另验 |
| D22 | 交互轴尺寸减半，正端常绘，负端只在悬停时显示文字。按深度自然遮挡，正对时点可见端切到相反方向 | 2026-12-24 用户提出，T04-B6–B9，沿用 D06，已接入 0.1.12 | 复核小字号、输入、截图和换屏 |
| D23 | 对 D21 中可独立核验的 STEP 原始几何恢复精确测量。恢复片体及其边点仅预览，不放开整模外形和剖切 | 2026-12-24 用户要求实施 C1–C3 | 继续验证混合零件、重复实例、标注和各级缓存权限 |
| D24 | 本机管理跨会话二进制缓存，统计阶段用时，在独占导入内动态分配有限并行并减少无效 STEP 转换 | 2026-12-24 用户要求实施 D10、D3–D5。这些是本轮优化编号，与表内旧决策分开 | 容量、性能、并行上限、压力保护需持续用留出装配复核 |
| D25 | 在 D11、D14 和 D24 基础上，X_T 按源单位分别复用；STEP 沿用原格式。统一管理两种格式的位置与容量。验证新版后按 D07 清理历史版本和历史测试产物 | 2026-12-24 用户要求实施 0.1.14，T23-E1、E2 和 T24 | 切换位置保留旧目录，不自动迁移。保护用户模型、用户缓存、原始样件和 QA 基线 |
| D26 | 将当前代码定为 1.0.0，拟用 v1.0.0 标签。只准备本机包、Windows 交接与发布操作说明，本轮保留旧构建，不提交、不推送、不外发 | 2026-12-24 用户明确，T24–T25、W01 准备 | Windows 实机与 Mac 正式发行条件分别核验，另行决定实际发布 |
| D27 | Windows 编译已完成，由维护者提供 ZIP。授权提交、推送并公开发布 v1.0.0，两端签名和未测项如实列出 | 2026-12-24 用户明确，取代 D26 本轮仅本地准备的范围 | W01–W04 实机记录及 Mac T24–T25 后续复核 |
| D28 | v1.0.1 及后续均使用原版 OCCT，结束内核优化。改进限于应用层，保留几何、权限和精测回归。两端成品一并发布 | 2026-12-25 用户明确，取代 T23-G 和 W-G 开发安排 | 升级上游版本时核对两端依赖、几何与量值 |
| D29 | 大型 STEP 先浏览，再按核验结果开放测量。G1–G7 为本次应用层任务，沿用 D28。预览属于当前请求，不能成为正式拾取源 | 2026-12-25 用户要求，开发构建 | 复测跨平台显示、内存和正式首帧耗时 |
| D30 | macOS 按可用余量和实际处理阶段评估一般内存警告。STEP 缓存源文件上限 1 GiB，X_T 读取和缓存源文件上限 500 MiB，独立保留几何、权限和缓存容量检查 | 2026-12-25 用户要求，T23-H1–H3 | 在更多机型和实际压力下核对峰值、可用余量与提前退出情况 |
| D31 | 以 Windows 1.1.0 定稿合并应用层改动，重新构建 Mac，与 Windows 免安装包共同发布。仅清理本机旧版构建及相关测试产物 | 2026-12-25 用户要求 | 保留旧标签和发布、上游 OCCT、原始样件和测量基线 |
| D32 | 应用层隔离 STEP 闭壳面列表错引，增加 X_T 28101 特定布局。保留原件和 D28，禁止用恢复片体精测 | 2026-12-30 用户要求诊断并修复两份文件打不开的问题，T23-I1–I2 | 对照源 CAD 重导件和跨平台实测，未知字段仍拒绝 |
| D33 | 准备 Mac 发布附件和 Windows 修复交接包。候选版本按补丁递增为 1.1.1，保留已发布的 v1.1.0 | 2026-12-30 用户要求准备两份本地交付物，版本号由本轮选定 | Windows 端完成 W01–W04 后核对两端成品，发布另行确认 |
| D34 | 核对 Windows 回交包后，以 v1.1.1 同步发布 GitHub 和 Gitee，清理本机历史构建及测试产物 | 2026-12-30 用户授权，T25 | 保留线上历史版本、当前成品、原始输入、测试源码及基线 |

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

## 2026-12-23 · T22、T23 · 大型 STEP 内存诊断

- 仅分析与本机原型验证。M2 arm64、16 GiB、macOS 26.3、SDK 26.2、Qt 6.12.0、OCCT 7.9.3、0.1.10 Release。未改应用、内测包、样件或 QA 基线。原件在本机只读，诊断程序及匿名记录留在被忽略的 `work/local/step-budget/`，复跑见该目录的 `analysis.md`。
- 通过 MainWindow 复现读取前预算拒绝，加载器调用 0 次。另用独立进程调用原导入器，转换后准备显示时进程内存峰值达 5.34 GiB，诊断保护请求取消。此次未出现系统分配失败的证据。256 MiB 条件仅影响 STEP 会话复用。
- 独立实验提前释放读取会话，按不共边的形状组分批剖分，保留整组拓扑检查和原显示参数。两轮实验遇系统压力中止。后续推迟视口初始化，按压力等级等待恢复或取消，保留显示前预算复核。一次部分预览首帧 196.57 秒，表面点选及前视图换帧成功，至此进程占用峰值约 1.82 GiB。原始边记录缺曲线和局部缺面另有核验，未认定整模完整。各轮条件不同，不能按一次结果推算稳定成功率。
- 原应用执行 `cmake --build --preset release`、`ctest --preset release` 和 `python3 tools/check.py --through M7 --report build/release/M7.json`，无需重编，30/30、50/50 通过。启动见 [RUN](../RUN.md)。临时实验未合入，未做完整回归。QA37 多次打开、关键尺寸、隔离与剖切未测，第二台 Mac 未测。
- 建议下一项 T23，先用合成多壳复合件验证分批剖分与读取会话释放，再校准分阶段预算及保护。最小回归入口 `ctest --preset release -R '^(step_import|import_budget|open_queue)$'`。原 T24、T25 及 Windows W01 待验事项保留。

## 2026-12-24 · T23 / T04 · 改动 A、B 执行方案

- 完成[改动 A](../docs/12-step-memory-plan.md)与[改动 B](../docs/13-navigation-gizmo-plan.md)，入口已加到[开发计划](../docs/06-plan.md)。本轮交付方案和离线交互示意，未修改应用、版本、样件、数值基线或安装包。
- A 延续三项 P0。限定 STEP 读取器生命周期，按拓扑独立组剖分，用阶段预算与压力保护决定准入。首次空窗延迟初始化单列对照。部分预览不能替代 QA37 完整实车验收。
- B 拟用视口右上角圆盘取代被动三轴，沿用 Y 向上的标准相机。点击与工具栏共用标准视图和适应逻辑，拖动保留观察中心与倍率。重合端点错开并保留引线。小视口或关闭时回退原三轴。
- 本机离线合订版保存在忽略目录 `work/local/ab-plans/EasyViewer-AB.html`。演示使用合成几何。离线浏览器检查 7 个起始视图 × 6 个端点、拖动阈值、越界旋转、Esc、键盘、目录和 320 至 1300 像素排版。数学布局另检查 7 个标准与 10,000 个固定种子方向，均通过。
- 原 0.1.10 Release 执行 `cmake --build --preset release` 无需重编，相关小集 7/7、全量 CTest 30/30、M7 数值比较 50/50 通过。启动见 [RUN](../RUN.md)。A、B 原生实现、新策略实车复测、真实输入设备与跨屏、两项联合验收均未测。
- 下一项 T23-A0、T04-B0。先验证早释放基线和屏幕覆盖层，再按两份方案分步实施。保留原 T24、T25 和 Windows W01 的独立未测项。

## 2026-12-24 · T23-A · 大型 STEP 低内存内测

- 0.1.11 候选实现提前退出 STEP 会话、按共用拓扑生成批次及 macOS 分阶段保护。窗口对受保护文档先尝试绘制再替换，失败时恢复原场景。原件只读，未修改几何基线。
- Release 专项 CTest 5/5，原生 stagedDisplay、transactions、memoryGuard、slowOpen、multipleFiles 均通过。首轮系统持续警告 10.23 秒后安全结束。压力正常时，使用普通 MainWindow 入口同机实测首帧 211.97 秒，进程 footprint 峰值 2,060,831,384 字节，RSS 峰值 1,971,322,880 字节。实际点选命中，连续旋转 30 秒 P95 为 21.85 ms。详见本机 work/local/a-run2.jsonl。
- 结果为部分预览。按定义计恢复 7 面、遗漏 27 面。未声称整模可用。随后补充批次密度反馈和独立提交标识，随 B 联测。多机与多样本阈值校准、整车尺寸和完整剖切未测。下一项 T04-B。

## 2026-12-24 · T04-B · 交互坐标轴

- 新增 NavigationGizmo 与 GizmoLayer。视口右上角可点选 X、−X、Y、−Y、Z、−Z，标准视图沿用 D06。盘内左键拖动旋转、Esc 撤回，重合端点错开。截图只留静态方向，固定标注避让。菜单关闭或视口过小时回退右下角三轴。
- 测试发现活动拖动时 Esc 可能先被应用快捷键接收，已由视口优先处理。F01 与 F09 右上角拾取处遇到圆盘时按真实操作平移，仍点原位置并比较原量值。遮挡测试有一轮被原生窗口事件打断，保留原断言后整套重跑。
- 模拟 1× 复现标注截图差异，物理宽度保持 950 像素，Qt 逻辑宽度从 950 到 949。差异 313 像素集中在导航层。对一个像素内的取整差异按实际画布右上角定位，超出时保留各轴实际像素比例。单独 review 逐像素核对恢复帧和保存的 PNG 通过。
- 默认自动化入口为 `bash tools/verify_macos.sh release --gui`、`./build/release/rcv_bench fixtures`，完整命令见 [RUN](../RUN.md)。原方案保留历史目标，未逐项完成的放行条件见后续联测记录。

## 2026-12-24 · T23-A5 / T04-B5 · 联测与 0.1.11 内测包

- 本地授权大装配初次联测在 19.26 秒时因压力停止。最终 Release 连续观察正常压力 20 秒后，重新走普通窗口路径，打开到首帧 95.60 秒。首帧前进程峰值 footprint 2,182,024,648 字节，RSS 2,631,958,528 字节。释放前后占用下降约 652.7 MiB。表面拾取成功，静置 1.3 秒零重绘，六向切换正确，交互轴连续旋转 30 秒，帧间隔 P95 为 18.76 ms，含交互峰值 footprint 2,206,420,472 字节。
- 与 A 一致，展开显示 131 个叶实例、73,990 面、3,825,599 三角形。按定义恢复 7 面、遗漏 27 面。只作部分预览及经校验的局部测量，不计 QA37。原件、个人路径及真实装配图像未写入项目。两次成功样本负载不同，不据此计算提速比。匿名记录保存在本机 `work/local/v0111-report.md`。
- 最终 Debug 和 Release 各 CTest 33/33，M2 至 M7 对应的五次比较 7/7、19/19、34/34、50/50、50/50。原生 2× 两种构建和模拟 1× Release 各通过窗口 28/28、遮挡 5/5 与独立 GLB 核验。记录目录为 `work/local/dev-20261224-095424`、`work/local/release-20261224-095510` 和 `work/local/v0111-1x`。原先 CocoaBridge 的弃用警告仍在。
- F01 和 F09 热开到首帧中位数分别为 31.13、162.11 ms。F09 中键和交互轴各持续旋转 30 秒，P95 为 18.78、18.82 ms。20 轮交替开关后被检查的文档、XDE、显示对象、上下文及驱动计数归零。合成件性能记录 `work/local/v0111-bench.jsonl`。
- [运行说明](../RUN.md) 中的打包命令使用新目录 `build/internal-0.1.11`。复核 54 个 arm64 Mach-O、版本 0.1.11、最低系统 26.0、深度临时签名、173 项 SHA256SUMS 和 ZIP 完整性。独立包启动并打开 F01，窗口显示 1 件及 120.00 × 60.00 × 8.00 mm。保留 0.1.10。临时签名未公证，qtbase 许可正文待补，仅限本机。
- 下一项 T23-A5。按方案压力保护触发后不连续加压。大装配 5 次独立打开加 5 次同窗重载、其他留出模型校准、完整实车已知尺寸与剖切、全部故障注入、睡眠唤醒、实体输入设备、物理 1×、第二台 Mac、Windows 均未完成或未测。

## 2026-12-24 · T23-A6 / T04-B6 前置分析 · 方案 A、B

- macOS 26.3，arm64 M2，16 GiB，SDK 26.2，CMake 4.2.3，Qt 6.12.0，OCCT 7.9.3，Release 0.1.11 工作区。完成[方案 A](../docs/14-step-topology-plan.md)、[方案 B](../docs/15-compact-navigation-plan.md)与[计划索引](../docs/06-plan.md)。应用、包、原件、fixtures 和数值基线未改。
- 本次 142.17 MiB 原件执行 `./build/release/rcv_bench --model "$STEP_FILE"` 约 6.53 秒失败。诊断定位到 STEP 记录校验返回 `InvalidInput`。两条有向边及一个边环成员错引闭壳，集中在重复 12 次的一个零件定义中。另有两条缺曲线边。F01 临时副本分别注入两种错引均拒绝，仅缺曲线时进入部分文档。
- 独立实验只在内存隔离。整实体隔离首帧 62.08 秒，首次旋转结束的联合断言失败，原因未定。复测 60.93 秒且旋转通过。逐面尝试首帧 61.58 秒，点选、六向和 30 秒旋转通过。在受损壳 903 个候选面中，每个实例显示 497 面，另取一个实例复核，仅 343 面通过几何和拓扑检查。只供查看，不能计作 QA37 或推算正式耗时。探针及匿名证据见本机 `work/local/step-gizmo-v2/README.md`。
- 轴示意用合成件验证一万个方向、36 种点击组合、六组正反往返、静止指针、悬停、拖动及 Esc。半尺寸组件按 84 逻辑像素设计。正式应用仍是原布局。新原生交互、截图、跨屏、完整源件已知尺寸和剖切、多轮恢复及第二台 Mac 未测。
- 现版执行 `cmake --build --preset release`，相关 CTest 8/8，全量 `ctest --preset release --output-on-failure` 33/33。新生成的 M7 报告比较 50/50。证据为 `work/local/step-gizmo-v2/release-ctest.log`、`work/local/step-gizmo-v2/M7.json`。启动用 `open build/release/EasyViewer.app`。
- 下一项为 T23-A6 的结构化诊断和 T04-B6 的投影与翻面测试。先跑 `ctest --preset release -R '^(step_import|camera|navigation_gizmo)$' --output-on-failure`。原 T23-A5 的多样本和多次重载另验。

## 2026-12-24 · T23-A6–A9、T04-B6–B8 · 实施与故障复查

- 0.1.12，macOS 26.3，SDK 26.2，Apple Silicon M2 16 GiB，Qt 6.12.0，OCCT 7.9.3，CMake 4.2.3。继续使用 dev / release。全程本机只读原件。原有改动保留，未更改 fixtures、qa/expected.json。
- StepImport 核对源标签、单字段类型和实际引用，复用原单位、外链、几何与压力检查。StepTopologyPlan 收窄可处理语法，按拓扑依赖反查，处理受影响的样式和图层。隔离受损体和单面开壳，按原始有向边连接核对候选裁剪环，重读一次。将来源绑定到转换结果，复核开放片体、显示网格与受影响实例。仅预览，保留部分 GLB 提示及标志。ImportResult、OpenQueue 与窗口传递错误码。
- 本机探针及基准见被忽略的 work/local/v012。首轮新流程 headless 验证读入 620 个通过检查的片体面。原型曾显示 497 面，其中 154 面未通过后验检查。新版在送入转换前先排除边界不连续的候选，转换及网格结果随输入变化。首个窗口实测 prod-1.jsonl 首帧 69.03 秒，旋转 30 秒 P95 为 22.35 ms。
- cold-1、prod-2、reload-1 分别于 23.71、25.56、33.49 秒触发压力保护。减少重读输入副本，回收已释放的分配器页。OCCT 转换进度回调可在工作线程暂停，累计等待上限 30 秒，活跃且无法暂停的持续警告、严重压力及硬预算仍触发保护。内容摘要、策略版本、保护模式与恢复选项相同时可复用只读快照，重载保留缺失标记和禁测权限。合成件检查同内容复用、策略切换拒绝、变更重读、取消及部分 GLB 回读。
- final-1.jsonl 的原件初次打开和旋转完成后，在同窗重载期间发生 EXC_BAD_ACCESS。系统栈位于 Viewport::render → OpenGl_View::Redraw → NSOpenGLContext flushBuffer。撤销同一 NSView 上替换图形上下文的做法，改为在原上下文离屏试绘，成功才移除旧对象。增加连续八次受保护换模和失败保留测试。stagedDisplay、stepBoundaryPreview、gizmoNavigation 通过，见 b6-gui.log。
- NavigationGizmo、GizmoLayer、PinLayer、Viewport 统一到直径 84 的真实投影，按深度绘制和命中，不避让。负向仅当前悬停显示文字。正对圆心翻面，拖动与点击分离，快速二次按下先同步新帧。覆盖 36 组切换、六组往返、静止指针、双击、Esc、隐藏、剖切与 PNG 静态画面。

## 2026-12-24 · T23-A10、T04-B9 · 原件和版本回归

- 使用 Release 的原生主窗口与视口加载本机授权 STEP。先执行 `./build/release/rcv_bench --model "$STEP_FILE" --repeat`，再分别以新进程执行四次 `./build/release/rcv_bench --model "$STEP_FILE" --open-only`。本地匿名记录在 work/local/v012 的 native.jsonl 和 cold-final-2 至 cold-final-5.jsonl，复核脚本 check-runs.py。文件只读，前后大小、文件号和修改时间一致。
- 5 次独立解析首帧 67.046、66.642、67.141、69.880、68.957 秒，中位数 67.141 秒。首帧前峰值 footprint 1.64–1.74 GiB，RSS 1.69–1.95 GiB。每次均 180 批，表面点选成功。独立进程不复用几何，未清系统文件缓存。另在第一进程同窗重载 5 次，复用标记均为真，1070.57–1092.90 ms，中位数 1077.45 ms。末次重新点选成功，未复现早期重载崩溃。
- 3 处闭壳错引、2 条缺曲线边，直接涉及 5 面，隔离 1 个实体、2 个开壳。903 个候选面排除 283 个，保留 620 个开放曲面。另重试恢复 6 面，排除 27 面。实例缺失标记 14 个。每次显示 363 个定义、582 个叶实例、69,898 个展开面和 3,691,916 个三角形。预览不完整且不可测量、不可剖切。首轮交互实测六向及六组翻面、隔离与恢复，静置 1.3 秒零重绘，交互轴 30 秒有效帧间隔 1,797 个，P95 19.04 ms，最长 33.55 ms。
- 首轮两种构建的全量测试见 work/local/v012 下 release.log、dev.log 及 1x。F09 独立基准曾报 rotation redraw timeout，原日志未能区分窗口失焦、视口失败和重绘超时。基准增加按下前 100 ms 稳定期、输入中断计数和失败原因，保持 30 秒采样与原断言。原记录 fixtures.jsonl 保留。另在 1× 截图发现负端圆环局部断开，为 0.75 逻辑像素宽的环加 1.35 物理像素下限，外半径和点选区域不变。补充底视截图四边和中心检查。
- 最终两种构建各执行 `bash tools/verify_macos.sh release --gui` 或 `bash tools/verify_macos.sh dev --gui`。Release 记录 work/local/release-20261224-111243，Debug 记录 work/local/dev-20261224-111540。九个样件散列正常，CTest 各 33/33，M2、M3、M4、M6、M7 各 7/7、19/19、34/34、50/50、50/50。原生 2× 和 Release 模拟 1× 均通过窗口 29/29、遮挡 5/5 及独立 F02 GLB 核对。两屏 45 次投影悬停点选的最大回差为 0.50、1.00 逻辑像素。额外检查模拟 1× 底视 PNG，圆环已闭合。构建有既有 AppKit OpenGL 弃用警告，配置提示可选 Vulkan 头文件未找到。
- 中途 Debug 的 work/local/dev-20261224-111330 在延迟悬停等待 1 秒后未命中。最初记录不足以判定原因。tests/occlusion.cpp 的事件观察补入 FocusOut、Hide 和 Qt 转发的非自发失活，和视口取消条件同步。保留原 1 秒上限、3 次输入上限和命中断言。全量重跑后两种构建各额外跑 5 轮 rcv_occlusion_tests，另加模拟 1× 一轮，11 轮均为 5/5。见 work/local/v012/final。
- `./build/release/rcv_bench fixtures` 复测成功。F01、F09 热开各 5 次，首帧中位数 32.25、158.59 ms。F09 中键、交互轴旋转各 30 秒和 1,800 个有效帧间隔，P95 18.81、19.06 ms，无超过 100 ms 的间隔。20 轮开关后逐轮检查窗口、控件、文档、XDE 持有者、显示对象、上下文和驱动计数均为零。原始记录 work/local/v012/final/fixtures.jsonl。
- 最终应用另做两轮原件复核。work/local/v012/final/native.jsonl 首帧 66.95 秒，实际点选、六向翻面、隔离及恢复正常。旋转场景不变，538 个采样间隔中只有 537 个相机变化，基准报错停止，原因未定。仅在 tests/bench.cpp 补充未变化时逐帧输入事件与间隔记录，未放松判定。confirm-2.jsonl 首帧 179.17 秒，读取 12.18、转换 65.92、提取 40.47、网格 53.94、提交 5.99 秒，压力等待 0。未确认变慢原因，独立列出。静置 1.3 秒重绘 1 次，六向翻面及隔离恢复通过。期间曾进行 1 秒调用栈采样，看到 OpenGl_View::Redraw。30 秒间隔 1,791/1,791 均有相机变化，P95 19.00 ms，最大 36.30 ms。另 5 次重载复用成功，中位数 1.09 秒，点选通过。compare.py 核对两轮模型统计、限制和缺失一致。
- T24 本机打包。用 `cmake --build --preset release` 构建，按 RUN.md 的 package_macos.sh 命令将目录指定为 build/internal-0.1.12。启动用 `open build/internal-0.1.12/EasyViewer.app`。版本 0.1.12，54 个 arm64 Mach-O、17 个依赖组件，本机 ad hoc 深度严格签名通过。build/EasyViewer-0.1.12-macOS-arm64.zip 的 SHA-256 为 `1b1c5b23943607d4df1155c5f1afa091820d33a7cca69996df922c52f25afdd4`，同目录有 .sha256。原包及解压副本各通过 173/173 项文件校验和深度签名，ZIP 完整性通过。见 work/local/v012/{package,sign,sums,archive}.log。
- 独立应用启动 F01，核对 1 件，120.00 × 60.00 × 8.00 mm。用 ⌘5 进入俯视，实点圆心确认底视，再点回俯视，⌘7 恢复等轴测。原件实测使用链接生产窗口及导入代码的 rcv_bench，独立包启动检查用合成件。两种构建增量检查无待编译目标。未改动原件、fixtures 和 qa，无提交或外发，旧包保留。
- 未测及后续。T23-A5 用独立留出装配核验覆盖、耗时波动和交互中断，完整重导件的已知尺寸与剖切另验，QA37 未通过完整验收。T24 待无开发环境第二台 Mac，T25 待实体输入、物理 1×、睡眠唤醒与发布条件复核，Windows W01 实机未测。qtbase 许可正文待补，未做 Developer ID 签名及公证，仅供本机内测。

## 2026-12-24 · T24 · 仅保留 EasyViewer 0.1.12

- 按 D07、D19 将 0.1.10、0.1.11 旧包、旧源码压缩包、重复解压副本、旧回归输出及临时编译产物移入废纸篓，合计约 520 MiB，未清空。保留同版 dev、release、独立应用、ZIP 与校验文件。启动用 `open build/internal-0.1.12/EasyViewer.app`。
- 当前验收记录保留在 `work/local/dev-20261224-111540`、`work/local/release-20261224-111243` 和 `work/local/v012`。保留模型、测试与诊断源码、Showcase 拍摄工具、设计资料和说明文档。早期记录及方案中指向已清理的日志、截图和探针输出的路径已失效。
- 清理后重跑 dev 和 release 的构建及 CTest，均无需重编，各 33/33。两套 M2、M3、M4、M6、M7 数值比较均为 7/7、19/19、34/34、50/50、50/50。九个样件散列、独立包 173 项校验、深度严格签名、ZIP 散列及完整性通过。本轮 GUI 和跨机未测。下一项 T23-A5。

## 2026-12-24　0.1.13　STEP 局部精测和加载优化

- T23-C1–C3。读入期记录源边、点、面和实体的传输对应关系。在拆分实体、应用实例位置后逐个生成许可集合，排除恢复片体及相关边点。无法核验时保留预览。同步限制拾取、吸附、辅助构造、精确包围盒和后台计算。装配树、底栏及诊断说明范围。针对错引、混合实例、仅片体、缺曲线及跨实例固定标注增补检查。
- T22-D10。帮助菜单显示首帧、内容核验、读取、转换、追溯、装配、网格、缓存和显示提交。展开查看进程 CPU、实际批次和最耗时的 8 个定义。基准每秒记录进程占用、系统压力、前台状态、系统交换使用量和热状态，不记录源文件信息和量值。
- T23-D3。文件菜单管理本机缓存，查看数量、名称、时间、大小及总量，支持开关、多选删除和清空。按内容、软件格式、内核、架构与恢复策略匹配。原子提交并核验摘要，保留原始 B-Rep、三角形、实例、样式、缺失及测量许可。读取异常重新导入，写入失败不丢失有效文档。
- T23-D4。串行队列与独占文档不变。检查和剖分可在局部 oneTBB 任务区内提速。根据样本、工作量、余量和压力动态分档。正常压力恢复后逐步提高上限。转换期间遇到内存警告时，暂停会持续占有源图。只允许已开始的串行转换在充足余量、连续采样、额外增量和时限约束下收尾。严重压力、占用越界及无法评估时仍停止。
- T23-D5。合并单位和可选特征检查。缺失相应实体时跳过高阶装配实例关系、样式和附加形状处理。未识别类型保持完整处理。保留曲面参数曲线、边界修复、单位和公差规则。单独统计内核 Transfer、追溯与释放耗时。

### 0.1.13　原件和性能核验

- 仅使用本机获准的约 142.17 MiB STEP，不记录路径、名称、图形或尺寸。测试前后大小和修改时间一致。实际读取、缓存命中与同窗重载均显示 582 个叶、69,898 个展开面、3,691,916 个三角形，恢复及缺失计数不变。495 个叶可完整测量，75 个局部可测，12 个仅预览。各抽查 75 条允许的直边和 75 条受限边，并检查圆直径、完整选中范围、预览顶点及整模限制。真实视口点选直边，工具栏读数与端点距离一致。
- T22-D10 记录位于受忽略的 work/local/v013。finalcold 为带写盘的独立进程，首帧 61.65 秒，含原文件读取与校验 12.04 秒、转换阶段 35.95 秒、装配与拓扑 5.25 秒、网格 5.89 秒、缓存写入 1.07 秒和显示提交 1.17 秒。内核转换 34.93 秒，追溯 0.40 秒，测量授权 0.18 秒。首帧前 footprint 峰值约 1.80 GiB，首帧采到系统警告。未出现压力等待。
- hit1 至 hit5 独立进程读盘均命中，中位首帧 2.40 秒，范围 2.32–2.42 秒。repeat 同窗重载 5 次中位 0.97 秒，权限与逐实例抽测一致。静置 1.3 秒零重绘，六组轴向翻面、隔离恢复、连续 30 秒旋转通过，P95 为 19.02 ms。每份缓存约 162.04 MiB。两份专用临时缓存已经删除，未清理用户的应用缓存。
- 关闭磁盘缓存的开发对照 limit1a、limit2b、limit4a 均在前台且无等待。各档单次首帧为 69.43、63.03、60.45 秒。内核约 34.8 秒，拓扑为 8.11、5.93、4.93 秒，网格为 11.84、7.54、5.93 秒。主要收益来自检查和剖分。D5 减少了不适用的转换分支，尚未证实内核调用提速。OCCT 并行循环在两种构建下实测峰值分别为 1、2、4。
- 早期两轮旧版和三轮开发版在 39.67–67.07 秒间触发资源限制。采样显示警告期间暂停保留源图，30 秒内 CPU 时间几乎不变。引入限额收尾及压力升级单测，未对实机强制造压。开发版本 limit2a 首帧 139.06 秒，初始压力等待 25.09 秒，窗口进入后台后拓扑、网格和显示提交耗时分别为 27.70、29.65、6.34 秒。进程忙于计算，热状态及系统交换用量无明显变化。随后声明 macOS 用户活动并补充遮挡采样。此前 179.17 秒样本证据不足，两轮均不能认定为同一原因或已消除。

### 0.1.13　构建和回归

- 本机 Apple M2，arm64，macOS 26.3，SDK 26.2，Qt 6.12、OCCT 7.9.3，CMake 在两套预设均检测到 oneTBB。重复运行 bash tools/verify_macos.sh release --gui 和 bash tools/verify_macos.sh dev --gui 即可复核。两套均保留已有的 AppKit OpenGL 弃用警告。无兼容并行后端的辅助构建在三个上限下均观察到 1 线程。
- work/local/release-20261224-121245 和 work/local/dev-20261224-121837。两套 CTest 各 35/35，样件散列 9/9，M2、M3、M4、M6、M7 数值分别为 7/7、19/19、34/34、50/50、50/50，遮挡 5/5、原生窗口 31/31、F02 GLB 独立回读通过。work/local/v013/1x 记录模拟单倍屏下相同的遮挡、窗口及回读结果。测试包含缓存数量和大小、关闭与重新启用、取消、指定删除、清空以及保留源件和既有窗口。
- 合成安装板 F01 和 400 件阵列 F09 各 5 次热开，首帧中位数为 32.08 和 134.19 ms。F09 中键及交互轴各旋转 30 秒，帧间隔 P95 为 21.08 和 18.38 ms，均未超过 100 ms。20 轮开关后受检文档、XDE 持有者、显示对象、窗口、上下文及驱动计数均归零。

### 0.1.13　T24 独立内测副本

- 本机独立应用 `build/internal-0.1.13/EasyViewer.app`。启动用 `open build/internal-0.1.13/EasyViewer.app`。开发版构建和原生回归见 RUN.md。ZIP 与校验文件在 build 下。ZIP SHA-256 为 `7351a4c6b98c847f6c7424fed2f8f8c022a7b17f1a16dee961414b14b26be907`。
- 54 个 arm64 Mach-O 通过依赖检查和 ad hoc 深度严格签名验证。独立副本和解压回读各通过 173 项散列校验，压缩包完整性检查通过。原件实测使用链接相同生产模块的 Release 原生基准。独立包未在第二台 Mac 启动验证。qtbase 的许可正文尚缺，未做正式分发签名、公证或外发。
- 自动审批拒绝了批量移至废纸篓的操作，本次任务未明确授权移除既有包和临时构建。保留 build/internal-0.1.12 及原 ZIP、校验文件、build/check-c、build/check-d3、build/check-d4 及 work/local/v013/unzip。这些与本次已清理的专用 STEP 临时缓存是不同目录。
- 下一项 T23-A5 用其他获准的装配验证并行阈值、内存压力与性能分布，重点检查耗时占比最高的内核传输。完整重导源件、QA37 完整整车、实体外设、物理单倍屏、睡眠唤醒、Windows W01、T24 跨机和 T25 正式发布条件仍未测或未满足。原始 fixtures 与 qa 未改，未提交或推送。

## 2026-12-24 · 0.1.14 · T23-E1、E2　统一模型缓存

- 旧路径在初次打开 X_T 及切换单位时分别进入 importXt，绕过 STEP 会话缓存。现由串行导入队列共享 SessionImporter，以内容、运行库、架构、格式和 X_T 源单位寻址。每次要求原文件可读。保留 0.1.13 的 STEP 键与二进制布局。X_T 使用 .evxt，恢复时核对格式、单位、层级、拓扑、许可集合、解析支撑面和显示计数。
- 统一「管理模型缓存」及「模型加载统计」。自定义目录使用本地 EasyViewerCache 子目录；未连接的磁盘不重建父目录。默认 2048 MiB，可设 1–262144 MiB，最多 256 项。超额时优先淘汰早期条目，设置变更涉及移除时先确认。切换目录、调整容量和清理时使旧任务失效。开关沿用原设置，缓存未加密。
- 本机 Apple M2、arm64、macOS 26.3、SDK 26.2、Qt 6.12.0、OCCT 7.9.3、oneTBB。先执行 step_cache、stepCacheManagement 和 xtUnits 专项检查，复核两种格式混合列表、打开目录 URL 与缩容取消和确认。旧版 Release 基准使用 F02 与临时目录写入，新版独立进程通过 --check-hit 核实磁盘命中与包围盒有效。记录位于 work/local/v014。
- bash tools/verify_macos.sh release --gui 和 bash tools/verify_macos.sh dev --gui 分别记录于 work/local/release-20261224-131104、work/local/dev-20261224-131137。各 CTest 35/35，原生窗口 31/31，遮挡 5/5，F02 GLB 独立回读通过。样件散列 9/9，M2、M3、M4、M6、M7 分别 7/7、19/19、34/34、50/50、50/50。保留既有 AppKit OpenGL 弃用提示。

### 0.1.14　T24 独立包及历史清理

- 新包 `build/internal-0.1.14/EasyViewer.app`，用 `open build/internal-0.1.14/EasyViewer.app` 启动。按 RUN.md 打包，检查 54 个 arm64 Mach-O 和 17 项依赖，最低系统 macOS 26.0。原包与解压副本均通过深度严格签名校验和 173/173 文件校验。ZIP SHA-256 为 `5ba69b355b28921e2f5134a8ba111e50de1e1feab59ff9dfde20541a51e9d43c`。
- 核对独立程序和 CMake 版本后，按 D07、D25 将两套旧应用及 ZIP 和校验文件、三个旧辅助构建、四份旧回归目录、0.1.10 至 0.1.13 的版本专用测试文件、本次兼容性临时缓存与解压副本共 19 项移入废纸篓，约 756 MiB，未清空。旧记录中的相应路径已失效。保留测试源码、诊断与设计资料、原始模型、fixtures、qa 和应用的用户缓存。清理后 dev、release 无需重编，CTest 各 35/35，五份数值报告分别复核通过。独立包 173 项、签名、ZIP 散列及完整性复核通过。
- 独立包本机空启动，通过 macOS 辅助功能点击「文件 → 管理模型缓存…」，检查更改、恢复默认和应用容量控件，点击「打开」后核对 Finder 实际目录与默认缓存路径一致，再点击按钮组中的「关闭」。未改用户偏好和模型缓存。
- 未测真实大型供应商 X_T 缓存性能及其他布局、外接盘物理拔插、完整整车、第二台 Mac 和 Windows W01。下一项 T23-A5 用更多获准装配复核加载、测量和内存占用。仍需 T24 跨机与 T25 正式发布评审。仅本机 ad hoc 签名，未公证，qtbase 许可正文待补，未提交、推送或外发。

## 2026-12-24 · D26 · 1.0.0 本机归档、T24–T25 与 W01 准备

- 以 `d463beb`（0.1.10）为交接基线。只读核对时远端 main 与本地 HEAD 相同，远端无标签。整理前 48 个修改和 25 个新文件，均应保留。版本与交接整理后共 51 个修改、28 个新增。未修改 fixtures 和 qa。没有提交、打标签、推送、上传或公证。
- 按当时的[发布步骤](../docs/08-release.md)在独立目录 `build/v1-release` 从头构建 arm64 Release。Apple M2、macOS 26.3、SDK 26.2、Apple Clang 17、CMake 4.2.3、Qt 6.12.0、OCCT 7.9.3、oneTBB。保留 CocoaBridge 旧 OpenGL 属性警告。9 份输入散列通过，专项 5/5、完整 CTest 35/35、M2/M3/M4/M6/M7 各 7/7、19/19、34/34、50/50、50/50。原生窗口 31/31、遮挡 5/5，无跳过，F02 独立 GLB 回读通过。
- `bash tools/archive_macos.sh build/v1-release` 生成 `build/internal-1.0.0/EasyViewer.app` 和 `build/EasyViewer-1.0.0-macOS-arm64-internal.zip`。最低系统 26.0，54 个 arm64 Mach-O，17 项组件。本机临时签名和解压后深度校验通过，内外两份清单各 173 项通过。ZIP SHA-256 为 `55b05fe06343805d0b54080989027dfc2c522d0374ac4b73c2f0521b93bade22`。空启动解压应用，方向测试块由等轴测切至俯视，核对状态后关闭。
- 首次脚本在校验完成后的路径提示处因 Bash 将相邻中文标点解析进变量名而报错。改用明确的变量边界，增加可选独立输出目录，在 `build/v1-release/verify-archive` 重新完整运行通过，未覆盖首份归档。另修复同类的重名提示，复跑原参数会明确拒绝覆盖，首份 ZIP 散列未变。
- Windows 清单见 [16](../docs/16-windows-upgrade.md)。本地交接文件在 `build/handoff-1.0.0`。新增保护覆盖模型缓存、缓存控制文件及仓库根目录的 EasyViewer 交付产物。未忽略新增源码、测试和设计文档，既有 build、work/local 和图标生成物继续忽略。
- 将补丁应用到独立的 d463beb 基线副本，对比源码 ZIP 解压结果，224 个文件内容逐一相同。qa/acceptance.csv 在工作区为 CRLF，交接包使用 Git 原有 LF，未更改工作区文件。两套副本中分别运行 tools/check.py 的输入检查通过。
- Windows W01–W04、第二台 Mac、完整整车、真实压力及多样本性能和本轮 Debug 未测。当前无可用签名身份，qtbase 许可正文、依赖分发复核、Developer ID、公证和 T24/T25 正式验收待补。Windows 先做 W01，Mac 下一项 T23-A5。

## 2026-12-24 · D27 · v1.0.0 双平台发布

- 维护者完成 Windows 编译并授权公开发布。沿用 1.0.0 交接源码，发布附件在本机 build/publish-v1.0.0，独立于 Git 工作树中的源码。Windows ZIP 原样保留，检查 PE x64、版本资源 1.0.0、压缩完整性和 206/206 文件校验。包内附 Qt 插件、OCCT 资源和 VC++ 运行库。未在本机执行 Windows 程序，未独立核实 Windows 编译所用源码或 W01–W04 回归。
- Mac 再次构建无需重编。CTest 35/35，M2、M3、M4、M6、M7 各 7/7、19/19、34/34、50/50、50/50。应用沿用 D26 已做实窗测试的副本，另建 ZIP，排除部署日志，补入同版 Qt 随附 LGPLv3、GPLv3 文本和使用说明。解压核对 172/172，应用与 D26 完整目录比对一致，54 个 arm64 Mach-O、临时签名通过审计。
- Windows ZIP SHA-256 为 4bce6c782e976883c69782703645b1256b1f7b7cbf3b0f97b078116dffba6623，macOS ZIP 为 1a403af0f0d25e21be8ff1788420b394ad35270062bd6c8ccd0a80cd0e01e61d。公开附件另附 SHA256SUMS。
- 按维护者决定保留受限项。Windows 主程序无签名，Mac 未做 Developer ID 签名和公证。第三方分发材料及源码提供方式仍待完整复核。第二台 Mac、真实整车、跨机交互未测。后续 W02、T23-A5、T24 和 T25。

### 2026-12-24 · T24 本地旧版清理

- 本地 HEAD 与标签 `v1.0.0` 一致。按 D07 和用户确认，将 0.1.14 的 ZIP、校验文件、三个构建与内测目录、三个版本专用测试目录，以及十项同版暂存、下载和交接副本移至废纸篓，未清空。两轮合计 18 项，按 `du -sk build work/local` 计算，工程占用减少约 1.28 GiB。旧记录中相应路径已失效。
- 保留 1.0.0 的 `build/v1-release`、`build/internal-1.0.0`、`build/publish-v1.0.0`、Mac 内测及 Windows 交接 ZIP 和校验文件。工程中两份 EasyViewer.app 均为 1.0.0。源码、设计资料、原始样件、QA 基线和 Git 历史未变。
- `build/v1-release` 无需重编，CTest 35/35，M2、M3、M4、M6、M7 分别通过 7/7、19/19、34/34、50/50、50/50。9 份样件散列、1.0.0 独立应用深度签名、173 项文件校验和双平台发布 ZIP 散列及完整性通过。启动用 `open build/internal-1.0.0/EasyViewer.app`。本轮手动交互、Windows 实机未测。

## 2026-12-24 · T23-F1、T22-F2、T23-F4 · 自适应首次导入

- 本轮保留 1.0.0 版本号、旧版构建和既有工作区改动。新增共享调度及 macOS 采样，Windows 专属实现留在 [17 交接](../docs/17-windows-adaptive-import.md)。独立目录 `build/f-release`。使用 Release 预设及本机 Qt 6.12.0、OCCT 7.9.3、oneTBB、arm64、SDK 26.2。启动入口 `open build/f-release/EasyViewer.app`。未提交、发布或改动验收基线。
- F1 保留单文档串行解析。用 Mach 各核计数与进程 CPU 时间增量估计其他任务占用，结合活跃逻辑核、负载、内存、压力和任务规模选取整数并发上限。未知信号时保守串行。STEP 的检查与剖分逐批调整，X_T 只在工作边界改变并发。环境变量只能降低上限。单批内不更改全局线程池，不强杀线程。
- F2 在“帮助 → 模型加载统计…”和 `rcv_bench --model` 补充 STEP 批次上限分布、X_T 分阶段耗时、重试与挽回、慢定义、预算采样、实际并发峰值以及首次拾取和精确测量计算。窗口统计随场景重置，不持久化。基准入口和计时含义见 [RUN](../RUN.md)。
- F4.1 预先验证装配与位姿，按拓扑和曲面特征排序。小任务合批，重任务只按面切分，按原始顺序合并并保留测量权限、颜色与层级。按展开量核算三角形、权限及颜色占用。复用局部曲线投影器，源顶点候选排序后仍做原三维距离核验。保留前后有效性检查和整面重试。失败和取消时等待当前任务结束并丢弃结果。
- F4.2 混合 X_T 在装配时使用保守显示范围，选中完整实例后从原始几何求精确包围盒。同一文档复用最近一次成功的同范围精确计算，显示估算单列。完整模型仍在状态栏显示精确尺寸。F4.3 大量小叶也启用按需拾取，空间索引仅筛选候选。保留独立显示对象和测量遮挡判定。稠密场景回退顺序遍历，无效范围保留候选。
- 最终策略在 macOS 能识别多种性能级别时，短时同步拓扑检查另以上报的性能核数为上限，网格和 X_T 仍可用其余逻辑核，不设亲和性。oneTBB 真实循环及预算模拟均通过。普通沙盒无法取得压力时按设计回退为串行，完整采样和窗口测试在正常本机权限下运行。
- 完整 Release 构建复核，仅保留 CocoaBridge 原有 OpenGL 属性弃用警告。9 份输入散列通过。专项后重跑 CTest 35/35，数值报告 M2、M3、M4、M6、M7 分别 7/7、19/19、34/34、50/50、50/50。原生窗口 33/33、遮挡 5/5，均无跳过。额外覆盖大叶场景、无效盒兜底、顺序合并、错误回传、取消、不同源单位、精测范围复用与估算隔离、加载统计弹窗、GLB 回读。
- 已授权的两份真实大装配仅在本机测试。X_T 交错复测两对独立进程，首帧明显缩短。串行与自适应读取逐对象核对拓扑、世界顶点、权限和可测边长通过。隔离临时缓存测试跨进程命中，真实拾取和测量一致。早期 STEP 一轮内存警告持续，等待达到保护上限后按预期停止，未将其计入成功首帧。压力正常后独立重测，局部测量和拒测回归通过，串行 Transfer 仍占主要耗时。
- 本阶段未测 Windows 实机和专属代码、第二台 Mac、更多格式布局与完整手工验收。仅为本地开发构建，未制作新分发包，未执行签名公证或外发。

## 2026-12-25 · D28 · T24 / T25 · 原版 OCCT 与 v1.0.1

- 用户决定停止定制 OCCT。已撤下原有实验入口、补丁接入、专用统计和相关测试文档。原版 SDK 的缓存键保持不变。继续使用应用层的动态并行、内存预算、显示和拾取改进，保留 `rcv_step_equivalence`。今后遵循 [AGENTS.md](../AGENTS.md) 的 D28。
- 在空的 `build/release` 目录中配置 Release，启用 `-DRCV_GUI_TESTS=ON`。Apple M2、macOS 26.3、SDK 26.2、Clang 17、Qt 6.12.0、OCCT 7.9.3、oneTBB 2023.1.0。旧实验 SDK 的配置和打包均已验证会被拒绝。只有 CocoaBridge 原有的 OpenGL 属性弃用警告。
- 导入与精测专项 5/5。非交互 CTest 36/36，原生窗口 33/33、遮挡恢复 5/5，界面两个入口均通过。核对 9 份样件散列，M2/M3/M4/M6/M7 分别通过 7/7、19/19、34/34、50/50、50/50，F02 GLB 独立回读通过。五份有效 STEP 与原版基准快照一致。每次均从原版安装加载 25 个 OCCT 动态库。
- T24 通过 `bash tools/archive_macos.sh --release` 生成 `EasyViewer-1.0.1-macOS-arm64.zip`。ZIP 为 46,366,509 字节，SHA-256 为 `2e407846945ba256e298d8a8bf363156d1a48ddb0951cb2fe196e651af1a0eb1`。解压校验 174/174，54 个 arm64 Mach-O，17 项组件均附许可文件。26 个 OCCT 库的 UUID 均与原版安装一致。最低 macOS 26.0，ad hoc 深度签名验证通过。
- 使用包内运行库回归时，首次 37/38。最小化后等待窗口重新显示在 `tests/gui.cpp:262` 超时，原因未确定。未改代码或超时阈值，`rcv_gui_tests nativeView` 连续复测两次通过，同环境完整复测 38/38。加载记录确认 26 个 OCCT 库、QtCore 和 Cocoa 插件都来自独立应用。测试用无界面插件仅在本机补充，未随包分发。
- 按 D07 在新包核验后将旧构建、旧 SDK、内测及交接包、过期实测报告与三份专项文档移至废纸篓。退役的 23 个专项源文件已逐一核对并在被忽略的 `work/local/` 内单独备份，不参与构建或交付。保留原始样件、QA 基线、用户缓存和项目外的 Windows 原始资料。
- 清理后 `cmake --build --preset release` 无需重编，`ctest --test-dir build/release -V` 38/38，五阶段数值、GLB、签名和校验清单再次通过。直接启动独立应用打开合成 F02 GLB，检查三件装配、160.00 × 100.00 × 28.00 mm 网格外形、切换前视和窗口恢复，正常退出。本机记录位于 `work/local/release-1.0.1-reHV712p/`。
- 本轮未做 Developer ID 签名、公证或完整人工验收。第二台 Mac、真实整车和 Windows 1.0.1 成品未测。未提交、打标签、推送或创建 Release。下一项 W04 / T25，收到 Windows 实包后复核原版内核、运行库、签名及所用源码，补齐两端校验清单。

## 2026-12-25 · W04 / T25 · v1.0.1 双平台成品核对

- Windows 原始 ZIP 为 32,261,825 字节，SHA-256 为 `5310cfdd52aafc66dba74acde1e834f248f44bb7f7220035aca1fe2d090f42d1`，与维护者提供的校验文件一致。CRC、路径及包内清单 169/169 通过。47 个 PE 均为 x64，主程序文件和产品版本均为 1.0.1.0，未嵌入签名。QtCore 6.12.0、Qt Windows 插件、VC++ 运行库、106 项 OCCT 资源及 14 项许可材料在包内。26 个 OCCT DLL 均报告 7.9.3.0，组件清单声明使用原版，未检出旧实验标记。仅静态核对，未在本机执行 Windows 程序，不能据此证明完整源码一致。
- Mac ZIP 重新解压后核对 174/174、12 条库链接、54 个 arm64 Mach-O、临时签名和原版安装的 26 个 OCCT 库 UUID。构建无需重编，非交互回归 36/36，五阶段数值通过。两端 ZIP 保留原字节。合并清单核对入口为 `(cd build/publish-v1.0.1 && shasum -a 256 -c SHA256SUMS)`。本机静态检查记录在 `work/local/publish-101-93HHg3vf/`。
- 成品中有 `GetSystemTimes`、`CreateMemoryResourceNotification`、`QueryMemoryResourceNotification` 等系统导入，以及 `EASYVIEWER_DISABLE_CACHE`、`EASYVIEWER_BUDGET_TRACE` 字符串。本机非 Mac 的 `systemImportCpu()` 仍返回空样本，Windows 的 `systemPressure()` 返回未知，上述开关也未接入。维护者决定提供 Windows 对应源码或补丁，合并核对后再发布。若涉及共享路径，重跑相关测试并复核是否需要重新打包。当前未提交、未推送、未打标签、未创建 Release。

## 2026-12-25 · W04 / T25 · v1.0.1 源码合并与双平台定稿

- 核验 Windows 源码交接清单 272/272，成品散列与交接记录一致。合并 CPU 负载、内存压力、缓存与预算开关、打包和验收工具。按 D28 排除已退役的内核实验、专项测试和交接资料。比对 90 个生产源文件、6 个资源和 35 个保留的测试文件。对有差异的 4 个生产文件和 1 个基准程序核对原版 Windows 条件分支，预处理后的有效内容一致。此项比对未使用 Windows 编译器。
- Windows 保留原始 ZIP，包内清单 169/169 和平台导入项复核通过。SHA-256 为 `5310cfdd52aafc66dba74acde1e834f248f44bb7f7220035aca1fe2d090f42d1`。39 项非图形、2 项图形测试和 50 项数值检查通过来自 [Windows 构建端记录](../release/Windows测试摘要.md)。本机未执行 Windows 构建或程序。
- Mac 在独立目录重新编译。Debug 非图形测试 39/39，Release 41/41。重新打包后，使用包内 Qt、Cocoa 插件和原版 OCCT 运行库重跑 41/41，原生视口 33/33、遮挡 5/5，无跳过。M2、M3、M4、M6、M7 分别为 7/7、19/19、34/34、50/50、50/50。F02 导出 GLB 独立检查通过，5 个公开 STEP 样件的结果与合并前一致。
- Mac 最终 ZIP 的 SHA-256 为 `02d977cb44d1b5853c5acdf299fd8616a00976a995eb351e71092920a72c3c04`，取代合并前的候选包。包内清单 174/174，54 个 arm64 Mach-O、26 个原版 OCCT 库及临时签名核对通过。两端合并校验入口为 `(cd build/publish-v1.0.1 && shasum -a 256 -c SHA256SUMS)`。
- W04 / T25 后续为 Windows 干净机、第二台 Mac 和完整人工验收，均未测。Windows 主程序未签名。Mac 未使用 Developer ID 签名，未公证。

## 2026-12-25 · T23-G · 大型 STEP 渐进显示

- G1。在独立 `build/progressive` 目录使用 Release、Qt 6.12.0、原版 OCCT 7.9.3 与 oneTBB 构建。按批次和定义分离首次剖分与逐面重试用时，记录二次尝试和最终排除数。新增统计均为网格阶段子项。入口为帮助菜单加载统计及 `rcv_bench --model "$STEP_FILE" --verify-local --open-only`。STEP 导入测试通过。
- 本机获准样件仅在本地只读复测。两次原始基线为 85.52、84.11 秒。只加统计后首帧 85.45 秒，首轮剖分合计 3.70 秒，6,082 面重试合计 37.73 秒，最慢定义首轮 45 毫秒，6,027 面重试 37.49 秒。按定义共排除 100 面。原始记录中另有 4 条边缺曲线，不能把两类数量等同。492 个完整可测、89 个局部可测显示对象，真实点选与边长核对通过。以上为单机无应用缓存实测，未清系统文件缓存。
- G2。后台串行收集装配，独立零件按面数调度，跨定义共享面或边时保持原序。逐面重试前提交已有图形，重试期间约每 1.5 秒检查是否有新面。最终按源装配顺序计算显示、告警和权限，未修改 OCCT 的剖分和重试参数。入口为 `step_preview` 与 `step_import`。
- G3。每次打开只保留最新一批可显示的独立数据。主线程增量更新临时视图，补面期间保留最多 4096 个轮廓实例，隔离或隐藏时清除跨来源的旧轮廓。用户调整的相机保留至正式提交。入口为 `preview_view`。
- G4。可展开预览树查看准备状态。着色后在树中点击待处理分支，优先级在下一个可调度的定义生效。按实例路径传递隐藏与隔离，正式拆分子实体继承可见性。轮廓与着色的行号没有可靠映射，切换时仅保留搜索内容。入口为 `visibility` 及原生 `progressiveAssembly`、`progressiveStep`、`progressiveSecondWindow`。
- G5。预览期间禁用视口拾取、测量、辅助输入、剖切、截图和导出。正式提交后根据原始几何及权限开放。未把加载中的三角网格当作精确几何，旧窗口的正式模型仍可操作。取消和显示预算失败可恢复原场景。入口为 `occlusion`、`preview_view` 和原生 `progressiveStep`。
- G6。同一 STEP 读取会话在单位和外部引用检查后尝试轮廓，转换仍由原版 OCCT 执行。实物初测遇到相反方向的装配关系，按父子归属核对两个轴系并在必要时反向应用变换。合成装配按双向关系及偏移轴系验证全部顶点与范围。仅直线和圆弧时覆盖 158/164 个定义，补充可校验端点的有界样条后达 164/164。该比例只反映每个定义有无图形。入口为 `step_outline`。
- G7。EVSTEP04 在原有本机文件内保存经过最终显示筛选的可选预览，共用摘要、配额与删除机制。旧 STEP 与 X_T 缓存仍可读取。多实体按拆分前的实例匹配子实体，超额可省略预览。实测发现复制同一个实体引用会被读取器识别为装配，故拆分测试改用 XDE 明确写入多实体零件。入口为 `step_cache`，覆盖过期、损坏、禁用、取消、配额和局部测量权限。
- 独立进程实测使用临时目录，两次完成后删除本次临时缓存。首次打开轮廓 5.82 秒，首批着色 40.65 秒，所有定义均有部分或完整着色 57.55 秒，正式首帧 91.07 秒，其中缓存写入 1.46 秒。跨进程命中时着色 0.40 秒，正式首帧 2.69 秒。首次打开 90 个采样中有 86 个处于后台且窗口被遮挡，命中时 2 个采样中有 1 个处于后台且被遮挡。两次正式模型都为 581 个叶实例、6,040,654 个三角形，保留 492 个完整和 89 个局部测量权限，受限边拒测、真实点选与端点距离核对通过。计时包含窗口提交，预览时间不代表可以测量。
- 最后使用同一 Release 构建先关闭再开启预览，各自从独立进程无应用缓存打开一次，未清系统文件缓存。正式首帧为 87.34 / 90.30 秒，后者晚 2.96 秒。开启时首个轮廓 5.46 秒，覆盖 164/164 个定义，首批着色 40.65 秒，全部定义有着色 57.25 秒，仍需逐面补充和核验。轮廓准备、装配预扫和网格提取分别为 158、136 和 65 毫秒。正式转换 33.32 / 35.02 秒，逐面重试 38.22 / 40.15 秒，进程物理占用峰值约 1309 / 1567 MiB。两次采样分别有 43/86、88/89 处于后台，均未遮挡，内存压力和热状态正常。仅为本机观察，不能将全部差异归因于预览。
- 本机构建与回归。Apple M2、arm64 Release、Qt 6.12.0。二进制依赖检查确认 OCCT 7.9.3。独立目录 `build/progressive` 下 CTest 44/44，含非 GUI 41 项和原生 3 项。窗口 36/36、遮挡 5/5、预览视口 6/6。M2、M3、M4、M6、M7 数值分别为 7/7、19/19、34/34、50/50、50/50。F02 窗口导出的 GLB 经独立检查通过。合成树实测轮廓可展开、点击与展开待处理分支产生优先请求，同树新帧保留展开和隐藏。关闭预览子窗保留原模型。入口为 [RUN](../RUN.md#大型-step-渐进浏览)。
- 未测与后续。Windows 构建和原生回归、第二台 Mac、真人操作及更广泛的供应商布局未测。下一项 W02/W03，在 Windows 复核预览切换、选取遮挡、内存与缓存。当前开发构建未打包、未发布。

## 2026-12-25 · T23-H1–H3 · macOS 内存与模型缓存

- 环境和范围。本机 M2、16 GiB、arm64 Release，macOS 26.3，SDK 26.2，Qt 6.12.0 与原版 OCCT 7.9.3。延续 D28、D29。仅修改应用层，不调整测量容差、拓扑权限或原始样件。在独立的 `build/progressive` 目录构建，使用临时缓存测试。没有写入用户缓存，没有打包、发布或提交。
- H1。旧入口对约 323.45 MiB 的 STEP 按文件大小计算出 5272 MiB。其规模高于细估上限 320 MiB，记录数也高于原来的 320 万，无法进入低内存评估。现在对至少 64 MiB 的 STEP 和至少 16 MiB 的 X_T 先检查会话和磁盘缓存，未命中才计算源文件预算。大型 STEP 仍先快速估算，余量不足时按记录、面和样条数量复核。该样件按结构估算约 2567 MiB。显示阶段按实际展开量重新核算。估算、导入峰值与正式首帧物理占用分别记录。
- H1 正常压力。最终构建在本机读取上述 STEP，首次着色 70.92 秒，正式首帧 111.98 秒，首帧时进程物理占用 1.48 GiB，峰值 2.39 GiB。跨进程命中后着色 0.56 秒，正式首帧 3.03 秒，首帧占用 1.34 GiB。首次 111 次采样有 0 次被遮挡。正常与模拟警告下的首次和缓存打开均为 1953 个显示叶、4052373 个三角形，保留 1943 个完整和 10 个局部可测对象。按定义仍有 36 个面未生成显示网格，保留部分模型标记。真实点选、边长与端点距离、直径抽测通过。
- H1 警告。保留系统预留、进程占用上限与单次打开的初始上限。一般警告额外保留 256 MiB，符合当前工作成本时继续，新的检查和剖分串行，网格批次软目标最多 256 面，跳过可选预览。严重压力、读数不可用或预算耗尽时协作停止。合成测试覆盖警告升高、恢复、临界值、取消、8 GiB 预算、受保护的首次加载和余量仅够读取缓存的情况。
- H1 模拟警告下的实物核对。独立临时基准仅将正常压力信号映射为警告，保留实际余量、危急信号与进程监测。首次和跨进程重开的正式首帧分别为 127.60 和 2.96 秒，进程物理峰值为 2.23 和 1.26 GiB，等待均为 0，均未提交预览。首次拓扑检查 331 批和网格 441 批均为单线程。首次 127 次采样有 120 次窗口被遮挡。此项验证警告分支，不代表真实系统内存不足时的耗时。
- H2。实物 X_T 源文件约 21.57 MiB，旧条目有完整文件头和摘要。复现两次跨进程均未命中。用临时副本定位到原版 BinTools 在读取非 C1 偏移曲面时抛出构造异常。该曲面只用于局部校验近似平面裁剪线。应用在生成三维曲线后去掉临时曲面上的参数曲线，保留原平面边界和测量权限，未修改内核或跳过读盘校验。新增合成折面用例，旧实现可复现失败，修复后逐个子形状比较拓扑、颜色和权限通过。
- H2 实物核对。最终构建以旧缓存副本重建一次，正式首帧 13.68 秒，此次与非界面测试有重叠。下一独立进程命中，读取缓存约 215 毫秒，正式首帧 0.54 秒。两次均为 2262 个显示叶、820784 个三角形，完整可测 2124、局部可测 133、禁止测量 5。抽测边长、端点、直径、预览拒测和真实视口拾取通过。有效旧缓存兼容。未能还原与内存不足跳过缓存两种原因分别显示，后者不覆盖原缓存。
- H3。STEP 缓存源文件最大 1 GiB，X_T 读取和缓存源文件最大 500 MiB，均含上限。单个缓存文件仍限 1 GiB，展开三角形仍限 800 万。X_T 按 4 MiB 分块读取，长度扩展运算改为 64 位。macOS 大型 X_T 在私有匿名内存中整理文本，构建几何前释放。两个源文件上限均通过边界测试。用临时稀疏文件核对内容摘要及缓存查找，恰好等于上限可查缓存，超过一字节的 STEP 跳过缓存，X_T 拒绝读取。用合成三角片和合法空白填充到恰好 500 MiB，首次及跨进程缓存重开通过。首帧进程物理占用在调整前后为 680 / 186 MiB，该数据仅用于检查文本缓冲的保留，不代表高复杂度几何。
- 回归。受限进程读不到系统压力时，最初对全部 X_T 启动持续监测会误拒小文件。真实系统复测通过后将持续监测限定于至少 16 MiB 的 X_T，小文件沿用原有检查。窗口测试复现最小化恢复后窗口状态正常但仍处于后台且不可见。测试先断言退出最小化，再按应用已有的置前方式核验可见性，未放宽断言或超时。最终 CTest 44/44，非 GUI 41 项，原生窗口 36/36、遮挡 5/5、预览视口 6/6，F02 窗口导出 GLB 独立检查通过。M2、M3、M4、M6、M7 数值分别为 7/7、19/19、34/34、50/50、50/50。
- 复跑。见 [RUN](../RUN.md#step-和-x_t-加载基准)。在 `build/progressive` 使用 `ctest --test-dir build/progressive -R '^(import_policy|import_budget|xt_reader|xt_import|step_cache)$' --output-on-failure`。独立临时目录运行两次 `./build/progressive/rcv_bench --model "$STEP_FILE" --cache-dir "$cache_dir" --verify-local --open-only`，X_T 相同。只读本机原件，严禁把真实缓存、路径或截图放进仓库。
- 未测与下一项。Windows 构建、第二台 Mac、真实持续内存压力、1 GiB 实物 STEP 和 500 MiB 高复杂度实物 X_T 未测。下一项 W02/W03，复核 Windows 首次打开、缓存重开、内存与测量，补充跨设备压力数据。

## 2026-12-25 · W01 前置 · 从 v1.0.1 向 Windows 交接 G1–G7 和 H1–H3

- 以标签 `v1.0.1` 指向的 `007d76705355a976c33af1066eb7a841b4446cc3` 为唯一基线。版本号保持 1.0.1，快照另标 GH。工程交接见[Windows 改动与验收清单](../docs/22-windows-handoff.md)。本轮仅更新文档及本地交付文件，未更改程序、测试代码、OCCT、原发布附件或用户缓存。
- 完整源码快照含 256 个文件，42 改、11 增，含全部 10 个新增的生产和测试文件。交付目录为 `build/handoff-win11-v1.0.1-GH/`。ZIP 内含完整源码、Windows 任务表、逐文件差异和摘要、基线补丁及校验清单。完整版与补丁二选一。不含 Git 历史、SDK、构建结果、私有模型、缓存或本机测试输出。
- 本机验证。按提交内容保留未改动文件，尤其是 9 份合成输入与验收基线。独立工作树通过补丁预检、应用及 256 项逐文件比对。隔离解压的同一组构建输入在 M2、arm64、SDK 26.2、Qt 6.12.0、原版 OCCT 7.9.3 与 oneTBB 下重新编译 Release，CTest 注册 44 项，非 GUI 41/41，五份数值报告再次通过。本轮没有复跑 Mac GUI，上轮结果见 H1–H3。入口为解压目录中的 `START-HERE.md` 和源码中的 `python -B tools/check.py`。
- 下一项 W01。Windows 编译、PowerShell 命令、桌面、实物模型及干净机均未测。W02 核对预览切换、DPI 和测量边界。W03 优先核实 X_T 查缓存前的源预算和大于 320 MiB STEP 的细估条件。W04 验证临时部署。无提交、推送或对外发布。

## 2026-12-25 · W01–W04 / T24–T25 · v1.1.0 双平台定稿

- **对齐**　基线 v1.0.1 加 G1–G7、H1–H3。Windows 构建端核实交接归档，新增 X_T 缓存优先、文本预算、STEP 大文件结构复核、中文长路径缓存锁和聚焦测试。合并前 Mac 工作区与上次交接源文件一致。核对 Windows 源码包 260/260 项，合并后构建清单、源码、测试、资源、样件和验收输入 158 项差异为零。额外核对 examples 和 tools。文档按平台合并，保留历史记录。
- **Windows**　使用维护者提供的原始 ZIP。静态复核 169/169 项、47 个 x64 PE 模块、EXE 两项版本 1.1.0、26 个 OCCT 7.9.3 模块、插件、资源及许可。构建端报告非图形 41/41、GUI 3/3、数值 7/19/34/50/50 及 F02 GLB 通过。3 个 NTFS 符号链接子项因权限不足跳过。Mac 未运行 Windows 程序。[定稿记录](../release/Windows测试摘要.md)。
- **Mac**　Apple M2、16 GiB、macOS 26.3、SDK 26.2、Qt 6.12.0、原版 OCCT 7.9.3、oneTBB 2023.1.0。独立 Release 和 Debug 目录各通过 41 个非图形测试及五份数值比较。Release 的原生窗口 36/36、遮挡 5/5、预览视口 6/6，F02 GLB 独立回读通过。F01、F02、F03、F04、F09 几何对照报告与 1.0.1 基线逐字节相同。额外运行 `EASYVIEWER_TEST_SOURCE_LIMITS=1 ctest --test-dir build/release -R '^step_cache$' -V` 通过。原有 AppKit OpenGL 属性弃用警告仍在。
- **归档**　解压校验 174/174，12 条库链接，54 个 arm64 Mach-O，26 个原版 OCCT 库，17 个组件的许可材料。仅含系统命令的 PATH，禁用模型缓存，用正式 app 和 F01 验证窗口显示、包内依赖及正常退出。两项离屏测试最初因限定了 Cocoa 插件目录而缺少测试专用 offscreen 插件，给测试环境补入同版 Qt 测试插件后通过 41/41。使用发行包库和 Cocoa 时，遮挡测试曾因额外 MouseMove 事件打断而失败。原断言不变，静止时三轮 5/5，随后完整 GUI 3/3 和 F02 独立回读通过。
- **交付**　仅使用下列两个 ZIP 及合并的 SHA256SUMS。Mac 使用 ad hoc 签名，未经 Apple 公证。Windows 主程序未签名。发布材料与本次输入及本地验证记录分目录保留。通过核验后，将 1.0.1 构建、历史交接、渐进预览试编及相关测试输出移至废纸篓。既有 Git 标签、发布、原始 fixtures 和 qa 未动。
- **复跑与未测**　[Mac](../RUN.md)、[Windows](../docs/21-windows-101.md)、[归档核对](../docs/08-release.md)。下一项 T24 / W04，分别核验第二台 Mac 和无开发工具的 Windows 干净机。实体多屏、唤醒、真实持续低内存及完整人工流程仍未测。

```text
d9104cf4e54c025e78e01aadeeb872469c49f3a7a1e3b037cdc2142caa2d29c0  EasyViewer-1.1.0-macOS-arm64.zip
4fb071fc488fc2ac3ab8e6e3c63335b46cd2145642d65a259c7174bee8d2fde6  EasyViewer-1.1.0-Windows-x64.zip
```

## 2026-12-25 · T25 · Gitee 同步发布 v1.1.0

- [Gitee 发行版](https://gitee.com/rms-tonight/EasyViewer/releases/tag/v1.1.0)已标为最新版。Gitee 的 `main` 和既有标签 `v1.1.0` 均指向 GitHub 发布提交 `1373722`。沿用上列两个 ZIP 和 `SHA256SUMS`，本地校验通过。
- 首次发布后，Gitee 公开页以 `release_1511987` 代替标题并隐藏正文。经授权精简原发行版正文，保留更新要点、适用平台、校验与签名说明。未登录复核列表和详情页，两页均显示 `EasyViewer 1.1.0` 和完整的精简说明，原提示已消失。
- 修改前后三个附件的编号、文件名和下载链接均一致。未重新上传，按要求未测试下载。GitHub 发行版及源码未改动。

## 2026-12-30 · T23-I1–I2 · 本地导入修复

- **I1 · STEP**　旧版在记录校验阶段拒绝读入。原件的 9 个闭壳共有 153 处面引用误指边环，另有 72 处有向边嵌套引用和 2 条边缺失曲线。仅在 OCCT 报错、空面位置和原文类型逐项吻合时隔离。按共边、方向、连通性和唯一归属找回 153 个无引用面作为候选。共送入转换 841 面，保留 819 面作预览。原始文件未写回。
- **I2 · X_T**　旧版只读 30000。28101 的交线节点使用 12 个字段，30000 使用 13 个。按声明选择读取和校验规则。原件按米读入，269 面中 266 面通过精测校验、3 面近似、0 面缺失。串行对照的 3457 个子形状权限和 1042 条边长一致，部分模型 GLB 回读通过。
- **原件实测**　两份原件在原生视口分别首开和跨进程缓存重开，几何统计和权限一致。STEP 显示 624 个叶实例，其中完整权限 519、局部精测 94、仅预览 11。首帧约 66.16 s，命中缓存约 2.61 s。X_T 约 0.22 s 和 0.04 s。实际点选、工具栏边长与端点间距、受限边拒测均通过。计时取本机单次结果，窗口曾被遮挡。两者均停用整模精确包围盒和剖切。
- **回归**　Apple M2，macOS 26.3，Qt 6.12.0，原版 OCCT 7.9.3。Release 非图形 CTest 41/41。窗口首轮最小化恢复等待超时，单独复测及原条件整组重跑通过 3/3。M2、M3、M4、M6、M7 分别通过 7/7、19/19、34/34、50/50、50/50。五份合成 STEP 与发布基线的几何、量值和权限等价，F02 独立 GLB 检查通过。记录在 `build/import-fix/` 下的 `verify-tests.log`、`gui.log`、`gui-recheck.log`、`M*.json` 和 `verified-*.jsonl`。
- **本机包**　保留原版本号，另放 `build/import-fix/local-mac/EasyViewer.app`。用合成件核对独立应用中的两种导入提示、源单位入口和剖切禁用。另存 `build/import-fix/EasyViewer-macOS-arm64-import-fix.zip`，解压复核 171 项校验和、54 个 arm64 二进制文件的依赖与本机临时签名，未公证。已发布包不变。
- **未测**　源 CAD 完整实体和尺寸对照、Windows 本轮改动、第二台 Mac 及完整人工验收。下一项 T23-I3，另保留 T24 和 W04。

本机复跑时使用独立构建目录。将两个文件变量仅在本机设为获准原件路径，跨进程缓存复测按 [RUN.md](../RUN.md) 指定独立临时目录。打包脚本需使用尚不存在的输出目录。

```sh
cmake --preset release -B build/import-fix -DRCV_GUI_TESTS=ON
cmake --build build/import-fix --parallel 3
ctest --test-dir build/import-fix -LE gui --output-on-failure
ctest --test-dir build/import-fix -L gui --output-on-failure
./build/import-fix/rcv_bench --model "$STEP_FILE" --verify-local --open-only
./build/import-fix/rcv_bench --model "$RCV_XT_FILE" --verify-local --open-only
./build/import-fix/rcv_xt_import_tests --verify-serial "$RCV_XT_FILE"
bash tools/package_macos.sh build/import-fix/local-mac-recheck --build-dir build/import-fix
open -n build/import-fix/local-mac-recheck/EasyViewer.app
```

## 2026-12-30 · T24 / W01 准备 · 1.1.1 导入修复候选包

- 上一份本机验证 ZIP 的内部版本仍是 1.1.0，未带发布说明材料。本轮将 CMake 版本调到 1.1.1，沿用 D28，保留 v1.1.0 标签、两个原始分发 ZIP 和校验清单。两份旧 ZIP 复核通过。未提交、外发或上传。
- Mac 在独立目录 `build/release-1.1.1` 构建。导入专项 3/3，非图形 CTest 41/41，图形 3/3，QtTest 分别通过 36、5、6 项，无跳过。五组数值报告 7/7、19/19、34/34、50/50、50/50，F02 独立 GLB 回读通过。五份 STEP 等价报告与 1.1.0 基线逐字节一致。仅有原 AppKit 弃用警告。证据在该目录的 `build.log`、`ctest.log`、`gui.log` 和 `M*.json`。
- 两份问题原件以 1.1.1 的 `rcv_bench` 重新验证。首次和跨进程缓存重开的显示、恢复及权限记录与 I1–I2 一致，实际选择、工具栏量值与端点间距核对通过。原生窗口实测和文件校验分开记录，私有输入、缓存和日志不随包交付。
- 按[发布步骤](../docs/08-release.md)运行 `bash tools/archive_macos.sh --release build/release-1.1.1`，生成 `build/publish-v1.1.1/EasyViewer-1.1.1-macOS-arm64.zip` 及同名 `.sha256`。46,471,645 字节，SHA-256 为 `c3ca8845b85ff8f2b68dd17e6de6242896519b4f20c9df60233843ad15e32bcc`。解压校验 174/174，54 个 arm64 二进制文件、26 个原版 OCCT 库、17 组许可、最低 macOS 26.0 和 ad hoc 签名均已核对。使用仅含系统目录的 PATH 启动独立应用，检查两份合成件的窗口提示和剖切禁用，正常退出。启动入口为 `open -n build/EasyViewer-1.1.1-macOS-arm64/EasyViewer.app`。
- [Windows 交接](../docs/23-windows-111.md)放在 `build/handoff-1.1.1/`。交接 ZIP 内有 259 个源码树文件、完整补丁、精简补丁、逐文件变更、校验清单和两份独立合成演示件。在干净的 v1.1.0 副本试应用完整补丁后逐文件对照一致。精简补丁分别在原标签和上次 Windows 回交的源码副本试应用，10 个目标文件一致，保留原有差异。三份副本均通过输入预检。解压后在顶层运行 `python -B handoff.py` 复核，改动测试副本后清单检查按预期失败。
- **下一项 T23-I3 / W01**　使用原有 SDK 在 Windows 11 x64 的开发者 PowerShell 运行 `python -B handoff.py --sdk "D:\SDK\EasyViewer" --package`，按实际目录替换示例路径。Windows 1.1.1 实机编译、图形验证、免安装包、干净机、第二台 Mac、正式签名和公证、完整人工及源 CAD 重导件对照均未测。本次没有生成 Windows EXE。

## 2026-12-30 · T23-I3 / T25 · v1.1.1 双平台核验

- Windows 端 W01–W04 本机回归通过。非图形 41/41，图形 3/3，五份数值报告通过，三个 NTFS 符号链接子项因权限不足未测。两个合成件的显示、缓存重开和权限核验通过。独立 Windows 干净机、第二台 Mac、完整人工及源 CAD 重导件对照未测。
- 核验 Windows 回交源码包 263 项清单。在交接的 259 个工程文件中，仅 11 份说明资料有更新，验收 CSV 换行不同。构建、测试源码和样件与本机一致。保留既有基线，整理两端说明和测试记录。Windows 成品校验 169/169，47 个 x64 模块，26 个 OCCT 库，主程序版本 1.1.1，未签名。Mac 复验 174/174、54 个 arm64 模块与临时签名，未公证。复跑 Mac 非图形 41/41 及五份数值报告通过。
- 仅分发 `build/publish-v1.1.1/` 内两份 ZIP 和 `SHA256SUMS`。将本机历史包、编译目录、临时验证件及旧版测试工具移到废纸篓，未清空，历史记录中的对应路径不再有效。保留本轮交接和回交原件，独立启动入口为 `open -n build/EasyViewer-1.1.1-macOS-arm64/EasyViewer.app`。远端历史发布不动。

```text
c3ca8845b85ff8f2b68dd17e6de6242896519b4f20c9df60233843ad15e32bcc  EasyViewer-1.1.1-macOS-arm64.zip
48f0f7f2aec20e47c34c4343ba16925b6c4ca08a55fe09e4208d63799aeba4e3  EasyViewer-1.1.1-Windows-x64.zip
```
