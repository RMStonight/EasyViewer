# 08　打包、发布与维护

## 1.2.0 双平台发布

按 D46 冻结 T23-K3-5，支持已验证的 6000、11000、18000 单配置布局，保留 SLDPRT 实验性提示。macOS `release` 与 Windows `win11` 预设均启用该功能。保留原版 OCCT 7.9.3。

```sh
cmake --preset release -B build/release-1.2.0 -DRCV_GUI_TESTS=ON
cmake --build build/release-1.2.0 --parallel 4
ctest --test-dir build/release-1.2.0 --output-on-failure --no-tests=error
bash tools/archive_macos.sh --release build/release-1.2.0
(cd build/publish-v1.2.0 && shasum -a 256 -c EasyViewer-1.2.0-macOS-arm64.zip.sha256)
open -n build/EasyViewer-1.2.0-macOS-arm64/EasyViewer.app
```

- [发布说明](../release/v1.2.0.md)和 [Mac 验收](../release/验收摘要.md)对应本次本机构建。归档脚本核对后缀与功能开关、生成 ZIP 后检查 UTF-8 中文文件名，解压复核签名及清单。保留临时签名、未经公证和跨机未测说明。
- [Windows 1.2.0 源码交付包](33-windows-120.md)单独存放在 `build/windows-handoff-v1.2.0`。[Windows 本机测试](../release/Windows测试摘要.md)与[逐件实测](../release/EasyViewer-1.2.0-Windows-x64-tests.md)均已回交。开发交接包、私有模型、缓存和原始日志均不得作为公开附件。
- 按 D47 发布到 [GitHub](https://github.com/RMStonight/EasyViewer/releases/tag/v1.2.0) 和 [Gitee](https://gitee.com/rms-tonight/EasyViewer/releases/tag/v1.2.0)。两个仓库使用同一提交和带注释的标签 `v1.2.0`，标题均为 `EasyViewer 1.2.0`。沿用下文双平台汇合流程，保留原始 ZIP 字节与历史标签。

### T25 核验与附件

回交源码清单 321 项均通过，317 个工程文件中 267 个非 Markdown 文件与 Mac 工作树逐字节一致。与最初交接快照相比，变化仅涉及 14 份文档和验收表的换行符。成品以 Windows 实测包为准，复建 EXE 的时间戳和部分数据段不同。核对 169 项清单、47 个 x64 模块、26 个 OCCT 库、插件、资源、许可和 EXE 的文件及产品版本。macOS 重新解压后复核 174 项清单、54 个 arm64 模块、框架依赖与临时签名。两平台单独的校验文件仅供本地核对。

从 `build/publish-v1.2.0/` 选取以下两个 ZIP 及合并的 `SHA256SUMS`，下载后在同一目录运行 `shasum -a 256 -c SHA256SUMS`。两站下载的原始文件应与此表一致。

| 文件 | 字节 | SHA-256 |
|---|---:|---|
| `EasyViewer-1.2.0-macOS-arm64.zip` | 46,618,920 | `9fb1d29ee5531dee9339564248d8560bdca6803f00c1ce369623f40cd7361d20` |
| `EasyViewer-1.2.0-Windows-x64.zip` | 32,507,761 | `ad864aa24f22210a3d51c344a0e8f96c551bf59eeecf37c7f12882101b59879b` |
| `SHA256SUMS` | 198 | `e7b43dab0c460fc24f3db8ae5b5c50c4442de13dd8d69d49b479632d9571775c` |

## 交付分级

| 交付物 | 适用对象 | 必须讲清 |
|---|---|---|
| 开发机 Debug app | 开发与排错 | 可以依赖本机 SDK，不等于可复制安装包 |
| 自包含 Release app | 内部验收 | 本机外离线启动、实际架构、系统下限、依赖许可和已验证范围 |
| 对外分发包 | 外部获授权用户 | 渠道所需的真实签名、公证、许可和分发审批，不把开发签名当正式签名 |

开发阶段不必先购买签名证书。只在受控环境交付已说明限制的测试构建。没有发布授权时不主动上传、提交公证或公开下载地址。

## 构建和依赖闭包

1. 使用 04 章已验证的 SDK 前缀，单独配置 build/release，CMAKE_BUILD_TYPE=Release，保持测试开启。完整运行 CTest、rcv_probe 与比较器。记录编译器及所有第三方依赖版本。
2. 将生成的 EasyViewer.app 复制到新的、按版本区分的暂存目录。使用同一 Qt 安装的 macdeployqt 处理副本；记录所用参数和日志。在包内核对 QtCore、QtGui、QtWidgets、平台 Cocoa 插件与实际使用的图像插件。
3. 递归检查主程序、framework、dylib、插件所有 Mach-O 依赖。macdeployqt 的成功退出不能证明 OCCT、TBB、FreeType 等非 Qt 库已齐全。只收集实际需要且可再分发的库，使用 CMake 安装规则、BundleUtilities 或明确的依赖收集脚本。
4. 统一处理 install name 和 RPATH。常用运行时根为 @executable_path/../Frameworks，库间依赖按 @rpath 或 @loader_path 配置。不得引用开发用户目录、Homebrew Cellar 或开发 SDK。系统库除外，不能把系统 framework 直接拷入 app。
5. 资源放到 Contents/Resources。按所选 OCCT 版本检查数据交换配置、消息文件、着色器、字体等是否实际需要，使用 bundle 内相对定位。不要依赖开发者终端中曾 source 的脚本。检查 Info.plist 的版本、最低系统、图标、bundle ID 及支持的查看器文件类型。不抢占原 CAD 默认打开方式。
6. 打包时先完成所有二进制修补和资源复制，再按所选渠道由内至外签名。签后不再改文件。验证签名、架构和实际系统启动。对外 Developer ID 渠道按 Apple 当前文档执行固化运行时、所需签名、公证和票据处理；测试构建应明确渠道限制。

以下为人工排查示例，不能代替递归检查。路径假设按 04 章约定。未签名的开发版校验失败须如实记录。

```sh
app="build/release/EasyViewer.app"
exe="$app/Contents/MacOS/EasyViewer"
file "$exe"
otool -L "$exe"
otool -l "$exe" | grep -A 3 LC_RPATH
find "$app/Contents" -type f -exec file {} + | grep 'Mach-O'
codesign --verify --deep --strict --verbose=2 "$app"
```

这些命令针对指定 bundle。检查打包副本时把 app 改为实际暂存目录。签名校验通过不代表已公证或 Gatekeeper 一定通过。正式包在目标设备按实际分发方式测试，不能依靠关闭系统保护通过。

## 软件授权与客户数据

- 在 docs 或 release/ 中维护依赖清单，至少包含组件、版本、来源、许可证文件、使用模块、链接方式、修改、随包文件和责任人。Qt 的开源模块条件并不完全一致，检查实际使用模块和 Qt 插件。OCCT 查看所用版本的 LGPL 文件和例外条款。动态链接只是一项技术选择。
- 发行前结合实际渠道审阅通知、许可证文本、库替换和对应源代码等要求。处于不确定状态时不承诺闭源发行完全免费。不得直接使用其他产品的图标、商标或源代码而忽略其许可。
- 运行时不接入云端模型转换和遥测。最近文件可关闭、可清空。错误报告默认省略完整文件路径与模型名称，不附几何。不要把客户文件、证书、密码、签名凭据放到代码库或样件包。
- 验收 GLB 与截图前提示它们也可能包含客户结构、隐藏件和零件名。只有经过授权的文件才可外发。崩溃分析所需的真实模型留在受控本地环境。

## M7 最终目录清单

| 文件 | 内容 |
|---|---|
| EasyViewer.app | 原生 bundle，标明版本、架构和实测系统 |
| README_使用说明.md | 安装、格式、快捷键、测量含义、剖切、完整导出与排错 |
| CHANGELOG.md | 本次变更、已知问题、支持边界和回退方式 |
| THIRD_PARTY_NOTICES 与许可证目录 | 实际依赖清单、对应版本与必要材料 |
| 验收摘要 | 脱敏的用例结果、版本、硬件、性能与未测项 |
| SHA256SUMS | 对最终分发文件计算哈希，便于核对传输完整性 |

本机按 D07 仅保留最新验证通过的内测包及同版本的 dev、release 构建。[核验新包](../RUN.md#release-与内测副本)通过后，将确认属于旧版本的编译目录、内测包及多余的暂存副本移至废纸篓。保留原始样件、客户模型、测试基准、测试记录和设置。新包未通过核验时保留上一版。

## 1.1.1 导入修复归档

本轮沿用 D28 和双平台流程。Mac 在独立目录完成 Release 回归、五份数值检查及 GUI 验证后，使用下列命令准备附件。目标目录和 ZIP 已存在时，归档脚本会停止。重建可另指定新的第二个目录参数。

```sh
cmake --preset release -B build/release-1.1.1 -DRCV_GUI_TESTS=ON
cmake --build build/release-1.1.1 --parallel 4
ctest --test-dir build/release-1.1.1 --output-on-failure
bash tools/archive_macos.sh --release build/release-1.1.1
(cd build/publish-v1.1.1 && shasum -a 256 -c EasyViewer-1.1.1-macOS-arm64.zip.sha256)
```

[Windows 交接](23-windows-111.md)包含 W01–W04 的验证和归档步骤。开发交接 ZIP 只用于移交源码。Windows 成品已完成本机核验。发布前请将源码包中的工程与 Mac 待发布代码比对，核对两份正式附件后再合并校验清单。保留历史标签和原有发布附件。

## 1.1.1 版本与双平台发布

**D28**　Windows 11 x64 和 macOS arm64 均使用原版 OCCT 7.9.3。两份 ZIP 和一份 `SHA256SUMS` 随同一个 `v1.1.1` 发布。保留 [1.1.0 历史说明](../release/v1.1.0.md)、[1.0.1 历史说明](../release/v1.0.1.md)、[1.0.0 历史说明](../release/v1.0.0.md) 和原标签。Mac 应用使用 ad hoc 签名，未经 Apple 公证。Windows 主程序未签名。签名状态和分发限制见[发布说明](../release/v1.1.1.md)。

### 在 Mac 上复建与归档

在已登录的 macOS 桌面、仓库根目录运行。使用干净的 `build/release`。若已有同名归档，在最后一行传入第二个路径参数选择新的输出根目录，保留已验证的包。

```sh
unset RCV_XT_FILE RCV_TIP_FILE
bash tools/verify_macos.sh release --gui
bash tools/archive_macos.sh --release build/release
```

[归档脚本](../tools/archive_macos.sh) 对照 CMake 和 plist 版本，核对每个 OCCT 动态库来源，收集运行库、许可和说明。生成 `build/EasyViewer-1.1.1-macOS-arm64/EasyViewer.app` 与 `build/publish-v1.1.1/EasyViewer-1.1.1-macOS-arm64.zip`。重新解压核查清单、架构、依赖及签名。ZIP 旁的 `.sha256` 供本机核对。省略 `--release` 会生成独立内测包，不作为发布附件。

### 双平台汇合

1. 对照 [Windows 构建说明](11-windows.md)，确认 Windows 实包和提交的源码相符。检查 ZIP 完整性、包内校验清单、PE x64 和 1.1.1 文件及产品版本、Qt 平台插件、原版 OCCT 及资源、VC++ 运行库与许可文件。保留原始 ZIP 字节，使用下面的发布名称。开发交接包、内测说明、构建日志和私有模型均不上传。
2. 两份候选包核对完毕后，在发布目录新建合并清单。若同名清单已经存在，先核对，避免覆盖。

```sh
(
    set -eC
    cd build/publish-v1.1.1
    mac=EasyViewer-1.1.1-macOS-arm64.zip
    win=EasyViewer-1.1.1-Windows-x64.zip
    test -f "$mac" && test -f "$win" || exit 1
    shasum -a 256 "$mac" "$win" > SHA256SUMS
    shasum -a 256 -c SHA256SUMS
)
```

3. 发布前按 [07 发布判定](07-validation.md#发布判定) 列出验收范围。Mac 正式签名和公证、第二台 Mac、Windows 干净机及第三方分发材料的复核分别记录。不要用关闭系统安全设置的方式通过启动检查。
4. 获得发布授权后，检查 `git status --short --untracked-files=all`、`git diff --check`、待提交清单和 `git diff --cached --check`。确认无模型、日志、缓存、个人路径、凭据或构建产物。核对远端为 `RMStonight/EasyViewer`，分支为 `main`。验证实际提交，确认远端没有分叉和同名标签。先推提交，再在该提交上创建并推送带注释的 `v1.1.1`，禁止强推或移动已有标签。
5. 在 [GitHub Releases](https://github.com/RMStonight/EasyViewer/releases) 建立草稿，核对提交和标签，标题为 `EasyViewer 1.1.1`。使用[正文](../release/v1.1.1.md)和两份 ZIP、合并的 `SHA256SUMS`。确认附件齐全后一起发布，并核对可下载文件与本地散列。源码由标签生成，不附带本机环境或测试数据。
6. 在 [Gitee 发行版](https://gitee.com/rms-tonight/EasyViewer/releases) 核对 `main` 和同一带注释的标签。使用相同的标题、两份 ZIP 和 `SHA256SUMS`。检查公开页的标题、说明、标签和三个附件。保留旧版发行记录。
