#!/usr/bin/env python3
"""离线检查本机内测包。独立运行，无需原构建目录、Qt、Homebrew 或 OCCT。"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys

EXE = "EasyViewer"
ROOT_RPATH = "@executable_path/../Frameworks"
PLUGINS = ("platforms/libqcocoa.dylib", "styles/libqmacstyle.dylib")
RESOURCES = (
    "BOPAlgo/BOPAlgo.msg", "SHMessage/SHAPE.us", "Shaders/Declarations.glsl",
    "StdResource/MigrationSheet.txt", "StdResource/Plugin", "StdResource/Standard",
    "StdResource/StandardLite", "StdResource/XCAF", "Textures/1d_elevation.rgb",
    "UnitsAPI/Units.dat", "XSMessage/XSTEP.us", "XSTEPResource/STEP", "XSTEPResource/IGES",
)
MAGICS = {bytes.fromhex(s) for s in (
    "feedface", "feedfacf", "cafebabe", "cafebabf", "cefaedfe", "cffaedfe", "bebafeca", "bfbafeca"
)}


def run(*args):
    proc = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode:
        details = (proc.stderr.strip() or proc.stdout.strip()).splitlines()[-3:]
        raise RuntimeError(f"{args[0]} 失败\n" + "\n".join(details))
    return proc.stdout


def system_library(name):
    return name.startswith(("/System/Library/", "/usr/lib/")) and ".." not in Path(name).parts


def inspect_macho(path):
    arch = run("/usr/bin/lipo", "-archs", path).split()
    if arch != ["arm64"]:
        raise ValueError(f"{path.name} 架构不符合本机 arm64 构建约定 {arch}")
    item = dict(arch=arch, links=[], rpaths=[], install_id=None, minimum=None)
    # 区分 LC_ID_DYLIB 和真正的加载命令，避免把 dylib 自身算作依赖。
    for command in run("/usr/bin/otool", "-l", path).split("Load command ")[1:]:
        match = re.search(r"\bcmd (LC_\w+)", command)
        if not match:
            continue
        kind = match[1]
        if kind in ("LC_BUILD_VERSION", "LC_VERSION_MIN_MACOSX"):
            item["minimum"] = re.search(r"\b(?:minos|version) ([0-9.]+)", command)[1]
        elif kind.endswith("_DYLIB") or kind in ("LC_RPATH", "LC_LAZY_LOAD_DYLIB"):
            name = re.search(r"\b(?:name|path) (.+?) \(offset \d+\)", command)
            if not name:
                raise ValueError(f"{path.name} 无法识别的加载命令 {kind}")
            if kind == "LC_ID_DYLIB":
                item["install_id"] = name[1]
            elif kind == "LC_RPATH":
                item["rpaths"].append(name[1])
            else:
                item["links"].append(name[1])
    if not item["minimum"]:
        raise ValueError(f"{path.name} 缺少系统版本标识")
    return item


PRIVATE_SUFFIXES = {".evstep", ".evxt", ".step", ".stp", ".x_t", ".x_b", ".iges", ".igs", ".stl", ".glb",
                    ".sldprt", ".sldasm", ".slddrw", ".brep", ".log", ".jsonl", ".key", ".pem", ".pfx"}


def binaries(app):
    files = []
    for path in sorted(app.rglob("*")):
        if path.suffix.lower() in PRIVATE_SUFFIXES:
            raise ValueError("应用中含有模型、缓存、日志或密钥文件")
        if path.is_symlink():
            if os.path.isabs(os.readlink(path)) or not path.resolve(strict=True).is_relative_to(app):
                raise ValueError(f"包外链接 {path.relative_to(app)}")
        elif path.is_file():
            with path.open("rb") as stream:
                if stream.read(4) in MAGICS:
                    files.append(path)
    with ThreadPoolExecutor(max_workers=6) as pool:
        return dict(zip(files, pool.map(inspect_macho, files)))


def version(value):
    return tuple(int(i) for i in (value.split(".") + ["0", "0"])[:3])


def app_info(contents, minimum, *, sldprt=None):
    metadata = plistlib.loads((contents / "Info.plist").read_bytes())
    names = ("CFBundleExecutable", "CFBundleName", "CFBundleDisplayName")
    if any(metadata.get(key) != EXE for key in names) or metadata.get("CFBundleIdentifier") != "com.easyviewer.app":
        raise ValueError(f"请检查 Info.plist 中 {EXE} 的主程序、名称、显示名及应用标识")
    fields = ("CFBundleVersion", "CFBundleShortVersionString", "LSMinimumSystemVersion")
    if metadata.get("CFBundleIconFile") != f"{EXE}.icns" or not all(metadata.get(key) for key in fields):
        raise ValueError("请检查 Info.plist 中的版本、图标及最低系统声明")
    target = metadata["LSMinimumSystemVersion"]
    if version(target) < version(minimum):
        raise ValueError(f"声明系统下限 {target} 低于依赖所需 {minimum}")
    icon = metadata["CFBundleIconFile"]
    path = contents / "Resources" / icon
    if Path(icon).name != icon or not path.is_file() or path.read_bytes()[:4] != b"icns":
        raise ValueError("Info.plist 声明的图标缺失或格式不符")
    types = metadata.get("CFBundleDocumentTypes", [])
    extensions = set()
    for entry in types:
        if entry.get("CFBundleTypeRole") != "Viewer" or entry.get("LSHandlerRank") != "Alternate":
            raise ValueError("文件类型应为备用查看器")
        extensions.update(ext.lower() for ext in entry.get("CFBundleTypeExtensions", []))
    expected = {"step", "stp", "iges", "igs", "stl", "glb", "x_t"}
    enabled = metadata.get("EasyViewerSLDPRT", False)
    if not isinstance(enabled, bool) or (sldprt is not None and enabled != sldprt):
        raise ValueError("SLDPRT 声明与构建选项不一致")
    if enabled:
        expected.add("sldprt")
    if extensions != expected:
        raise ValueError("Info.plist 的文件后缀与支持范围不符")
    return dict(bundle=metadata["CFBundleIdentifier"], version=metadata["CFBundleShortVersionString"],
                declared_minimum=target, linked_minimum=minimum, icon=icon, document_types=types)


def audit(app):
    app = app.resolve(strict=True)
    contents = app / "Contents"
    resource = contents / "Resources"
    frameworks = contents / "Frameworks"
    exe = contents / "MacOS" / EXE
    plugins = {contents / "PlugIns" / name for name in PLUGINS}
    objects = binaries(app)
    required = {exe, *plugins}
    for module in ("QtCore", "QtGui", "QtWidgets"):
        required.add((frameworks / f"{module}.framework" / module).resolve(strict=True))
    for path in required:
        if path not in objects:
            raise ValueError(f"未找到必要的 Mach-O 文件 {path.name}")
    for name in RESOURCES:
        path = resource / "occt" / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"OCCT 运行资源缺失 {name}")
    if (resource / "qt.conf").read_text().strip() != "[Paths]\nPlugins=PlugIns":
        raise ValueError("qt.conf 未指向包内插件目录")

    # 约定只在主程序设置一个包内 RPATH，所有库 ID 与加载项均按此根解析。
    graph = {}
    for path, item in objects.items():
        if item["rpaths"] != ([ROOT_RPATH] if path == exe else []):
            raise ValueError(f"{path.name} 搜索路径错误 {item['rpaths']}")
        if path.is_relative_to(frameworks):
            if item["install_id"] != f"@rpath/{path.relative_to(frameworks)}":
                raise ValueError(f"{path.name} 运行库 ID 错误")
        elif item["install_id"]:
            raise ValueError(f"{path.name} 存在意外的运行库 ID")
        graph[path] = set()
        for name in item["links"]:
            if system_library(name):
                continue
            dep = frameworks / name.removeprefix("@rpath/")
            if not name.startswith("@rpath/") or dep not in objects or not dep.is_relative_to(frameworks):
                raise ValueError(f"{path.name} 包外或未解析的依赖 {name}")
            graph[path].add(dep)
    seen = set()
    pending = {exe, *plugins}
    while pending:
        path = pending.pop()
        seen.add(path)
        pending.update(graph[path] - seen)
    if seen != set(objects):
        raise ValueError(f"发现未使用的可执行文件 {[p.name for p in set(objects) - seen]}")

    minimum = max((obj["minimum"] for obj in objects.values()), key=version)
    metadata = app_info(contents, minimum)
    run("/usr/bin/codesign", "--verify", "--deep", "--strict", "--verbose=2", app)
    signature = subprocess.run(["/usr/bin/codesign", "--display", "--verbose=2", app],
                               text=True, stderr=subprocess.PIPE)
    if signature.returncode or "Signature=adhoc" not in signature.stderr.splitlines():
        raise ValueError("没有找到预期的本机 ad hoc 签名")
    return dict(
        **metadata, signature="ad hoc, codesign --verify --deep --strict --verbose=2 PASS",
        architecture="arm64",
        count=len(objects), objects={str(k.relative_to(app)): v for k, v in objects.items()},
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("--json", action="store_true", help="输出逐文件检查信息")
    args = parser.parse_args()
    try:
        result = audit(args.app)
    except (OSError, ValueError, RuntimeError) as exc:
        print(f"审计未通过，{exc}".replace(str(Path.home()), "<home>"), file=sys.stderr)
        return 1
    if not args.json:
        result.pop("objects")
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
