# 09　开发资料与核对入口

查阅日期为 2026-12-22。以下均为外部链接，只供开发者核对版本、API 与分发要求。离线使用手册、测试包及最终应用都不依赖实时访问这些页面。OCCT 官方站点可能重定向到新文档域名。在线文档随版本变化，接口以本地安装的头文件、CMake 导出和实际验证为准。

## 构建与视图

| 一手资料 | 需要查什么 |
|---|---|
| [Qt for macOS](https://doc.qt.io/qt-6/macos.html) | Qt 支持的 Xcode、SDK、架构与 deployment target |
| [Homebrew · qtbase](https://formulae.brew.sh/formula/qtbase) 和 [opencascade](https://formulae.brew.sh/formula/opencascade) | 可用的预编译平台、版本及依赖。页面不保证本机可用 |
| [Qt High DPI](https://doc.qt.io/qt-6/highdpi.html) | 逻辑尺寸、屏幕倍率与低层图形像素 |
| [QWidget](https://doc.qt.io/qt-6/qwidget.html) · [Cocoa_Window](https://dev.opencascade.org/doc/refman/html/class_cocoa___window.html) | 原生视图和包装 NSView 的构造方式 |
| [QOpenGLWidget](https://doc.qt.io/qt-6/qopenglwidget.html) | 备用上下文路线、默认 FBO 与生命周期 |
| [OCCT Visualization](https://dev.opencascade.org/doc/overview/html/occt_user_guides__visualization.html) · [Graphic3d_ClipPlane](https://dev.opencascade.org/doc/refman/html/class_graphic3d___clip_plane.html) | 显示、选择、裁剪和封盖 |

## 文件、装配与测量

| 一手资料 | 需要查什么 |
|---|---|
| [STEP Translator](https://dev.opencascade.org/doc/overview/html/occt_user_guides__step.html) · [XDE Guide](https://dev.opencascade.org/doc/overview/html/occt_user_guides__xde.html) | 几何转换、单位、装配和元数据 |
| [STEPCAFControl_Reader](https://dev.opencascade.org/doc/refman/html/class_s_t_e_p_c_a_f_control___reader.html) · [XCAFDoc_ShapeTool](https://dev.opencascade.org/doc/refman/html/class_x_c_a_f_doc___shape_tool.html) | 根、引用、组件位置、外部文件。特别核对带位置的 GetShape 返回值 |
| [BRepAdaptor_Curve](https://dev.opencascade.org/doc/refman/html/class_b_rep_adaptor___curve.html) · [BRepAdaptor_Surface](https://dev.opencascade.org/doc/refman/html/class_b_rep_adaptor___surface.html) | 解析曲线与曲面类型 |
| [BRepExtrema_DistShapeShape](https://dev.opencascade.org/doc/refman/html/class_b_rep_extrema___dist_shape_shape.html) · [BRepBndLib](https://dev.opencascade.org/doc/refman/html/class_b_rep_bnd_lib.html) | 最小距离、见证点、包围盒和容差参数 |
| [RWGltf_CafReader](https://dev.opencascade.org/doc/refman/html/class_r_w_gltf___caf_reader.html) · [RWGltf_CafWriter](https://dev.opencascade.org/doc/refman/html/class_r_w_gltf___caf_writer.html) | GLB 读写、坐标转换、预三角化 |
| [Khronos glTF 2.0](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html) | 3.4 坐标系与单位，节点、缓冲和 GLB 结构 |

## 发布与参考

- [Qt for macOS Deployment](https://doc.qt.io/qt-6/macos-deployment.html) 与 [Apple 公证文档](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution) 用于制定打包和分发流程。
- [Qt Licensing](https://doc.qt.io/qt-6/licensing.html) 与 [OCCT 官方源仓库](https://github.com/Open-Cascade-SAS/OCCT) 用于查阅对应版本的许可证和例外文本。
- [Mayo 源仓库](https://github.com/fougue/mayo) 仅作为交互、功能覆盖和性能对照。方案 B 保留自主工程结构，本包没有引入其源码。

## 2026-12-23 追加核对

- [SOLIDWORKS 选择选项](https://help.solidworks.com/2024/english/SolidWorks/sldworks/HIDD_OPTIONS_SELECTION.htm?id=f4200d70998046cab0f198daeb1288bf) 分别控制着色模式下的隐藏边和顶点、透明穿透。[透明穿透](https://help.solidworks.com/2024/English/solidworks/sldworks/c_Select_Through_Transparency.htm) 说明了 Shift 临时选取透明对象的行为。
- [eDrawings 组件管理](https://help.solidworks.com/2026/english/edrawings/c_Components_Tab.htm?id=2.0.2.6.12) 说明了右键隐藏、透明和恢复。[测量](https://help.solidworks.com/2025/English/eDrawings/c_Measure.htm) 说明了几何筛选、顶点和中点。这两页没有说明透明穿透是否完全沿用 SOLIDWORKS 的选项。
- [Parasolid XT 格式参考](https://www.13thmonkey.org/documentation/CAD/Parasolid-XT-format-reference.pdf) 用于核对文本流、装配、拓扑、方向和曲线曲面。旧版手册中的圆锥参数方向与本次目标布局有差异，实测依据见开发状态。[Autodesk 关于 X_T 单位的说明](https://www.autodesk.com/support/technical/article/caas/sfdcarticles/sfdcarticles/Length-unit-changes-to-meters-after-exporting-and-re-importing-a-Parasolid-x-t-file-in-Inventor.html) 与 [Ansys 的 Parasolid 单位说明](https://ansyshelp.ansys.com/public/Views/Secured/corp/v242/en/ans_con/Hlp_CAD_CKU3.html) 用于核对米制约定。源 CAD 的显示单位与几何的交换单位可能不同。0.1.6 默认按米读取，保留手动更正。
