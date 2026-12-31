#!/usr/bin/env python3
"""Offline Windows 11 x64 build, CTest and optional desktop / deployment checks."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
from datetime import datetime

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "win11"
STAGES = ("M2", "M3", "M4", "M6", "M7")


def configure(args):
    cmd = ["cmake", "--preset", "win11", "-DPython3_EXECUTABLE=" + Path(sys.executable).as_posix(),
           "-DRCV_GUI_TESTS=" + ("ON" if args.gui else "OFF"),
           "-DRCV_ENABLE_SLDPRT=" + ("OFF" if args.without_sldprt else "ON")]
    if args.zlib:
        root = args.zlib.resolve()
        if not (root / "include/zlib.h").is_file():
            raise ValueError("--zlib must point to the x64 SDK prefix containing include/zlib.h")
        cmd.append(f"-DZLIB_ROOT:PATH={root.as_posix()}")
    for key, directory, check in (("Qt6_DIR", args.qt, "Qt6Config.cmake"),
                                  ("OpenCASCADE_DIR", args.occt, "OpenCASCADEConfig.cmake"),
                                  ("RCV_OCCT_RESOURCES", args.resources, "Shaders/Declarations.glsl")):
        if directory:
            if not (directory / check).is_file():
                raise ValueError(f"{key} must contain {check}")
            cmd.append(f"-D{key}:PATH={directory.resolve().as_posix()}")
    if args.tbb:
        if not (args.tbb / "TBBConfig.cmake").is_file():
            raise ValueError("Expected the directory containing TBBConfig.cmake")
        cmd.append("-DTBB_DIR:PATH=" + args.tbb.resolve().as_posix())
    dirs = list(args.dll_dir or [])
    if args.zlib and (args.zlib / "bin").is_dir():
        dirs.append(args.zlib / "bin")
    if dirs:
        cmd.append("-DRCV_EXTRA_DLL_DIRS:STRING=" + ";".join(dict.fromkeys(p.resolve().as_posix() for p in dirs)))
    return cmd


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qt", type=Path, help="directory containing Qt6Config.cmake")
    parser.add_argument("--occt", type=Path, help="directory containing OpenCASCADEConfig.cmake")
    parser.add_argument("--resources", type=Path, help="OCCT data root if the SDK default is incorrect")
    parser.add_argument("--tbb", type=Path, help="directory containing TBBConfig.cmake")
    feature = parser.add_mutually_exclusive_group()
    feature.add_argument("--zlib", type=Path, help="x64 zlib prefix containing include, lib and optionally bin")
    feature.add_argument("--without-sldprt", action="store_true", help="run the fallback test configuration")
    parser.add_argument("--dll-dir", type=Path, action="append", help="additional DLL directory (repeatable)")
    parser.add_argument("--gui", action="store_true", help="also run interactive desktop tests and GLB check")
    parser.add_argument("--stage", action="store_true", help="also assemble a new local test copy")
    args = parser.parse_args()
    if sys.platform != "win32":
        parser.error("run this entry point on Windows 11 x64")
    cmd = configure(args)
    evidence = ROOT / "work" / "local" / datetime.now().strftime("win11-%Y%m%d-%H%M%S-%f")
    evidence.mkdir(parents=True)
    print("Results in", evidence.relative_to(ROOT), flush=True)
    env = os.environ.copy()
    # All default validation runs use the public fixtures and synthetic data.
    for key in ("RCV_STEP_FILE", "RCV_XT_FILE", "RCV_TIP_FILE", "RCV_SLDPRT_FILE", "RCV_TEST_IMAGES", "QT_QPA_PLATFORM",
                "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"):
        env.pop(key, None)

    def run(*command):
        subprocess.run(command, cwd=ROOT, env=env, check=True)

    run(sys.executable, "tools/check.py")
    run(*cmd)
    run("cmake", "--build", "--preset", "win11")
    # Preserve diagnostics from successful tests too. In particular, an NTFS
    # symlink subcase can lack privileges even when its parent test passes.
    run("ctest", "--preset", "win11", "-LE", "gui", "-V", "--output-log", evidence / "ctest.log")
    for stage in STAGES:
        report = evidence / (stage + ".json")
        shutil.copyfile(BUILD / report.name, report)
        run(sys.executable, "tools/check.py", "--through", stage, "--report", report)
    if args.gui:
        env["RCV_TEST_IMAGES"] = str(evidence)
        run("ctest", "--preset", "win11", "-L", "gui", "-V", "--output-log", evidence / "gui.log")
        run(sys.executable, "tools/check_glb.py", evidence / "F02-ui.glb")
    if args.stage:
        run("cmake", "--build", "--preset", "win11", "--target", "stage_win11")
    print("To launch the development build: cmake --build --preset win11 --target run_win11")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Windows verification failed: {error}")
