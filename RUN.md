# EasyViewer 本机构建与启动

本页适用于 macOS。Windows 11 x64 请从[Windows 构建与验收](docs/11-windows.md)开始。两端均可在配置测试工程后，执行 `cmake --build --preset release --target bearing_demo`（Windows 将 `release` 换为 `win11`），在对应构建目录生成 [README](README.md) 中的 `BearingAssembly.step`。

此版在 Apple M2、macOS 26.3、SDK 26.2、Apple Clang 17、Qt 6.12.0 和 OCCT 7.9.3 下开发。使用 Homebrew 的 qtbase、opencascade 与 Ninja。本机预设按已装依赖的最低二进制版本设置为 macOS 26.0，其他版本和架构未验证。开发构建依赖本机环境。更多记录见 [开发状态](work/STATUS.md)，内测副本的操作说明见 [使用说明](release/README_使用说明.md)。

## SLDPRT 实验版

[1.2.0](release/v1.2.0.md) 包含 [K3-5](docs/32-sldprt-k35.md)，已验证三种布局的部分单一配置文件。以下命令使用系统 SDK 的 zlib 和原版 OCCT 7.9.3，另建验收目录。回退构建可在新目录显式指定 `-DRCV_ENABLE_SLDPRT=OFF`。

```sh
cmake --preset release -B build/release-1.2.0 -DRCV_ENABLE_SLDPRT=ON -DRCV_GUI_TESTS=ON
cmake --build build/release-1.2.0 --parallel 4
ctest --test-dir build/release-1.2.0 -R '^sldprt_' --no-tests=error --output-on-failure
open -n build/release-1.2.0/EasyViewer.app
```

用 ⌘O 的「SOLIDWORKS 零件（实验性）」筛选或直接拖入模型。底栏显示「保存的网格」和可显示体数。通过提示按钮查看空体、含空面的显示体编号，或从「帮助 → 模型加载统计」查看细分数据与耗时。默认采用着色显示，可切换「显示网格边线」。[测试与回退](docs/24-sldprt-plan.md)使用独立目录，私有原件路径只在本机设置。

完整网格可查看近似包围盒。已验证的 6000、11000、18000 单配置布局沿用[方案 C 的 K2](docs/27-sldprt-k2.md)，打开后自动核验原始几何。若核验未通过，仍可查看已打开的网格。看到「可局部精测」后按 M。可点圆柱、圆锥、球面和圆环面查看曲面参数。量边时可选直边长度、弧长或边间最小距离。透明、隐藏、无网格或未核验的对象不可选。无需运行 [K0 逐面重建](docs/25-sldprt-k0.md)。

原件复测只在本机设置 `RCV_SLDPRT_FILE`，将输出保存在本机。第一条适用于三个布局，第二条用于已通过原始几何核验的文件，第三条要求具备全部 19 个场景的几何，适用于 11000 基准件。第四条逐项复读可测特征。完整五件的轮换顺序与统计口径见[实测报告](docs/32-sldprt-k35.md)。

```sh
build/release-1.2.0/rcv_sldprt_open_speed --model "$RCV_SLDPRT_FILE"
build/release-1.2.0/rcv_sldprt_speed --model "$RCV_SLDPRT_FILE" --available --verify-source --samples 21
build/release-1.2.0/rcv_sldprt_speed --model "$RCV_SLDPRT_FILE" --extended --verify-source --samples 2
build/release-1.2.0/rcv_sldprt_k0 --model "$RCV_SLDPRT_FILE" --verify-geometry --verify-round
```
## 编译和启动

v1.0.1 起，两端都使用原版 OCCT。本机选择 Homebrew 的 opencascade 7.9.3。按 [D28](AGENTS.md) 不再尝试优化内核。开发版构建与启动如下。

```sh
bash tools/verify_macos.sh release
open -a "$PWD/build/release/EasyViewer.app" "$PWD/fixtures/F01_mount.step"
```

