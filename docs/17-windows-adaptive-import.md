# Windows 11 x64 的自适应导入

1.1.0 使用原版 OCCT 7.9.3 和 oneTBB，按 D28 在应用层调度。参见[构建与打包](21-windows-101.md)、[Windows 验收](11-windows.md)和[实测结果](../release/Windows测试摘要.md)。

## 1　加载路径

- **F1**　[平台采样](../src/platform/windows/Memory.cpp)提供 CPU、内存和压力读数。[ImportBudget](../src/core/ImportBudget.cpp)计算并行预算。STEP 读取与几何转换仍在单个导入线程上执行，拓扑检查与网格剖分按批调整并行度。
- **F2**　在「帮助 → 模型加载统计…」查看用时和并发情况。[rcv_bench](../tests/bench.cpp) 用于单独测量首次加载、缓存与拾取。
- **F4**　[XtBuild](../src/cad/XtBuild.cpp) 按面环、边界引用、复杂裁剪和圆角估算任务量。唯一体定义可拆成相邻面段，小任务合批，重任务先派。各工作线程独占构建结果，按源顺序合并，再展开实例。协调线程用私有 Qt 线程池，约每 100 ms 更新预算。保留原树、逐片选择及几何许可。

## W-F1　运行时动态分配的约定

这里的线程数指单次批处理允许的并发参与数。程序按需调度，不绑定物理核心。预设中的 `jobs: 4` 只控制编译。环境变量 `EASYVIEWER_STEP_THREADS`、`EASYVIEWER_XT_THREADS` 默认为未设置，正整数只限制上限，1 用于串行对照。非法非空值保守取 1。不得把开发机测出的最佳线程数写成产品默认值。

| 时机 | 共享实现如何决定下一批的并发上限 |
|---|---|
| 开始导入 | STEP 和 X_T 均在导入线程调用 `primeImportCpu()`。首样、无有效增量、核数变化或时钟异常时先按 1 处理。两次采样至少相隔 80 ms。 |
| 获取有效增量 | 系统忙碌核数 = 逻辑核数 × Δ忙碌 / (Δ忙碌 + Δ空闲)。扣除同期本进程 CPU 时间除以经过时间，负值归零并四舍五入，得到其他程序占用核数。逻辑核数减去外部占用得到可用容量。首次有效样本按实值起步，后续负载上升立即收缩，恢复时每个新样本最多增加 1。 |
| 通用预算 | 容量小于 3 或任务不足 2 时串行。其余取任务数、容量减 1 和显式上限的最小值，留出交互余量。内存余量取可用量扣除预留与物理内存 75% 扣除进程占用的较小值，均截断至非负。预留为物理内存的 1/32，限制在 256–1024 MiB。 |
| STEP 检查、剖分 | 每批由 `runStepBatch` 重新决定。少于 64 面、后端不匹配或无可信压力时不放大并发。每 32 面至多一名参与者。扣除串行估算后，每个并发名额另计至少 128 MiB 或串行估算的 1/8，取较大值。保护路径还受 `ImportPolicy::threadLimit`、暂停和恢复限制。读入和 Transfer 保持串行。 |
| X_T 片体构建 | 私有线程池按剩余任务和最大待处理任务估算，每个名额至少 64 MiB。已有在途任务时一次最多再增 1。压力未知或警告时保守串行，危急、剩余预算不足或无工作时不再派发，等待在途工作安全结束。不能用停派信号丢弃未完成的片体。 |

这些是 [ImportBudget.cpp](../src/core/ImportBudget.cpp)、[ImportPolicy.cpp](../src/core/ImportPolicy.cpp) 和 [StepParallel.cpp](../src/cad/StepParallel.cpp) 的现有约束。Windows 接入系统读数并复用共享实现，避免再维护一份预算公式。普通路径的串行回退与保护路径的停止准入须分别测试。

## 2　Windows 实现

