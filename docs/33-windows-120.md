# EasyViewer v1.2.0 · Windows 11 x64 交付与验收

Windows 端使用本次快照完成原生编译、桌面验收和打包。基线为 `v1.1.1`（`eb6b83aa95166e85395f6e27d13d328d7c30ccda`），包含到 T23-K3-5 的全部工作树变化。Mac 发布构建已通过 52 项 CTest 和五份原件的实窗复测。Windows 1.2.0 已完成[本机回归和免安装包验收](../release/Windows测试摘要.md)。以下步骤用于复跑原始交接包。无需从远端获取开发分支。

## 1　核对交付物

将 `EasyViewer-1.2.0-Windows-handoff.zip` 和 `.zip.sha256` 放在同一文件夹。在登录了图形桌面的 VS 2022 x64 Developer PowerShell 中执行。请使用一个不存在的本地短路径，避开已安装的程序、SDK 和现有工程。

```powershell
$ErrorActionPreference = 'Stop'
$zip = 'EasyViewer-1.2.0-Windows-handoff.zip'
$expected = ((Get-Content "$zip.sha256" -Raw).Trim() -split '\s+')[0]
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $expected) { throw '交付包校验失败' }
$dest = 'C:\EV120'
if (Test-Path $dest) { throw '请换用全新目录' }
Expand-Archive -LiteralPath $zip -DestinationPath $dest
Set-Location "$dest\EasyViewer-1.2.0-Windows-handoff"
python -B handoff.py
if ($LASTEXITCODE) { throw '文件校验未通过' }
```

- `source/` 是完整源码，包含新增读取器、测试代码、工程配置、资源、说明、公开合成样件和 QA 基线。推荐直接使用此目录。不要再对它应用补丁。
- `changes.tsv` 列出每个变化文件的状态与前后摘要。`SHA256SUMS` 覆盖随附文件。未附 SDK、供应商原件、模型缓存、Mac 二进制、历史测试输出、开发路径或私钥。
- 使用现有 Git 工程时，在原仓库的独立工作树上执行下列可选命令。若 Windows 端已有其他改动，按文件清单合并。补丁已含全量变化，无需叠加旧补丁。

```powershell
$base = 'eb6b83aa95166e85395f6e27d13d328d7c30ccda'
$patch = 'C:\EV120\EasyViewer-1.2.0-Windows-handoff\v1.1.1-to-v1.2.0.patch'
if ((git rev-parse 'v1.1.1^{commit}') -ne $base) { throw '基线不符' }
git -c core.autocrlf=false worktree add --detach ..\EV120-src $base
if ($LASTEXITCODE) { throw '创建工作树失败' }
Set-Location ..\EV120-src
git -c core.autocrlf=false apply --check --binary $patch
if ($LASTEXITCODE) { throw '补丁预检失败' }
git -c core.autocrlf=false apply --binary $patch
if ($LASTEXITCODE) { throw '补丁未应用' }
git diff --check
git status --short --untracked-files=all
```

## 2　W01–W03 编译与验证

沿用已验证的 Windows 11 x64 开发环境，使用 VS 2022 MSVC v143、Windows SDK、CMake 3.25+、64 位 Python 3.9+、Qt 6.12 MSVC x64、原版 OCCT 7.9.3 动态库、oneTBB 2022.2.0 和 FreeType。新增 x64 zlib，需头文件、链接库及动态链接时使用的 DLL。不要引入自定义 OCCT 补丁。不要复用旧构建缓存。

完整交付包内，请在含 `handoff.py` 的顶层运行。下列 SDK 示例沿用 [Windows 构建说明](11-windows.md)和旧版安装布局。请将示例根目录换为实际路径。

```powershell
Get-Command cl,rc,dumpbin,cmake,ctest,python
$sdk = 'D:\SDK\EasyViewer'
python -B handoff.py --sdk "$sdk" --package
if ($LASTEXITCODE) { throw 'Windows 验证或打包失败' }
```

入口先核对源码和合成件，再运行 `tools/verify_windows.py --gui --stage`。默认使用 SDK 中的 `lib/cmake/Qt6`、`occt793/cmake`、`occt793/src`、`onetbb/Library` 与 `occ/Library`。若 zlib 安装在独立位置，可追加 `--zlib 'D:\SDK\zlib'`。优先选用同一运行库前缀中可由包元数据追溯的 zlib DLL。缺失许可或来源校验失败时先补齐材料。省略 `--package` 可只做验证和临时部署。若 SDK 布局不同或使用补丁工作树，按 [Windows W01–W04](11-windows.md) 分步传参，再运行 [免安装打包脚本](../tools/package_windows.py)。

- 核对 `RCV_ENABLE_SLDPRT=ON`，实际注册的 CTest 全部通过，包括八个 SLDPRT 测试、视口、遮挡与预览。检查原生窗口日志和跳过项。五份数值报告应通过 7、19、34、50、50 项检查，F02 窗口 GLB 独立回读成功。
- 在真实桌面测试中文路径、拖放、Ctrl+O、M 键、窗口缩放、遮挡与跨屏。先显示保存的网格，活动配置、原始体面及位置核验通过才允许局部精测。核对「仅预览」拒测、透明对象、空面隔离、首次标注和静态轴。保留原始曲线和载面的双精度计算。
- 若有获准的模型，在完成运行库和 OCCT 资源路径配置的终端，按 [K3-5 实测口径](32-sldprt-k35.md) 用 `build/win11/Release/rcv_sldprt_open_speed.exe --model <本机模型> --expect exact` 和 `rcv_sldprt_speed.exe --model <本机模型> --available --verify-views --samples 2` 测试。分别记录 6000、11000、18000 的首帧、精测就绪、出值及重绘时间。没有原件的项目列为未测，避免写入客户信息。

## 3　W04 成品和回传

验证成功且传入 `--package` 后，入口调用现有打包程序核对应用版本、运行库、DLL 来源、平台插件、许可和架构。脚本重新解压候选 ZIP，检查清单，并用仅含系统目录的 PATH 进行图形启动测试。任何一步报错都会停止流程。另在无开发工具的 Windows 11 x64 上验证离线启动、文件打开、测量、导出和退出。不能执行的项目记录为未测。

请交回以下文件，保留最终 ZIP 的原始字节。

1. `source/release/EasyViewer-1.2.0-Windows-x64.zip` 和同名 `.zip.sha256`。
2. 本轮 Windows 测试摘要，含系统和工具链版本、通过和跳过数、图形桌面与离线检查、签名情况和未测范围。仓库里的旧版 Windows 摘要仅供历史参考。
3. 若 Windows 适配改动了源码，另附差异和验证结果。共享代码改动需复核 Mac 成品。请勿回传 SDK、客户原件、缓存或原始日志。源码交付 ZIP 单独保留，公开发布时只使用验收后的成品。
