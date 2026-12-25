# EasyViewer · v1.0.1 之后的 Windows 11 x64 开发交接

> 本文保留交接时的版本、任务和预期。Windows 1.1.0 的实际结果见[定稿摘要](../release/Windows测试摘要.md)。

**交付目标**　用现有 Windows 工具链编译本轮共享源码，验证大型 STEP 渐进浏览、精测权限、缓存重开及资源保护。优先核查源文件预算是否会拦截可用的 X_T 缓存。请按 W01 → W02 → W03 → W04 记录结果。

| 起点 | 本次交接 |
|---|---|
| 基线 | `v1.0.1`，提交 `007d76705355a976c33af1066eb7a841b4446cc3` |
| 开发快照 | 基线加 T23-G1–G7、H1–H3 及交接资料。版本字段仍为 1.0.1，测试记录另标 `GH` 和交接包摘要，避免与正式版混淆 |
| 范围 | 42 个文件修改、11 个新增，其中生产源码 25 改、7 增，测试 8 改、3 增。逐文件状态、基线和当前摘要见包内 `changes.tsv` |
| 当前证据 | [Mac 开发记录](../work/STATUS.md)含实物验证和限制。[Windows 1.0.1 测试摘要](../release/Windows测试摘要.md)仅覆盖原标签。本轮 Windows 编译、原生窗口和部署均未测 |
| 保持项 | D28 使用原版 OCCT 7.9.3 和 oneTBB。保持 Win32 视口、宽路径、系统资源采样、原始几何精测、毫米双精度及权限限制。未更改 `fixtures/`、`qa/` 和现有发布附件 |

## 1　接入源码，二选一

**建议直接用完整源码。** 核对随包校验值，解压到新的本地 NTFS 短路径，进入 `source`，确认有 `CMakeLists.txt`。已有 SDK 可以从原位置引用。无需再打补丁。此快照含未提交的新文件，只取远端标签会漏掉本轮全部功能。

**已有 v1.0.1 Git 仓库时可用补丁。** 在原仓库根目录执行下列命令，示例假定解压目录与原仓库同级。创建独立工作树，保留原分支、改动和 SDK。已有 Windows 私有修改请按 `changes.tsv` 逐项合并，遇到不匹配先停下核对。

```powershell
$base = '007d76705355a976c33af1066eb7a841b4446cc3'
$patch = (Resolve-Path '..\EasyViewer-v1.0.1-GH-Windows\v1.0.1-to-GH.patch' -ErrorAction Stop).Path
if ((git rev-parse 'v1.0.1^{commit}') -ne $base) { throw '基线不符' }
git -c core.autocrlf=false worktree add --detach ..\EV-GH $base
if ($LASTEXITCODE) { throw '创建工作树失败，请换用新目录' }
Set-Location ..\EV-GH
git -c core.autocrlf=false apply --check --binary $patch
if ($LASTEXITCODE) { throw '补丁检查失败' }
git -c core.autocrlf=false apply --binary $patch
if ($LASTEXITCODE) { throw '补丁应用失败' }
git status --short --untracked-files=all
git diff --check
```

## 2　W01 · 先编译共享改动

[构建表](../CMakeLists.txt)已接入下列目标。无需另抄 Mac 工程或手工加入 Visual Studio 项目。若链接失败，首先核对新文件、[OCCT 导出目标](../cmake/OCCT.cmake)和 [Windows 环境](../cmake/Windows.cmake)。

| 目标 | 相对 v1.0.1 增量 | Windows 核对 |
|---|---|---|
| `rcv_cad` | `src/cad/StepOutline.{h,cpp}`、`StepPreview.h`、`StepPreviewMesh.{h,cpp}` | C++20、OCCT 的 STEP 表示及几何转换符号、oneTBB。同步 `StepImport`、`Import`、`StepCache` 的头和实现 |
| `rcv_view`、`rcv_ui` | `src/view/PreviewLayer.{h,cpp}`，调整 `Viewport`、`ModelWindows`、`MainWindow`、`AssemblyPanel`、`Visibility` | 用现有 `WinView.cpp` 和 HWND。检查 Qt MOC、OpenGL 上下文、显隐和主线程提交 |
| CTest | `tests/step_outline.cpp`、`tests/step_preview.cpp`、`tests/preview_view.cpp` | 新增 `step_outline`、`step_preview`、`preview_view`。第三项需要真实桌面。现有 `verify_windows.py` 通过 CTest 标签自动覆盖 |
| 平台边界 | `src/platform/windows/`、`resources/windows/` 和 `win11` 预设沿用基线 | 保留 `NOMINMAX`、`/utf-8`、`/bigobj`、manifest 和 Windows 资源。`mmap`、`malloc_zone_pressure_relief`、Cocoa 和 `verify_macos.sh` 留在 Mac 端 |

