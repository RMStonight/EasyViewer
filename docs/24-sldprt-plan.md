# 24　SLDPRT 零件离线导入执行方案

**状态**　2026-12-30，D35–D40。已在 1.1.1 基线上实现首阶段网格浏览，并按[方案 C · K2](27-sldprt-k2.md)开放经核验的局部几何精测。macOS arm64 实验构建已用指定原件 J-A 验证。1.2.0 的 release 和 win11 预设启用实验性支持，已发布的 1.1.1 不变。Windows、第二台 Mac、留出零件与源 CAD 尺寸对照未测。

**内测结论**　J-A 可直接打开、旋转、查看多体结构、隔离显示体、检查缺失提示并截图。该原件存在空组和空面，保持「部分模型」标记，停用包围盒和剖切。确认后 GLB 可保存已读入的网格并标记缺失。第 1–6 节所述网格权限适用于首阶段和核验失败后的回退。K1、K2 通过后台核验后显示「可局部精测」，见第 7 节。

## 1　目标、证据与限制

### 1.1　范围调整

- 本轮将 D11 排除的 SLDPRT 零件纳入后续开发计划。沿用 D20、D28，macOS arm64 先验证，Windows 11 x64 同源复验，两端使用未经修改的 OCCT 7.9.3、Qt 6 Widgets 和 C++20。无第二内核、私有补丁、在线转换、模型上传或强制安装 SOLIDWORKS。
- 首批只接受已实测的分块容器、零件类型和可归属到一个保存状态的显示数据。支持多体零件。保留可证实的显示分组、名称、基础色和显隐。整车保存成零件后，不根据名称推测原装配层级、配合、实例复用或物料清单。
- 暂不开放 SLDASM、SLDDRW、外部 X_B、旧 OLE 容器、配置切换、外链解析、特征重建、编辑及回写。未知布局提示另存自包含 STEP。已有五种输入的行为与已发布版本保持一致。

### 1.2　指定原件 J-A

J-A 唯一对应本轮用户指定的本地原件。开发和验收使用同一份内容，不能换成名称相似的旧版本。仅在本机以 `RCV_SLDPRT_FILE` 指向原件。原文件保持只读，核对 SHA-256 后再复测。重新保存或内容变化时另立样本编号，保留原基线。模型、散列、数据明细、截图和导出仅限本机，不能进入 Git、公开日志、交接包或发布包。

| J0 已核对 | 对实施的约束 |
|---|---|
| 在分块容器中找到零件类标记、模型和显示版本标记 11000。多个候选头复用相同流名，实际数据可按解压终点、长度及 CRC-32 交叉核对 | 以验证过的结构选择布局。禁止只比后缀、固定文件头、固定偏移、首个同名块或年份 |
| `Contents/DisplayLists` 含逐体、逐面记录。条带数量、长度、坐标及法向数组可交叉计数。显示体计数与 `LocalBodies` 开头的计数相符 | 具备实现直接三维浏览的依据。计数相符不能证明体之间一一对应、几何完整、单位、位置或活动配置正确 |
| 存在整组为空、组内部分面为空、三角形退化和绕序与存储法向不一致的候选 | 分项统计并定位，保留空记录的序号。成因未证实前按部分预览处理。禁止静默漏件、按法向逐个自动翻面或补洞 |
| `Config-0-Partition` 内有二进制 Parasolid 的 `partition` 与 `deltas`，另有 `LocalBodies` 和 `GhostPartition` | [XtReader](../src/cad/XtReader.cpp) 只认文本头、声明和字段。即使模式编号相似也不能直接读入。不可只取首段或简单并集作为最终几何 |

未跟踪的本机记录在 `work/local/sldprt/J0-survey.json`。其中「显示体」指文件中归为一组的显示数据，「面记录」指组内的一条面数据。按条带推算的三角形数包含退化项。J0 统计用于核对读取覆盖率，不能证明原始实体数或原 CAD 的尺寸。

