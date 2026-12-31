"""Make and test an offline Windows ZIP from the verified win11 Release stage.

Run after verify_windows.py --gui --stage:
python -B tools/package_windows.py --runtime <conda-prefix> --tbb <wheel-prefix>
Repeat after extracting the ZIP:
python -B tools/check_windows_stage.py --stage <extracted-folder> --gui --portable
"""

import argparse
from base64 import urlsafe_b64encode
import csv
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

from check_windows_stage import KERNEL, LOCAL_RUNTIME, ROOT, STAGE, verify_files

BUILD = STAGE.parent
DIST = ROOT / "release"
# Explicit OS imports for this Windows 11 build. Never accept a third-party DLL
# just because it happens to be installed in System32 on the build host.
SYSTEM = set("""
advapi32 authz comdlg32 d3d11 d3d12 d3d9 dwmapi dwrite dxgi gdi32 icuuc imm32
kernel32 mpr mscms netapi32 ntdll ole32 oleaut32 opengl32 setupapi shell32
shlwapi uiautomationcore user32 userenv uxtheme version winmm ws2_32 wsock32
wtsapi32 ucrtbase wintrust
""".split())


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def audit(folder, dumpbin):
    modules = [folder / "EasyViewer.exe", *folder.rglob("*.dll")]
    local = {p.name.lower() for p in folder.glob("*.dll")}
    for module in modules:
        output = subprocess.check_output([dumpbin, "/headers", "/dependents", module])
        if b"8664 machine (x64)" not in output:
            raise ValueError(f"Expected an x64 module: {module.name}")
        imports = re.findall(rb"(?im)^[ \t]+(\S+\.dll)\s*$", output)
        if not imports:
            raise ValueError(f"No imports found for {module.name}")
        for raw in imports:
            dll = raw.decode("ascii").lower()
            if dll in local or dll.startswith(("api-ms-", "ext-ms-")) or dll[:-4] in SYSTEM:
                continue
            raise ValueError(f"Unbundled import {dll} in {module.name}")
    print(f"PASS x64 and DLL imports for {len(modules)} binaries", flush=True)
    # Reject experimental kernel DLLs, including mixed imports.
    for name in (*KERNEL, "EasyViewer.exe"):
        export = name == "TKGeomBase.dll"
        listing = subprocess.check_output([dumpbin, "/exports" if export else "/imports", folder / name])
        symbols = [line for line in listing.splitlines() if b"?slot@evg@@" in line]
        if symbols:
            raise ValueError("Unexpected optimized kernel symbol in " + name)
    print("PASS upstream OCCT", flush=True)


def tbb_notices(folder, tbb, notices):
    metadata = tbb / "Lib/site-packages/tbb-2022.2.0.dist-info"
    with (metadata / "RECORD").open(encoding="utf-8", newline="") as record:
        expected = {Path(path).name: checksum for path, checksum, _ in csv.reader(record)}
    components = sorted(folder.glob("tbb*.dll"))
    if not (folder / "tbb12.dll").is_file():
        raise ValueError("Missing oneTBB runtime")
    dest = notices / "oneTBB"
    dest.mkdir()
    for file in (*components, metadata / "LICENSE.txt",
                 tbb / "Library/share/doc/tbb/licensing/third-party-programs.txt"):
        actual = urlsafe_b64encode(sha256(file.read_bytes()).digest()).decode("ascii").rstrip("=")
        if expected.get(file.name) != "sha256=" + actual:
            raise ValueError("oneTBB wheel checksum mismatch for " + file.name)
        if file.suffix == ".txt":
            shutil.copyfile(file, dest / file.name)
    return ", ".join(file.name for file in components)


