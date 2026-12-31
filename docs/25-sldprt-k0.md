# 25　SLDPRT 原始几何与测量可行性验证

本章记录 K0 的独立试验和当时权限。后续应用已按 [K1 · 快速打开与局部精测](26-sldprt-k1.md)调整。二进制解码和历史核验已移入 `src/cad/` 供两条路径共用，完整逐面重建仍只用于诊断。

**T23-K0 · 2026-12-30 · D37**　指定多体零件 J-A 已跑通从二进制原始记录到局部直径、圆心距的计算。结论限于这份文件和已核验的记录类型。整件最终状态、封闭实体和工程精度仍需补验。暂缓方案 A、B。保留 [J 阶段的预览权限](24-sldprt-plan.md)和原版 OCCT 7.9.3。

## 1　结论与范围

| 检查 | 实测结论 | 仍需核实 |
|---|---|---|
| 原始几何在哪里 | J-A 的普通分区初始记录仅含 WORLD。按双向链走完增量，只有 WORLD 替换。辅助分区只含带标记的参考点。带面几何来自各自独立的 LocalBodies 记录 | 含实体增删、非空几何指针或分支历史的其他布局一律不据此推断 |
| 显示对象对应哪块几何 | 当前单配置的体属性和体内面 ID 能唯一匹配每条显示记录，包括没有三角形的面。直接按文件顺序关联会错配 | 仍需在源 CAD 对照修改、删除、抑制、重存和配置切换后的最终体集 |
| 单位与位置 | 在原零件坐标系核对顶点、解析曲面原点、方向和参考半径。米转毫米仅一次。合成件检查已知长度、比例与平移 | 空组、无原生顶点的面、其他放置方式和真实标称尺寸未独立核实 |
| 能否测量 | 对通过裁剪校验的独立原始面，圆柱直径及所抽取的圆心距与原始记录相符 | 只证明本件内部一致性。圆心距不自动等于设计孔距。无法追溯的边、曲面参数线、容差顶点和缺失边界均需单独复核 |
| 能否整件精测 | 部分面只能近似重建或缺失。原来没有三角形的面都找到了源记录，均未通过完整裁剪检查 | 不能据此开放整件精确外形、实体间隙、任意最小距离或剖切 |

**本轮边界**　[独立程序](../tests/sldprt_k0/main.cpp)只在启用测试和 `RCV_ENABLE_SLDPRT` 的工程里构建。应用正常打开时仍只读保存网格。本件仍显示「部分模型 · 仅预览」。没有上线二进制读取入口、放开独立 X_B、改变 UI 授权或分发新包。

## 2　方法与判定

1. 用 [SldprtContainer](../src/cad/SldprtContainer.cpp) 校验当前容器索引、区段、CRC、版本及显示更新戳。额外读取配置、模型头和原始流，检查读取前后来源一致。私有复核另比对配置目录和特征归属。未证实的特征偏移只作线索。
2. [Neutral](../src/cad/SldprtNeutral.cpp) 按每段长度和压缩成员的实际终点解码，限制解压、节点及字段数量。只处理已核验的 neutral 二进制布局和 `SCH_*_30000_13006` 声明。与文本 X_T 共享[字段和引用规则](../src/cad/XtSchema.h)，两个物理编码分别解析。局部引用不跨段。
3. [History](../tests/sldprt_k0/History.h) 核对基础分区、增量根、双向引用、序号、空列表与终点。只接受无几何引用的 WORLD 变化。若含辅助分区，核实仅有与标记相连的参考点，不能将其拼成额外零件。报告的 `localBodyOwnershipProven` 只表示能否由普通历史自身证明局部体归属。
4. 由 BODY 直接拥有的 `ATOM_ID_2001` 和 `BODY_IN_LIGHTWEIGHT_PERM` 核对显示体，再比较对应 FACE 的节点号、所属 SHELL、REGION 和载面类型。拒绝歧义、重复、缺失和多余记录。显示数据只参与对应与位置核对。
5. [Placement](../tests/sldprt_k0/Placement.h) 对原生顶点与显示点按体、单精度坐标交叉核查。另沿 FIN → LOOP → FACE 和 FIN → VERTEX → POINT 计算顶点偏离解析载面的距离，覆盖平面、圆柱、圆锥、球和环面。按体内顶点与面去重。0.001 mm 与 1 mm 只是统计分界。源顶点容差能解释偏离，但不能证明边界可精测。
6. [Rebuild](../tests/sldprt_k0/Rebuild.h) 逐面调用现有 [XtGeometry](../src/cad/XtGeometry.cpp)。完整裁剪、近似、遗漏三类互斥。仅有可用解析支撑面的项目已包含于近似类。所有面通过裁剪检查的体也尚未证明壳闭合或实体有效。
7. 每次只把本面 `part.original` 放入临时文档，调用[现有测量服务](../src/cad/Measure.cpp)。核对圆柱载面定义，以及本面环可追溯的圆定义与许可圆边的中心、轴向和直径。每个合格面按传输编号至多取一组圆心不同的边。中心和圆心距差小于 1e−7 mm，直径差小于 2e−8 mm，轴线平行阈值为 1e−8 rad。这些是数值复算阈值，不能作为加工精度承诺。圆边计数可含相邻面的重复使用。
8. 独立的本机复核按体重建，用曲线句柄追溯边的来源。原始圆或以原始圆为基础的裁剪曲线与曲面参数线分别统计。程序未将邻近、等半径或同体存在等值圆视为唯一身份。另一组测试在测量服务中复核旧文档和预览对象的拒绝条件。

