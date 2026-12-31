"""Check a staged Windows folder and optionally open synthetic models."""

import argparse
import ctypes as ct
from ctypes import wintypes as win
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
STAGE = ROOT / "build/win11/stage"
LOCAL_RUNTIME = ("msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll",
                 "msvcp140_atomic_wait.dll", "vcruntime140.dll", "vcruntime140_1.dll")
KERNEL = ("TKGeomBase.dll", "TKGeomAlgo.dll", "TKShHealing.dll")


def verify_files(folder):
    expected = {}
    for line in (folder / "SHA256SUMS").read_text(encoding="utf-8").splitlines():
        digest, filename = line.split("  ", 1)
        if filename in expected:
            raise ValueError("Duplicate manifest entry")
        expected[filename] = digest
    actual = {p.relative_to(folder).as_posix() for p in folder.rglob("*")
              if p.is_file() and p != folder / "SHA256SUMS"}
    if actual != set(expected) or "EasyViewer.exe" not in expected:
        raise ValueError("Manifest and files differ: " + str(actual ^ set(expected)))
    # A valid checksum does not make local models or unencrypted caches distributable.
    private = {".evstep", ".evxt", ".step", ".stp", ".x_t", ".x_b", ".iges", ".igs", ".stl", ".glb",
               ".sldprt", ".sldasm", ".slddrw",
               ".brep", ".pdb", ".log", ".stderr", ".jsonl", ".dmp", ".pfx", ".key", ".pem"}
    if any(Path(name).suffix.lower() in private for name in actual):
        raise ValueError("Model or cache found in the Windows package")
    for key in ("platforms/qwindows.dll", "imageformats/qico.dll", "qt.conf", "occt/StdResource/XCAF",
                "occt/XSTEPResource/STEP", "occt/XSTEPResource/IGES", "occt/Shaders/Declarations.glsl",
                "occt/UnitsAPI/Units.dat", "occt/XSMessage/XSTEP.us", "occt/SHMessage/SHAPE.us",
                "occt/BOPAlgo/BOPAlgo.msg", "occt/Textures/1d_elevation.rgb", *KERNEL):
        if not (folder / key).is_file():
            raise ValueError("Missing component: " + key)
    for name, digest in expected.items():
        if sha256((folder / name).read_bytes()).hexdigest() != digest:
            raise ValueError("SHA-256 mismatch for " + name)
    print(f"SHA-256 OK for {len(expected)} files in {folder.name}", flush=True)


