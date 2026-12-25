# EasyViewer 1.0.0 · Windows 11 x64 升级清单

> 本文仅记录 0.1.10 升到 1.0.0 的历史流程。当前 1.0.1 见 [Windows 构建](11-windows.md)。

**交接基线**　`d463beb0b3ccb61e34944f80414fcc2c8547fa00`（0.1.10）。当时已有 win11 预设、WinView、Windows 资源、部署与验证脚本。本次从未提交的工作区交接，直接拉该提交会缺少下列改动。

在版本整理前，已有 **48 个修改文件和 25 个新增文件**。其中 29 个生产文件修改、16 个生产文件新增，8 个测试文件修改、5 个测试文件新增，另有构建和文档。1.0.0 整理另更新版本、发布指引、Windows 文档和忽略规则。逐文件状态见交接目录的 `EasyViewer-1.0.0-changes.tsv`。没有变更 fixtures 和 qa/expected.json。

## 选择一种同步方式

- **新环境推荐完整源码**。核对随附 SHA-256 后，将 `EasyViewer-1.0.0-source.zip` 解压到新的本地短路径，进入有 CMakeLists.txt 的根目录。包含新增文件、公共样件和测试，没有 .git、构建目录、个人缓存和 SDK。不要再应用补丁。
- **已有干净的 0.1.10 仓库**。将补丁放在仓库的上级目录，在仓库根目录运行下列 PowerShell。检查失败就停下。若 Windows 分支已有本地修改，另开目录应用，按下面的模块表比对合并，保留已有 Win32 修复。
- **已有本地改动需要保留**。可用 `git worktree add --detach ..\EasyViewer-v1-review d463beb` 创建独立工作树。将补丁应用在该目录，原工作树保持不动。不要用解压覆盖、强制重置或忽略冲突。

```powershell
$base = 'd463beb0b3ccb61e34944f80414fcc2c8547fa00'
$patch = '..\EasyViewer-d463beb-to-1.0.0.patch'
if ((git rev-parse HEAD) -ne $base -or (git status --porcelain)) { throw '请使用干净的基线工作树' }
git apply --check --binary $patch
if ($LASTEXITCODE -ne 0) { throw '补丁与工作树不匹配' }
git apply --binary $patch
if ($LASTEXITCODE -ne 0) { throw '应用失败，请检查文件状态' }
git status --short --untracked-files=all
git diff --check
```

## 改动和实现入口

下表按合并顺序排列。类名旁的 `.h/.cpp` 表示头文件和实现需一起同步。新增 8 对生产文件为 ImportPolicy、NavigationGizmo、StepMeshPlan、StepParallel、StepTopologyPlan、StepCache、GizmoLayer、StepCacheDialog。优先使用交接源码，以下方法名便于定位冲突和调试。

