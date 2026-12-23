# EasyViewer · macOS 图标候选

面向 STP、STEP、X_T 等工程模型的快速查看与测量。图形中省去格式名称，让立体轮廓、测点和刻度在小尺寸下也有空间。

![10 款图标](EasyViewer.png)

[深浅背景下的 64、32、16 像素对照](Sizes.png) · 建议按原始像素查看。若优先简洁，先看 **01**。若希望强调打开模型后能直接量尺寸，先看 **03** 和 **05**。

| 方案 | 构思 | 文件 |
| --- | --- | --- |
| 01 棱边刻度 | 把立方体的右下棱做成短尺，让模型和量尺共用一条边。 | [SVG](SVG/EasyViewer-01-edge.svg) · [PNG](PNG/EasyViewer-01-edge.png) · [ICNS](ICNS/EasyViewer-01-edge.icns) |
| 02 视野刻度 | 用立方体做瞳孔，沿下眼睑排布测量刻度。 | [SVG](SVG/EasyViewer-02-eye.svg) · [PNG](PNG/EasyViewer-02-eye.png) · [ICNS](ICNS/EasyViewer-02-eye.icns) |
| 03 双孔中心距 | 连接板的两个孔心用亮色线段相连，标出中心距。 | [SVG](SVG/EasyViewer-03-pitch.svg) · [PNG](PNG/EasyViewer-03-pitch.png) · [ICNS](ICNS/EasyViewer-03-pitch.icns) |
| 04 V 形角规 | 将 Viewer 的 V 折成立体零件，用带刻度的圆弧标出夹角。 | [SVG](SVG/EasyViewer-04-angle.svg) · [PNG](PNG/EasyViewer-04-angle.png) · [ICNS](ICNS/EasyViewer-04-angle.icns) |
| 05 取景测宽 | 取景框锁定带孔零件，底边的双向箭头标出整体宽度。 | [SVG](SVG/EasyViewer-05-fit.svg) · [PNG](PNG/EasyViewer-05-fit.png) · [ICNS](ICNS/EasyViewer-05-fit.icns) |
| 06 螺母内径 | 从正面看六角螺母，斜向的双箭头标出孔径。 | [SVG](SVG/EasyViewer-06-bore.svg) · [PNG](PNG/EasyViewer-06-bore.png) · [ICNS](ICNS/EasyViewer-06-bore.icns) |
| 07 刻度放大镜 | 镜片里是线框模型，握柄是一把短尺。 | [SVG](SVG/EasyViewer-07-lens.svg) · [PNG](PNG/EasyViewer-07-lens.png) · [ICNS](ICNS/EasyViewer-07-lens.icns) |
| 08 E 形测高 | 把 Easy 的 E 拉伸成台阶零件，右侧标记整体高度。 | [SVG](SVG/EasyViewer-08-height.svg) · [PNG](PNG/EasyViewer-08-height.png) · [ICNS](ICNS/EasyViewer-08-height.icns) |
| 09 平面间距 | 连接两块平行板的对应点，标出面间距离。 | [SVG](SVG/EasyViewer-09-gap.svg) · [PNG](PNG/EasyViewer-09-gap.png) · [ICNS](ICNS/EasyViewer-09-gap.icns) |
| 10 游标卡尺 | 卡尺夹住立方体的两条外棱，量出零件宽度。 | [SVG](SVG/EasyViewer-10-caliper.svg) · [PNG](PNG/EasyViewer-10-caliper.png) · [ICNS](ICNS/EasyViewer-10-caliper.icns) |

## 文件使用

- SVG 是可编辑的矢量母稿。背景、常规图形和小尺寸图形分组保存。调整造型时同步修改 `regular` 与 `compact`，小尺寸组默认隐藏。
- PNG 为 1024 × 1024 像素，圆角外沿保留透明通道。
- ICNS 包含 16、32、128、256、512 点的 1× 和 2× 图像。实际边长为 16 或 32 像素时使用精简组，部分细刻度合并或加粗。

## 重新导出

浏览和使用成品无需构建。重新导出可在装有 Node.js、sharp 和系统 iconutil 的 Mac 上，从本目录运行以下命令。本轮使用 Node.js 20.9.0 和 sharp 0.35.6，应用本身不依赖两者。

```sh
node export.cjs ./exported
```

结果写入指定输出目录。追加 `--iconsets-only` 可只导出 PNG 与 iconset。总览和尺寸对照是本次设计的快照，脚本只生成图标文件。