在没有 Qt 的 Mac 上测试时，需要复制完整的独立 `.app`，保留包内框架、插件、资源及符号链接。内测包携带 Qt、OCCT 等非系统依赖，目标机无需另装 Qt、OCCT 或 Homebrew。不要只取 `Contents/MacOS/EasyViewer`。直接编译出的 `build/dev` 和 `build/release` 应用依赖开发机库。当前独立包仅限 Apple Silicon、macOS 26.0 起，使用本机临时签名，未公证，第二台 Mac 未测。

在工程根目录运行。验证脚本只读测试输入，构建写入 build，日志和数值报告写入 work/local。首次配置前可先运行 `bash tools/doctor_macos.sh`。

```sh
bash tools/verify_macos.sh dev
open "$PWD/build/dev/EasyViewer.app"
```

需要登录桌面的真实窗口回归时运行 `bash tools/verify_macos.sh dev --gui`。它会打开和关闭多个测试窗口，并在本地保存合成样件的视口帧。无图形会话时省略 --gui。将 dev 换成 release 可构建 Release 版。已有其他位置的 Qt 与 OCCT 时，先分别指定 QTDIR、OCCT_ROOT 安装前缀。

手动执行各步的命令如下。

```sh
cmake --preset dev -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase);$(brew --prefix opencascade)"
cmake --build --preset dev
ctest --preset dev
./build/dev/rcv_probe --fixtures fixtures --through M7 --out build/dev/M7.json
python3 tools/check.py --report build/dev/M7.json --through M7
open -a "$PWD/build/dev/EasyViewer.app" "$PWD/fixtures/F01_mount.step"
```

## 一次打开多份模型

按 ⌘O 多选文件，或把本地文件一起拖到三维视口。同一进程为每份模型保留独立窗口，可用「窗口」菜单切换或并排比较。下面的命令可将多份文件交给同一个应用。仅在刻意测试新进程时才加 `-n`。

```sh
open -a "$PWD/build/release/EasyViewer.app" "$PWD/fixtures/F01_mount.step" "$PWD/fixtures/F03_inch.step"
```

应用在后台逐份读取，底栏显示进度。旧模型仍可旋转、选择和测量。读取期间暂停截图、GLB 导出、重载和更改 X_T 单位。STL 逐份确认单位，X_T 默认按米载入。将大型装配交给视口显示时，界面可能短暂停顿。

读取前检查文件大小、格式和 macOS 可用内存，显示前按展开后的几何和实例数复查。估算无法保证峰值用量。内存不足或文件损坏时会跳过该文件，点击底部「未打开」查看原因。Esc 或「取消」撤回当前及等待中的读取，已打开的窗口不受影响。「文件 → 重新载入当前模型」只替换指定窗口。

macOS 1.2.0 对至少 64 MiB 的 STEP 和至少 16 MiB 的 X_T 文件按阶段检查内存。可直接复用时跳过源文件解析预算。大型 STEP 若按大小估算超出余量，会再按记录和曲面数量估算。一般警告时额外保留 256 MiB，余量足够就继续，并减少并行和预览开销。余量不足时等待，压力严重、读数不可用或预算耗尽时停止。加载统计里的读取预算是预计新增量，实际峰值和打开后驻留量会随模型、显示和缓存路径变化。

Windows 1.2.0 沿用上述两种文件的监测起点。先检查会话和磁盘缓存，未命中再核算源文件。X_T 文本和解码表按较小的一项估算，分别为 96 MiB 加源文件的 24 倍、864 MiB 加源文件大小。几何分批和显示提交另行核算。Windows 可见物理内存至少 16 GiB 时，快速估算不足的 STEP 可在 1 GiB 内按结构复核，异常拓扑恢复仍限 320 MiB。可用物理内存和剩余提交量共同限制预算。一般警告下仅符合条件的串行转换允许限额收尾，严重压力、采样失败或超预算仍会停止。见 [Windows 实测](release/Windows测试摘要.md)。