| 改动 | 文件和方法 | 实现与 Windows 核对点 |
|---|---|---|
| 01　版本和构建 | [CMakeLists.txt](../CMakeLists.txt)、[main.cpp](../src/app/main.cpp)、[EasyViewer.rc.in](../resources/windows/EasyViewer.rc.in) | `project` 统一 1.0.0，`setApplicationVersion` 同步 Qt。保留已有 RC 模板与 manifest。检查四个库的新增源文件和五个测试目标。可选 oneTBB 由 OCCT 导出开关和 `TBB::tbb` 共同决定。 |
| 02　内存预算 | [ImportBudget.h/.cpp](../src/core/ImportBudget.cpp)、[ImportPolicy.h/.cpp](../src/core/ImportPolicy.cpp) | `memoryRoom` 扣除余量和进程占用。`StepProfile::forecast` 预估工作量。`admit/checkpoint/sample` 控制准入、暂停、限额收尾和停止。`observeBatch/threadLimit` 按面密度和余量调整后续批次。 |
| 03　串行队列与错误 | [OpenQueue.h/.cpp](../src/core/OpenQueue.cpp)、[ImportResult.h](../src/core/ImportResult.h)、[ModelWindows.h/.cpp](../src/app/ModelWindows.cpp) | `checked/advance` 先做读入预算再检查显示预算。单个后台工作线程共享 SessionImporter，按代次丢弃过期结果。`finish/lastError` 将解析异常、UnsafeBoundary、DisplayFailed 等诊断传回窗口。关闭时等待退出。 |
| 04　STEP 读取 | [StepImport.h/.cpp](../src/cad/StepImport.cpp) | `openStream/checkRecords/readUnits/StepFeatures::observe` 校验单位、记录类型、上下文和外链。`importStep` 跳过不用的附加转换，保留实例、颜色。先绑定来源，再销毁读入会话，最后进入 `Walker::run`，避免两份大图同时驻留。保留 Windows 宽路径。 |
| 05　异常边界隔离 | [StepTopologyPlan.h/.cpp](../src/cad/StepTopologyPlan.cpp)、[StepImport.cpp](../src/cad/StepImport.cpp) | `isolateTopology` 按 Part 21 实体编号索引，沿必要的反向拓扑关系隔离坏边、环、面、壳及受损实体。只改内存中的第二次输入，重读并复核源文件和单位。无法证明影响范围时拒绝。`EASYVIEWER_STEP_RECOVERY=off` 可用于严格拒绝对照。 |
| 06　分批剖分 | [StepMeshPlan.h/.cpp](../src/cad/StepMeshPlan.cpp)、[StepParallel.h/.cpp](../src/cad/StepParallel.cpp) | `meshGroups` 只拆 compound，用并查集合并共享面、边或点的部件，保留放置。`meshBatches` 检查覆盖面数。`Walker::prepare/retryFace` 处理定义和失败面。`runStepBatch` 在允许时用 task_arena 把并行范围限制在单次检查或剖分。 |
| 07　局部可测范围 | [StepImport.h](../src/cad/StepImport.h)、[BodySelection.cpp](../src/cad/BodySelection.cpp)、[Measure.cpp](../src/cad/Measure.cpp) | `PreviewGeometry::bind/grant` 追溯原始形状。`Document::stepAccess` 区分 Full、Local、Preview。`appendSelectableBodies` 拆分时取子体权限交集。`validateOwner/worldBounds` 再次拒绝预览几何和不完整范围。禁止把空集合当成无限制。 |
| 08　拾取与标注 | [MeasurementVisibility.h](../src/view/MeasurementVisibility.h)、[AssemblyPanel.cpp](../src/app/AssemblyPanel.cpp)、[MeasurePanel.cpp](../src/app/MeasurePanel.cpp) | `restrictTo` 让预览面继续遮挡后方对象，但不能参与吸附和辅助构造。树行和提示展示权限。`refreshPins/annotations` 标识局部测量。部分模型继续禁用剖切并限制整模精确外形，GLB 保留缺失提示。 |
| 09　跨会话复用 | [Import.h/.cpp](../src/cad/Import.cpp)、[XtImport.h/.cpp](../src/cad/XtImport.cpp) | `SessionImporter::read` 先查弱引用快照，再读磁盘，最后从源转换。`fingerprint/cacheKey` 包含内容、运行库 ABI、恢复策略或 X_T 单位，重开时更新代次。`xtSourceUnit` 区分米、毫米、英寸。超出缓存范围仍走原读取检查。 |
| 10　磁盘缓存 | [StepCache.h/.cpp](../src/cad/StepCache.cpp) | `begin/load/save` 用会话票据、目录修订和锁保护读写，QSaveFile 原子提交。`verifyDigest/decode` 先验摘要，再恢复拓扑、实例和权限。损坏时回源。`configure/erase/trim` 控制缩容与删除。测试目录断开、只读、占用、并发清理和非缓存文件保护。 |
| 11　设置与统计 | [StepCacheDialog.h/.cpp](../src/app/StepCacheDialog.cpp)、[MainWindow.h/.cpp](../src/app/MainWindow.cpp)、[ModelWindows.cpp](../src/app/ModelWindows.cpp) | `fromSettings/configure/refresh/erase` 管理位置与配额，默认 2 GiB。`manageCache` 复用对话框，`changeXtUnit` 经队列重读。`install` 监听首帧，`showStepStats` 区分转换、磁盘命中、会话复用与阶段计时。 |
| 12　显示失败回滚 | [Viewport.h/.cpp](../src/view/Viewport.cpp)、[ModelWindows.cpp](../src/app/ModelWindows.cpp) | `publish/awaitView/install` 等待受保护视口就绪。`Viewport::setDocument` 复用图形上下文，受保护文档先离屏试绘，失败移除候选对象、保留旧文档。测试切窗、重复换模与关闭。 |
| 13　右上角交互轴 | [NavigationGizmo.h/.cpp](../src/core/NavigationGizmo.cpp)、[GizmoLayer.h/.cpp](../src/view/GizmoLayer.cpp)、[Viewport.cpp](../src/view/Viewport.cpp)、[PinLayer.h/.cpp](../src/view/PinLayer.cpp) | `gizmoLayout/hit/clickTarget` 做 84 逻辑像素投影、深度命中与翻面。`orbitCamera/axisMove/cancelGizmoGesture` 实现拖转和 Esc。`GizmoLayer::update` 绘制覆盖层，`PinLayer::update` 处理静态轴回退。核对 DPI、负端悬停、截图与测量互斥。 |

