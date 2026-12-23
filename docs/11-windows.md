# Windows 11 移植评估

本次按 EasyViewer 0.1.10 的源码和本机 OCCT 7.9.3 头文件做静态评估。Windows 编译、原生窗口及安装包均未测。首发范围仍是 macOS。

## 可行性

建议沿用同一份 C++20 工程，保留 src/cad 的几何计算和 X_T 还原、Qt Widgets 面板、装配树、导出逻辑和合成测试。现在直接在 Windows 配置会因 Objective-C++ 和 Darwin 限制而中断。需要先实现平台适配层。

建议首测 Windows 11 x64、Visual Studio 2022、MSVC、Qt 6.12 与 OCCT 7.9.3，Qt 和 OCCT 采用相同架构、编译器及兼容的运行库。[Qt 的 Windows 支持表](https://doc.qt.io/qt-6/windows.html)列出了可用工具链。项目当前没有 Windows 构建预设。

## 建议验证顺序

| 顺序 | 需要改动的位置 | 完成判据 |
|---|---|---|
| 1. 工程与计算 | CMakeLists.txt 按 APPLE 和 WIN32 选语言、警告、源文件和系统库。MSVC 启用 /utf-8。cmake/OCCT.cmake 核对 Windows 包导出的目标。独立构建目录 | 在新机器编译无界面测试，通过九个样件校验和 50 项数值。保留 fixtures 的原始字节 |
| 2. 原生窗口 | 用 Qt 子窗口 HWND 和 [OCCT 的 WNT_Window](https://raw.githubusercontent.com/Open-Cascade-SAS/OCCT/V7_9_3/src/WNT/WNT_Window.hxx) 实现 wrapView 与 backingSize。替换 CocoaBridge，核对 Viewport.cpp 中的 OpenGL 上下文、刷新及销毁 | 100%、125%、150%、200% 下跨屏操作，准星与真实命中一致。测试最小化、窗口重建、关窗、截图及显卡驱动 |
| 3. 内存与读取 | 替换 src/platform/macos/Memory.cpp。空采样会被 ImportBudget 拒绝。OtherImport.cpp 的 IGES 使用 /dev/fd，需要本地文件读取实现。StepImport.cpp 的输入流需验证宽字符路径 | 中文、空格和长路径可用，内存不足、取消、坏文件及文件被占用时保留旧模型，导出不会破坏原文件 |
| 4. 交互与测试 | main.cpp 资源定位和命令行，平台快捷键提示、滚轮和触控板，tests/bench.cpp 与原生测试依赖 | 多选、拖放、跨窗口操作可用。若资源管理器连续双击要复用现有进程，需增加本机进程间转发。只关闭 RCV_GUI_TESTS 仍会编译 GUI 测试目标 |
| 5. 分发 | 增加 exe 图标、版本信息、文件关联和打包脚本。[windeployqt](https://doc.qt.io/qt-6/windows-deployment.html) 收集 Qt 和平台插件，另查 OCCT、OpenGL 所需资源、第三方 DLL 及运行库 | 在无开发工具的干净 Windows 11 上离线打开、测量、截图和回读 GLB，验证无开发路径依赖 |

## 工作量判断

按一名熟悉 Qt 和 OCCT 的开发者、已有可用 Windows 依赖及测试机估算，约 2–5 个工作日可争取跑通 STEP 显示和基础测量。全格式、跨屏拾取、内存保护、回归和可复制的内测包合计预留 1–3 周。依赖自行编译、驱动兼容、签名和多机测试可能延长工期。这是规划估算，首个 Windows 原型完成后再校正。