## 打开 X_T

用 ⌘O 选择本地 .x_t 文件。按 Parasolid 米制约定直接读取，内部长度和测量结果使用毫米。若已知尺寸不符，点击右下「源单位 m…」或「文件 → 更改 X_T 源单位…」，选择米、毫米或英寸。修改后会核对原文件并按新单位重新载入，请先保存要保留的标注截图。取消或读入失败时保留旧模型。「重新载入」沿用此窗口的单位，独立打开另一份时恢复默认米。当前源码支持 `SCH_*_28101_13006` 和 `SCH_*_30000_13006` 的特定文本布局和刚性实例，上限 500 MiB。1.1.0 仅含后者。请保留文件中的版本声明，两个版本的交线字段数不同。片体可单独选择、隐藏和透明。树上「部分还原」的项目可能只显示边界或近似曲面。通过右下提示查看数量。仅可量测核验过的几何。边界近似但保留原始平面的面仍可测无限平面的垂距与夹角，不能用作有限面的最小距离输入。部分还原时停用整模精确包围盒和剖切，可改用显示估算。

自动测试使用合成数据。要在本机复测已获准使用的文件，可先将本机路径放入环境变量 RCV_XT_FILE。两项测试都按米读取。第一项做几何和 GLB 回读，第二项在原生窗口操作选择与两点测量。测试只报告汇总值，临时 GLB 随测试结束删除。

```sh
./build/release/rcv_xt_import_tests "$RCV_XT_FILE"
./build/release/rcv_gui_tests xtImport
```

对于具有两条向世界 −X 伸出、沿 Z 分开的圆弧轮廓的样件，可再运行下列检查。测试从曲线求出极点，在俯视图逐一悬停并单击，比较工具输出与两个候选点的空间距离，不保存外部模型截图。

```sh
RCV_TIP_FILE="$RCV_XT_FILE" ./build/release/rcv_gui_tests curveSnaps:twin-contours
```

## 世界包围盒

按 M，选「世界包围盒」。它给出沿模型世界 X、Y、Z 轴的三个跨度，单位为毫米。视口会显示外框，旋转视图不改变数值。点「详情与标注」查看最小点、最大点及来源。

- 关闭剖切，确认单位有效。在视口或左侧装配树选零件，按住 ⌘ 加选。也可先选好再按 M 切换到包围盒。多选计算所有所选件的共同外框。
- 完整 CAD 在没有选择时计算整模，包含隐藏件。也可直接选「整份模型（含隐藏件）」。STL 和完整 GLB 只提供网格近似值。
- 标有「局部测量」的模型仅支持完整零件的精确包围盒。所选范围有缺面、近似面或模型不完整且选中全部时，切到「显示估算（所选或可见）」。选中时只估算所选可见件，点空白取消选择后估算全部可见件。隐藏件、缺面及独立点线不计入显示三角网格范围。界面用 ≈、视口用 ~ 标记。不能用估算值判断精确净空。
- 单位不明、仅预览的文件或估算范围没有可用三角面时无法读数。

## 曲面辅助几何

- 按 M，展开「辅助几何」工具栏，直接点击五个新建按钮之一。窄窗口会换行。在完整可见的 CAD 面上添加曲面点 P、切平面 F、法线 L 或圆柱 / 圆锥轴线 L。添加切线请点曲边。青色预览，单击确认，Esc 取消。切平面小网格与辅助线只表示方向。
- 可先选一个点再建辅助线或切平面。在「已有」列表选择编号，点击「用于测量」、删除或清空。选中曲面点可直接按「过点建切平面」或「过点建法线」。视图改变不影响已建几何。离开测量暂时隐藏，重新载入或关闭清空。
- 点至直线和点至平面按无限延伸计算。要量到指定位置，先在曲面上建立辅助点，使用「两点距离」选取该点和另一个端点。原始曲面缺失或裁剪仅近似的面、纯网格不能代替完整 CAD 面。
- 复测用 `./build/release/rcv_gui_tests constructionTools curveSnaps:mount midpointSnap` 和 `./build/release/rcv_occlusion_tests`。几何回归用 `ctest --preset release -R '^(measure|measure_panel)$'`。

