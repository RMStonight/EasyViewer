#!/bin/bash
# Offline, ad hoc validation only. Never publish this archive as a signed release.
set -euo pipefail
cd "$(dirname "$0")/.."
build=${1:-build/release}
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$build/CMakeCache.txt")
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "缺少有效的 CMake 版本" >&2; exit 1; }
plist="$build/EasyViewer.app/Contents/Info.plist"
for field in CFBundleVersion CFBundleShortVersionString; do
    [[ $(/usr/libexec/PlistBuddy -c "Print :$field" "$plist") == "$version" ]] ||
        { echo "应用与构建版本不符" >&2; exit 1; }
done
output=${2:-build}
mkdir -p "$output"
stage="$output/internal-$version"
archive="EasyViewer-$version-macOS-arm64-internal.zip"
for file in "$stage" "$output/$archive" "$output/$archive.sha256"; do
    if [[ -e "$file" || -L "$file" ]]; then echo "已有 ${file}，停止以免覆盖" >&2; exit 1; fi
done
bash tools/package_macos.sh "$stage" --build-dir "$build" \
    --document release/README_使用说明.md --document release/CHANGELOG.md --document release/验收摘要.md
(cd "$stage" && shasum -a 256 -c --quiet SHA256SUMS)
ditto -c -k --norsrc --keepParent "$stage" "$output/$archive"
check=$(mktemp -d "$output/check-XXXXXX")
ditto -x -k "$output/$archive" "$check"
copy="$check/${stage##*/}"
(cd "$copy" && shasum -a 256 -c --quiet SHA256SUMS)
python3 tools/audit_bundle.py "$copy/EasyViewer.app"
(cd "$output" && shasum -a 256 "$archive" > "$archive.sha256" && shasum -a 256 -c "$archive.sha256")
echo "本机验证包 ${output}/${archive}，解压验证目录 $copy"
