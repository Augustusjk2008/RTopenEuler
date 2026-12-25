#!/usr/bin/env python3
"""Build the RK1 sysroot package and the RK1 project template (Windows hosts).

  python3 tools/build_rk1_sysroot_pkg.py OUTPUT_DIR

Output (a new folder):
  rk1-sysroot-oe2203sp3-k5.10.zip rk1-sysroot\\ - the board's headers and libraries for the Arm GNU
      Toolchain 11.3.rel1: openEuler 22.03 LTS SP3 (glibc 2.34, libstdc++ 10.3.1, Linux 5.10 UAPI
      headers), MB_DDF 1.2.1; CMake toolchain file, setup/selftest, check-binary, Ninja, gdbserver
  rk1-app-template.zip            rk1-app-template\\ - project template: config\\*.psd1 and *.cmake,
      build.ps1/.bat, debug.ps1/.bat, CMakeLists.txt, src\\, libs\\, .vscode\\
  README.md, SHA256SUMS

Inputs (checked against their SHA-256): those of build_rk1_win_sdk.py - the Linux SDK sysroot (with
its kernel-headers-5.10.0-182.0.0.95.oe2203sp3, matching the board's 5.10 kernel), the root file
system, Ninja and the GNU GDB 12.1 source - and the MB_DDF bundle of MBDDF_DIR.
Templates: tools/rk1-sysroot-pkg/ and tools/rk1-app-template/.
"""
import argparse
import collections
import datetime
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_rk1_win_sdk as w  # noqa: E402  (sysroot preparation, gdbserver, board ABI)

ROOT = w.ROOT
PKG_TEMPLATES = Path(__file__).resolve().parent / "rk1-sysroot-pkg"
APP_TEMPLATES = Path(__file__).resolve().parent / "rk1-app-template"
SYSROOT_NAME = "rk1-sysroot"
SYSROOT_ZIP = "rk1-sysroot-oe2203sp3-k5.10.zip"
APP_NAME = "rk1-app-template"
APP_ZIP = "rk1-app-template.zip"
STAMP = (2026, 12, 25, 0, 0, 0)
MBDDF_VERSION = "1.2.1"
MBDDF_NAME = f"mb_ddf-{MBDDF_VERSION}-rk1-aarch64"
MBDDF_DIR = "deliverables/rk1-oe2203sp3-rt62/20261225-2000-mbddf1"
PINNED = dict(w.PINNED, mbddf="6e5c87601707d39117e3415eb547831e4cb941bac0d9d116eb1da1c58615b027")
KHEADERS = "kernel-headers-5.10.0-182.0.0.95.oe2203sp3"


def install_file(src, dst):
    """Copy a template file, giving Windows its preferred form: PowerShell files (.ps1, .psd1) with
    exactly one UTF-8 byte-order mark and CRLF; cmd.exe scripts plain ASCII with CRLF."""
    data = src.read_bytes()
    if src.suffix in (".ps1", ".psd1"):
        text = data.decode("utf-8-sig").replace("\r\n", "\n").replace("\n", "\r\n")
        w.require(not text.startswith("\ufeff"), f"{src.name}: more than one byte-order mark")
        data = b"\xef\xbb\xbf" + text.encode("utf-8")
    elif src.suffix in (".cmd", ".bat"):
        w.require(data.isascii(), f"{src.name}: cmd.exe scripts must be plain ASCII")
        data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(data)


def windows_checks(top, limit):
    """Regular files only, unique names ignoring case, ASCII names, paths short enough under D:\\tc\\."""
    files = sorted(p for p in top.rglob("*") if p.is_file())
    w.require(not [p for p in top.rglob("*") if p.is_symlink()], f"links left in {top.name}")
    lower = collections.Counter(str(p.relative_to(top.parent)).lower() for p in top.rglob("*"))
    w.require(not [k for k, n in lower.items() if n > 1], f"case collisions left in {top.name}")
    names = [str(p.relative_to(top.parent)) for p in files]
    w.require(not [n for n in names if not n.isascii()], f"non-ASCII file names in {top.name}")
    longest = max(names, key=len)
    w.require(len(longest) < limit, f"path too long for Windows: {longest}")
    return files