## Windows 不能直接沿用的部分

1. [Windows 内存接口](../src/platform/windows/Memory.cpp) 以可用物理内存和提交余量的较小值估算，进程使用 PrivateUsage。新增 `systemPressure()` 返回 Unknown。`ModelWindows::checked` 的 ≥64 MiB STEP 动态策略目前仅在 macOS 启用。Windows 保留前后预算检查，普通路径的 `runStepBatch` 在压力未知时串行。`EASYVIEWER_STEP_THREADS=4` 只是上限。不要直接把 Unknown 改成 Normal，也不要直接去掉平台条件，否则可能放宽保护或让 `checkpoint/install` 拒绝合法模型。要对齐性能，先实现和测试可靠压力采样，再单独评审启用。
2. [NativeView.h](../src/platform/NativeView.h)、[CocoaBridge.mm](../src/platform/macos/CocoaBridge.mm) 的 `beginStepActivity`、[macOS Memory.cpp](../src/platform/macos/Memory.cpp) 的 sysctl、QoS、分配器回收及 `tests/CocoaBenchPool.h/.mm` 均保留在 Apple 分支。Windows 继续使用 [WinView.cpp](../src/platform/windows/WinView.cpp) 和 HWND，视口按客户区物理像素映射一次。
3. `StepCache::defaultDirectory` 使用 Qt CacheLocation 下的 `step` 子目录。自定义目录为 EasyViewerCache。Windows 的 `localVolume` 使用 GetDriveTypeW，核对本地固定盘、可移动盘、映射盘、UNC、目录联接、中文及长路径，检查锁冲突和断开后不误写。缓存含明文几何，禁止打进发布包。

## 从 W01 到可执行目录

详细依赖、DLL 和故障定位见 [11 Windows 交接](11-windows.md)。以下为 x64 Developer PowerShell 示例，先替换两处 SDK 目录。使用独立的 1.0.0 源码目录，避免继承旧的构建缓存。

```powershell
Get-Command cl,rc,dumpbin,cmake,ctest
py -3 tools/verify_windows.py --qt 'C:\Qt\6.12.0\msvc2022_64\lib\cmake\Qt6' --occt 'C:\SDK\occt\cmake'
if ($LASTEXITCODE -ne 0) { throw 'W01 失败，先检查配置和测试日志' }
(Get-Item .\build\win11\Release\EasyViewer.exe).VersionInfo | Select-Object FileVersion,ProductVersion
cmake --build --preset win11 --target bearing_demo
cmake --build --preset win11 --target run_win11
py -3 tools/verify_windows.py --gui --stage
```

| 验证 | 具体入口及判据 |
|---|---|
| W01 | 新增 `tests/import_policy.cpp`、`navigation_gizmo.cpp`、`step_cache.cpp`、`step_mesh_plan.cpp`、`step_parallel.cpp`。另改 `tests/import.cpp`、`import_budget.cpp`、`measure.cpp`。非 GUI 目标 35 项，M2/M3/M4/M6/M7 分别通过 7/19/34/50/50 项。失败后可用 `ctest --preset win11 -R '^(import_policy\|navigation_gizmo\|step_cache\|step_mesh_plan\|step_parallel)$' --output-on-failure` 定位。 |
| W02 | `tests/gui.cpp` 中 gizmoNavigation、stagedDisplay、stepBoundaryPreview、stepRecoveredMeasurement。逐档核对 100% 至 200% 缩放、换屏拾取、翻面和回滚。F01 孔距 80.00 mm，示例装配前排沉孔中心距 184.00 mm。 |
| W03 | `tests/gui.cpp` 的 memoryGuard、transactions、stepCacheManagement、xtUnits 和 `tests/occlusion.cpp`。再独立回读 F02 GLB。`tests/bench.cpp` 记录加载、命中、资源、旋转及局部复核。区分真实系统压力和模拟采样，跳过项单列。 |
| W04 | 开发程序 `build/win11/Release/EasyViewer.exe`。将 `build/win11/stage/EasyViewer-1.0.0-时间戳/` 整目录复制到干净机器，保留 qt.conf、platforms/qwindows.dll 等插件、OCCT 资源、DLL、SHA256SUMS。验证 x64 VC++ 运行库和无 SDK 环境离线启动。 |

同时同步 README、RUN、docs/02、03、06、07、12–15、release 下三份历史文档和 work/STATUS.md。12–15 是设计过程，最终行为以当前实现、[测量定义](05-geometry.md) 和 [验证契约](07-validation.md) 为准。新增发布流程与 macOS 打包脚本无需纳入 MSVC 目标。Windows 结果请在 work/STATUS.md 另列，维护者已完成 Windows 编译，实机回归记录待补。