def modules(pid):
    kernel, api = ct.windll.kernel32, ct.windll.psapi
    kernel.OpenProcess.restype = win.HANDLE
    process = win.HANDLE(kernel.OpenProcess(0x0400 | 0x0010, False, pid))  # query, read
    if not process.value:
        raise ct.WinError()
    try:
        handles = (win.HMODULE * 1024)()
        needed = win.DWORD()
        if not api.EnumProcessModules(process, handles, ct.sizeof(handles), ct.byref(needed)):
            raise ct.WinError()
        if needed.value > ct.sizeof(handles):
            raise RuntimeError("Unexpected number of loaded modules")
        result = {}
        path = ct.create_unicode_buffer(32768)
        for handle in handles[:needed.value // ct.sizeof(win.HMODULE)]:
            if not api.GetModuleFileNameExW(process, win.HMODULE(handle), path, len(path)):
                raise ct.WinError()
            module = Path(path.value)
            name = module.name.lower()
            if name.startswith(("tk", "qt6", "tbb")) and name in result and module != result[name]:
                raise RuntimeError(f"Conflicting module {name}")
            result[name] = module
        return result
    finally:
        kernel.CloseHandle(process)


class IconInfo(ct.Structure):
    _fields_ = [("icon", win.BOOL), ("x", win.DWORD), ("y", win.DWORD),
                ("mask", win.HBITMAP), ("color", win.HBITMAP)]


class Bitmap(ct.Structure):
    _fields_ = [("kind", win.LONG), ("width", win.LONG), ("height", win.LONG),
                ("stride", win.LONG), ("planes", win.WORD), ("bits", win.WORD),
                ("data", ct.c_void_p)]


def icon_pixels(handle):
    info, bitmap = IconInfo(), Bitmap()
    gdi = ct.windll.gdi32
    if not ct.windll.user32.GetIconInfo(win.HICON(handle), ct.byref(info)):
        raise ct.WinError()
    try:
        color = win.HBITMAP(info.color)
        if not gdi.GetObjectW(color, ct.sizeof(bitmap), ct.byref(bitmap)):
            raise ct.WinError()
        if bitmap.bits != 32 or bitmap.width != bitmap.height or not 1 <= bitmap.width <= 256:
            raise RuntimeError("Expected a square 32-bit application icon")
        pixels = ct.create_string_buffer(bitmap.stride * bitmap.height)
        if gdi.GetBitmapBits(color, len(pixels), pixels) != len(pixels):
            raise ct.WinError()
        return bitmap.width, pixels.raw
    finally:
        gdi.DeleteObject(win.HBITMAP(info.color))
        gdi.DeleteObject(win.HBITMAP(info.mask))


def check_icons(hwnd, exe):
    """Compare actual WM_GETICON results to Explorer's embedded icon group."""
    kernel, user = ct.windll.kernel32, ct.windll.user32
    kernel.LoadLibraryExW.restype = win.HMODULE
    user.LoadImageW.restype = win.HICON
    module = win.HMODULE(kernel.LoadLibraryExW(str(exe), None, 2))  # LOAD_LIBRARY_AS_DATAFILE
    if not module:
        raise ct.WinError()
    try:
        for kind, name in enumerate(("caption", "taskbar")):
            handle = win.HICON()
            if not user.SendMessageTimeoutW(hwnd, 0x007F, kind, 0, 2, 3000, ct.byref(handle)) or not handle:
                raise RuntimeError(f"No {name} icon on the EasyViewer window")
            size, actual = icon_pixels(handle.value)
            resource = user.LoadImageW(module, 1, 1, size, size, 0)  # 1 ICON in EasyViewer.rc
            if not resource:
                raise ct.WinError()
            try:
                width, expected = icon_pixels(resource)
            finally:
                user.DestroyIcon(win.HICON(resource))
            # Qt and Win32 can use different filters between native ICO sizes.
            difference = sum(abs(a - b) for a, b in zip(actual, expected)) / len(actual)
            if width != size or not any(actual[3::4]) or difference > 12:
                raise RuntimeError(f"Unexpected {name} icon at {size}px (mean error {difference:.2f})")
            print(f"PASS {name} icon {size}px (mean channel error {difference:.2f})")
    finally:
        kernel.FreeLibrary(module)


def check_windows(folder, *models, portable=False):
    user = ct.windll.user32
    env = {k: v for k, v in os.environ.items()
           if not k.upper().startswith(("QT", "QML", "CSF_", "CASROOT", "OPENCASCADE", "OCCT",
                                        "RCV_", "EASYVIEWER_", "TBB"))}
    system = Path(os.environ["SystemRoot"])
    env["PATH"] = os.pathsep.join(map(str, (system / "System32", system)))
    # Load the actual inputs without reusing or evicting the user's model cache.
    env["EASYVIEWER_DISABLE_CACHE"] = "1"
    viewer = subprocess.Popen([folder / "EasyViewer.exe", *models], cwd=folder.parent, env=env)
    windows = {}

    @ct.WINFUNCTYPE(win.BOOL, win.HWND, win.LPARAM)
    def visit(handle, _):
        hwnd = win.HWND(handle)
        pid = win.DWORD()
        user.GetWindowThreadProcessId(hwnd, ct.byref(pid))
        if pid.value == viewer.pid and user.IsWindowVisible(hwnd):
            title = ct.create_unicode_buffer(1024)
            user.GetWindowTextW(hwnd, title, len(title))
            windows[title.value] = hwnd
        return True

    names = [m.name for m in models] or ["方向测试块"]
    titles = [name + " — EasyViewer" for name in names]
    try:
        deadline = time.monotonic() + 30
        while viewer.poll() is None and time.monotonic() < deadline:
            windows.clear()
            user.EnumWindows(visit, 0)
            if all(t in windows and not user.IsHungAppWindow(windows[t]) for t in titles):
                break
            time.sleep(.15)
        else:
            raise RuntimeError(f"Expected windows {titles}, got {list(windows)}, exit={viewer.poll()}")
        for title in titles:
            check_icons(windows[title], folder / "EasyViewer.exe")
        loaded = modules(viewer.pid)
        required = ["Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll", "platforms/qwindows.dll",
                    "TKernel.dll", "TKOpenGl.dll", "TKXCAF.dll", "TKDESTEP.dll", *KERNEL]
        required.extend(name for name in ("FreeImage.dll", "freetype.dll") if (folder / name).exists())
        if portable or (folder / "tbb12.dll").exists():
            required.append("tbb12.dll")
        for name, module in loaded.items():
            if name.startswith(("tk", "qt6", "tbb")) and module.parent != folder:
                raise RuntimeError(f"External module {name}")
        if portable:
            required.extend(LOCAL_RUNTIME)
            # If any bundled DLL was loaded, it must come from this extraction.
            for dll in folder.rglob("*.dll"):
                actual = loaded.get(dll.name.lower())
                if actual and actual != dll:
                    raise RuntimeError(f"External copy loaded for {dll.name}")
        for name in required:
            if loaded.get(Path(name).name.lower()) != folder / name:
                raise RuntimeError(f"Missing or external module {name}")
        if not portable and loaded.get("msvcp140.dll") != system / "System32/msvcp140.dll":
            raise RuntimeError("Expected the system MSVC runtime")
    finally:
        if viewer.poll() is None:
            for hwnd in windows.values():
                user.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE
            viewer.wait(timeout=10)
    if viewer.returncode:
        raise RuntimeError(f"Viewer exit {viewer.returncode}")
    runtime = "local" if portable else "system"
    print(f"PASS {', '.join(names)} | local {', '.join(required)} | {runtime} MSVC | exit 0")


if __name__ == "__main__":
    if not sys.stdout.isatty():
        sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--gui", action="store_true")
    parser.add_argument("--portable", action="store_true", help="require app-local VC++ and oneTBB")
    args = parser.parse_args()
    package = (args.stage or STAGE / (STAGE / "latest.txt").read_text().strip()).resolve()
    verify_files(package)
    if args.portable:
        if any((package / "licenses/occt").glob("*.patch")):
            parser.error("Unexpected OCCT patches")
        if "Unmodified OCCT 7.9.3" not in (package / "licenses/COMPONENTS.txt").read_text(encoding="utf-8"):
            parser.error("Missing upstream OCCT identification")
    if args.portable and not all((package / name).is_file() for name in
            (*LOCAL_RUNTIME, "tbb12.dll", "licenses/COMPONENTS.txt", "licenses/occt/LICENSE_LGPL_21.txt",
             "licenses/occt/OCCT_LGPL_EXCEPTION.txt", "licenses/oneTBB/LICENSE.txt", "README.txt",
             "licenses/oneTBB/third-party-programs.txt")):
        parser.error("Incomplete portable runtime")
    if args.gui:
        if sys.platform != "win32" or ct.sizeof(win.HMODULE) != 8:
            parser.error("Use x64 Python on Windows for module checks")
        check_windows(package, portable=args.portable)
        check_windows(package, ROOT / "fixtures/F01_mount.step", ROOT / "fixtures/F03_inch.step",
                      portable=args.portable)
        if args.portable:
            check_windows(package, ROOT / "fixtures/F05_mount.igs", ROOT / "fixtures/F07_box.glb",
                          portable=True)
        with tempfile.TemporaryDirectory() as temp:
            copy = Path(temp) / "安装 板 Ω.step"
            copy.write_bytes((ROOT / "fixtures/F01_mount.step").read_bytes())
            # Reuse the C++ tests' synthetic sheet without installing test binaries.
            source = (ROOT / "tests/xt_sample.h").read_text(encoding="utf-8")
            _, start, body = source.partition('R"XT(')
            sample, end, _ = body.partition(')XT"')
            if not start or not end or not sample:
                raise ValueError("Missing synthetic X_T sample")
            sheet = Path(temp) / "三角 片 Ω.x_t"
            sheet.write_bytes(sample.replace("\n", "\r\n").encode("ascii"))
            check_windows(package, copy, sheet, portable=args.portable)