def write_zip(top, files, archive):
    with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in files:
            info = zipfile.ZipInfo(str(p.relative_to(top.parent)).replace(os.sep, "/"), STAMP)
            info.create_system = 0
            info.external_attr = 0x20  # MS-DOS "archive" attribute: a plain file
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, p.read_bytes())
    with zipfile.ZipFile(archive) as z:
        w.require(z.testzip() is None and len(z.namelist()) == len(files), f"{archive.name}: read-back failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", type=Path, help="new output folder")
    parser.add_argument("--sdk", type=Path, default=w.BASE / "sdk" / f"{w.SDK_DIR}.tar.xz")
    parser.add_argument("--mbddf", type=Path, default=ROOT / MBDDF_DIR / f"{MBDDF_NAME}.tar.gz")
    parser.add_argument("--rootfs", type=Path, default=w.BASE / "rootfs/light.final.img.xz")
    parser.add_argument("--ninja-zip", type=Path, default=ROOT / "tmp/winsdk-inputs/ninja/ninja-win.zip")
    parser.add_argument("--ninja-license", type=Path, default=ROOT / "tmp/winsdk-inputs/ninja/COPYING")
    parser.add_argument("--gdb-source", type=Path, default=ROOT / "tmp/winsdk-inputs/gdb-src/gdb-12.1.tar.xz")
    args = parser.parse_args()
    out = args.output.resolve()
    w.require(not out.exists(), f"choose a new output folder: {out}")
    inputs = {"sdk": args.sdk, "mbddf": args.mbddf, "rootfs": args.rootfs, "ninja_zip": args.ninja_zip,
              "ninja_license": args.ninja_license, "gdb_source": args.gdb_source}
    for key, path in inputs.items():
        w.require(path.is_file() and w.sha(path) == PINNED[key], f"{path}: missing or not the expected file")

    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rk1-sysroot-pkg-", dir=out.parent) as tmp:
        tmp = Path(tmp)
        w.run("tar", "-xJf", args.sdk, "-C", tmp)
        sdk_sysroot = Path(os.path.realpath(tmp / w.SDK_DIR / "sysroot"))
        readelf = tmp / w.SDK_DIR / "toolchain/bin/aarch64-openeuler-linux-gnu-readelf"

        # ---- sysroot package
        pkg = tmp / "pkg" / SYSROOT_NAME
        sysroot = pkg / "sysroot"
        sysroot.mkdir(parents=True)
        links = w.copy_sysroot(sdk_sysroot, sysroot)
        # The kernel headers are the SDK's own (openEuler 22.03 LTS SP3), matching the board's 5.10 kernel.
        w.require("#define LINUX_VERSION_CODE 330240" in (sysroot / "usr/include/linux/version.h").read_text(),
                  "linux/version.h is not 5.10.0")
        dropped = w.drop_case_duplicates(sysroot)
        shutil.copyfile(sysroot / "usr/lib/ld-linux-aarch64.so.1", sysroot / "usr/lib64/ld-linux-aarch64.so.1")
        (sysroot / "lib").mkdir()
        shutil.copyfile(sysroot / "usr/lib/ld-linux-aarch64.so.1", sysroot / "lib/ld-linux-aarch64.so.1")
        scripts = w.rewrite_linker_scripts(sysroot)

        mb = tmp / "mbddf"
        mb.mkdir()
        w.run("tar", "-xzf", args.mbddf, "-C", mb)
        bundle = mb / MBDDF_NAME
        for part in ("include", "lib"):
            for p in sorted((bundle / part).rglob("*")):
                if p.is_dir():
                    continue
                dst = sysroot / "usr/local" / p.relative_to(bundle)
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(os.path.realpath(p), dst)

        for src in sorted(PKG_TEMPLATES.rglob("*")):
            if src.is_file() and "__pycache__" not in src.parts:
                install_file(src, pkg / src.relative_to(PKG_TEMPLATES))
        with zipfile.ZipFile(args.ninja_zip) as z:
            (pkg / "tools/ninja.exe").write_bytes(z.read("ninja.exe"))
        shutil.copyfile(args.ninja_license, pkg / "tools/ninja-COPYING.txt")
        (pkg / "board-abi.txt").write_text(w.board_abi(readelf, sysroot))
        gdbserver = pkg / "board/gdbserver"
        gdbserver.parent.mkdir()
        w.build_gdbserver(tmp / w.SDK_DIR, args.gdb_source.resolve(), tmp / "gdb", gdbserver)
        abi = {}
        for line in (pkg / "board-abi.txt").read_text().splitlines():
            if line and not line.startswith("#"):
                soname, *versions = line.split()
                abi[soname] = set(versions)
        for soname, versions in w.needed_versions(readelf, gdbserver).items():
            missing = versions - abi.get(soname, versions)
            w.require(not missing, f"gdbserver needs {soname} {sorted(missing)}, not on the board")
        (pkg / "board/README.txt").write_text(
            "board/gdbserver: GNU gdbserver 12.1 for the RK1 board (debug.ps1 of the project template copies it\n"
            "to /data/rk1-tools). Built from the GNU release " + w.GDB_URL + "\n"
            f"(SHA-256 {PINNED['gdb_source']}, GNU signature checked) with the openEuler 22.03 LTS SP3\n"
            "Linux SDK rk1-sdk-20261128-0245, so it needs only the board's own libraries. Configure options:\n"
            f"  {' '.join(w.GDB_CONFIGURE)}\n"
            "Licence: GPLv3+. Corresponding source code: " + w.GDB_URL + "\n")
        (pkg / "board-libs.txt").write_text(w.board_libs(args.rootfs, tmp))
        files = windows_checks(pkg, 200)
        manifest = {
            "name": SYSROOT_NAME,
            "description": "RK1 sysroot for Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu on Windows: "
                           f"openEuler 22.03 LTS SP3 (Linux 5.10 UAPI headers), MB_DDF {MBDDF_VERSION} "
                           "(the compiler is not included)",
            "date": datetime.date(*STAMP[:3]).isoformat(),
            "board": {"glibc": "2.34", "libstdc++": "10.3.1", "max_GLIBCXX": "3.4.28",
                      "kernel_headers": f"5.10.0 ({KHEADERS}, part of the Linux SDK)",
                      "loader": "/lib/ld-linux-aarch64.so.1"},
            "inputs": {
                "sysroot": {"file": f"{w.SDK_DIR}.tar.xz (deliverables/irtos-1.0/sdk/)", "sha256": PINNED["sdk"]},
                "mbddf": {"file": f"{MBDDF_NAME}.tar.gz ({MBDDF_DIR}/)", "sha256": PINNED["mbddf"]},
                "rootfs": {"file": "light.final.img.xz (deliverables/irtos-1.0/rootfs/)", "sha256": PINNED["rootfs"]},
                "ninja": {"file": "https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip",
                          "sha256": PINNED["ninja_zip"]},
                "gdbserver": {"file": w.GDB_URL, "sha256": PINNED["gdb_source"], "configure": w.GDB_CONFIGURE},
            },
            "windows_changes": {
                "links_replaced_by_copies": links,
                "dropped_case_duplicates": dropped,
                "linker_scripts_rewritten": scripts,
                "added": ["usr/lib64/ld-linux-aarch64.so.1 and lib/ld-linux-aarch64.so.1 (copies of "
                          "usr/lib/ld-linux-aarch64.so.1, for the linker and for gdb)"],
            },
            "files": len(files) + 1,
            "bytes": sum(p.stat().st_size for p in files),
        }
        (pkg / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
        files = sorted(p for p in pkg.rglob("*") if p.is_file())

        # ---- project template
        app = tmp / "app" / APP_NAME
        for src in sorted(APP_TEMPLATES.rglob("*")):
            if src.is_file() and "__pycache__" not in src.parts:
                install_file(src, app / src.relative_to(APP_TEMPLATES))
        app_files = windows_checks(app, 120)

        ready = tmp / "ready"
        ready.mkdir()
        write_zip(pkg, files, ready / SYSROOT_ZIP)
        write_zip(app, app_files, ready / APP_ZIP)
        shutil.copyfile(PKG_TEMPLATES.parent / "rk1-sysroot-pkg-overview.md", ready / "README.md")
        sums = "".join(f"{w.sha(ready / n)}  {n}\n" for n in (SYSROOT_ZIP, APP_ZIP))
        (ready / "SHA256SUMS").write_text(sums)
        os.rename(ready, out)
    print(f"{out / SYSROOT_ZIP}: {len(files)} files, {manifest['bytes']:,} bytes unpacked; "
          f"case duplicates dropped: {len(dropped)}")
    print(f"{out / APP_ZIP}: {len(app_files)} files")
    print((out / "SHA256SUMS").read_text().strip())


if __name__ == "__main__":
    main()
