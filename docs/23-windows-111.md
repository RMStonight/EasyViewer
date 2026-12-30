# EasyViewer 1.1.1 · Windows 11 x64 导入修复交接

目标是把 v1.1.0 的两项导入修复带到 Windows，完成 W01–W04，并交回免安装包和脱敏测试结果。基线为 `v1.1.0`，提交 `13737221ed895fbd68d43fde4c4c46c0bc6cb23a`。交接时的任务已完成 Windows 本机复测，见[测试摘要](../release/Windows测试摘要.md)。Mac 结果见[验收摘要](../release/验收摘要.md)。

## 接入方式

**推荐直接编译交接包中的 `source`。** 它已包含本轮修改。将 ZIP 和同名 `.sha256` 放在一起，用 PowerShell 核对后完整解压到新的本地 NTFS 短路径。在解压后的顶层目录运行 `python -B handoff.py`，校验清单和 9 份合成样件。不要将交接包解压到已安装的程序或已有工程中。

**已有 Git 工程也可以只应用一份补丁。** `v1.1.0-to-v1.1.1.patch` 包含完整源码与文档改动。`import-fix-only.patch` 仅含 4 个生产文件、4 个测试文件、CMake 版本和随 Windows 包附带的使用说明。Windows 上次交回的源码若保留有独立文档改动，优先选后者。两份补丁包含相同的修复，无需叠加。文件摘要见 `changes.tsv`，路径以源码根目录为准。

在现有 Git 工程根目录执行下列命令。假定解压后的交接包与原工程同级。准备独立工作树，遇到冲突请先核对文件摘要和本地修改。

```powershell
$ErrorActionPreference = 'Stop'
$base = '13737221ed895fbd68d43fde4c4c46c0bc6cb23a'
$patch = (Resolve-Path '..\EasyViewer-1.1.1-Windows-handoff\v1.1.0-to-v1.1.1.patch').Path
if ((git rev-parse 'v1.1.0^{commit}') -ne $base) { throw '基线不符' }
git -c core.autocrlf=false worktree add --detach ..\EV111 $base
if ($LASTEXITCODE) { throw '创建工作树失败' }
Set-Location ..\EV111
git -c core.autocrlf=false apply --check --binary $patch
if ($LASTEXITCODE) { throw '补丁预检失败' }
git -c core.autocrlf=false apply --binary $patch
if ($LASTEXITCODE) { throw '补丁应用失败' }
git diff --check
git status --short --untracked-files=all
```

## W01–W02 · 编译和桌面回归

使用已登录图形桌面的 VS 2022 x64 Developer PowerShell。沿用 v1.1.0 的 MSVC v143、Windows SDK、CMake 3.25+、Python 3.9+、Qt 6.12.0 MSVC x64、原版 OCCT 7.9.3 动态库、oneTBB 和 FreeType。SDK 不随包。保留 [D28](../AGENTS.md) 和原有的 [SDK 布局](21-windows-101.md)。无需新建 VS 工程、安装插件或修改几何内核。

使用完整交接包时，在顶层运行 `python -B handoff.py --sdk "D:\SDK\EasyViewer" --package`，把示例路径改为现有 SDK 根目录。入口先核验交接文件，再编译、运行全部回归、部署及打包。若只做编译和回归，可省略 `--package`。若使用独立工作树或 SDK 布局不同，在源码根目录按下列方式运行。

```powershell
$ErrorActionPreference = 'Stop'
Get-Command cl,rc,dumpbin,cmake,ctest,python
$sdk = (Resolve-Path 'D:\SDK\EasyViewer').Path
$tbb = "$sdk\onetbb\Library"
$sdkArgs = @(
  '--qt', "$sdk\lib\cmake\Qt6",
  '--occt', "$sdk\occt793\cmake",
  '--resources', "$sdk\occt793\src",
  '--tbb', "$tbb\lib\cmake\tbb",
  '--dll-dir', "$tbb\bin",
  '--dll-dir', "$sdk\occ\Library\bin"
)
python -B tools/verify_windows.py --gui --stage @sdkArgs
if ($LASTEXITCODE) { throw 'Windows 构建、测试或部署失败' }
cmake --build --preset win11 --target run_win11
```

在 `work/local/win11-*/` 核对非图形 CTest 41 项及 `viewport`、`occlusion`、`preview_view` 三项 GUI 测试。逐项记录失败和跳过。M2、M3、M4、M6、M7 应分别通过 7、19、34、50、50 项，F02 窗口导出的 GLB 需独立回读。检查可执行文件版本和产品版本均为 1.1.1。

## W03 · 两项修复的验收重点

| 范围 | 生产路径及回归 | 应观察到的结果 |
|---|---|---|
| STEP 闭壳面列表 | `StepImport.cpp`、`StepTopologyPlan.cpp/.h`、`step_import` | 同一闭壳多处面指向边环时，仅在 OCCT 报错位置和原始类型逐项吻合时恢复。保留被错引的完好零件。通过共边、方向和连通性检查的面只能作预览。反向错误、无关孤立面、坐标异常和关闭恢复均不得放宽权限 |
| X_T 28101 | `XtReader.cpp`、`xt_reader`、`xt_import` | 交线节点 38 在 28101 和 30000 中分别用 12 和 13 个字段。检查头与正文冲突、字段错位、未知布局拒绝。米转毫米只做一次，近似边界不可精测 |
| 窗口与缓存 | [Windows 验收流程](11-windows.md) | 复核中文路径、首次打开与缓存重开、局部测量、恢复片体拒测及部分 GLB 提示。部分模型禁用整模精确包围盒和剖切。原始文件只读，不清空用户缓存 |

测试使用随包合成件，在临时目录生成异常输入。另有获准原件时，可以本地补测。若无原件，记录未测。请勿在共享记录附上模型、缓存、路径或私有截图。

## W04 · 验证成品和回传

若已通过交接入口的 `--package` 打包，直接核对产物。手工流程在桌面回归和临时部署通过后运行以下命令。

```powershell
python -B tools/package_windows.py --runtime "$sdk\occ" --tbb "$sdk\onetbb"
if ($LASTEXITCODE) { throw 'Windows 免安装包验证失败' }
Get-FileHash -Algorithm SHA256 release\EasyViewer-1.1.1-Windows-x64.zip
```

检查独立目录解压、仅系统 PATH 的启动、中文路径及缺少开发工具时的离线运行。交回 `release/EasyViewer-1.1.1-Windows-x64.zip`、同名 `.sha256`、本轮 Windows 测试摘要及必要的源码差异。标明编译环境、测试数、跳过项、未测项和签名状态。交接包无需作为发布附件上传。
