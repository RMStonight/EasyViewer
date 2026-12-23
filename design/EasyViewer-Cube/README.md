# EasyViewer · 棱边刻度系列

![棱边刻度系列十款新图标](EasyViewer-Cube.png)

这 10 款都从「棱边刻度」原稿延伸而来，沿用蓝色渐变底板、白色顶面和青色刻度。01 最接近原稿，05 通过剖角表现机加工零件，08 把 EasyViewer 的首字母融进了模型。

[查看深浅背景下的实际像素对照](Sizes.png)。每组从上到下依次为 64、32、16 像素，从左到右依次为 01 至 10。

| 方案 | 设计 | 文件 |
| --- | --- | --- |
| 01 转角双尺 | 两组刻度沿相邻的底棱折转，一眼能看出长、宽两个方向。 | [SVG](SVG/EasyViewer-Cube-01-wrap.svg) · [PNG](PNG/EasyViewer-Cube-01-wrap.png) · [ICNS](ICNS/EasyViewer-Cube-01-wrap.icns) |
| 02 通孔量块 | 在白色顶面切出圆柱孔，沿用侧面短尺，让量块更像机加工零件。 | [SVG](SVG/EasyViewer-Cube-02-bore.svg) · [PNG](PNG/EasyViewer-Cube-02-bore.png) · [ICNS](ICNS/EasyViewer-Cube-02-bore.icns) |
| 03 透视内芯 | 半透明外壳包住蓝色内芯，右下角的短尺保留外部尺寸参照。 | [SVG](SVG/EasyViewer-Cube-03-core.svg) · [PNG](PNG/EasyViewer-Cube-03-core.png) · [ICNS](ICNS/EasyViewer-Cube-03-core.icns) |
| 04 双孔定位 | 在顶面标出两个孔心和它们之间的距离，呼应安装板测量。 | [SVG](SVG/EasyViewer-Cube-04-centers.svg) · [PNG](PNG/EasyViewer-Cube-04-centers.png) · [ICNS](ICNS/EasyViewer-Cube-04-centers.icns) |
| 05 剖角量块 | 移去靠近观察者的一个角，露出两面内壁和底部台阶。 | [SVG](SVG/EasyViewer-Cube-05-pocket.svg) · [PNG](PNG/EasyViewer-Cube-05-pocket.png) · [ICNS](ICNS/EasyViewer-Cube-05-pocket.icns) |
| 06 分层量尺 | 将立方体拆为三层，底层的青色边缘用作量尺。 | [SVG](SVG/EasyViewer-Cube-06-layers.svg) · [PNG](PNG/EasyViewer-Cube-06-layers.png) · [ICNS](ICNS/EasyViewer-Cube-06-layers.icns) |
| 07 金色卡尺 | 把刻度面延展为一把金色卡尺，两只量爪贴着模型的外棱。 | [SVG](SVG/EasyViewer-Cube-07-jaw.svg) · [PNG](PNG/EasyViewer-Cube-07-jaw.png) · [ICNS](ICNS/EasyViewer-Cube-07-jaw.icns) |
| 08 折面 E | 将 Easy 的 E 融入冰蓝色侧面，另一面保留五个刻度槽。 | [SVG](SVG/EasyViewer-Cube-08-initial.svg) · [PNG](PNG/EasyViewer-Cube-08-initial.png) · [ICNS](ICNS/EasyViewer-Cube-08-initial.icns) |
| 09 环视测点 | 一条倾斜的轨迹环绕量块，亮色测点提示可以旋转查看。 | [SVG](SVG/EasyViewer-Cube-09-orbit.svg) · [PNG](PNG/EasyViewer-Cube-09-orbit.png) · [ICNS](ICNS/EasyViewer-Cube-09-orbit.icns) |
| 10 刻度透镜 | 用放大镜放大青色侧面的刻度，突出查看和测量两个动作。 | [SVG](SVG/EasyViewer-Cube-10-loupe.svg) · [PNG](PNG/EasyViewer-Cube-10-loupe.png) · [ICNS](ICNS/EasyViewer-Cube-10-loupe.icns) |

## 文件与导出

- PNG 为 1024 × 1024 像素，圆角底板外侧透明。预览图中的编号和名称只用于选款。
- ICNS 用于 macOS，每款包含 16、32、128、256、512 点的 1× 和 2× 图像。16 和 32 像素使用独立的小尺寸绘图。
- SVG 为可编辑源文件。默认显示 `regular` 组，小尺寸图形保存在隐藏的 `compact` 组。

成品可直接预览，无需编译。修改 SVG 后，可在装有 Node.js、sharp 和系统 iconutil 的 Mac 上，从本目录运行以下命令重新导出 PNG、iconset 和 ICNS。

```sh
node export.cjs ./exported
```