使用 VS 2022 **x64 Developer PowerShell**，MSVC v143、Windows SDK、CMake 3.25+、Python 3.9+。沿用[上次验证的 SDK 布局](21-windows-101.md)，Qt 6.12.0 MSVC x64 动态库、OCCT 7.9.3 动态库（USE_TBB=ON）、oneTBB 2022.2.0、FreeType。SDK 另备。以下在选定的源码根目录运行，`$sdk` 可指向现有 SDK 根目录，路径与示例不同时调整各参数。

```powershell
$ErrorActionPreference = 'Stop'
Get-Command cl,rc,dumpbin,cmake,ctest,python
$sdk = (Resolve-Path 'work\local\sdk').Path
$tbb = "$sdk\onetbb\Library"
$sdkArgs = @(
  '--qt', "$sdk\lib\cmake\Qt6",
  '--occt', "$sdk\occt793\cmake",
  '--resources', "$sdk\occt793\src",
  '--tbb', "$tbb\lib\cmake\tbb",
  '--dll-dir', "$tbb\bin",
  '--dll-dir', "$sdk\occ\Library\bin"
)
python -B tools/verify_windows.py @sdkArgs
if ($LASTEXITCODE) { throw 'W01 构建或非图形验证失败' }
```

目标为 `build/win11/Release/EasyViewer.exe`。检查新生成的 `work/local/win11-*/ctest.log` 和五份报告。预计非图形 CTest **41 项**，其中包含新增两项。M2、M3、M4、M6、M7 分别核对 7、19、34、50、50 项。检查 `SKIP NTFS` 等子项提示，保留未测原因。

## 3　W02 · G1–G7 按顺序验收

在已登录的 Windows 桌面用同一 PowerShell 执行。`--gui` 会重新配置 GUI、运行完整回归及 F02 GLB 独立检查。`--stage` 创建临时部署目录，便于 W03、W04 使用。

```powershell
python -B tools/verify_windows.py --gui --stage @sdkArgs
if ($LASTEXITCODE) { throw '请按本轮 ctest.log、gui.log 和部署输出定位失败' }
cmake --build --preset win11 --target run_win11
```

预期合计 **44 项 CTest**，其中原生三项为 `viewport`、`occlusion`、`preview_view`。分别记录 QtTest 通过、失败和跳过数。Windows 还有专用的轴承装配检查。不要沿用原标签的 39 + 2 项总数。

| 顺序与实现 | Windows 需要验证的现象 |
|---|---|
| G1　[计时](../tests/bench.cpp) | 区分首次可交互、首次着色和正式首帧。查看首次剖分、逐面重试、恢复与排除面数。总时长与其子项不重复相加 |
| G2　[装配调度](../src/cad/StepPreviewMesh.cpp) | 独立轻件优先，共享拓扑保持安全顺序。保持正式树顺序、重复实例、单位、颜色和变换，避免二次变换 |
| G3　[视口](../src/view/PreviewLayer.cpp) | 在主线程显示最新快照。旋转后换帧保持视角。试最小化还原、遮挡、关闭临时子窗、取消再开、重载失败。旧模型仍可用，迟到帧不得覆盖新模型 |
| G4　[装配树](../src/app/AssemblyPanel.cpp) | 轮廓期可展开。着色期点选或展开待处理分支，下一次可调度时优先准备。按实例隐藏、隔离和恢复，重复实例互不误伤，正式切换保留能匹配的状态 |
| G5　[拾取与精测](../src/view/Viewport.cpp) | 预览阶段拒绝精测、吸附、辅助构造和导出。正式切换清除临时选择，按完整、局部、仅预览权限核验遮挡和测量。部分模型继续限制整模精确范围和剖切 |
| G6　[轮廓](../src/cad/StepOutline.cpp) | 默认新开 ≥64 MiB STEP 才尝试预览。轮廓还需 ≥20 万实体、支持的布局、单位与足够预算。无轮廓可回退着色或正式显示。对照 `EASYVIEWER_STEP_PREVIEW=off`，测试后恢复默认 |
| G7　[缓存](../src/cad/StepCache.cpp) | 可读取 `EVSTEP03`，带预览的新条目为 `EVSTEP04`。完整性核对后才能显示缓存预览。旧条目可直接显示正式几何。验证损坏、取消、并行清理、缩容和源文件变化 |

