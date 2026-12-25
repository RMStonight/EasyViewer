#!/bin/bash
# Both modes use ad hoc signing. --release prepares a ZIP, never uploads it.
set -euo pipefail
cd "$(dirname "$0")/.."
mode=internal
if [[ ${1:-} == --release ]]; then
    mode=release
    shift
fi
build=${1:-build/release}
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$build/CMakeCache.txt")
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "缺少有效的 CMake 版本" >&2; exit 1; }
plist="$build/EasyViewer.app/Contents/Info.plist"
for field in CFBundleVersion CFBundleShortVersionString; do
    [[ $(/usr/libexec/PlistBuddy -c "Print :$field" "$plist") == "$version" ]] ||
        { echo "应用与构建版本不符" >&2; exit 1; }
done
output=${2:-build}
if [[ $mode == release ]]; then
    stage="$output/EasyViewer-$version-macOS-arm64"
    archive="EasyViewer-$version-macOS-arm64.zip"
    output="$output/publish-v$version"
else
    stage="$output/internal-$version"
    archive="EasyViewer-$version-macOS-arm64-internal.zip"
fi
mkdir -p "$output"
for file in "$stage" "$output/$archive" "$output/$archive.sha256"; do
    if [[ -e "$file" || -L "$file" ]]; then echo "已有 ${file}，停止以免覆盖" >&2; exit 1; fi
done
bash tools/package_macos.sh "$stage" --build-dir "$build" \
    --document release/README_使用说明.md --document release/CHANGELOG.md --document release/验收摘要.md
(cd "$stage" && shasum -a 256 -c --quiet SHA256SUMS)
ditto -c -k --norsrc --keepParent "$stage" "$output/$archive"
python3 -B - "$output/$archive" "${stage##*/}" <<'PY'
from pathlib import Path
from subprocess import run
import sys
from tempfile import TemporaryDirectory

with TemporaryDirectory(prefix="easyviewer-verify-") as temp:
    run(["ditto", "-x", "-k", sys.argv[1], temp], check=True)
    copy = Path(temp) / sys.argv[2]
    run(["shasum", "-a", "256", "-c", "--quiet", "SHA256SUMS"], cwd=copy, check=True)
    run([sys.executable, "-B", "tools/audit_bundle.py", copy / "EasyViewer.app"], check=True)
PY
(cd "$output" && shasum -a 256 "$archive" > "$archive.sha256" && shasum -a 256 -c "$archive.sha256")
echo "已核验 ${output}/${archive}，应用目录 $stage"