二进制编码依据 [Parasolid XT Format Reference](https://ww3.cad.de/foren/ubb/uploads/Rainer%2BSchulze/XT_Format_April_2008_tcm73-62642.pdf#page=25) 的字段与 neutral 表示核对。[容器研究](https://fileformats.org/3d/cad/sldprt/container/)和[分区研究](https://github.com/blussyya/sldprt-format-research/blob/main/format/3-parasolid-body.md)提供定位线索。配置归属、几何结果及限制来自本机验证。

## 3　复跑

在仓库根执行。使用测试构建，无需安装或替换 EasyViewer。先运行不依赖外部模型的[合成测试](../tests/sldprt_k0/Controls.cpp)。

```sh
cmake --preset release -B build-sldprt/k0-mac -DBUILD_TESTING=ON -DRCV_ENABLE_SLDPRT=ON -DRCV_GUI_TESTS=ON
cmake --build build-sldprt/k0-mac --parallel 3
ctest --test-dir build-sldprt/k0-mac -R '^(sldprt_k0|xt_reader)$' --no-tests=error --output-on-failure
```

仅在本地将 `RCV_SLDPRT_FILE` 指向已获准的原件。先核对 J0 指纹。第一条命令只检查结构和位置，第二条另做逐面重建和局部测量，耗时可达数分钟。第三条通过实际导入器检查预览权限。最后两条需要交互图形桌面。

```sh
build-sldprt/k0-mac/rcv_sldprt_k0 --model "$RCV_SLDPRT_FILE"
build-sldprt/k0-mac/rcv_sldprt_k0 --model "$RCV_SLDPRT_FILE" --rebuild
build-sldprt/k0-mac/rcv_sldprt_probe --model "$RCV_SLDPRT_FILE"
build-sldprt/k0-mac/rcv_sldprt_gui_tests --model "$RCV_SLDPRT_FILE" openRoutes
ctest --test-dir build-sldprt/k0-mac --no-tests=error --output-on-failure
```

程序成功退出只表示本次检查已完成。查看 `reconstruction` 中的遗漏、近似、原先空面、容差和各类测量试验的分母与命中数。未知结构或关键引用冲突会停止检查。保存报告时使用被忽略的本机目录 `work/local/sldprt/k0/`。不要将私有数据、路径或报告放入仓库和共享日志。

## 4　后续判断

- **T23-K0 补验**　取得同配置源 CAD 的直边、直径、圆心距及基准放置，优先对照当前争议区域。用已知尺寸的真实单体、修改重存前后文件与多体件，核对抑制、删除及变换是否会残留过期几何。合成片段只验证解码和量值路径。
- **T23-K1 候选范围**　优先处理来源唯一的圆柱直径和原始圆。先验证边的参数区间、点与曲面公差、跨对象放置及选择权限。对耗时的重建采用后台串行、按需验证和可丢弃结果。不能要求用户等待整件逐面重建后才开始浏览。
- **T23-K2–K3**　逐对象接入前复核预览、缺面、旧选取、隐藏和缓存恢复均不扩大权限。按[既定验收条件](24-sldprt-plan.md)补不同来源样件、Windows 和跨机复核。整件测量另验拓扑完整性。
