# EasyViewer 1.2.0 · Windows 11 x64 验收摘要

2026 年 12 月 31 日 · W01–W04 / T23-K3-5

Windows 本机 Release 回归通过。5 份指定 SLDPRT 原件均显示保存网格，并在后台核验后开放局部精测。3 份仍有缺面，不能用于整件精确包围盒或剖切。SLDPRT 保持实验性标识。未取得同配置源 CAD 的独立尺寸对照。

## 5 份原件的实窗结果

P1 至 P5 按 PowerShell 的 `Sort-Object FullName` 升序编号。可测面指至少有一个已核验特征的面。分母只计有显示网格的面，整件是否完整另列。下表的时间单位为毫秒。

| 编号 | 布局 | 显示网格 | 无网格面 | 可测面 / 非空显示面 | 首帧 | 精测就绪 | 首次出值 | 首次重绘 |
|---|---:|---|---:|---:|---:|---:|---:|---:|
| P1 | 11000 | 部分 | 32 | 27,174 / 32,664 | 2,280.77 | 4,459.42 | 1.49 | 33.09 |
| P2 | 18000 | 完整 | 0 | 1,365 / 1,498 | 137.70 | 274.42 | 1.46 | 8.82 |
| P3 | 6000 | 部分 | 94 | 31,766 / 38,914 | 5,730.73 | 10,933.05 | 2.11 | 46.24 |
| P4 | 6000 | 部分 | 163 | 52,973 / 63,499 | 7,802.71 | 15,688.52 | 2.16 | 45.63 |
| P5 | 18000 | 完整 | 0 | 4,706 / 6,661 | 326.95 | 1,347.19 | 12.78 | 22.07 |

- P4 的 163 个无网格面包含 5 个被隔离的面。未向空面、未核验边界或显示三角形授予精测权限。P2、P5 的整件包围盒仅为网格估算。
- 每件用独立进程测一次首帧和精测就绪。从已就绪的窗口发起打开开始计时，两列共用起点。首次出值、重绘另用一个进程测量，均从首次有效圆柱直径点击按下起算，重绘包含出值。系统文件缓存未清空。这组单次观测不能代替多轮基准或物理输入延迟。
- 每件实际点选圆柱直径、圆边直径、圆心距、直边长度、两点距离、点至直线、点至平面、平行面距离、平面夹角、轴线距、弧长及直边间最小距离。12 项各测 2 次，共 120 次有效测量，60 个场景无失败、无不可用项。另复核 180 次视图重绘，标注、选取来源、坐标和量值保持一致。
- 使用同一 Release 生产库和独立 QtTest 入口，将交接测试中打开动作的直接触发改为发送 Ctrl+O。逐件验证文件对话框、拖放、网格先显示、核验后开启局部精测和 M 键切换。对话框用 Qt 控件，未人工操作 Windows 系统选文件框。
- 使用 K0 重读原始几何，核对 893,424 次特征引用和 1,071,709 次量值。最大长度差约 9.92 × 10⁻¹¹ mm，最大位置差约 5.51 × 10⁻¹² mm，最大角度差约 1.71 × 10⁻¹³°。另检查 140,423 次圆边和 37,347 次圆柱直径，存在重叠，不与总数相加。数据来自同一文件的原始记录复算，仅证明本次所覆盖对象的内部一致性。
- 以 P1、P5、P2、P3、P4 的顺序连续切换 3 轮。15 次建立索引，10 次重载完全一致，执行 141,270 次量测。拒绝 15 次来源不符、10 次旧代次选择及 30 次同代跨文件选择。原件测试前后的 SHA-256 全部一致，未在报告中记录原件路径或摘要值。

## 编译和回归

- Windows 11 家庭中文版 x64 build 26200，AMD Ryzen 7 7730U，VS 2022 17.13.6、MSVC 19.43.34810、Windows SDK 10.0.22621、CMake 3.30.5、Python 3.9.10 x64。Qt 6.12.0、原版 OCCT 7.9.3、oneTBB 2022.2.0、FreeType 2.15.0、zlib 1.3.2。独立构建，开启 SLDPRT、测试和原生窗口测试。
- 交接清单 320 项、9 份合成样件、44 个验收用例及 50 项量值定义核对通过。生产代码、测试和构建脚本与交接包一致，无 Windows 适配补丁。额外测试工具放在独立构建目录，未打入成品。
- CTest 非图形 48/48、图形 4/4，包含全部 8 项 SLDPRT 测试。SLDPRT 窗口、视口、遮挡、预览的 QtTest 分别通过 6、40、5、6 项，均无跳过。GLB 导出和 PNG 中共 3 个 NTFS 符号链接子项因权限不足跳过。未改动系统权限。
- M2、M3、M4、M6、M7 数值核对分别为 7/7、19/19、34/34、50/50、50/50。F01 孔距 80.00 mm、F02 间隙 15.00 mm、F03 长度 50.80 mm。F02 窗口导出 GLB 独立回读通过。轴承装配 39 个实例，孔径 20.00 mm、孔距 184.00 mm，复查了标注截图和剖切回归结果。
- 合成件覆盖仅预览拒测、空面、透明与隔离、损坏文件回退、首次标注和静态轴。三代合成件另按正反序各重载三轮，错误来源、旧代次及同代其他文件的选取均拒绝。K0 合成测量共 84 次，最大位置或尺寸差 1.43 × 10⁻¹⁴ mm 以内。
- 正式编译中测试代码有 C4310、C4456、C4458、C4701 警告。C4701 位于可靠性工具的量测模式选择，当前枚举分支均已处理。Qt 头文件有 C4702。离屏控件测试有平台插件能力提示。
- Qt 原生窗口检测到一块屏幕，DPR 为 2。最小化恢复、连续缩放窗口、最大化、拾取、遮挡、标注和静态轴通过。用进程级 QT_SCALE_FACTOR 补测 100%、125%、150%、175%，各 6/6。五档投影、悬停与点选最大偏差 1.1039 逻辑像素，限值 2。未改变系统缩放设置。