## 圆心与叉尖

- 两点距离可分别指定 A、B 的取点方式。默认「自动」。先捕捉就近的可见顶点、直线段中点或曲线极点，点圆边其他位置取圆心。光标底栏可核对候选。选完 A 可手动换取点方式选 B。直径和半径随 A、B 分别标注。
- 圆心到面用「点至平面 → 取点 → 圆心」。先点圆边，随后点平面。测量取无限延伸平面的垂距。
- 俯视图量叉尖，按 M 后可直接靠近弧顶。有歧义时选「两点距离 → 取点 → 曲线极点」。移到圆弧最靠前处，等菱形出现再点。圆与椭圆按模型的 X、Y、Z 轴求极值，旋转视图不改变位置。弧段端点用「顶点 / 中点」选择。遮挡时可先回普通选择，隐藏遮挡件或将它设为透明。

## 先试安装板

1. 空启动时显示带方向色的 40 × 30 × 20 mm 测试块。中键拖动旋转，右键拖动平移，滚轮围绕指针缩放。触控板双指平移、捏合缩放，保留 ⌥ 左键旋转和 ⇧⌥ 左键平移。F 适应窗口。右下为 XYZ，帮助菜单可查看视口像素和倍率。
2. 用 ⌘O 打开 fixtures/F01_mount.step，或直接拖入。选「前视」（⌘1，从 +Z 观察），点顶部直尺或按 M，在「两点距离」下将「取点」设为「圆心」，依次点左、右上圆边。应得到 80.00 mm。若点错可后退或按 Esc。点「固定」后可继续测同一对边的最小距离，应为 73.50 mm。
3. 固定值只留在当前会话里。隐藏关联零件会暂时隐藏标注。⌘⇧P 以当前视口的物理分辨率保存 PNG，包含可见标注、剖切和临时透明。顶部「详情与标注」可核对和删除固定值。重新载入或关窗时按提示可先截图。
4. 换到 F02_platform.stp，左树可搜索、隔离和恢复。按 S 开启单个剖切面，选 XY，输入 12 mm，切换「翻转」看两侧。剖面无盖板。剖切时暂停新增几何拾取，再按 S 恢复。用「最小距离」选两个实体应为 15 mm。
5. 换到 F03_inch.step，状态栏应为 50.80 × 25.40 × 12.70 mm。再开 F08_invalid.stp，检查失败提示以及保留下来的 F03 是否能继续旋转。正在加载时可取消，不能中断的 OCCT 读入会等安全返回，关窗也可能需要等待。

## 复核鼠标、面与中点

- 前视安装板，将指针放在孔口，滚轮上下滚动时孔口应停在指针下方。右键拖动只改变位置，中键拖动改变朝向。触控板双指滚动默认平移，可在「视图」菜单勾选「双指滚动用于缩放」。
- 普通选择点击一个实体，右键单击「隐藏」并核对左树取消勾选。重新勾选，选中后右键设为「透明」，再选中并取消透明。按 M 确认默认「两点距离」，切换至「平面夹角」，确认悬停整面青色。分别在前、后视图点选板的两侧，确认 A 蓝、B 橙且孔洞未填。交换 A/B 后角度保持 0°。
- 退出测量，再按 M，前视时移到安装板上边中间，底栏应显示线段中点和坐标 (60.00, 60.00, 8.00) mm，空心三角形与顶点的圆圈十字不同。用「两点距离」选上下两条长边中点，得到 60.00 mm。改用「点至平面」选前侧长边中点，切到后视再点背面，得到 8.00 mm。
- 自动复测可运行 `./build/release/rcv_gui_tests mouseNavigation selectionMenu multiBodySelection faceHighlight midpointSnap curveSnaps:mount constructionTools xtUnits largeNavigation`，另运行 `./build/release/rcv_occlusion_tests` 核对遮挡、透明透选与孔洞。这些用例使用合成输入事件，实体设备需另行操作验证。