def add_notices(folder, prefix, qt, sdk, tbb):
    notices = folder / "licenses"
    shutil.copytree(ROOT / "release/licenses", notices)
    kernel = notices / "occt"
    kernel.mkdir()
    for name in ("LICENSE_LGPL_21.txt", "OCCT_LGPL_EXCEPTION.txt"):
        shutil.copyfile(sdk / name, kernel / name)
    for dll in folder.glob("TK*.dll"):
        if digest(dll) != digest(sdk / "bin" / dll.name):
            raise ValueError("Incorrect OCCT DLL: " + dll.name)
    for dll in folder.rglob("*.dll"):
        relative = dll.relative_to(folder)
        if dll.name.lower().startswith("qt6") or len(relative.parts) > 1:
            reference = qt / ("bin" if len(relative.parts) == 1 else "plugins") / relative
            if digest(dll) != digest(reference):
                raise ValueError("Incorrect Qt DLL: " + dll.name)
    tbb_components = tbb_notices(folder, tbb, notices)
    lines = [
        "Qt Core, Gui, Widgets and plugins (LGPL-3.0), Copyright (C) The Qt Company Ltd. and other contributors.",
        "https://download.qt.io/archive/qt/",
        "This software uses Open CASCADE Technology 7.9.3 (LGPL-2.1 with OCCT exception).",
        "https://github.com/Open-Cascade-SAS/OCCT/archive/refs/tags/V7_9_3.tar.gz",
        "Upstream SHA-256 5ecf094ec6b12d5413dfb851d8c3590c354058aee556e32e408bdfbf8c357d57",
        "Unmodified OCCT 7.9.3. No EasyViewer kernel patches.",
        "Intel oneTBB 2022.2.0 (Intel Simplified Software License), Copyright Intel Corporation.",
        "https://pypi.org/project/tbb/2022.2.0/ | " + tbb_components,
        "", "Conda-forge win-64 components (package metadata and license texts):"
    ]
    # Record only components present in the ZIP. Do not ship SDK metadata
    # containing local environment paths, package cache locations or user names.
    pending = {p.name.lower() for p in folder.glob("*.dll")
               if not p.name.lower().startswith(("qt6", "tk", "tbb"))}
    for meta in sorted((prefix / "conda-meta").glob("*.json")):
        data = json.loads(meta.read_text(encoding="utf-8"))
        files = {Path(f["_path"]).name.lower(): f for f in data["paths_data"]["paths"]
                 if f["_path"].startswith("Library/bin/")}
        included = sorted(pending.intersection(files))
        if not included:
            continue
        for dll in included:
            if digest(folder / dll) != files[dll]["sha256_in_prefix"]:
                raise ValueError(f"SDK checksum mismatch for {dll}")
        pending.difference_update(included)
        licenses = Path(data["extracted_package_dir"]) / "info/licenses"
        shutil.copytree(licenses, notices / data["name"], ignore=shutil.ignore_patterns("*.RTF", "*.DOCX"))
        lines.append(f"{meta.stem} | {data['license']} | {', '.join(included)}")
    if pending:
        raise ValueError(f"Unattributed DLLs: {sorted(pending)}")
    sbom = json.loads(next((qt / "sbom").glob("qtbase-*.spdx.json")).read_text(encoding="utf-8"))
    lines.extend(["", "Qt SDK reference: " + sbom["name"], "https://code.qt.io/cgit/qt/qtbase.git/"])
    (notices / "COMPONENTS.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True, help="Conda prefix with FreeType and VC++")
    parser.add_argument("--tbb", type=Path, required=True, help="oneTBB wheel installation prefix")
    args = parser.parse_args()
    cache = dict(re.findall(r"^(\w+):\w+=(.*)$", (BUILD / "CMakeCache.txt").read_text(encoding="utf-8"), re.M))
    version = cache["CMAKE_PROJECT_VERSION"]
    if cache.get("RCV_ENABLE_SLDPRT", "").upper() not in {"ON", "1", "YES", "TRUE", "Y"}:
        raise ValueError("The release package requires SLDPRT. Re-run verify_windows.py --gui --stage with zlib.")
    stage = STAGE / (STAGE / "latest.txt").read_text().strip()
    verify_files(stage)
    if not stage.name.startswith(f"EasyViewer-{version}-") or (
            digest(stage / "EasyViewer.exe") != digest(BUILD / "Release/EasyViewer.exe")):
        raise ValueError("Stage differs from Release. Run verify_windows.py --gui --stage first.")
    prefix = args.runtime.resolve(strict=True)
    sdk = Path(cache["OpenCASCADE_DIR"]).parent
    qt = Path(cache["Qt6_DIR"]).parents[2]
    if (sdk / ".easyviewer-sdk").exists() or not (stage / "tbb12.dll").is_file():
        raise ValueError("Expected upstream OCCT 7.9.3 with oneTBB")
    name = f"EasyViewer-{version}-Windows-x64"
    DIST.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        folder = Path(temp) / name
        shutil.copytree(stage, folder)
        for dll in LOCAL_RUNTIME:
            shutil.copyfile(prefix / "Library/bin" / dll, folder / dll)
        add_notices(folder, prefix, qt, sdk, args.tbb)
        shutil.copyfile(ROOT / "release/Windows-Portable.txt", folder / "README.txt")
        manifest = folder / "SHA256SUMS"
        files = sorted(p for p in folder.rglob("*") if p.is_file() and p != manifest)
        manifest.write_text("".join(f"{digest(p)}  {p.relative_to(folder).as_posix()}\n" for p in files),
                            encoding="utf-8")
        archive = folder.parent / (name + ".zip")
        with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
            for p in [*files, manifest]:
                z.write(p, p.relative_to(folder.parent))
        unpack = Path(temp) / "解压 测试 Ω"
        with ZipFile(archive) as z:
            z.extractall(unpack)
        audit(unpack / name, Path(cache["CMAKE_LINKER"]).with_name("dumpbin.exe"))
        subprocess.run([sys.executable, "-B", ROOT / "tools/check_windows_stage.py",
                        "--portable", "--gui", "--stage", unpack / name], check=True)
        checksum = digest(archive)
        target = DIST / archive.name
        if target.exists() or target.with_suffix(".zip.sha256").exists():
            raise FileExistsError(f"Release already exists: {target.name}")
        sidecar = target.with_suffix(".zip.sha256")
        archive.rename(target)
        with sidecar.open("x", encoding="ascii", newline="\n") as output:
            output.write(f"{checksum}  {target.name}\n")
        print(f"{target.name}  {target.stat().st_size} bytes  SHA-256 {checksum}")


if __name__ == "__main__":
    main()
