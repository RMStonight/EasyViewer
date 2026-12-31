# 28　SLDPRT 跨版本兼容性实测

以下为 K2 候选包的诊断基线。后续开发版已按 [K3-1 / K3-2 实测](29-sldprt-k3.md)增加两个布局。

**2026-12-30 · 1.2.0 · T23-K3 前置诊断**　对照件 J-A 仍可读取。按本次用户给定顺序编号的 J-B、J-C 均在读取显示网格前退出。两者共用一个尚未支持的布局。这次验证只覆盖两种布局，无法推算任意 SLDPRT 文件的打开率。

## 同一构建下的对照

| 检查项 | J-A | J-B | J-C |
|---|---|---|---|
| 1.2.0 实际导入器 | 能读入显示网格 | 拒绝此版本 | 拒绝此版本 |
| 模型与显示流标识 MO / DL | 11000 / 11000 | 18000 / 18000 | 18000 / 18000 |
| LocalBodies 内嵌几何声明 | `SCH_*_30000_13006` | `SCH_*_36001_13006` | `SCH_*_36001_13006` |
| 逐条核对 LocalBodies 外层长度和内部压缩段 | 通过 | 通过 | 通过 |
| 本轮实际精测 | 未重测，见 [K2](27-sldprt-k2.md) | 无法打开 | 无法打开 |

J-B、J-C 均有 `moPart_c` 零件标志和单一 Config-0。两件各 43 个目录流全部通过解压长度与 CRC-32 校验。两件均存在 DisplayLists、Partition 和 LocalBodies，轻量显示记录的更新时间戳和范围与对应数据一致。这些检查可以排除本次报错源于缺少显示流，不能证明整件几何有效。内部版本标识不直接换算成 SOLIDWORKS 年份。

## 失败发生在哪里

1. **正式路径**　[容器校验](../src/cad/SldprtContainer.cpp)的 `validatePart` 仅接受 11000 的 MO、DL 键。[显示读取](../src/cad/SldprtDisplay.cpp)的 `readDisplay` 和[精测索引](../src/cad/SldprtIndex.cpp)的 `buildIndex` 也各自检查 11000。两件均在第一处返回不支持的格式或版本，未执行网格构造或 OCCT 量值计算。
2. **隔离对照**　在本机临时诊断副本中，只将容器和显示读取的 11000 常量替换为 18000 并记录失败位置。两件均通过容器检查。沿用旧显示结构时，`Archive::environment` 在读取灯光列表之前预期一个宽字符串，两件在同一位置都没有相应标记。尚未解析首个显示体。该位置是旧解析器首次检测到的矛盾，不能据此断定新增字段的起点。
3. **独立检查精测前提**　用 `readGeometryStreams` 分别调用 [checkConfiguration、forEachBody](../src/cad/SldprtNeutral.cpp) 和 [inspectHistory](../src/cad/SldprtHistory.h)，避免前一项失败遮住后面的错误。两件的配置尾部均剩 24 字节，旧规则要求 16。Partition 解压成功，但声明使用 36001，旧字段表使用 30000。首个 LocalBodies 条目的标志均为 1，旧逻辑要求 0。
4. **进一步只读核对**　对三件的 LocalBodies 按条目数顺序遍历，检查宽字符串和标志。在这两份新样件中，标志 1 后多计 8 字节即可按记录长度逐条验证内外边界、压缩段终点和几何声明，最后恰好消耗完整流。J-A 标志为 0，按原规则通过。额外字段的语义、节点引用、体和面归属仍未证实，不能将跳过字节用作正式兼容策略。

## 能否做通用读取器

可以沿用方案 C，把容器、配置、显示记录和内嵌几何分别识别。多版本读取器已有工程先例，[HOOPS Exchange 的 SolidWorks 读取说明](https://docs.techsoft3d.com/hoops/exchange/start/format/solidworks_reader.html)分别描述了显示数据和 Parasolid 边界表示的读取。[SOLIDWORKS 对显示三角形的说明](https://help.solidworks.com/2025/English/api/sldworksapi/SolidWorks.Interop.sldworks~SolidWorks.Interop.sldworks.IPartDoc~IGetTessTriangles.html)解释了精确用途需要的原始拓扑与几何。这里只参考分层方式，遵循 D28，继续离线使用原版 OCCT 7.9.3。

建议下一项为 **T23-K3 的跨版本验证**，开发仍暂停。

- 先保留 11000 路径，补 18000 配置和显示解码。验证记录边界、单位、保存状态、体面清单和缺失标记。能可靠读取显示数据时允许仅浏览，未知布局明确报告失败层级。
- 再按内部几何声明独立解析 36001，核对历史与最终体集、单位、放置和显示面与原始面的映射。复用 [K2](27-sldprt-k2.md) 的拾取与量值算法，逐对象授权。没有可靠对应关系时保持精测关闭。
- 让同一零件在多个保存版本下复测，同时在同一版本测试不同来源零件。另留未参与开发的样件盲测，并与源 CAD 同配置对照。分别统计成功显示、成功建立索引、可测几何覆盖与数值偏差。缺少显示流、多配置和旧容器单独验收。

## 复跑实际导入

在仓库根目录执行。仅在本地将 `RCV_SLDPRT_FILE` 依次设为获准的原件路径。下列入口复现正式导入结果，不含临时诊断改动。

```sh
cmake --preset release -B build-local-sldprt-120 -DRCV_ENABLE_SLDPRT=ON
cmake --build build-local-sldprt-120 --parallel 4 --target rcv_sldprt_probe \
  rcv_sldprt_container_tests rcv_sldprt_display_tests rcv_sldprt_import_tests \
  rcv_sldprt_native_tests rcv_sldprt_k0_tests
ctest --test-dir build-local-sldprt-120 -R '^sldprt_(container|display|import|native|k0)$' --output-on-failure --no-tests=error
build-local-sldprt-120/rcv_sldprt_probe --model "$RCV_SLDPRT_FILE"
```

macOS arm64 Release 上五项 CTest 通过。探针在 J-A 返回 0，在 J-B、J-C 返回 1。两份新样件未能进入三维窗口或测量，未测绘制和测量耗时，未做源 CAD、Windows 或跨机复核。此次没有改动应用代码、发布包或原件。