⌘⇧E 可从已读入的 STEP、X_T、IGES、STL 和 GLB 另存 GLB，含隐藏件和独立点线。部分模型需明确确认，导出会写入缺失标记，不会补齐缺件。无法可靠表示的几何会提示错误。请勿用任一已打开的输入文件作为输出目标。

## 方向与大装配复测

⌘1 至 ⌘7 依次切换前视、后视、左视、右视、俯视、底视、等轴测。核对前视的 X 向右、Y 向上和俯视的 −Z 向上。窄窗可展开「视图方向」查看全部图示。

原生验收可单独运行 `./build/release/rcv_gui_tests stagedDisplay orientationControls largeNavigation gizmoNavigation measurement`。本机大装配用下文专项复核中的命令。省略 `--repeat` 可只做一次加载和交互。匿名报告含首帧、进程内存峰值、表面拾取、静止 1.3 秒重绘次数、六向点选和圆盘连续旋转 30 秒。加 --repeat 还会同窗重开 5 次并再次拾取。超过 1 GiB 的 STEP 每轮重新转换，需预留时间和内存。保持视口大小和供电条件一致，测试时勿拖动窗口。

## Release 与内测副本

在工程根目录执行以下命令，生成供核验的独立应用和 GitHub Release 候选 ZIP。现有同名输出不会被覆盖。需要另建一份时，可在归档命令末尾追加新的输出根目录。

```sh
bash tools/verify_macos.sh release --gui
bash tools/archive_macos.sh --release build/release
(cd build/publish-v1.2.0 && shasum -a 256 -c EasyViewer-1.2.0-macOS-arm64.zip.sha256)
open -n build/EasyViewer-1.2.0-macOS-arm64/EasyViewer.app
```

归档命令只在本机打包、解压核验，不联网或发布。保留完整应用目录和框架链接。独立包使用临时签名，未公证。Windows ZIP 和合并校验清单见[双平台发布流程](docs/08-release.md)。

在登录桌面的 Mac 上，性能入口会在本地按顺序打开合成文件，使用真实视口连续旋转至少 30 秒，并在独立窗口交替开关 20 轮。可另加 `--isolate` 对比同窗口换模与新建窗口，或 `--cycles-only` 只测关窗。打包步骤在新的暂存目录工作，不覆盖已有副本。每次重做请换个未使用的目录名。

```sh
bash tools/verify_macos.sh release --gui
./build/release/rcv_bench fixtures
bash tools/package_macos.sh build/local-review --document release/README_使用说明.md --document release/CHANGELOG.md --document release/验收摘要.md
python3 tools/audit_bundle.py build/local-review/EasyViewer.app
(cd build/local-review && shasum -a 256 -c SHA256SUMS)
open "$PWD/build/local-review/EasyViewer.app"
```

原生测试入口是 `./build/release/rcv_gui_tests`，可按需指定 mouseNavigation、nativeView、gizmoNavigation、stagedDisplay、orientationControls、measureToolbar、multipleFiles、memoryGuard、transactions、slowOpen、assembly、largeNavigation、faceHighlight、partialMeasurement、midpointSnap、measurement、review、section、exchange、closeWindows。部署脚本按这台 Mac 的 Homebrew 布局工作，处理副本的动态库、资源、查看器声明、许可清单及本机 ad hoc 签名。图标直接使用提供的 Cube 10 Loupe ICNS。SVG 一并保存在 resources/macos 下。用 `cmake --build --preset dev --target inspect_icon` 可将各分辨率解到 build/dev 检查。应用标识与旧文件兼容性见 [EasyViewer 更名记录](docs/10-easyviewer-rename.md)。

