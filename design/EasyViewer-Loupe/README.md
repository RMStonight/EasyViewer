# EasyViewer · 刻度透镜

![原版与五个新版本](EasyViewer-Loupe.png)

原版取自「棱边刻度」系列的第 10 款。各版共用圆角底板、白色顶面和青色刻度。百分比以原版的立方体宽度与镜框外径分别为 100%。

| 版本 | 模型 | 镜框 | 调整 | 文件 |
| --- | ---: | ---: | --- | --- |
| A 原尺寸内移 | 100% | 100% | 保留原版模型和放大镜的尺寸，将镜心移向图标中心。 | [SVG](SVG/EasyViewer-Loupe-A.svg) · [PNG](PNG/EasyViewer-Loupe-A.png) · [ICNS](ICNS/EasyViewer-Loupe-A.icns) |
| B 整体缩小 | 85% | 85% | 同步缩小模型和放大镜，为蓝色底板留出更多空间。 | [SVG](SVG/EasyViewer-Loupe-B.svg) · [PNG](PNG/EasyViewer-Loupe-B.png) · [ICNS](ICNS/EasyViewer-Loupe-B.icns) |
| C 小镜居中 | 116% | 76% | 放大模型并缩小镜框，镜心与底板中心重合，略微加长手柄。 | [SVG](SVG/EasyViewer-Loupe-C.svg) · [PNG](PNG/EasyViewer-Loupe-C.png) · [ICNS](ICNS/EasyViewer-Loupe-C.icns) |
| D 整体放大 | 116% | 116% | 同步放大模型和放大镜，保留两者的原始大小关系。 | [SVG](SVG/EasyViewer-Loupe-D.svg) · [PNG](PNG/EasyViewer-Loupe-D.png) · [ICNS](ICNS/EasyViewer-Loupe-D.icns) |
| E 透镜特写 | 108% | 130% | 模型放大 8%，镜框直径增加 30%，突出镜片内的刻度。 | [SVG](SVG/EasyViewer-Loupe-E.svg) · [PNG](PNG/EasyViewer-Loupe-E.png) · [ICNS](ICNS/EasyViewer-Loupe-E.icns) |

[深浅背景与小尺寸对照](Sizes.png)中各列依次为原版和 A 至 E。D 版适合兼顾模型外形与刻度，C 版露出更多模型，E 版突出测量。

## 使用与导出

PNG 为 1024 × 1024 像素，圆角外透明。SVG 可直接编辑。ICNS 包含 macOS 的 10 个常用尺寸和倍率组合，16 和 32 像素采用三根刻度并加强镜框边缘的对比。

成品可直接预览，无需编译。修改矢量稿时，regular 和 compact 组分别控制常规和小尺寸的绘图。在装有 Node.js、sharp 和 iconutil 的 Mac 上，从本目录执行以下命令可重新导出图标。

```sh
node export.cjs ./exported
```