按[Windows 验收](11-windows.md)在 100% 至 200% 缩放、跨屏和恢复后验证拾取点。用 F01 核对 80.00 mm 孔距，用轴承装配核对 39 个实例、Ø20.00 mm 和 184.00 mm 中心距。网格覆盖数达到总数时可能仍在补面，精测以正式模型权限为准。

## 4　W03 · 内存与缓存，区分已合入和待开发

以下判断来自源码。Windows 的内存数字需在目标机复测。先保留一组基线结果，再决定是否调整平台策略。

### H1　优先处理 Windows 大文件预算

| 状态 | 代码位置及下一步 |
|---|---|
| 已合入共享代码 | [ModelWindows::checked](../src/app/ModelWindows.cpp) 对 ≥64 MiB STEP 先启动监测。[SessionImporter::read](../src/cad/Import.cpp) 按会话、磁盘、源文件依次尝试。受保护缓存读取按 64 MiB 加缓存字节数三倍检查。显示前按实际三角形、面和实例再检查，预算紧张可先释放预览 |
| **Windows 优先项 A** | `monitorXt` 在 Windows 返回 false。X_T 仍先按 `96 MiB + 24 × 源文件大小` 检查，500 MiB 会估到 **12,096 MiB**，可能在查缓存前被拦截。用可读缓存、仅够读缓存的预算和同文件无缓存三组复现。建议将大型 X_T 的复用和缓存查询移到源文件预算前，未命中再评估文本、表和几何，保留 X_T 分批构建、取消及显示检查。补充 Windows 受控样本测试 |
| **Windows 优先项 B** | [ImportPolicy::admitSource 和 StepProfile::forecast](../src/core/ImportPolicy.cpp) 仍限制 Windows 的 STEP 细估。快速估算不够时，超过 320 MiB、320 万条记录等条件可能阻止复核。以 320 MiB 上下及更大装配核对源读入、转换、剖分、显示各阶段峰值。可据实测扩展细估范围，保留独立的异常拓扑恢复上限。1 GiB 源文件的快速估算达 16,480 MiB，需区分缓存资格与本机可用预算 |
| Windows 必须保留 | [系统采样](../src/platform/windows/Memory.cpp) 同时看可用物理内存、进程和系统剩余提交额度，记录私有提交量与工作集。验证一般警告下仅符合条件的串行转换可限额收尾，危急、采样失败或超预算时安全停止受保护的读取。不得以禁用监测、扩大系统交换文件或固定并发数代替修复 |
| Mac 单独实现 | 一般警告额外预留 256 MiB 后降载继续、≥16 MiB X_T 持续监测、匿名内存和分配器回收属于 macOS 路径。Windows 使用自己的提交量与压力信号。现有 [import_policy](../tests/import_policy.cpp) 和 [step_cache](../tests/step_cache.cpp) 中部分测试受 `Q_OS_MACOS` 保护，需另补 Windows 样本 |

### H2　验证 X_T 旧缓存自动修复

- [XtGeometry::boundary](../src/cad/XtGeometry.cpp) 在取得三维边和真实平面裁剪后移除临时偏移曲面上的参数曲线，避免 BinTools 恢复非 C1 曲面失败。缓存标识仍为 `EVXT0001`，保留可用旧条目。
- 用相同 Windows ABI、SDK、源文件和单位，让 v1.0.1 与本轮程序在**隔离目录**内先后运行。有效旧条目应命中。遇到不可还原的条目，允许首次回源并重建，随后独立进程应命中。内存不足跳过缓存时不得覆盖旧条目。米、毫米和英寸应各自匹配。
- 核对 `cacheRejected`、`cacheBudgetSkipped`、`cacheBytes`、`diskHit` 和 `reused`。写入成功不能证明重开命中。比对装配实例、颜色、局部权限、拒测对象、直边端点和未舍入值。没有同源问题缓存时运行 `step_cache` 中的合成偏移曲面测试，并标注实物迁移未测。

### H3　核对四个字节边界

| 格式 | v1.0.1 | 新上限，含等号 | 多一字节 |
|---|---:|---:|---|
| STEP / STP 缓存源文件 | 256 MiB | 1 GiB，即 1,073,741,824 字节 | 跳过缓存，按源文件准入和安全检查决定能否打开 |
| X_T 读取与缓存源文件 | 128 MiB | 500 MiB，即 524,288,000 字节 | 在分配整份文本前拒绝读取 |

[StepCache](../src/cad/StepCache.cpp) 单项仍限 1 GiB 和展开后 800 万三角形。可选预览另受 400 万三角形及内存限制。测试配额不足、目录失联、只读、锁占用、中文长路径、取消和回退。[XtImport](../src/cad/XtImport.cpp) 使用 4 MiB 分块读取，[XtReader](../src/cad/XtReader.cpp) 原地解码。核对 MSVC x64 长度运算、转义扩展、截断和中途取消。稀疏文件只可证明尺寸分支，真实解析和命中需要有效输入。

