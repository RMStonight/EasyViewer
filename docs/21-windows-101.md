# EasyViewer 1.2.0 · Windows 11 x64 构建

Windows 定稿采用未修改的 OCCT 7.9.3 和 oneTBB。按 [D28](../AGENTS.md) 只使用上游源码。应用层并发与资源保护见 [17](17-windows-adaptive-import.md)，成品验证见 [Windows 测试摘要](../release/Windows测试摘要.md)。

## 用现有 SDK 编译

在工程根目录的 VS 2022 x64 Developer PowerShell 中运行。开发机使用 MSVC 19.43、Windows SDK 10.0.22621、CMake 3.30.5、Python 3.9、Qt 6.12.0 MSVC x64、FreeType 2.15.0、zlib 1.3.2 和 oneTBB 2022.2.0。SDK 放在忽略目录 `work/local/sdk`，与发布文件分开。验证原生窗口时需登录 Windows 图形桌面。

```powershell
$sdk = (Resolve-Path work/local/sdk).Path
$tbb = "$sdk/onetbb/Library"
python -B tools/verify_windows.py --gui --stage --qt "$sdk/lib/cmake/Qt6" --occt "$sdk/occt793/cmake" --resources "$sdk/occt793/src" --tbb "$tbb/lib/cmake/tbb" --dll-dir "$tbb/bin" --dll-dir "$sdk/occ/Library/bin" --zlib "$sdk/occ/Library"
if ($LASTEXITCODE) { throw 'Windows 验证失败' }
cmake --build --preset win11 --target run_win11
```

验证入口执行 Release 编译、CTest、五份数值报告、原生 GUI、独立 GLB 及临时部署。开发启动目标负责设置运行库路径。Windows 的正式配置会拒绝私有内核标记、版本不匹配和缺少 oneTBB 的环境。

## 生成 Windows 附件

在同一环境完成验证后执行。生成器校验 Qt、OCCT、oneTBB 和运行库，检查原生 DLL 依赖以及许可文件，重新解压 ZIP 后在仅含系统目录的 PATH 下启动并检查示例。为防误覆盖，生成器在同名 ZIP 或校验文件已存在时退出。

```powershell
python -B tools/package_windows.py --runtime "$sdk/occ" --tbb "$sdk/onetbb"
if ($LASTEXITCODE) { throw 'Windows 打包失败' }
Get-FileHash -Algorithm SHA256 release/EasyViewer-1.2.0-Windows-x64.zip
```

正式文件为 `release/EasyViewer-1.2.0-Windows-x64.zip` 和同名 `.zip.sha256`。发布正文中的 Windows 内容见 [v1.2.0.md](../release/v1.2.0.md)。macOS 附件由对应环境生成。无需上传开发 SDK、工程交接包或测试资料。

## 需要重建 OCCT 时

使用原始 `OCCT-7_9_3.tar.gz`，验证 SHA-256 后从上游源码构建。构建脚本会检查上游归档和十个关键文件的 SHA-256。需要 Ninja、tar、x64 编译环境、FreeType 和 oneTBB。已存在的 SDK 无须重建。下面使用新的目录，验证时将上方的 occt793 改为 occt793-new。

```powershell
python -B tools/build_occt_windows.py --archive $archive --work build/occt793 --install "$sdk/occt793-new" --tbb "$sdk/onetbb/Library" --freetype "$sdk/occ/Library"
```

`$archive` 是上游归档的本地路径。Qt 目录需包含部署工具、插件和 SBOM。oneTBB 目录由 tbb 和 tbb-devel 2022.2.0 的 Windows x64 wheel 安装生成。FreeType 和 VC++ 前缀应保留 conda-meta、组件原始许可和包元数据，供打包核验。
