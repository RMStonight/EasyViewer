# EasyViewer · 白底线条图标

![白底线条图标总览](EasyViewer-Line.png)

白色底板上只保留深墨色轮廓和蓝色测量标记。圆角外侧透明，图标内没有文字、渐变或阴影。[对比浅色和深色背景下的 64、32、16 像素效果](Sizes.png)。

| 方案 | 构思 | 文件 |
| --- | --- | --- |
| 01 棱边测距 | 在轴测立方体上选取一条棱，用两个圆点标出端点。 | [SVG](SVG/EasyViewer-Line-01-edge.svg) · [PNG](PNG/EasyViewer-Line-01-edge.png) · [ICNS](ICNS/EasyViewer-Line-01-edge.icns) |
| 02 孔径之眼 | 眼睛轮廓包住机械制图的直径符号。 | [SVG](SVG/EasyViewer-Line-02-sight.svg) · [PNG](PNG/EasyViewer-Line-02-sight.png) · [ICNS](ICNS/EasyViewer-Line-02-sight.icns) |
| 03 台阶测高 | 沿竖直方向标记台阶零件两级之间的高度差。 | [SVG](SVG/EasyViewer-Line-03-step.svg) · [PNG](PNG/EasyViewer-Line-03-step.png) · [ICNS](ICNS/EasyViewer-Line-03-step.icns) |
| 04 V 形量角 | 取 Viewer 的首字母 V，两条斜线之间展开弧形刻度。 | [SVG](SVG/EasyViewer-Line-04-angle.svg) · [PNG](PNG/EasyViewer-Line-04-angle.png) · [ICNS](ICNS/EasyViewer-Line-04-angle.icns) |
| 05 双孔连线 | 连接板的两个孔心之间只留一条测距线。 | [SVG](SVG/EasyViewer-Line-05-pitch.svg) · [PNG](PNG/EasyViewer-Line-05-pitch.png) · [ICNS](ICNS/EasyViewer-Line-05-pitch.icns) |
| 06 取景标尺 | 取景框围住模型，底边是一把短尺。 | [SVG](SVG/EasyViewer-Line-06-frame.svg) · [PNG](PNG/EasyViewer-Line-06-frame.png) · [ICNS](ICNS/EasyViewer-Line-06-frame.icns) |
| 07 卡尺外径 | 量爪贴住圆形零件两侧，蓝色圆周表示被测外径。 | [SVG](SVG/EasyViewer-Line-07-jaws.svg) · [PNG](PNG/EasyViewer-Line-07-jaws.png) · [ICNS](ICNS/EasyViewer-Line-07-jaws.icns) |
| 08 折面 E | 立方体左侧折成字母 E，右侧两条长短刻度沿棱边排列。 | [SVG](SVG/EasyViewer-Line-08-fold.svg) · [PNG](PNG/EasyViewer-Line-08-fold.png) · [ICNS](ICNS/EasyViewer-Line-08-fold.icns) |
| 09 刻度放大镜 | 将一段带刻度的直尺放进放大镜里。 | [SVG](SVG/EasyViewer-Line-09-lens.svg) · [PNG](PNG/EasyViewer-Line-09-lens.png) · [ICNS](ICNS/EasyViewer-Line-09-lens.icns) |
| 10 层间距离 | 两个平行面的对应顶点由蓝线相连，标记装配间隙。 | [SVG](SVG/EasyViewer-Line-10-gap.svg) · [PNG](PNG/EasyViewer-Line-10-gap.png) · [ICNS](ICNS/EasyViewer-Line-10-gap.icns) |

## 使用与导出

- 每款均有可编辑 SVG、1024 × 1024 PNG 和 10 个尺寸与倍率组合的 macOS ICNS 文件。可直接打开预览，无需运行应用。
- 白底为 `#FFFFFF`，轮廓为 `#17263B`，测量标记为 `#0A69F5`。SVG 的 `regular` 组用于常规尺寸，隐藏的 `compact` 组用于 16 和 32 像素。修改时可分别调整两个图形组的线宽和刻度。
- 如需重新导出，在具备 Node.js、sharp 和系统 iconutil 的 Mac 上从本目录运行 `node export.cjs ./exported`。此脚本仅用于设计资产，与查看器的构建无关。
