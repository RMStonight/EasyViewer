# Windows 11 x64 开发交接

**从 W01 开始。** 先按 [0.1.10 → 1.0.0 升级清单](16-windows-upgrade.md) 同步完整源码。当前以 EasyViewer 1.0.0 为基线，Windows 的源码、构建入口、测试和本地部署脚本已准备好。维护者已提供 Windows x64 编译包，附带运行库。以下是从源码复建和补齐实机验证的步骤。本仓库的 stage_win11 目标仍按开发测试目录处理，不收集编译器运行库。macOS 保持独立的构建目录和验收流程。

## 直接交给 Windows 上的 Codex

在 Windows 本地打开包含本次修改的仓库根目录，复制这一段即可。若使用未携带 `.git` 的源码压缩包，先解压到独立目录，确认能看到 `CMakePresets.json` 和 `tools/verify_windows.py`，按源码快照记录版本，跳过 Git 检查。

```text
请在 Windows 11 x64 上继续 EasyViewer 适配。先检查 git status 和当前版本，读 AGENTS.md、README.md、work/STATUS.md 的 D20、docs/06-plan.md、docs/11-windows.md、docs/16-windows-upgrade.md。核对 CMake 版本为 1.0.0，确认包含新的缓存、拓扑隔离、资源控制和坐标轴文件。用户已明确同意 Windows 适配，首版的 macOS 限制按 D20 调整。用现有 win11 预设和 tools/verify_windows.py，依次完成 W01–W04，实际编译、修复、运行测试和验证本地测试包。先查已有的 MSVC、Windows SDK、Qt、OCCT 及第三方 DLL，缺少时说明准确缺项，避免全局改动。沿用共同的几何与测量实现，平台差异隔离在 WIN32 / Q_OS_WIN 分支。保留 macOS 的 Cocoa 路径、构建预设、fixtures 和 qa/expected.json，不降低判据，不在测试中硬编码返回值。只用本地公开样件和 bearing_demo，不上传资料。无图形会话时先完成非交互测试和能做的部署检查。每步在 work/STATUS.md 记录版本、可复跑命令、真实结果、失败原因与未测项。最后提供 exe 位置、启动方法、依赖和剩余阻塞。未经要求不提交、推送或发布。
```

## W01 · 编译和数值回归

建议先在本机 NTFS 目录中使用 Visual Studio 2022 的 x64 Developer PowerShell。命令均从仓库根目录执行，例子中的 SDK 目录须换成本机实际位置。不要复制 Mac 的 build 目录或 CMake 缓存。

