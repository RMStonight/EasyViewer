# 08　打包、发布与维护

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

## 1.0.0 版本与 GitHub Release

**首发决定 D27**　使用标签 `v1.0.0` 和标题 `EasyViewer 1.0.0`。按维护者授权发布 Windows x64 原包、macOS arm64 独立包与 SHA256SUMS。Mac 复用已核验的应用，另建目录补入 Qt 许可正文和新版使用说明，排除部署日志并重建校验清单。此次明确披露两端签名限制，后续 Developer ID 分发仍需完成下方验收。当前 `d463beb` 是 0.1.10，不能直接给它打标签。按 [07 发布判定](07-validation.md#发布判定)，当前 Mac 二进制为受限候选。下面分开处理源码和可执行程序。

### 本机生成与复核

版本只改 [CMakeLists.txt](../CMakeLists.txt) 的 `project(... VERSION ...)`。CMake 将版本传给 Qt 应用、macOS 的两个 plist 字段、Windows RC 资源、基准和数值报告。更新 [使用说明](../release/README_使用说明.md)、[变更记录](../release/CHANGELOG.md)、[验收摘要](../release/验收摘要.md) 与 [GitHub 正文](../release/v1.0.0.md)。缓存格式版本只在数据布局或权限策略改变时更新。

在仓库根目录、已登录的 macOS 桌面执行。使用全新构建目录，保留已有版本。已有同版本内测包时，最后一行可加第二个参数指定新的输出目录，如 `build/review-02`。

```sh
set -e
unset RCV_XT_FILE RCV_TIP_FILE
b=build/v1-release
python3 tools/check.py
cmake --preset release -B "$b" -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase);$(brew --prefix opencascade)"
cmake --build "$b" -j4
ctest --test-dir "$b" --output-on-failure
for m in M2 M3 M4 M6 M7; do
  python3 tools/check.py --through "$m" --report "$b/$m.json"
done
mkdir -p "$b/images"
"$b/rcv_occlusion_tests"
RCV_TEST_IMAGES="$PWD/$b/images" "$b/rcv_gui_tests"
python3 tools/check_glb.py "$b/images/F02-ui.glb"
bash tools/archive_macos.sh "$b"
```

[归档脚本](../tools/archive_macos.sh) 先核对应用版本与 CMake 缓存，再调用本机打包脚本，用 ditto 保留框架链接，重新解压、复核内部清单和签名，输出 ZIP 及同名 `.sha256`。本机启动用 `open build/internal-1.0.0/EasyViewer.app`。校验用 `(cd build && shasum -a 256 -c EasyViewer-1.0.0-macOS-arm64-internal.zip.sha256)`。已有包不会被覆盖。

### 正式附件怎么选

- **源码**。GitHub 按标签自动提供 ZIP 和 tar.gz。当前 [正文](../release/v1.0.0.md) 列明两个平台的附件和限制。另附的 Windows 交接 ZIP 和补丁用于内部开发，不传到 Release。
- **Mac**。建议单个 ZIP，内含完整应用、使用说明、依赖材料和验收范围，另附 `EasyViewer-1.0.0-macOS-arm64.zip.sha256`。无需安装器。现有脚本限定 ad hoc，审计脚本同样只接受 ad hoc。带 `-internal` 的 ZIP、构建日志、原始缓存及本机验收目录均不可作为正式附件。
- **后续 Developer ID 分发前**。复核 qtbase 文本，审核所打包的 17 项组件和源码提供方式。另建分发暂存目录，从同一提交构建，按 [Apple 分发打包说明](https://developer.apple.com/documentation/xcode/packaging-mac-software-for-distribution) 由内至外用 Developer ID Application 签名，启用固化运行时和可信时间戳。按 [Apple 公证流程](https://developer.apple.com/documentation/security/customizing-the-notarization-workflow) 提交公证 ZIP，确认 Accepted 后将票据装订到 app，验证 stapler、codesign 和 Gatekeeper。更新依赖与验收说明，重新生成包内清单，再用 ditto 生成最终 ZIP，最后生成外层哈希。用无 Homebrew 的第二台 Mac 按实际下载路径验证启动、打开、测量、截图和导出，复核 QA36–44。更改签名或装订后原哈希失效。
- **Windows 后续复建**。完成 [W01–W04](11-windows.md) 和分发评审后，压缩包含 exe、DLL、平台插件、OCCT 资源和许可材料的完整目录。说明所需 x64 VC++ 运行库。按平台区分附件名，使用 `EasyViewer-1.0.0-Windows-x64.zip`。

### 获得发布授权后再执行

1. 检查 `git status --short --untracked-files=all`、`git diff --check` 和新增文件。逐项暂存已审核的源文件、测试、文档、脚本和忽略规则。运行 `git diff --cached --check`、`git diff --cached --stat`，确认没有真实模型、缓存、个人路径、私钥和产物。提交后从该提交复建、验证，确认工作区干净、目标分支为 main。若使用 PR，等合入后核对实际合入提交。
2. **先推提交，再打标签**。确认 `git remote get-url origin` 归属 `RMStonight/EasyViewer`。以下命令遇到同名标签或远端分叉应停下核对。不要强推、移动旧标签或推送全部标签。

```sh
set -e
test "$(git branch --show-current)" = main
test -z "$(git status --porcelain)"
grep -Fqx 'project(EasyViewer VERSION 1.0.0 LANGUAGES CXX)' CMakeLists.txt
git fetch origin --tags
git merge-base --is-ancestor origin/main HEAD
test -z "$(git tag --list v1.0.0)"
git push origin HEAD:refs/heads/main
test "$(git rev-parse HEAD)" = "$(git ls-remote origin refs/heads/main | cut -f1)"
git tag -a v1.0.0 -m "EasyViewer 1.0.0" HEAD
git push origin refs/tags/v1.0.0
git ls-remote origin 'refs/tags/v1.0.0*'
```

3. 进入 [新建 Release](https://github.com/RMStonight/EasyViewer/releases/new)，选择已推送的 `v1.0.0`，核对解引用后的提交 SHA。填写标题、粘贴正文，保存草稿。已安装并登录 GitHub CLI 时，也可用下列命令代替网页建草稿。推送标签本身不会执行这些步骤。

```sh
gh release create v1.0.0 --repo RMStonight/EasyViewer --verify-tag --draft \
  --title "EasyViewer 1.0.0" --notes-file release/v1.0.0.md
```

4. 发布前核对仓库可见范围与源码授权。若希望首发即能下载应用，保持草稿直至正式包就绪，更新正文里的下载范围，逐个上传已验收的 ZIP 和对应校验文件。启用不可变发布时，发布后不能再补附件，见 [GitHub Release 管理](https://docs.github.com/en/repositories/releasing-projects-on-github/managing-releases-in-a-repository)。稳定版不勾选 Pre-release，按需要设为 Latest，最后点 Publish release。
5. 在 [目标页面](https://github.com/RMStonight/EasyViewer/releases/tag/v1.0.0) 核对标题、标签、提交、附件和 SHA-256，重新下载验证。若发现错误，记录影响并停止推荐有问题的版本，修复后用新补丁版本和新标签发布。