- **CPU**　[ImportSamples.h](../src/platform/windows/ImportSamples.h) 将系统计数和本进程时间交给共享预算。当前只对单个处理器组、进程和线程均可使用完整掩码、没有 CPU 集限制或作业配额的情况估算竞争。无法取得可靠读数时回退到串行。
- **内存**　同时检查可用物理内存、进程剩余提交量和系统剩余提交量，取最小值。进程私有提交量与工作集分别统计。低内存通知或有效样本显示预算耗尽时进入危急状态。负载消退后按间隔采样，逐步恢复并行度。
- **大型 STEP**　[应用入口](../src/app/ModelWindows.cpp)和[几何核验](../tests/step_equivalence.cpp)共用 64 MiB 阈值。保留读取前检查、阶段检查、显示前检查与取消机制。可见物理内存至少 16 GiB 时，允许对不超过 1 GiB 的 STEP 流式复核结构。拓扑修复仍受 320 MiB 限制。
- **大型 X_T**　从 16 MiB 起先监测余量和查找缓存，未命中时才估算解析开销。加载前的预算采用 96 MiB 加文件大小的 24 倍与 864 MiB 加文件大小之中的较小值。
- **诊断**　设置 `EASYVIEWER_BUDGET_TRACE=1` 可将调度采样写到标准错误，诊断与正式计时分开。设置 `EASYVIEWER_DISABLE_CACHE=1` 启动独立应用时不使用用户的模型缓存。两个开关均只在测试进程中设置。

## 3　验证与交付

在独立的 x64 Developer PowerShell 中按 [W01](11-windows.md) 配好 Qt、OCCT、oneTBB、DLL 及资源目录。直接运行基准时，当前进程也须有 [Windows.cmake](../cmake/Windows.cmake) 中的运行环境。以下两个环境变量由测试员在本机设为已授权、完整下载、具有可见可测直边的输入。X_T 默认按米读取。

```powershell
cmake --build --preset win11
if ($LASTEXITCODE -ne 0) { throw '构建失败' }
ctest --preset win11 -R '^(import_budget|import_policy|step_parallel|step_mesh_plan|step_import|step_cache|xt_.*)$' --output-on-failure
if ($LASTEXITCODE -ne 0) { throw '先排查聚焦回归' }
$bench = '.\build\win11\Release\rcv_bench.exe'
foreach ($model in @($env:RCV_XT_FILE, $env:RCV_STEP_FILE)) {
    if (-not $model) { throw '缺少本地测试输入' }
    & $bench --model $model --open-only --verify-local
    if ($LASTEXITCODE -ne 0) { throw '加载、拾取或局部测量验证失败' }
}
py -3 tools/verify_windows.py --gui
```

- **对照**　分别给 `EASYVIEWER_XT_THREADS`、`EASYVIEWER_STEP_THREADS` 设置 1、2、3、4、超过 4 的正整数及未设置的自动档，限额只能下调。各组交错至少五次，每次新进程，同机同电源和前台条件。另给 `--cache-dir` 传独立空目录的绝对路径，连跑两进程。单独以 `--repeat` 替代 `--open-only`，按 `diskHit/reused` 区分写入、磁盘命中、会话复用。应用未命中不能证明系统文件缓存已冷。
- **定位**　可用 `rcv_xt_import_tests.exe --verify-serial "$env:RCV_XT_FILE"`（同时保留两份模型，需额外内存）复核独立导入、测量和 GLB 回读，用 `rcv_gui_tests.exe xtImport` 复核适配后首帧与原生拾取。两次测量独立，直接相减无法推断显示耗时。
- **读数**　比较 `localOpen.firstFrameMs`、`viewStages`、`localPick`、`localTool` 和 `localPermissions`。X_T 的 `xtStages.limitSamples` 是预算采样，`peakWorkers` 是实际峰值。比较 `buildMs`、`tailMs`、`p95WorkMs`、重试和慢定义。工作线程累计用时、重试及各算法细项会交叠。STEP 分开看 `convertMs`、拓扑、剖分及 `checkLimits/meshLimits`。用 `step_parallel` 核对实际峰值未超限。另采 Windows 峰值工作集、提交余量和压力。
- **同机对比**　区分启动、首次可见、适配后可旋转、首次选中并隔离、首次相同精确测量。与 eDrawings 对照时试选并分别隐藏相距较远的两个片体，树顶层项数不足以判定是否合并。不可核实的时间或能力标为未知。
- **回归**　覆盖多层重复实例、带孔片体、圆角、异常 STEP、不同单位、缓存回读、低提交余量、采样失败、取消重开及显示回滚。按 [几何定义](05-geometry.md) 和 [验收契约](07-validation.md) 核对逐源面权限、解析支撑、拒绝原因、未舍入量值、遮挡、变换、颜色和 GLB 层级。精度、权限或覆盖退化即停止启用。

按版本、SDK、CPU 组数、显卡与驱动、格式、缓存状态、限额及实际并发提交匿名逐轮结果、中位数和范围。记录失败、回退与未测项。模型、路径、截图、缓存和原始转储只留在受控本机。