| 依赖 | 要核对的项目 |
| --- | --- |
| Windows 11 x64、Visual Studio 2022 | 安装 C++ 桌面开发、MSVC v143、Windows SDK，能找到 cl、rc、dumpbin。首测选 x64 Release 和动态运行库 |
| CMake 3.25+、Python 3.9+ | 启动目标使用 [cmake -E env --modify](https://cmake.org/cmake/help/v3.25/manual/cmake.1.html#run-a-command-line-tool)。Python 只用于开发验证，无额外 Python 包 |
| Qt 6.12 MSVC 2022 x64 动态库 | 需要 Core、Gui、Widgets、Test、平台插件及 windeployqt。最低 6.11，导出使用 [QTemporaryFile::renameOverwrite](https://doc.qt.io/qt-6/qtemporaryfile.html#renameOverwrite)。见 [Qt 支持的 Windows 工具链](https://doc.qt.io/qt-6/windows.html) |
| OCCT 7.9.3 动态库 | 与 Qt 的架构和运行库匹配。需要头文件、导入库、Release DLL、资源和 [CMake 导出目标](../cmake/OCCT.cmake)，包含 TKOpenGl、TKDESTEP、TKDEIGES、XCAF、TKFillet 和 TKBO。核对该 SDK 实际使用的 FreeType、TBB 等依赖 |
| 显卡驱动 | 本地交互桌面可创建 OCCT 所需的 OpenGL 上下文。核对实际显卡和驱动，记录是否为远程桌面 |

```powershell
if (Test-Path .git) { git status --short --branch }
Get-Command cl,rc,dumpbin,cmake,ctest
cmake --version
cmake --list-presets
py -3 --version
py -3 tools/check.py
py -3 tools/verify_windows.py --qt 'C:\Qt\6.12.0\msvc2022_64\lib\cmake\Qt6' --occt 'C:\SDK\occt\cmake'
```

- `--qt` 和 `--occt` 分别指向含 `Qt6Config.cmake` 和 `OpenCASCADEConfig.cmake` 的目录。用 Python 可执行文件替代 `py -3` 也可以。
- OCCT 默认资源不正确时加 `--resources 'C:\SDK\occt\data\resources'`，目录下应有 Shaders、XSTEPResource、StdResource、UnitsAPI、Textures、XSMessage、SHMessage 和 BOPAlgo。依赖分散时可多次追加 `--dll-dir 'C:\SDK\thirdparty\bin'`。请使用实际的 Release DLL 目录，保持系统 PATH 不变。
- [验证脚本](../tools/verify_windows.py)使用 [win11 预设](../CMakePresets.json)配置到 `build/win11`，编译全部默认目标并运行非图形 CTest。再次执行可沿用缓存。更换 SDK 时请重新指定相应参数，检查旧资源与 DLL 目录。架构或编译器主版本变更应使用独立目录。
- 目标程序为 `build/win11/Release/EasyViewer.exe`。日志和五份 JSON 报告写入 `work/local/win11-时间戳/`。第一次先核对 9 份合成输入的哈希。预期非交互 CTest 35/35，M2、M3、M4、M6、M7 各为 7、19、34、50、50 项，含独立 GLB 检查。仅通过 `tools/check.py` 输入预检不算达标。
- 如果出现找不到头文件、链接符号或 DLL，先对照 [Windows 构建设置](../cmake/Windows.cmake)和本机 SDK 的导出名称、IMPORTED_LOCATION_RELEASE、IMPORTED_IMPLIB_RELEASE。用 `dumpbin /dependents build\win11\Release\EasyViewer.exe` 追查依赖。将适配集中在 CMake 中，勿提交个人安装路径。

修复后可先缩小复测范围，最后仍需运行整套验证。

```powershell
cmake --build --preset win11
ctest --preset win11 -R '^(step_import|other_import|camera|png|glb_export|import_budget)$' --output-on-failure
py -3 tools/verify_windows.py
```

## W02 · 原生窗口、跨屏与测量

```powershell
cmake --build --preset win11 --target bearing_demo
cmake --build --preset win11 --target run_win11
```

`run_win11` 注入开发用 DLL 和资源路径，关闭程序后命令返回。Visual Studio 中也可选择 EasyViewer 启动。开发目录中的 exe 单独双击可能缺库。

1. 打开 `build/win11/BearingAssembly.step`，对照 [README 截图](../README.md)。应有 39 个零件实例，整模约 220.00 × 143.00 × 108.50 mm。按 M，取底板前排两个沉孔顶部外圆的圆心，核对 Ø20.00 mm、中心距 184.00 mm。按 S，XZ 平面位置 81 mm，翻转后核对轴心剖切。
2. 用 [F01](../fixtures/F01_mount.step) 核对孔距 80.00 mm，用 F02 核对实例独立显隐、透明与 15.00 mm 间隙，用 F03 核对 2 英寸为 50.80 mm。验证遮挡、七项工具、辅助几何、标注、剖切与 PNG。数值以 [05](05-geometry.md) 和 [07](07-validation.md) 为准。
3. 在 100%、125%、150%、175%、200% 下测旋转、拖动、缩放、回点、跨显示器移动、最小化还原、休眠唤醒、关窗及多次打开。核对 QPA 为 windows，记录逻辑尺寸、物理尺寸和误差。没有的硬件或倍率写「未测」。
4. 黑屏、闪烁或坐标偏移优先查 [WinView.cpp](../src/platform/windows/WinView.cpp)、[Viewport.cpp](../src/view/Viewport.cpp) 与 [应用清单](../resources/windows/EasyViewer.manifest)。Qt 管理 HWND，OCCT 用 [WNT_Window](https://raw.githubusercontent.com/Open-Cascade-SAS/OCCT/V7_9_3/src/WNT/WNT_Window.cxx) 包装子窗口。应按客户区物理像素拾取，避免再次乘缩放系数。见 [Qt 高 DPI 说明](https://doc.qt.io/qt-6/highdpi.html)。

## W03 · 文件、资源和桌面回归

在已登录且能显示本地窗口的桌面上运行。原生窗口用例执行期间保持鼠标和焦点稳定。

```powershell
py -3 tools/verify_windows.py --gui
```

- 该命令另注册并运行 viewport 和 occlusion，保存视口证据并用独立脚本复读 `F02-ui.glb`。检查 gui.log 中的实际通过、失败和跳过数。Mac 的参考值为窗口 31 项、遮挡 5 项。中断应保留首轮日志，定位原因后复跑。GUI 未执行时不能计作通过。
- 核对 Ctrl+O、多选、拖放、命令行中文文件名、Ctrl 加选、Alt 拖动、中键旋转、右键平移、水平滚轮与触控板。文件队列逐一读取，加载失败或取消后原窗口仍能操作。资源管理器多次启动是否合并到同一进程另行决策，当前未做进程间转发。
- STEP 使用宽字符流。IGES 使用只读锁和 [OCCT 文件接口](https://raw.githubusercontent.com/Open-Cascade-SAS/OCCT/V7_9_3/src/OSD/OSD_OpenFile.cxx)。实测本地中文、空格、Ω、超过 260 字符路径、CRLF、被独占文件、坏文件及导出冲突。验证拒绝 UNC、设备路径与 NTFS 附加数据流。记录系统的[长路径条件](https://learn.microsoft.com/en-us/windows/win32/fileio/maximum-file-path-limitation)，不要擅改系统策略。
- 用只读、占用和已存在的目标检查 PNG、GLB 保存失败时旧内容完整。在 ctest.log 中搜索 `SKIP NTFS`。符号链接创建权限不足时测试会打印错误码 1314 对应的跳过提示，该子项单列「未测」。不要为测试关闭系统安全保护。
- [内存实现](../src/platform/windows/Memory.cpp)同时检查可用物理内存和提交额度，进程用 PrivateUsage。核对低预算拒绝、批量读取、取消及关闭后的资源释放。Windows 的私有提交量和工作集应分别记录。用合成样件回归 X_T、STL、IGES 和 GLB，保留局部测量、近似与缺失标识。

## W04 · 建立本地测试包，验证干净机器

```powershell
py -3 tools/verify_windows.py --gui --stage
```

无桌面时可先运行 `py -3 tools/verify_windows.py --stage`，单独记录 W02 和 W03 的剩余项。只重建测试包可用 `cmake --build --preset win11 --target stage_win11`。

[部署脚本](../cmake/StageWindows.cmake)每次新建 `build/win11/stage/EasyViewer-版本-时间戳/`。[windeployqt](https://doc.qt.io/qt-6/windows-deployment.html) 收集 Qt 及平台插件，[CMake 的运行时依赖扫描](https://cmake.org/cmake/help/latest/command/file.html#get-runtime-dependencies)配合 dumpbin 收集 OCCT 和第三方 DLL，并再次扫描。目录中还应有 qt.conf、occt 资源及 SHA256SUMS。脚本排除编译器运行库，测试机需预先具备兼容的 x64 Visual C++ 运行库。静态依赖扫描无法覆盖所有运行时插件加载。

- 将**整个测试目录**复制到无开发工具、无 Qt 和 OCCT 环境变量的 Windows 11 机器，核对文件哈希。断网从资源管理器启动，验证图标、版本、中文路径、着色器、测量、剖切、截图、GLB 导出回读以及退出。记录系统版本、GPU、驱动、DPI、运行库和实际加载路径。仅用于本地验证，尚无签名安装包。
- 继续分发前还需审查 Qt、OCCT 及第三方依赖的许可材料，确认安装、更新、卸载、签名和文件关联需求。未经明确授权，不注册系统关联或发布。
- 保持 macOS 的 dev、release、Cocoa 视图、应用资源和打包逻辑独立。修改共享代码后需在 Mac 复跑 `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui`。Windows 上无法完成的 Mac 验收写「未测」。所有日志、模型及临时包保留在被忽略的目录，只将脱敏结果写入[工作记录](../work/STATUS.md)。