**实测依据**　J-A 的显示记录与同一配置的轻量数据在更新戳和六个范围值上对应，局部几何中抽查的三维点与网格坐标吻合。文件主长度单位为毫米，显示布局中记录了 1000。结合 [SOLIDWORKS 长度枚举](https://help.solidworks.com/2023/english/api/swconst/SOLIDWORKS.Interop.swconst~SOLIDWORKS.Interop.swconst.swLengthUnit_e.html)和[零件细分接口说明](https://help.solidworks.com/2024/english/api/sldworksapi/SolidWorks.Interop.sldworks~SolidWorks.Interop.sldworks.IPartDoc~GetTessTriangles.html)，本布局按米读顶点并转换一次至毫米，沿用 D06 的原始右手坐标和标准相机。接口说明不能代替文件布局验证。其他尺度字段拒绝，不猜测单位。未取得同版源 CAD 标注尺寸。

**实际显示**　树按文件次序编号，含空面的体有文字标记，整组为空时只进诊断。使用中性颜色，全部可读体初始可见。尚未验证原名、颜色与初始显隐，不能据此推断原装配或物料清单。首次进入此格式默认隐藏三角带边线，保留手动切换。模型加载统计列出已绘制数量、空体和空面、阶段耗时及最多 16 个方向或退化异常的体面位置示例。部分 GLB 保存 `easyViewerPartial` 标记与匿名缺失计数，回读保持限制。

### 1.3　路线取舍

本机 [OCCT 链接目标](../cmake/OCCT.cmake)和已安装的 DataExchange 导出项没有可直接调用的 SLDPRT 读取器。按 [OCCT 数据交换说明](https://dev.opencascade.org/doc/occt-7.9.0/overview/html/occt_user_guides__de_wrapper.html)核对后，保留 OCCT 的网格承载、显示和几何服务，在应用层增加零件读取器。

[SOLIDWORKS 图像品质说明](https://help.solidworks.com/2022/english/SolidWorks/sldworks/HIDD_OPTIONS_IMAGE_QUALITY.htm?id=6.7.3.18)明确允许保存零件时省略细分数据。没有可用三维网格时，提示在源 CAD 勾选保存细分数据后另存副本，或另存 STEP。用户无需为正常的 J-A 打开流程预先转换文件。

[Document Manager 官方说明](https://help.solidworks.com/2026/english/api/swdocmgrapi/GettingStarted-swdocmgrapi.html?id=8.2)及[按配置提取分区的示例](https://help.solidworks.com/2024/English/api/swdocmgrapi/Write_Parasolid_Partition_Stream_to_File_Example_CPlusPlus_COM.htm)涉及授权和单独处理的几何流，不作为双平台运行依赖。[容器研究](https://fileformats.org/3d/cad/sldprt/container/)和[显示记录研究](https://github.com/blussyya/sldprt-format-research/blob/main/format/2-display-mesh.md)仅提供待验证的结构线索。按实物和受控样本独立实现，不直接引入第三方应用、代码或样件。

## 2　首阶段的用户可见行为

| 读入结果 | 允许 | 限制及提示 |
|---|---|---|
| 保存的网格覆盖已核实，配置、单位及位置明确 | 三维浏览、结构选择、显隐、隔离、透明、PNG、网格近似包围盒、显示剖切、GLB | 标明「SLDPRT · 保存的网格 · 近似」。包围盒只代表该网格，不能称为精确 CAD 外形 |
| 可定位的部分网格，单位和位置已确认 | 浏览已读入的显示体、PNG，确认后导出带缺失标记的 GLB | 标明「部分模型 · 仅预览」，列出缺失计数和可定位的体。首阶段停用测量和剖切 |
| 有可读记录，无法确认单位、坐标变换、所属零件或唯一保存状态 | 返回具体原因并保留已有窗口和文档 | 不推断比例，不拼接配置，不访问外部引用。无可靠坐标时不提交模型 |
| 仅有位图、无三维细分、全部为空或布局未支持 | 区分「未保存三维显示数据」「没有可显示的三角形」「此版本尚未验证」 | 给出可执行的重存或 STEP 建议。损坏、超预算和主动取消各自报告 |

所有显示网格禁用精确点、边、面、圆心、直径、间隙、辅助构造和精确包围盒。树和视口均允许选择显示体。底栏、测量结果、复制、固定标注及带测量的截图一致标明近似。对 J-A 先按第二行设计验收，只有独立证据解释全部空记录且其余条件通过，才能按第一行验收。

## 3　按任务执行

以下保留 D35 最初的工作量估算。实际执行进度、回归与未测项见 [STATUS](../work/STATUS.md)。J1–J6 已实现并在本机验证。J7–J8 已完成本机回归和内测打包，待补长时内存复核、跨机与独立样本验证。

| 任务 | 人日 | 工作与完成条件 |
|---|---:|---|
| J0　只读调查 | 已做 | 核对现有范围、SDK、导入与测量限制，检查 J-A 容器、网格和二进制分区。窗口验证见 J5 |
| J1　基线与测试入口 | 1–2 | 独立构建 1.1.1 并保留测试结果。核对 J-A 指纹，建立本机对照表。增加默认关闭的开发选项、合成输入生成器和测试目标。选项关时包和入口维持原状 |
| J2　容器与解压 | 2–3 | 只读解析目录和所需流，校验零件身份、边界、长度和 CRC。合成正常、重复、截断及超限样例通过。J-A 所需流的结果与 J0 一致 |
| J3　显示记录 | 3–5 | 从已核验的流按结构解析体、面、条带、顶点、法向。输出逐体计数与异常分类。原件与独立统计核对，空记录不引起错位。无法解释的边界冲突先停在测试工具 |
| J4　文档和权限 | 1–2 | 接入生产分发、单位和变换、网格构造、缺失传播及拒测。用无界面测试证明正常、部分、拒绝三条路径均正确，再接 UI |
| J5　可交互内测 | 2–3 | 接入串行队列、菜单、拖放、重载、树与视口、加载诊断。直接打开 J-A，能旋转、双向选择、隔离和恢复，取消或失败保留旧文档。此时只交内部查看版 |
| J6　复核和输出 | 1–2 | 按第 2 节验证 PNG、近似外形、剖切权限、部分导出确认和独立 GLB 回读。未完成的入口继续禁用 |
| J7　性能与回归 | 2–3 | 完成 J-A 性能和稳定性记录，补负例、留出样件，跑全量 CTest、数值比较和原生交互。确认现有格式无回退 |
| J8　双平台交付检查 | 2–4 | 复验 Windows W01–W04 和 macOS T24，核查依赖、关联、许可和隐私。给出实测支持表、未测范围及回退包。T25 发布另行决定 |

每项先跑最小测试，再跑受影响回归。在 [STATUS](../work/STATUS.md) 记录变更范围、执行入口、测试结论、未测项和下一项。J-A 必须贯穿 J2–J8，不能用单一合成件代替原件验收。

## 4　实现设计

### 4.1　J1–J2　读取边界

1. 在 [CMakeLists.txt](../CMakeLists.txt) 增加选项 `RCV_ENABLE_SLDPRT`。仅启用时给 `rcv_cad` 私有链接 `ZLIB::ZLIB`。macOS 使用 SDK 自带库，Windows 需核实 x64 目标、运行库、许可和可再分发文件。按 [zlib 手册](https://zlib.net/manual.html)使用流式解压并单独校验外层 CRC。不依赖 Qt 私有 ZIP 接口、外部命令或运行时下载。
2. 新增 `src/cad/SldprtContainer.{h,cpp}`。通过 `isLocalPath` 和只读文件句柄获取源。读取前后复核长度、修改时间和内容摘要，变化即丢弃。使用检查过的 64 位加法和乘法，限制条目数、名称长度、输入区间、单流及累计展开量。只按内存中的逻辑名称访问所需数据，禁止按内部路径落盘、执行宏、解析外链或枚举同目录模型。
3. 区分索引、占位记录和内联负载。交叉验证版本、根类型、配置引用、压缩方法和区间。要求所用流解压到正常终点、输入消耗和声明长度一致、CRC 一致。只靠扫描字节模式、CRC 数值大小或抽取最大的流均不能通过。关键流重复且不能唯一消歧、互相重叠、配置冲突、文档类型不符即拒绝。加密或受保护内容不处理。
4. 输入失败统一返回 [ImportError](../src/core/ImportResult.h)。区分 `UnsupportedFormat`、`UnsupportedGeometry`、`InvalidInput`、`MissingReference`、`UnitUnknown`、`EmptyModel`、`ResourceLimit` 和 `Cancelled`。不把合法但无显示数据报为损坏。不会将未知格式轮流交给别的读取器尝试。

### 4.2　J3　核对三维数据

- 新增 `SldprtDisplay.{h,cpp}`。解压后的只读视图按体声明、面声明、计数和各数组边界顺序读取。校验后续对象标签、记录尾部、父子归属和总计，避免把浮点数据中的相同字节误认作新面。未知字段只在长度和语义允许安全跳过时忽略。不能证明下一条记录边界时整次失败。
- 逐面核对条带数、每带顶点数、顶点和法向计数、边标记长度。非空条带至少三个顶点，三角形声明数等于各带顶点数减二后求和。逐带重置奇偶绕序，镜像时只反转一次。检查非有限数、越界、重复索引、零面积和法向。零面积单列并排除，保留条带原始奇偶次序。对法向异常分组检查薄面、接缝、浮点精度和变换，禁止以修正数量为目标强翻或焊接。
- 每个显示体保留原始序号。全空体只进诊断，不能生成虚假的可选几何。组内存在空面则标记对应体并保留其余可定位部分。分开记录有效、空、退化、方向待核、主动省略及不能解码的数量。方向待核可与其他项重叠，单独列出。所有可定位记录均有去向，无法定位的损坏不能伪装成受控缺面。
- 先用同一形状的毫米、英寸和非对称位置试件确认存储比例及坐标系。分清设计显示单位和网格存储单位。验证为米的布局仅在导入边界乘 1000。保留右手 CAD 世界坐标，按 [05](05-geometry.md) 和 D06 令标准视图向上为 +Y。检查局部和已放置顶点，禁止重复应用变换。坐标运算使用双精度，GLB 的米制及轴映射只在交换边界处理。

### 4.3　J4–J6　生产路径和权限

| 接入点 | 改动及防错措施 |
|---|---|
| [Import.cpp](../src/cad/Import.cpp)、新增 `SldprtImport.{h,cpp}` | `importModel` 和 `SessionImporter::read` 进入同一生产读取器。将资源控制、取消和进度一直传入解压与构造。首阶段不写磁盘缓存、不复用 STEP 或 X_T 缓存键。保持 `sourceFormat=SLDPRT` |
| [StepImport.h](../src/cad/StepImport.h)、[GlbImport.cpp](../src/cad/GlbImport.cpp) | 复用 `Document`、`Occurrence`、`Poly_Triangulation` 和网格面承载方式。按显示体合并同色批次，构建可追溯的根和叶。只记录已核实的可见性与颜色，否则用中性样式及序号。显示体数量不写入 `solids`。记录实际提交的三角形、网格面和节点开销 |
| [Measure.cpp](../src/cad/Measure.cpp)、[MeasurePanel.cpp](../src/app/MeasurePanel.cpp)、[Presentation.cpp](../src/view/Presentation.cpp) | [文档](../src/cad/StepImport.h)的 `meshOnly()` 已覆盖 STL、GLB 和 SLDPRT。由统一的能力判断管理拾取、辅助构造、测量与导出。区分网格与覆盖状态。部分文档设置 `complete=false`、`partialMeasurement=false`，受影响叶置 `geometryOmitted`。不用 `StepAccess::Full` 推断网格权限。服务层和 UI 各做拒测回归 |
| [ModelWindows.cpp](../src/app/ModelWindows.cpp)、[OpenQueue.cpp](../src/core/OpenQueue.cpp)、[Viewport.cpp](../src/view/Viewport.cpp) | 后台单队列独占解析，阶段性检查取消。完成后只交不可变快照，Qt 窗口、AIS、选择上下文和 GL 仅主线程使用。保留代次校验，重载失败保留旧视图、选择和标注。显示网格是正式的只读文档，不进入 STEP 临时预览通道 |
| [MainWindow.cpp](../src/app/MainWindow.cpp)、[AssemblyPanel.cpp](../src/app/AssemblyPanel.cpp) | 增加大小写后缀过滤及「SOLIDWORKS 零件（实验性）」入口，覆盖多选、中文路径、命令行、系统打开与重载。明确显示数据来源、可显示体数、空组与未核实范围。保留诊断入口。未验证输出通过菜单和快捷键都不可用 |
| [GlbExport.cpp](../src/cad/GlbExport.cpp)、[GlbImport.cpp](../src/cad/GlbImport.cpp) | 核对烘焙顶点与节点矩阵，避免再次放置。导出前提示包含已读取的隐藏件和名称。部分导出须确认，按现有 `easyViewerPartial` 写入文件和受影响节点，回读保持受限。未读取的体留在缺失摘要。源文件、已存在输出及取消路径必须安全 |

### 4.4　J7–J8　资源和发布

- [ImportBudget](../src/core/ImportBudget.cpp) 和 [ImportPolicy](../src/core/ImportPolicy.cpp) 当前保护路径主要针对 STEP、X_T。为压缩零件增加按目录、解压、网格、显示和拾取阶段的预算。解压前检查声明，过程中限制实际输出字节数，分配前再以顶点、索引、法向、体、峰值临时副本和显示开销复算。首批只解码必要流，不同时保留全部分区。保留提交前的 `checkDisplayBudget`，压力过高提前结束。
- 参考 [GLB 读取限制](../src/cad/GlbImport.cpp)设首轮试验上限，先用 512 MiB 文件、单个显示流展开 384 MiB、累计展开 512 MiB、1500 万顶点和 500 万三角形做两侧试验。可用内存不足时提前拒绝。仅为开发起点，J3 后用目标机实测校准，不承诺上限内的全部模型均能打开。
- 记录读盘、索引、解压、网格、树、AIS、首帧、首次可旋转、首次可点选和取消延时。CPU 内存记录 macOS footprint/RSS 与 Windows 私有提交量/工作集，显存可测时单列。不可测项标未测。优化顺序为缩短缓冲生命周期、按体批量显示、按需拾取。性能不足时先定位，不能减少几何或降低权限检查。
- J8 通过后才考虑默认开启。同步 [Info.plist.in](../resources/macos/Info.plist.in) 和 [audit_bundle.py](../tools/audit_bundle.py) 的精确后缀集合，开关两态分别验包。Mac 仅注册备用查看器，Windows 验证资源管理器「打开方式」且不改默认关联。检查 [Windows 部署](../cmake/Windows.cmake) 和[包审计](../tools/check_windows_stage.py)，两端拒绝夹带私有模型、日志、缓存和路径。复核 zlib 依赖闭包及许可。

## 5　测试和判定

### 5.1　指定样件必测

1. **确认输入。** 首次开发、每次调整解析规则、候选包复验都重新核对 J-A 的指纹。原件只从本机指定位置读取。Windows 仅在已有获准本地副本时复跑，缺少时标「J-A 原件未测」，不随源码转交。所有实测走生产代码，测试程序不得按名称、散列、版本号或期望数量代填结果。
2. **逐项核对记录。** 将新读取器的结果与独立统计比对，检查所用流长度、体数、面数、空组、空面、条带、顶点与三角形数量。逐体核对三角形声明数等于提交数、排除的退化数和其他未提交数之和。对方向异常按面定位并在正反视角检查。检查首、中、末记录和空记录相邻体，防止错位后总数仍相等。J0 不能直接用作几何真值。
3. **检查真实画面。** 原生窗口通过选择文件、拖入、系统打开、同窗重载各打开一次，核对中文和空格。对照同版同配置源 CAD 的六向视图和轴测图，检查车体、门架、左右货叉、轮组等实际可见结构，重点排查重影、镜像、飞散、整组偏移和隐形面。树与视口分别选择至少三个相距较远的显示体，隔离、隐藏、透明、恢复，核对不会串选。缺少对应结构时记录源端证据，不按名称预设结构。
4. **独立核对比例。** 在本机另记同配置的基准轴、原点、可见与隐藏状态、三个不共线的对应点、XYZ 范围及可辨识的纵向、横向、竖向尺寸。优先使用源 CAD 实测及同版自包含 STEP 或同细分网格。对齐相同选择范围，记录输入精度、细分偏差和比较容差后再比对。几何包围盒与离散外形分列。未拿到独立对照时仅记读取与浏览结论，完整性、尺寸符合性保留未测，不能换用其他版次。
5. **验证限制。** 空组为零几何诊断对象，空面所在体能在诊断中找到。只读网格无法进入精确测量和辅助构造。部分状态不能剖切、不能显示整车尺寸。验证按键、工具栏和服务调用均一致。打开其他 STEP 后其原有测量权限必须恢复，旧代次选择失效。
6. **独立检查输出。** PNG 检查视角、透明、可见标注和高分屏。GLB 先取消再确认，用独立读取器累计节点矩阵，核对已提交体、隐藏件、三角形、至少三个基准点、方向、米制比例、颜色与缺失标记。回读保留网格属性及权限。禁止只对比本程序的导出和导入。无独立依据确认尺度时不交付可导出的版本。

### 5.2　自动化与故障覆盖

| 分组 | 最小用例与判据 |
|---|---|
| 容器 | 测试临时目录生成最小分块、同名占位、重复真流、截断、CRC 错、长度溢出、解压超限、假后缀、仅图片、装配或图纸改名、未知版本与多配置冲突。预期状态码明确，不能越界、回退到错误读取器或显示空白成功 |
| 网格 | 使用不同尺寸的非对称多体、单条和多条奇偶带、空组夹在两正常体之间、组内空面、镜像、退化、无穷、错误法向和无有效面。核对计数、绕序、毫米换算、索引及坐标。程序生成的已知规则网格范围暂按 0.05 mm 绝对容差，数量精确匹配，另测远离原点的单精度影响 |
| 权限和输出 | 完整网格只能得到 `mesh_approx`，部分网格拒测。模拟伪造精测选择、切换窗口、标注复制、导出取消及写入失败。独立检查受控直角试件 GLB 回读跨度误差不超过 0.1 mm，实际原件另定容差 |
| 文件与队列 | 长路径、Unicode、大小写、只读、同大小改写、云端占位不可读、本地链接及网络路径策略。混合打开 STEP、SLDPRT 和失败件，逐阶段取消、关窗、快速重载、显示提交失败和内存不足。旧文档仍可操作，队列继续，原文件无变化 |
| 兼容与留出 | [tests/import.cpp](../tests/import.cpp) 保留关闭选项的拒绝测试，打开时仍拒绝 STEP 冒名。SLDASM、X_B 和 DWG 继续拒绝。增加获准的单体、多体及无细分对照件，至少一份不参与调试。真实样本不足则只声明已测布局，不能宣传全版本通用 |
| 回归 | 保留原始 fixtures、[期望值](../qa/expected.json)和现有 44 项 CTest 基线，另加新套件。两端跑非图形、原生窗口和 M2/M3/M4/M6/M7 数值报告，原有指标应分别为 7/19/34/50/50 项全过。复核 STEP 等价、X_T 两种布局、缓存隔离和 F02 GLB 独立检查 |

### 5.3　性能和交付条件

按 [07 验收基准](07-validation.md) 固定 Release 构建、视口、供电和内存条件。本机参考 Apple M2、16 GiB。启动首轮单列，随后重复 5 次取中位数，连续旋转 30 秒取 P95，重复开关 20 轮。J5 实测后确定首帧和首次选择预算，报告脚本操控与人工体验差异。现有 F01、F09 性能门槛继续生效。无崩溃、无持续资源增长、可取消且旧窗口可用。超预算要给出原因和失败退出耗时。

- **可进入内部试用**　J-A 由生产路径直接打开，存在可交互三维画面，所有未绘制内容有记录且界面明确提示，权限和失败回退通过。未取得同版源端对照时，仅允许标明限制的内部查看。
- **可列入支持表**　完成独立对照、留出样本、性能评审、两端适用的回归和离线包检查。支持表注明布局、已验证平台、配置范围和网格能力。未通过的项目按 [07](07-validation.md) 保留受限或阻塞结论。
- **阻塞与回退**　比例或位置错误、无提示漏体、越权测量、源文件受损、崩溃、意外外传或旧格式回退均阻塞。关闭开发选项后重建，验证入口与文件关联消失、原格式和缓存仍可用。保留已发布的 1.1.1 和用户数据。更新 01、03、05、07、08、11、README、RUN 和使用说明须与实际能力同步，版本号和发布另定。

## 6　执行入口

**基线与原件**　在本机图形桌面、仓库根目录执行。基线从 1.1.1 标签取出至新的独立目录，不修改 `build/` 中的正式成品。将文件变量仅设在本地会话。第二条检查命令只确认原件与 J0 相同。

```sh
python3 -B tools/check.py
python3 -B - <<'PY'
import hashlib, json, os, pathlib
ref = json.loads(pathlib.Path("work/local/sldprt/J0-survey.json").read_text(encoding="utf-8"))
digest = hashlib.sha256()
with open(os.environ["RCV_SLDPRT_FILE"], "rb") as source:
    for chunk in iter(lambda: source.read(1024 * 1024), b""):
        digest.update(chunk)
if digest.hexdigest() != ref["source_sha256"]:
    raise SystemExit("J-A 内容不符，请保留原基线")
print("J-A 指纹一致")
PY
mkdir -p build-sldprt/base-src
git archive v1.1.1 | tar -x -C build-sldprt/base-src
cmake --preset release -S build-sldprt/base-src -B build-sldprt/base-mac -DRCV_GUI_TESTS=ON
cmake --build build-sldprt/base-mac --parallel 3
ctest --test-dir build-sldprt/base-mac -LE gui --output-on-failure
ctest --test-dir build-sldprt/base-mac -L gui --output-on-failure
```

**内测构建**　默认测试只用合成件。显式指定原件后，Qt 图形测试驱动打开对话框、拖入和加载统计。[rcv_bench](../tests/bench.cpp) 检查三处选体、七个视角、测量权限和性能。输出目录需为新的本机目录。探针的 `--glb` 表示明确导出部分网格到全新文件，不覆盖已有文件。

```sh
cmake --preset release -B build-sldprt/j-mac -DRCV_GUI_TESTS=ON -DRCV_ENABLE_SLDPRT=ON
cmake --build build-sldprt/j-mac --parallel 3
ctest --test-dir build-sldprt/j-mac --no-tests=error -R '^sldprt_' --output-on-failure
mkdir -p work/local/sldprt
./build-sldprt/j-mac/rcv_sldprt_probe --model "$RCV_SLDPRT_FILE" --bodies --glb work/local/sldprt/check.glb > work/local/sldprt/check.json
./build-sldprt/j-mac/rcv_sldprt_gui_tests --model "$RCV_SLDPRT_FILE" openRoutes
./build-sldprt/j-mac/rcv_bench --model "$RCV_SLDPRT_FILE" --verify-local --open-only
./build-sldprt/j-mac/rcv_bench --model "$RCV_SLDPRT_FILE" --verify-local --repeat --sldprt-shots work/local/sldprt/views
./build-sldprt/j-mac/rcv_bench --model "$RCV_SLDPRT_FILE" --cycles-only
open -n -a "$PWD/build-sldprt/j-mac/EasyViewer.app" "$RCV_SLDPRT_FILE"
ctest --test-dir build-sldprt/j-mac --output-on-failure
bash tools/package_macos.sh build-sldprt/internal-mac --build-dir build-sldprt/j-mac --document release/README_使用说明.md
```

Windows 在 [11 章](11-windows.md) 的 x64 Developer PowerShell 配好既有 SDK 及 zlib 后执行。复跑旧行为另建关闭该选项的构建目录。

```powershell
cmake --preset win11 -B build-sldprt/j-win -DRCV_GUI_TESTS=ON -DRCV_ENABLE_SLDPRT=ON
cmake --build build-sldprt/j-win --config Release --parallel 3
ctest --test-dir build-sldprt/j-win -C Release --no-tests=error --output-on-failure
cmake --build build-sldprt/j-win --config Release --target run_win11
```

## 7　后续工程精测路线

**D37–D38 进展**　按用户要求暂缓方案 A、B，直接开展方案 C。[T23-K0 本机验证](25-sldprt-k0.md)已证明指定原件可以读取原始体面记录。K1 改为先显示保存网格、后台核验解析几何、选取时只构造当前对象。完整逐面重建不在打开路径中。整件最终状态与工程精度仍需独立对照。

J 系列只承诺保存的三维网格。K2 支持范围以[本期验收说明](27-sldprt-k2.md)为准。工程复核可用同版同配置的自包含 STEP，沿用已有 STEP 权限。该方式不计作原生 SLDPRT 精测通过。

| 任务 | 证据与停止条件 |
|---|---|
| T23-K0　可行性验证，先限 3–5 人日 | 用可独立对照的单体、修改后重存件和多体件，验证二进制分区、增量顺序、局部体、活动配置及最终放置。对 J-A 核对每个体的归属和覆盖。无法唯一确定最终状态则停留在网格版本，记录缺口后重估 |
| K1　快速显示和基础精测 | 已实现。共用原始记录解码、OCCT 与既有测量服务，验证局部身份、坐标和公差。禁止将二进制伪装成文本、从三角形拟合孔径或直接拼入历史体。保持 D28，不放开独立 X_B |
| K2　按对象验证 | 已实施 [D39](27-sldprt-k2.md) 解析面与有限边扩展。逐体逐面验证单位、位置和拓扑身份。仅开放已核验原始对象。整模精确外形、实体间隙及剖切仍受限 |
| K3　独立复核 | 至少 3 份不同来源的获准零件，按 G01–G10 适用项核对直边、圆与孔距、平面、最小距离、分量及包围盒，复验粗细显示和相机不变性。与原 CAD 同配置结果及同版交换件对照，按实测范围决定是否开放。补充修改重存样件、最终体集和新曲面工具复核 |