单独复核局部测量与标注可运行 `./build/release/rcv_gui_tests partialMeasurement measurement`。前者从合成安装板生成缺少一条边曲线的临时副本，点选完好孔边测量。后者在等轴测视图中检查 ΔX 红、ΔY 绿、ΔZ 蓝，核对 D、交换 A/B 及小数位。选点后即可看到线条和读数，点击「固定」可在下一轮测量时保留。

每次清理前先核验独立包版本、签名、SHA256SUMS 和 ZIP 解压结果。保留原始输入、验收基线、测试代码、当前验证记录和源文档。

## 缓存专项复核

正向 X、Y、Z 始终绘制，负向平时只显示圆圈，悬停才显示文字。端点自然遮挡。正对某个轴时再点圆心可翻面，例如俯视点 Y 进入底视，再点圆心回到俯视。

遇到 STEP 边界错引时，程序会先核查影响范围，能安全隔离时才保留其余几何。若底栏显示「部分模型 · 可局部测量」，按 M 可测量通过核验的原始几何。查看装配树和底栏，区分完整零件、仅能局部测量的零件和仅预览的片体。恢复片体及其边点不能吸附、测量或用于辅助构造。整模精确包围盒和剖切仍停用，导出 GLB 需确认缺失。若无可核验的对象，底栏会显示「部分模型 · 仅预览」。完整几何需在源 CAD 修复后重新导出。

当前源码还会核查闭壳面列表误指向边环的情况。点击底栏显示提示条数的按钮，可查看隔离的壳、排除的面和实际保留的片体数。数量按定义统计，装配中同一零件可以出现多次。若需要完整实体，请在源 CAD 检查壳的面列表、嵌套有向边和缺少曲线的边，修复后另存为自包含 STEP，再复核关键尺寸。

### 管理模型缓存

「文件 → 管理模型缓存…」列出 STEP 和 X_T 的文件名、格式、源单位、大小及写入时间。「帮助 → 模型加载统计…」显示本次是解析原文件、命中磁盘缓存还是复用当前会话，并列出实际用时。

- **位置**　选中路径即可复制。点「打开」在 Finder 查看。默认沿用 `~/Library/Caches/EasyViewer/EasyViewer/step/`，兼容 0.1.13 的 STEP 缓存。点「更改…」选择本地文件夹，应用使用其中的 `EasyViewerCache` 专属目录。选中该目录本身也可再次使用。切换位置不会迁移或删除原缓存。「恢复默认目录」仅重置位置。外接盘不可用时仍可从原文件加载。
- **容量**　输入 1–262144 MiB 后点「应用容量」。默认 2048 MiB（2 GiB），两种格式合计最多 256 项。超限优先移除较早写入的条目。更改设置需要移除已有条目时先提示确认。目录、容量和开关在重启后保留。
- **隐私**　缓存默认开启，含文件名、装配、几何、网格、样式和测量权限，未加密。请使用可信、非云同步的本地目录。处理敏感模型前可关闭磁盘缓存，已有条目仍保留。「删除所选」和「清空缓存…」仅作用于当前目录的缓存，不影响源文件及已打开的模型。
- **匹配**　每次打开仍需可读的本地源文件。内容相同且导入设置一致时，改名也可复用。X_T 按米、毫米和英寸分别缓存。STEP 的缓存源文件上限为 1 GiB，X_T 的读取和缓存源文件上限为 500 MiB，均含边界值。单个缓存仍限 1 GiB、展开后最多 800 万个三角形。配额、可用内存和几何复杂度仍会限制写入。
- **旧缓存**　列表只读取文件头。打开时还要核验内容、还原几何并核对可测范围。遇到旧版无法还原的 X_T 临时偏移曲面时，首次打开会重新解析，写入成功后下次可命中，无需手动清空缓存。若读取缓存的内存预算不足，保留原缓存并单独评估源文件。「帮助 → 模型加载统计…」会说明回退情况。

