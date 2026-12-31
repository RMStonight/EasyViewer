#!/bin/bash
# Run from anywhere. Existing SDKs only, no package installation.
set -euo pipefail
cd "$(dirname "$0")/.."
preset="${1:-dev}"
case "$preset" in
  dev|release) ;;
  *) echo 'usage: bash tools/verify_macos.sh [dev|release] [--gui]' >&2; exit 2 ;;
esac
if [[ "${2:-}" != "" && "${2:-}" != "--gui" ]]; then
  echo 'usage: bash tools/verify_macos.sh [dev|release] [--gui]' >&2
  exit 2
fi
binary="build/$preset"
unset RCV_STEP_FILE RCV_XT_FILE RCV_TIP_FILE RCV_SLDPRT_FILE RCV_TEST_IMAGES
evidence="work/local/$preset-$(date '+%Y%m%d-%H%M%S')"
mkdir -p "$evidence"
echo "Results in $evidence"
python3 tools/check.py
qt="${QTDIR:-$(brew --prefix qtbase)}"
occ="${OCCT_ROOT:-$(brew --prefix opencascade)}"
gui=OFF
if [[ "${2:-}" == "--gui" ]]; then gui=ON; fi
cmake --preset "$preset" -DCMAKE_PREFIX_PATH="$qt;$occ" -DBUILD_TESTING=ON -DRCV_GUI_TESTS="$gui" 2>&1 | tee "$evidence/configure.log"
cmake --build --preset "$preset" 2>&1 | tee "$evidence/build.log"
ctest --preset "$preset" -LE gui --no-tests=error 2>&1 | tee "$evidence/ctest.log"
for stage in M2 M3 M4 M6 M7; do
  report="$evidence/$stage.json"
  "./$binary/rcv_probe" --fixtures fixtures --through "$stage" --out "$report"
  python3 tools/check.py --through "$stage" --report "$report" | tee "$evidence/$stage.log"
done
if [[ "${2:-}" == "--gui" ]]; then
  if grep -Eiq '^RCV_ENABLE_SLDPRT:BOOL=(ON|YES|1|TRUE|Y)$' "$binary/CMakeCache.txt"; then
    "./$binary/rcv_sldprt_gui_tests" 2>&1 | tee "$evidence/sldprt_gui.log"
  fi
  "./$binary/rcv_occlusion_tests" 2>&1 | tee "$evidence/occlusion.log"
  "./$binary/rcv_preview_view_tests" 2>&1 | tee "$evidence/preview_view.log"
  RCV_TEST_IMAGES="$evidence" "./$binary/rcv_gui_tests" 2>&1 | tee "$evidence/gui.log"
  python3 tools/check_glb.py "$evidence/F02-ui.glb" | tee "$evidence/glb.log"
fi
echo "open $binary/EasyViewer.app"
