#!/usr/bin/env python3
"""从本机 Homebrew Release 构建制作自包含的 arm64 本机签名包。"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

from audit_bundle import (EXE, PLUGINS, PRIVATE_SUFFIXES, RESOURCES, ROOT_RPATH, app_info, audit, binaries,
                          inspect_macho, run, system_library)

ROOT = Path(__file__).resolve().parent.parent
DEPLOY_ARGS = ("-no-plugins", "-no-strip", "-no-codesign", "-verbose=2")
LICENSE = re.compile(r"license|licence|copying|copyright|lgpl|notice", re.I)


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def checksum(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def deploy(app, qt, occt):
    # 强制使用构建时的 Qt。显式收集插件，不引入未使用的 SQL、TLS、图像编解码等插件。
    tool = qt / "bin/macdeployqt"
    proc = subprocess.run([tool, app.name, *DEPLOY_ARGS], cwd=app.parent, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = f"macdeployqt {app.name} {' '.join(DEPLOY_ARGS)}\n" + proc.stdout
    clean = (log.replace(str(app.parent), "<stage>").replace(str(ROOT), "<project>")
             .replace(str(Path.home()), "<home>"))
    if proc.returncode or re.search(r"^ERROR:", log, re.M):
        (app.parent / "macdeployqt.log").write_text(clean, encoding="utf-8")
        raise RuntimeError("macdeployqt 部署失败，请检查暂存目录内的 macdeployqt.log")
    # 以真实拷贝来源建立清单。不能将未知库静默归到 Qt。
    origins = {}
    for source in re.findall(r'copied:\s+"([^"]+\.dylib)"', proc.stdout):
        path = Path(source).resolve(strict=True)
        key = Path(source).name
        if origins.setdefault(key, path) != path:
            raise ValueError(f"发现两个不同的同名依赖 {key}")
    for name in PLUGINS:
        dest = app / "Contents/PlugIns" / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(qt / "share/qt/plugins" / name, dest)
    resources = app / "Contents/Resources"
    resources.mkdir(exist_ok=True)
    (resources / "qt.conf").write_text("[Paths]\nPlugins=PlugIns\n")
    for name in sorted({Path(path).parts[0] for path in RESOURCES}):
        shutil.copytree(occt / "share/opencascade/resources" / name, resources / "occt" / name,
                        ignore=shutil.ignore_patterns("FILES", "*.pxx"))
    return origins


def relocate(app, qt, occt, origins):
    frameworks = app / "Contents/Frameworks"
    exe = app / "Contents/MacOS" / EXE
    objects = binaries(app)
    packages = {}
    # arm64 Homebrew 的这些依赖具有唯一 basename。出现歧义或缺项时停止。
    targets = {}
    for path in objects:
        if path.is_relative_to(frameworks):
            if path.name in targets:
                raise ValueError(f"不唯一的依赖目标 {path.name}")
            targets[path.name] = f"@rpath/{path.relative_to(frameworks)}"
            if path.parent == frameworks:
                source = origins.get(path.name)
                if not source or not source.is_relative_to(qt.parents[1]):
                    raise ValueError(f"无法核实来源 {path.name}")
                if path.name.startswith("libTK") and source.parent != occt / "lib":
                    raise ValueError(f"OCCT 与构建时选用的原版 SDK 不一致 {path.name}")
                package = source.parents[1]
            else:
                if not (qt / "lib" / path.relative_to(frameworks)).is_file():
                    raise ValueError(f"未知的 framework {path.name}")
                package = qt
        elif path == exe:
            continue
        elif path.is_relative_to(app / "Contents/PlugIns"):
            package = qt
        else:
            raise ValueError(f"意外的二进制 {path.name}")
        packages.setdefault(package, []).append(str(path.relative_to(app)))
    if occt not in packages:
        raise ValueError("部署的 OCCT 与构建配置不符")

    for path, obj in objects.items():
        edits = []
        for rpath in obj["rpaths"]:
            if path != exe or rpath != ROOT_RPATH:
                edits.extend(("-delete_rpath", rpath))
        if path == exe and ROOT_RPATH not in obj["rpaths"]:
            edits.extend(("-add_rpath", ROOT_RPATH))
        if obj["install_id"]:
            edits.extend(("-id", targets[path.name]))
        for name in set(obj["links"]):
            if system_library(name):
                continue
            target = targets.get(Path(name).name)
            if not target:
                raise ValueError(f"{path.name} 缺少依赖 {name}")
            if name != target:
                edits.extend(("-change", name, target))
        if edits:
            path.chmod(path.stat().st_mode | 0o200)
            run("/usr/bin/install_name_tool", *edits, path)
    return packages, objects


def sign(app, objects):
    nested = set()
    for path in objects:
        if path != app / "Contents/MacOS" / EXE:
            nested.add(next((p for p in path.parents if p.suffix == ".framework"), path))
    for path in [*sorted(nested, key=lambda p: (-len(p.parts), str(p))), app]:
        run("/usr/bin/codesign", "--force", "--timestamp=none", "--sign", "-", path)


def notices(dest, packages, cache):
    rows = [
        f"# {EXE} macOS 第三方组件",
        "",
        "本应用动态链接或加载以下组件，使用原版 OCCT。打包时调整动态库路径并进行本机签名，"
        "未修改第三方源码。许可标识来自 Homebrew 的组件清单，具体条款见各组件的许可文件。",
        "",
        "dependencies.json 记录组件来源、模块与库路径，licenses 仅收集实际取得的文件。"
        "包内附带 OCCT 运行资源，PNG 编解码由 QtGui 提供。",
        "",
        "| Homebrew 组件 | 安装版 | 组件许可标识 | 取得的文件数 |",
        "|---|---|---|---|",
    ]
    entries = []
    for prefix, files in sorted(packages.items()):
        name = prefix.parent.name
        data = json.loads((prefix / "sbom.spdx.json").read_text())["packages"][0]
        if data["name"] != name:
            raise ValueError(f"组件名与 Homebrew 清单不一致 {name}")
        licenses = []
        paths = [*prefix.iterdir(), *(prefix / "share/doc").rglob("*"),
                 *(prefix / "share/licenses").rglob("*")]
        for path in sorted(paths):
            if path.is_file() and LICENSE.search(path.name) and path.resolve().is_relative_to(prefix):
                rel = Path("licenses") / name / path.relative_to(prefix)
                (dest / rel.parent).mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, dest / rel)
                licenses.append(str(rel))
        # Homebrew's Qt bottle omits the top-level license texts. Only use
        # the reviewed copy for the exact component version being deployed.
        extra = ROOT / "release/licenses" / name / prefix.name
        if name == "qtbase" and extra.is_dir():
            for filename in ("LGPL-3.0.txt", "GPL-3.0.txt"):
                source = extra / filename
                rel = Path("licenses") / name / filename
                if source.is_symlink() or not source.is_file():
                    raise ValueError(f"随附的 Qt 许可文件缺失或异常 {filename}")
                if str(rel) not in licenses:
                    (dest / rel.parent).mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(source, dest / rel)
                    licenses.append(str(rel))
        label = data.get("licenseConcluded", "NOASSERTION")
        entries.append(dict(name=name, version=prefix.name, source=data["downloadLocation"],
                            declared_by_homebrew=label, license_files=licenses, binaries=files))
        rows.append(f"| {name} | {prefix.name} | {label} | {len(licenses) or '缺失'} |")
    compiler = run(cache["CMAKE_CXX_COMPILER"], "--version").splitlines()[0]
    write_json(dest / "dependencies.json", dict(compiler=compiler, components=entries))
    (dest / "THIRD_PARTY_NOTICES.md").write_text("\n".join(rows) + "\n", encoding="utf-8")
    return [c["name"] for c in entries if not c["license_files"]]


def bundle(build, dest, documents):
    build = build.resolve(strict=True)
    source = build / f"{EXE}.app"
    if dest.is_symlink() or dest.exists() or dest.resolve().is_relative_to(source):
        raise ValueError("请指定尚不存在且位于源 app 之外的暂存目录")
    if source.is_symlink() or not source.is_dir() or any(p.is_symlink() for p in source.rglob("*")):
        raise ValueError("需要未部署且不含符号链接的 Release 源 app")
    cache = dict(re.findall(r"^(\w+):\w+=(.*)$", (build / "CMakeCache.txt").read_text(), re.M))
    enabled = cache.get("RCV_ENABLE_SLDPRT", "OFF").upper() in {"ON", "1", "TRUE", "YES", "Y"}
    app_info(source / "Contents", inspect_macho(source / "Contents/MacOS" / EXE)["minimum"], sldprt=enabled)
    reserved = {source.name, "SHA256SUMS", "licenses", "audit.json", "macdeployqt.log",
                "dependencies.json", "THIRD_PARTY_NOTICES.md"}
    names = {name.casefold() for name in reserved}
    for doc in documents:
        if doc.suffix.lower() in PRIVATE_SUFFIXES:
            raise ValueError("不能随包分发模型、缓存、日志或密钥文件")
        if doc.is_symlink() or not doc.is_file() or not doc.name.isprintable() or doc.name.casefold() in names:
            raise ValueError(f"文档不存在、名称冲突或非常规文件 {doc.name}")
        names.add(doc.name.casefold())
    if cache.get("CMAKE_BUILD_TYPE") != "Release":
        raise ValueError("请使用单独配置的 Release 构建目录")
    qt = Path(cache["Qt6_DIR"]).resolve(strict=True).parents[2]
    occt = Path(cache["OpenCASCADE_DIR"]).resolve(strict=True).parents[2]
    if (occt / ".easyviewer-sdk").exists():
        raise ValueError("请使用原版 OCCT 重新构建")
    if qt.parent.name != "qtbase" or occt.parent.name != "opencascade" or qt.parents[1] != occt.parents[1]:
        raise ValueError("仅支持同一 Homebrew 安装中的 qtbase 和 opencascade")
    dest.mkdir(parents=True, exist_ok=False)
    dest = dest.resolve(strict=True)
    app = dest / source.name
    shutil.copytree(source, app)
    origins = deploy(app, qt, occt)
    packages, objects = relocate(app, qt, occt, origins)
    missing = notices(dest, packages, cache)
    sign(app, objects)
    report = audit(app)
    write_json(dest / "audit.json", report)
    for doc in documents:
        with doc.open("rb") as src, (dest / doc.name).open("xb") as out:
            shutil.copyfileobj(src, out)
    sums = [f"{checksum(p)}  {p.relative_to(dest)}\n"
            for p in sorted(dest.rglob("*")) if p.is_file() and not p.is_symlink()]
    (dest / "SHA256SUMS").write_text("".join(sums))
    print(f"本机 ad hoc 签名包 {app.name}，{report['count']} 个 arm64 Mach-O，"
          f"依赖最低系统 {report['linked_minimum']}，深度签名校验通过。")
    print(f"{len(packages)} 个组件，未取得许可证文本的组件 {', '.join(missing) or '无'}。"
          "未做正式签名、公证、分发审批或第二台 Mac 验证。")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, help="新的暂存目录，不允许覆盖已有目录")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build/release")
    parser.add_argument("--document", type=Path, action="append", default=[],
                        help="随包附带指定文档并计入校验清单，可多次使用")
    args = parser.parse_args()
    try:
        bundle(args.build_dir, args.destination, args.document)
    except (OSError, ValueError, RuntimeError, KeyError) as exc:
        print(f"打包未完成，{exc}".replace(str(Path.home()), "<home>"), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