专项复测用 `ctest --preset release -R "^step_cache$"` 和 `./build/release/rcv_gui_tests stepCacheManagement xtUnits`。测试在临时目录生成 X_T 和缓存，目录打开测试拦截 file URL，不启动 Finder。

### 大型 STEP 渐进浏览

1.2.0 使用原版 OCCT 7.9.3。新开本地 STEP 或 STP 默认从 64 MiB 起尝试预览。设置进程环境变量 `EASYVIEWER_STEP_PREVIEW=off` 可关闭本次预览，`on` 可让小样件也尝试装配和网格预览。重新载入正式文档仍保留旧视图。预览不改变正式文档的单位、拓扑或精测权限。

| 看到的状态 | 可以做什么 | 限制 |
|---|---|---|
| 轮廓预览 | 旋转、缩放、平移、展开装配树 | 从已解析的 STEP 记录提取部分线段、圆弧和端点匹配的样条。暂不隐藏或隔离 |
| 着色预览 | 用树选中实例，隐藏、隔离、恢复。点待准备的分支可调整后续顺序 | 当前定义的工作不会被打断。共享可变拓扑时保持源顺序。底栏计数只表示已有图形 |
| 缓存预览 | 用树浏览、隐藏或隔离 | 仅在本机缓存校验通过且有可用预览时出现 |
| 正式视图 | 按核验结果进行选择和测量，查看导入诊断 | 不完整模型沿用已有的局部精测、剖切和导出限制 |

原始轮廓树与正式装配树的节点身份不同。着色后按装配实例路径承接隐藏、隔离和展开状态，拆分出的实体继承原零件的可见性。预览选择不会成为测量输入。取消、读取失败或窗口关闭时丢弃当前请求的预览。内存不足时可跳过或提前释放预览。

轮廓需要至少 20 万条实体记录，只尝试可核对装配关系与统一长度单位的 AP203、AP214 布局。轮廓提取设有 1.2 秒软上限。网格预览上限为 3 万节点、64 MiB 净几何数据、展开后 400 万个三角形。新缓存可在同一文件内附加网格与最多 8 MiB 的表数据，共用容量、清理规则和摘要。旧缓存仍可读取，未带预览的条目会直接加载正式几何。以上限额不代表进程峰值。

以下命令从仓库根目录运行，原生窗口测试需登录图形桌面。

```sh
cmake --preset release -B build/progressive -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase);$(brew --prefix opencascade)" -DRCV_GUI_TESTS=ON
cmake --build build/progressive --parallel 5
ctest --test-dir build/progressive -R '^(step_import|step_outline|step_preview|step_cache|visibility|preview_view|occlusion)$' --output-on-failure
./build/progressive/rcv_gui_tests progressiveAssembly progressiveStep progressiveSecondWindow
open build/progressive/EasyViewer.app
```

对同一份已获准的本地文件，分别用 `EASYVIEWER_STEP_PREVIEW=off` 和默认模式运行下方无应用缓存的命令。对照 `previewFrame` 的 `outline`、`cache`、`ready` 和 `definitions`。在 `localOpen` 中分别查看可交互预览 `previewMs`、首次着色 `shadedPreviewMs` 和正式首帧 `firstFrameMs`。没有对应预览时用时为空。轮廓时间已计入读取，预览扫描与显示数据提取已计入装配，首轮剖分与逐面重试已计入网格。核对几何、局部权限和真实拾取结果后再比较耗时。

### STEP 和 X_T 加载基准

仅在本机将 STEP_FILE 和 RCV_XT_FILE 指向获准的本地原件。X_T 基准按米读取。基准进程默认不读写应用缓存。通过 --cache-dir 指定新的专用临时目录，两次调用分别验证写入和跨进程命中。临时目录含原始几何，完成后仅清理本次创建的目录。--verify-local 适合含可测直线边的装配，核对实际边长和端点距离，抽测直径、局部限制与预览拒测。配合 --open-only 或 --repeat 还会在首帧计时结束后通过真实视口点选直边，核对工具栏结果。单独验证仅预览文件时省略此参数。

