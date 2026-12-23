# EasyViewer · macOS 三维模型查看器

0.1.10 改进 X_T 的曲面交线、圆角与周期接缝。测量栏保留七项工具。要量到曲面上的指定位置，可先建曲面点，再选「两点距离」。支持在同一进程中并排查看多个模型。打开新文件时，旧模型仍可旋转、选择和测量。

本机可直接打开 `build/internal-0.1.10/EasyViewer.app`。这份内测副本包含 Qt、OCCT 和运行资源，适用于 Apple Silicon、macOS 26.0 及以上，仅在开发机验证。构建和打包命令见 [本机内测说明](RUN.md)，另见 [实测记录](work/STATUS.md) 与 [更名及兼容说明](docs/10-easyviewer-rename.md)。

给需要快速核对供应商数模和 AGV 安装结构的工程人员。第一条验收路径是打开一份 STEP，定位到安装板，点选两个圆孔，得到孔径、中心距和 XYZ 分量。第二条是找到装配中两个相同的零件，分别隐藏、复原并测量实际间隙。

本目录包含应用源码、开发计划、测试数据和验收工具。[开发手册](Handbook.html) 保留初始交接时的离线快照。当前版本以可编辑 Markdown 和工作记录为准。

## 现在怎么做

1. 使用者可按 [使用说明](release/README_使用说明.md) 打开安装板样件，核对孔距。
2. 开发时从含 AGENTS.md 和 CMakeLists.txt 的目录运行 `bash tools/verify_macos.sh dev`，再运行 `open build/dev/EasyViewer.app`。继续开发请先读 [工作记录](work/STATUS.md)。
3. 以下两条命令分别检查环境、九份测试输入及验收数据，均不下载依赖。

```sh
bash tools/doctor_macos.sh
python3 tools/check.py
```

## 范围和里程碑

| 到达节点 | 你在 Mac 上能做的事 | 必须看到的证据 |
|---|---|---|
| M1 图形验证 | 转动立方体，在不同缩放比例下选择顶点 | 真机可见、点选不偏移、重复关窗不崩溃 |
| M2 导入 | 打开毫米和英寸 STEP，错误文件不破坏当前模型 | 2 英寸边显示 50.80 mm |
| M3 装配 | 展开装配树，选中并隔离一个重复实例 | 另一个实例仍在正确位置 |
| M4 测量 | 核对孔距、角度、空间距离 | 双孔中心距 80 mm，两块之间间隙 15 mm |
| M5 评审 | 动态剖切、临时标注、导出 PNG | 图片与当前视图一致，剖切不改变实体 |
| M6 交换 | 预览 IGES、STL、GLB，将已读入的模型导出 GLB | 无错误缩放和轴向翻转，网格明确标识 |
| M7 交付 | 在没有开发环境的同事 Mac 上离线启动 | 依赖检查、实机记录、测试清单和已知限制 |

M0 先探测开发机。M5 是 STEP 内测版，M7 是建议的完整 V1。只做 macOS。X_T 的适用范围见 [格式能力](docs/01-product.md)，暂不支持 X_B 和 SolidWorks 原生格式。优先在手上的 Mac 上原生构建。Apple Silicon 是建议的首测平台，未假设用户机器一定是该架构。

## 阅读顺序

| 读者和问题 | 文档 |
|---|---|
| 项目负责人 · 做到什么程度 | [01 产品边界](docs/01-product.md) · [06 开发任务](docs/06-plan.md) |
| 使用者 · 操作和界面 | [02 界面与交互](docs/02-interaction.md) |
| 开发者 · 工程如何分层 | [03 架构与数据流](docs/03-architecture.md) · [04 macOS 构建](docs/04-macos.md) |
| 几何开发 · 数值如何定义 | [05 测量规范](docs/05-geometry.md) · [样件说明](fixtures/README.md) |
| 测试与交付 · 如何判定完成 | [07 验收与性能](docs/07-validation.md) · [08 打包与维护](docs/08-release.md) |
| 需要查 API 或授权条件 | [09 一手资料](docs/09-sources.md) |
| 本地 Codex | [执行规则](AGENTS.md) · [首轮与续做指令](CODEX_START.md) · [工作记录](work/STATUS.md) |

## 源码与本地文件

本地 Git 使用 main 分支。构建、日志、临时验收结果和真实模型放在 build、work/local 或 local-data，均由 .gitignore 排除。tests 保留可复跑的测试代码，fixtures 和 qa 保留原始基线。提交前可用 `git status --short --ignored` 和 `git add --dry-run .` 核对范围。

当前仅构建 macOS 应用。另见 [Windows 11 移植评估](docs/11-windows.md)。

## 机器可读的输入

- [验收表](qa/acceptance.csv) 可用 Numbers 或 Excel 打开。执行时复制到本地记录目录，按用例 ID 回填，保留原表。
- [数值基准](qa/expected.json) 定义容差、键、单位和里程碑。应用的测试程序只读样件，自行计算结果。外部比较器才读取数值基准。
- [环境探测](tools/doctor_macos.sh) 和 [测试比较器](tools/check.py) 都可先阅读再执行。后者的默认检查通过只说明输入完好，不代表软件通过测试。

软件运行时无需网络。研发阶段可按需获取公开依赖。客户图纸、真实整车、路径和截图留在本机；本包仅含合成样件。
