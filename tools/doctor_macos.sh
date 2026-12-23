#!/bin/bash
# Read-only local inventory for a development Mac. No package installation.
set -u
if [ "$(uname -s)" != Darwin ]; then
    echo "macOS only. Run this script on the target Mac." >&2
    exit 2
fi
export HOMEBREW_NO_AUTO_UPDATE=1
export HOMEBREW_NO_ANALYTICS=1
printf '\n== System and tools ==\n'
sw_vers
printf 'Shell architecture: '; uname -m
printf 'Rosetta translation (1=yes): '
sysctl -in sysctl.proc_translated 2>/dev/null || echo unknown
printf '\n'
xcode-select -p
xcrun --sdk macosx --show-sdk-version
xcrun --sdk macosx --show-sdk-path
xcrun --find clang++
for tool in clang++ cmake ninja git python3; do
    if command -v "$tool" >/dev/null 2>&1; then
        command -v "$tool"
        "$tool" --version | head -n 1
    else
        echo "Not on PATH: $tool"
    fi
done
show_prefix() {
    if [ ! -d "$1" ]; then return; fi
    printf '\nSDK prefix: %s\n' "$1"
    find -L "$1" \( -name Qt6Config.cmake -o -name OpenCASCADEConfig.cmake -o -name macdeployqt \) -print 2>/dev/null
    for lib in "$1"/lib/libTKernel.dylib "$1"/lib/QtCore.framework/QtCore "$1"/lib/libQt6Core.dylib; do
        if [ -f "$lib" ]; then
            printf '%s: ' "$lib"
            xcrun lipo -archs "$lib"
        fi
    done
}
printf '\n== SDK hints ==\n'
if command -v brew >/dev/null 2>&1; then
    brew --prefix
    for f in qtbase qt opencascade; do
        installed="$(brew list --versions "$f" 2>/dev/null || true)"
        if [ -n "$installed" ]; then
            echo "$installed"
            p="$(brew --prefix "$f" 2>/dev/null || true)"
            if [ -n "$p" ]; then show_prefix "$p"; fi
        fi
    done
else
    echo 'No brew on PATH. Existing official SDKs or custom prefixes are also usable.'
fi
for p in "${QTDIR:-}" "${OCCT_ROOT:-}" "$HOME"/Qt/6.*/macos; do
    if [ -n "$p" ]; then show_prefix "$p"; fi
done
printf '\nQt6_DIR=%s\nOpenCASCADE_DIR=%s\nCMAKE_PREFIX_PATH=%s\n' "${Qt6_DIR:-unset}" "${OpenCASCADE_DIR:-unset}" "${CMAKE_PREFIX_PATH:-unset}"
echo 'Inventory only. A real build, unit tests and a visible viewport are still required.'
