# EasyViewer 更名与兼容说明

0.1.9 起，工程、应用和可执行文件统一命名为 EasyViewer。独立内测包的相对路径为 `build/internal-0.1.10/EasyViewer.app`。使用方法见 [RUN.md](../RUN.md)，本机验证记录见 [工作记录](../work/STATUS.md)。

## 再次移动工作区时

1. 先保存标注截图，关闭正在运行的查看器，等构建、测试、打包结束。记录可用的验收结果。若项目受版本管理，先检查未提交内容和外部工作树引用。
2. 从上级目录将工程文件夹改为 EasyViewer，保留隐藏文件、AGENTS.md、源码、资源、fixtures、qa 和工作记录。检查编辑器、启动器、自动化任务、快捷方式、脚本及个人预设中的绝对路径。
3. 有项目文件夹管理入口时，可以继续用原 Codex 项目。在项目菜单中打开 Edit project，通过 Add folder 添加新路径，设为 Make primary，再在同一项目开新对话，用 `pwd`、`ls AGENTS.md CMakeLists.txt` 核验工作区。确认后移除旧路径的关联。已有对话可能仍绑定旧目录。若客户端只提供打开本地文件夹的入口，重新选择改名后的目录即可。参见 [OpenAI 项目与对话说明](https://learn.chatgpt.com/docs/projects)。
4. 旧构建树的 CMakeCache、Ninja 文件、自动生成代码以及测试路径可能仍引用旧位置。将旧构建目录移出预设使用的位置，在新路径从零配置 dev 和 release。保留输入及验收基准，避免整库替换历史记录。

## 本次变更

- CMake 从项目名生成应用目标、包名、图标文件名和测试报告的构建标识。Qt 的组织名、应用名、显示名、窗口标题和 GLB 生成器均使用 EasyViewer。内部 `rcv` 命名空间、库名、测试入口和环境变量沿用原名，现有回归脚本仍可使用。
- 内测包标识改为 `com.easyviewer.app`。macOS 可能将其识别为新的应用，以前手动指定的默认打开方式可能需要重选。程序仍只声明备用查看器，不修改系统默认关联。当前源码无使用 QSettings 保存的应用偏好。正式签名前需复核签名账户下的标识。
- 图标文件为 `resources/macos/EasyViewer.icns` 与 `EasyViewer.svg`，保留原图。打包和审计工具检查 Info.plist 的名称、标识、主程序及图标。
- 导出的部分 GLB 在文件和受损节点的 `extras` 中使用 `easyViewerPartial`。导入时仍识别旧键，任一为真即保留缺失警告和相应测量限制。旧版应用可能不识别新键，复核部分模型请使用 0.1.9 或更新版本。

## 构建与复核

从当前根目录执行 `bash tools/verify_macos.sh dev` 和 `bash tools/verify_macos.sh release --gui`，再按 [打包步骤](../RUN.md#release-与内测副本) 制作新的独立应用。运行 `python3 tools/audit_bundle.py build/internal-0.1.10/EasyViewer.app` 并在包目录核对 `shasum -a 256 -c SHA256SUMS`。新包验证成功后按 D07 只保留当版构建。