## 成品核对与边界

- [免安装 ZIP](https://github.com/RMStonight/EasyViewer/releases/download/v1.2.0/EasyViewer-1.2.0-Windows-x64.zip) 共 32,507,761 字节，发布版附[校验清单](https://github.com/RMStonight/EasyViewer/releases/download/v1.2.0/SHA256SUMS)。SHA-256 为 `ad864aa24f22210a3d51c344a0e8f96c551bf59eeecf37c7f12882101b59879b`。已核对根目录附件与交接构建的原始 ZIP 逐字节相同。完整解压后运行 EasyViewer.exe，保留相邻文件和目录。
- 包内清单覆盖 169 个文件，另含 SHA256SUMS。47 个 x64 二进制模块通过架构与依赖扫描。核对上游 OCCT、Qt 插件、VC++ 运行库、oneTBB、FreeType 和 zlib 的来源及许可材料。主程序与交接阶段的 Release 输出相同，文件和产品版本均为 1.2.0，未签名。
- 中文、空格与 Ω 路径下重新解压，仅给子进程保留系统 PATH，验证空启动、图标、STEP 多窗口、IGES、GLB、X_T、正常退出。另用根目录附件的解压副本逐一打开 5 份 SLDPRT 原件，核对标题、实际加载模块及正常退出。上述点击量测和复算由同源 Release 测试程序完成。
- 未测独立无开发工具的 Windows 11 干净机断网、物理跨屏、真实触控板、休眠唤醒、持续系统内存压力、长稳、独立留出件及本轮 macOS 成品。该记录来自 Windows 构建端。双平台附件核验见[发布记录](../docs/08-release.md)。T23-K3-6 的同配置源 CAD 对照仍暂缓。

## 根目录复跑入口

在 VS 2022 x64 Developer PowerShell 中从工程根目录执行。先按[Windows 构建说明](../docs/21-windows-101.md)准备 SDK。成品保留原始 ZIP，验证时无需重新打包。原件仅在本机传参。

```powershell
$sdk = (Resolve-Path work/local/sdk).Path
python -B tools/verify_windows.py --gui --stage --qt "$sdk/lib/cmake/Qt6" --occt "$sdk/occt793/cmake" --resources "$sdk/occt793/src" --tbb "$sdk/onetbb/Library/lib/cmake/tbb" --dll-dir "$sdk/onetbb/Library/bin" --dll-dir "$sdk/occ/Library/bin" --zlib "$sdk/occ/Library"
if ($LASTEXITCODE) { throw '验收失败' }

$bin = (Resolve-Path build/win11/Release).Path
$env:PATH = "$sdk/bin;$sdk/occt793/bin;$sdk/onetbb/Library/bin;$sdk/occ/Library/bin;$env:PATH"
$env:CSF_OCCTResourcePath = "$sdk/occt793/src"
$env:CSF_ShadersDirectory = "$sdk/occt793/src/Shaders"
$env:CSF_STEPDefaults = "$sdk/occt793/src/XSTEPResource"
$env:CSF_XSMessage = "$sdk/occt793/src/XSMessage"
# $model 为本机授权原件的绝对路径
& "$bin/rcv_sldprt_probe.exe" --model $model
& "$bin/rcv_sldprt_open_speed.exe" --model $model --expect exact
& "$bin/rcv_sldprt_speed.exe" --model $model --available --verify-views --samples 2
& "$bin/rcv_sldprt_k0.exe" --model $model --verify-geometry --verify-round
& "$bin/rcv_sldprt_gui_tests.exe" --model $model openRoutes
# $models 按上文的切换顺序保存五份原件路径
$inputs = foreach ($file in $models) { "--model"; $file }
& "$bin/rcv_sldprt_reliability.exe" --rounds 3 --versions "11000,18000,18000,6000,6000" --expect "exact,exact,exact,exact,exact" @inputs
```