```sh
./build/release/rcv_gui_tests stepCacheManagement stepBoundaryPreview stepRecoveredMeasurement partialMeasurement gizmoNavigation
cache_dir="$(mktemp -d)"
./build/release/rcv_bench --model "$STEP_FILE" --cache-dir "$cache_dir" --verify-local --open-only
./build/release/rcv_bench --model "$STEP_FILE" --cache-dir "$cache_dir" --verify-local --repeat
```

用独立进程依次比较无磁盘缓存的首次打开，保持相同供电、前台状态和视口。等待内存压力正常后再执行下一条。STEP 的批次上限包含调用线程，分布见 stepStages 中的 checkLimits 和 meshLimits。统计首帧时保留等待用时，单列压力等待、后台或遮挡样本。openSample 按秒记录，系统交换量反映全机。localOpen 的 reused 是同会话复用，diskHit 是读磁盘。两者均为假才是原文件转换。不要清除操作系统缓存。

`localOpen.sourceEstimate` 是这次受保护读取采用的源文件预算，单位字节，零表示未走该检查。`reducedForPressure` 记录内存警告期间的降载。`cacheRejected` 表示缓存未能还原，`cacheBudgetSkipped` 表示因内存预算跳过已有条目。专项回归可运行 `ctest --test-dir build/progressive -R '^(import_policy|import_budget|step_cache|xt_reader|xt_import)$' --output-on-failure`。

```sh
EASYVIEWER_STEP_THREADS=1 ./build/release/rcv_bench --model "$STEP_FILE" --verify-local --open-only
EASYVIEWER_STEP_THREADS=2 ./build/release/rcv_bench --model "$STEP_FILE" --verify-local --open-only
./build/release/rcv_bench --model "$STEP_FILE" --verify-local --open-only
```

自动模式不设固定线程档位。EASYVIEWER_STEP_THREADS 和 EASYVIEWER_XT_THREADS 可设为任意正整数，仅用于限制上限。不要把预算采样当作实测线程数。X_T 的 xtStages 分别报告预算采样 limitSamples、实际峰值 peakWorkers、重建经过时间 buildMs、工作线程累计用时和慢定义。首轮及重试与各算法阶段交叉。viewStages、localPick 和 localTool 分别反映显示、点选和精测，不能直接相加。应用内可在“帮助 → 模型加载统计…”展开详细信息。

```sh
./build/release/rcv_bench --model "$RCV_XT_FILE" --verify-local --open-only
EASYVIEWER_XT_THREADS=1 ./build/release/rcv_bench --model "$RCV_XT_FILE" --verify-local --open-only
./build/release/rcv_xt_import_tests --verify-serial "$RCV_XT_FILE"
```

`--verify-serial` 会在同一进程另读一份单线程结果，按原实例顺序比对拓扑、点坐标、颜色、权限和边长。额外占用一份模型内存，仅在资源充足的测试机使用。

需要退回更保守的行为时，可对单个本地进程设置环境变量 `EASYVIEWER_STEP_RECOVERY=solid`，仅隔离受损实体，或 `EASYVIEWER_STEP_RECOVERY=off` 禁用错引恢复。两者均保留常规读取校验。取消变量后恢复默认策略。不开启任何向外发送的诊断。

## 数据边界

只在本机处理模型。STEP 首轮接受有明确长度单位、自包含且具有原始几何的文件，外链、单位不明或只有三角面的 STEP 会被拒绝。所有计算采用毫米和原始右手坐标。标准相机以 +Y 向上，选取装配实例时采用其世界位置。点到平面和夹角依据无限平面，实体间隙和圆边最小距使用有限几何。外形尺寸按世界轴向计算，整模范围包含隐藏件。

使用测试数据和获准的本地副本。不要把真实供应商模型、标注截图或含个人路径的构建日志发到仓库。Mac 应用仍未完成 Developer ID 签名、公证及第二台 Mac 验收。