## 5　复测与回传

**聚焦回归**　完整 GUI 配置后可从源码根目录单独复跑。最终再跑一次含 `--gui --stage` 的完整验证。

```powershell
cmake --build --preset win11
if ($LASTEXITCODE) { throw '重新编译失败' }
ctest --preset win11 -R '^(step_import|step_outline|step_preview|step_cache|step_equivalence|import_budget|import_policy|xt_reader|xt_import|visibility|viewport|occlusion|preview_view)$' --output-on-failure
if ($LASTEXITCODE) { throw '聚焦验证失败' }
```

**跨进程重开**　只在本地将 `RCV_STEP_FILE` 和 `RCV_XT_FILE` 指向已授权、可完整读取且含可测直边的模型。X_T 基准按米读取。用同一构建刚生成的 stage 提供运行库和资源。以下只设置当前 PowerShell 进程，结束后关闭该终端。每种模型均用全新本地缓存，第二次复用同一目录。保留原始输入和用户缓存。

```powershell
$stage = Get-ChildItem .\build\win11\stage -Directory -Filter 'EasyViewer-1.0.1-*' |
    Sort-Object Name -Descending | Select-Object -First 1
if (!$stage) { throw '先完成本轮 --stage' }
# rcv_bench 还需要 SDK 的 Qt6Test.dll，应用部署目录不包含测试库。
$env:PATH = "$($stage.FullName);$sdk\bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $stage.FullName 'platforms'
$env:CSF_OCCTResourcePath = Join-Path $stage.FullName 'occt'
$env:CSF_STEPDefaults = Join-Path $env:CSF_OCCTResourcePath 'XSTEPResource'
$env:CSF_XSMessage = Join-Path $env:CSF_OCCTResourcePath 'XSMessage'
$bench = (Resolve-Path '.\build\win11\Release\rcv_bench.exe').Path
foreach ($model in @($env:RCV_STEP_FILE, $env:RCV_XT_FILE)) {
    if (!$model -or !(Test-Path -LiteralPath $model -PathType Leaf)) { throw '需要本地测试输入' }
    $cache = Join-Path $env:TEMP ('EV-GH-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $cache | Out-Null
    foreach ($pass in 1,2) {
        & $bench --model $model --cache-dir $cache --verify-local --open-only
        if ($LASTEXITCODE) { throw "第 $pass 次打开或精测失败" }
    }
}
```

1. **结果判断**　首轮查看 `cacheBytes`，第二轮确认 `diskHit=true` 且 `reused=false`。无预览的缓存也可以命中。分开记录 `previewMs`、`shadedPreviewMs`、`firstFrameMs`、`waitMs`，无预览填「无」。分别记录 `peakCommitBytes`、`peakWorkingSetBytes` 和首帧对应的当前值。测试后仅清理本次创建的临时缓存。
2. **与原版对照**　用各自目录的 `rcv_bench.exe` 单独新开同一文件，不传 `--cache-dir`，保持同机同电源和视口。另用 `rcv_step_equivalence.exe --model <本地文件> --out <基线.json>` 生成 v1.0.1 的 STEP 快照，新版改用 `--compare <基线.json>`。`tools/compare_windows.py --baseline` 针对更早的 1.0.0，不能直接识别本轮两个同版本号的构建。性能对照方法见[动态调度验证](17-windows-adaptive-import.md)。几何、测量或拒测范围不一致时先定位差异。
3. **W04**　核对 `build/win11/stage/EasyViewer-1.0.1-时间戳/` 的资源和依赖，按[干净机验证](11-windows.md)检查离线启动、加载、测量、导出和退出。保留现有发布包。暂不变更版本、签名、发布或上传。
4. **回传**　按下表提供摘要、Windows 修复补丁及新增文件清单。用 `work/STATUS.md` 记录实际运行范围。原件、缓存、完整路径、私有截图、SDK、原始转储及可识别客户的数据留在本机。

| 项目 | Windows 开发端填写 |
|---|---|
| W01 | 基线与交接包 SHA-256、SDK、配置、编译结果、非 GUI CTest 和五份数值报告 |
| W02 | GPU、驱动、DPI、三组 GUI 实际通过与跳过数、预览交互、终态精测与 F02 GLB |
| W03 | 每种格式和测试模式的次数、首次可见与正式首帧、提交量和工作集峰值、缓存来源、权限差异、失败原因 |
| W04 | 临时部署与干净机结果、仍未测的场景、修改文件和复跑命令 |
