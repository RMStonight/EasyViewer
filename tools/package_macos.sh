#!/bin/bash
# 仅在新目录制作 Apple Silicon 内测副本，不安装、不联网、不做正式分发签名。
set -euo pipefail
script_dir="$(cd "$(dirname "$0")" && pwd)"
exec python3 -B "$script_dir/bundle_macos.py" "$@"
