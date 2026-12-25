"""Build OCCT 7.9.3 in a fresh workspace in x64 VS 2022 Developer PowerShell."""
import argparse
from hashlib import sha256
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
ARCHIVE = "5ecf094ec6b12d5413dfb851d8c3590c354058aee556e32e408bdfbf8c357d57"


def check(path, expected):
    if sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError("Unexpected SHA-256 for " + path.name)


def run(*argv, **kwargs):
    subprocess.run(argv, check=True, **kwargs)


def build(args):
    root = args.work.resolve()
    src, binary, sdk = root / "src", root / "build", args.install.resolve()
    if any(d.exists() for d in (src, binary, sdk)):
        raise FileExistsError("Use a fresh workspace, or resume the generated Ninja build directly.")
    src.mkdir(parents=True)
    run("tar", "-xzf", args.archive.resolve(), "--strip-components", "1", "-C", src)
    for line in (HERE / "occt793-sources.sha256").read_text().splitlines():
        digest, rel = line.split()
        check(src / rel, digest)
    tbb = args.tbb.resolve()
    options = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_LIBRARY_TYPE=Shared",
               "-DBUILD_MODULE_Draw=OFF", "-DBUILD_MODULE_DETools=OFF", "-DUSE_TBB=ON",
               "-DUSE_FREETYPE=ON", "-DUSE_FREEIMAGE=OFF", "-DUSE_RAPIDJSON=OFF",
               "-DBUILD_USE_PCH=ON", "-DINSTALL_DIR_BIN=bin", "-DINSTALL_DIR_LIB=lib",
               "-D3RDPARTY_DIR:PATH=" + root.as_posix(), "-D3RDPARTY_TBB_DIR:PATH=" + tbb.as_posix(),
               "-DTBB_DIR:PATH=" + (tbb / "lib/cmake/tbb").as_posix(),
               "-D3RDPARTY_FREETYPE_DIR:PATH=" + args.freetype.resolve().as_posix(),
               "-DINSTALL_DIR:PATH=" + sdk.as_posix()]
    command = ["cmake", "-S", src, "-B", binary]
    configured = subprocess.run(command + options, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(configured.stdout.decode(errors="replace"))
    # A fresh OCCT configure can probe oneTBB before the FreeType search
    # has finished populating the Windows library suffixes. Retry from cache.
    if configured.returncode and b"Missed required oneTBB component" in configured.stdout:
        run(*command)
    else:
        configured.check_returncode()
    run("cmake", "--build", binary, "--parallel", str(args.jobs))
    run("cmake", "--install", binary)
    for lib in ("TKernel", "TKGeomBase", "TKGeomAlgo", "TKShHealing", "TKDESTEP"):
        if not (sdk / "bin" / (lib + ".dll")).is_file():
            raise RuntimeError("Missing installed toolkit " + lib)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for key in ("archive", "work", "tbb", "freetype"):
        cli.add_argument("--" + key, type=Path, required=True)
    cli.add_argument("--jobs", type=int, default=8)
    cli.add_argument("--install", type=Path, required=True, help="New SDK directory")
    args = cli.parse_args()
    check(args.archive, ARCHIVE)
    build(args)
