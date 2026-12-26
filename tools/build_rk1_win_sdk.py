#!/usr/bin/env python3
"""Build the rk1-irtos-1.0 Windows toolchain package.

The package pairs the Arm GNU Toolchain 11.3.rel1 (aarch64-none-linux-gnu, installed separately on
the Windows PC and found through PATH) with the board's own headers and libraries, so programs
built on Windows need no more than the board's glibc 2.34 and GLIBCXX_3.4.28.

  python3 tools/build_rk1_win_sdk.py OUTPUT_DIR [--sdk ...] [--mbddf ...] [--rootfs ...]
                                     [--ninja-zip ...] [--ninja-license ...]

Inputs (checked against their SHA-256):
  sysroot   the 1.0 baseline's Linux SDK rk1-sdk-20261128-0245 (sdk2), made Windows-friendly:
            links become copies, absolute paths in libc.so become file names, and of each pair of
            headers whose names differ only in case the lower-case one is kept
  MB_DDF    mb_ddf-1.1.0-rk1-aarch64.tar.gz, placed in sysroot/usr/local
  rootfs    the 1.0 root filesystem, for the list of libraries present on the board
  Ninja     ninja-win.zip 1.13.2 from github.com/ninja-build/ninja, with its licence
  gdbserver built here from the GNU GDB 12.1 release (gdb-12.1.tar.xz, GNU-signed) with the SDK's
            compiler and the board libraries. The gdbserver shipped with the Arm GNU Toolchain needs
            GLIBCXX_3.4.29, and openEuler SP3's gdbserver 11.1 aborts on this kernel as soon as a
            debugger connects ("Unknown register tag_ctl requested", fixed upstream in GDB 11.2)
Templates (scripts, CMake toolchain file, examples, README) come from tools/rk1-win-sdk/.
"""
import argparse
import collections
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "deliverables/irtos-1.0"
TEMPLATES = Path(__file__).resolve().parent / "rk1-win-sdk"
NAME = "rk1-irtos-1.0"
ZIP_NAME = "rk1-irtos-1.0-windows.zip"
SDK_DIR = "rk1-sdk-20261128-0245-linux-x86_64"
STAMP = (2026, 12, 8, 0, 0, 0)
PINNED = {
    "sdk": "64380ca7643bb7a2853df9c6a1e0926bec91313c4b59526fe5fe64dfae8b648c",
    "mbddf": "61b20305c6c4933bfaee2186ed14c7ffd53ae173fbc15a73c534ecc91f42fc31",
    "rootfs": "95d491047bbb9d4bee4c9659dcf7d8c31f10273235fd41340f140f1d8b801b56",
    "ninja_zip": "07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65",
    "ninja_license": "eb7e9ab9690124c5c9f42bdc81383d886a3dede26345b6ed15bbad7caf81f7ea",
    "gdb_source": "0e1793bf8f2b54d53f46dea84ccfd446f48f81b297b28c4f7fc017b818d69fed",
}
GDB_URL = "https://ftp.gnu.org/gnu/gdb/gdb-12.1.tar.xz"
GDB_CONFIGURE = ["--host=aarch64-openeuler-linux-gnu", "--build=x86_64-pc-linux-gnu", "--prefix=/usr",
                 "--disable-gdb", "--disable-sim", "--disable-ld", "--disable-gas", "--disable-binutils",
                 "--disable-gprof", "--disable-gold", "--disable-gdbsupport-tests", "--disable-nls",
                 "--disable-werror", "--without-python", "--disable-inprocess-agent",
                 "--with-pkgversion=rk1-openEuler-22.03-sp3"]
# Links that only make sense on Linux: /lib and /lib64 point into /usr, and the openEuler
# compiler's triplet name for the libstdc++ target headers. Only the program loader is put back,
# as a file in lib/ (see main).
SKIP = {"lib", "lib64", "usr/include/c++/10.3.1/aarch64-openeuler-linux-gnu"}


def sha(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def require(test, message):
    if not test:
        raise SystemExit("build_rk1_win_sdk: " + message)


def run(*args, **kw):
    return subprocess.run([str(a) for a in args], check=True, **kw)


def copy_sysroot(src, dst):
    """Copy the SDK sysroot with every file link replaced by a copy of its target."""
    links = 0
    for dirpath, dirnames, filenames in os.walk(src):
        rel_dir = os.path.relpath(dirpath, src)
        for name in sorted(dirnames + filenames):
            rel = os.path.normpath(os.path.join(rel_dir, name))
            if rel in SKIP:
                continue
            path = os.path.join(dirpath, name)
            out = dst / rel
            if os.path.islink(path):
                target = os.path.realpath(path)
                require(target.startswith(str(src) + os.sep), f"link leaves the sysroot: {rel}")
                require(os.path.isfile(target), f"link to a folder: {rel}")
                out.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(target, out)
                links += 1
            elif os.path.isdir(path):
                out.mkdir(parents=True, exist_ok=True)
            elif os.path.isfile(path):
                out.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, out)
            else:
                raise SystemExit(f"build_rk1_win_sdk: unexpected file type: {rel}")
        dirnames[:] = [d for d in dirnames
                       if os.path.normpath(os.path.join(rel_dir, d)) not in SKIP
                       and not os.path.islink(os.path.join(dirpath, d))]
    return links


def drop_case_duplicates(tree):
    """Windows file names ignore case: keep the lower-case member of each colliding pair."""
    groups = collections.defaultdict(list)
    for p in tree.rglob("*"):
        groups[str(p.relative_to(tree)).lower()].append(p)
    dropped = []
    for members in groups.values():
        if len(members) < 2:
            continue
        keep = [m for m in members if m.name == m.name.lower()]
        require(len(keep) == 1 and all(m.is_file() for m in members), f"cannot resolve case collision: {members}")
        for m in members:
            if m is not keep[0]:
                m.unlink()
                dropped.append(str(m.relative_to(tree)))
    return sorted(dropped)


def rewrite_linker_scripts(sysroot):
    """Absolute paths in GNU ld scripts depend on the linker matching them against --sysroot,
    which is fragile with Windows drive letters. File names are searched in the -L folders."""
    changed = []
    lib64 = sysroot / "usr/lib64"
    for p in sorted(lib64.glob("*.so")):
        data = p.read_bytes()
        if not data.startswith(b"/* GNU ld script"):
            continue
        text = data.decode()
        names = re.findall(r"(?<=[\s(])/[^\s()]+", text)
        if not names:
            continue
        for absolute in names:
            base = absolute.rsplit("/", 1)[1]
            require((lib64 / base).is_file(), f"{p.name} refers to {absolute}, missing from usr/lib64")
            text = re.sub(r"(?<=[\s(])" + re.escape(absolute) + r"(?=[\s)])", base, text)
        p.write_text(text)
        changed.append({"file": str(p.relative_to(sysroot.parent)), "replaced": names})
    return changed


def elf_versions(readelf, path):
    """(soname, [version definitions]) of a shared library, or None."""
    dyn = run(readelf, "-dW", path, capture_output=True, text=True).stdout
    m = re.search(r"\(SONAME\)\s+Library soname: \[(.+)\]", dyn)
    if not m:
        return None
    out = run(readelf, "-VW", path, capture_output=True, text=True).stdout
    versions, inside = [], False
    for line in out.splitlines():
        if line.startswith("Version definition section"):
            inside = True
            continue
        if line.startswith("Version "):
            inside = False
        if inside:
            d = re.search(r"Flags: (\S+)\s+Index: \d+\s+Cnt: \d+\s+Name: (\S+)", line)
            if d and d.group(1) != "BASE":
                versions.append(d.group(2))
    return m.group(1), versions


def board_abi(readelf, sysroot):
    abi = {}
    for folder in ("usr/lib64", "usr/local/lib"):
        for p in sorted((sysroot / folder).iterdir()):
            if not p.is_file() or ".so" not in p.name or p.read_bytes()[:4] != b"\x7fELF":
                continue
            found = elf_versions(readelf, p)
            if found and found[1]:
                abi.setdefault(found[0], set()).update(found[1])
    lines = ["# Library versions provided by RK1 openEuler 22.03 LTS SP3, read from the package sysroot.",
             "# <soname> <version> ...   (used by tools/check-binary.ps1)"]
    for soname in sorted(abi):
        lines.append(soname + " " + " ".join(sorted(abi[soname])))
    return "\n".join(lines) + "\n"


def needed_versions(readelf, path):
    """{soname: {version, ...}} required by an ELF file (its version-needs section)."""
    out = run(readelf, "-VW", path, capture_output=True, text=True).stdout
    needs, current, inside = {}, None, False
    for line in out.splitlines():
        if line.startswith("Version needs section"):
            inside = True
            continue
        if line.startswith("Version "):
            inside = False
        if not inside:
            continue
        f = re.search(r"File: (\S+)", line)
        if f:
            current = f.group(1)
            continue
        n = re.search(r"Name: (\S+)", line)
        if n and current:
            needs.setdefault(current, set()).add(n.group(1))
    return needs


def build_gdbserver(sdk, source, work, dest):
    """Cross-compile gdbserver from the GNU GDB 12.1 release with the 1.0 Linux SDK (board libraries)."""
    work.mkdir()
    run("tar", "-xJf", source, "-C", work)
    build = work / "build"
    build.mkdir()
    configure = " ".join(GDB_CONFIGURE)
    script = (f"set -e; source {sdk}/environment-setup.sh; cd {build}; "
              f"../gdb-12.1/configure {configure} > configure.log 2>&1; "
              f"make -j{os.cpu_count() or 4} all-gdbserver > make.log 2>&1; "
              f"$STRIP -o {dest} gdbserver/gdbserver")
    try:
        run("bash", "-c", script)
    except subprocess.CalledProcessError:
        for log in ("make.log", "configure.log"):
            if (build / log).is_file():
                print((build / log).read_text()[-3000:])
        raise


def board_libs(rootfs_xz, scratch):
    image = scratch / "rootfs.img"
    with image.open("wb") as out:
        run("xz", "-dc", rootfs_xz, stdout=out)
    names = set()
    for folder in ("/usr/lib64", "/usr/lib"):
        listing = run("debugfs", "-R", f"ls -l {folder}", image, capture_output=True, text=True).stdout
        for line in listing.splitlines():
            parts = line.split()
            if parts and re.search(r"\.so(\.|$)", parts[-1]):
                names.add(parts[-1])
    image.unlink()
    require("libc.so.6" in names and "libstdc++.so.6" in names, "unexpected root filesystem listing")
    header = ["# Shared library files in /usr/lib64 and /usr/lib of the RK1 root filesystem",
              "# (rootfs/light.final.img.xz). libMB_DDF.so.1 is added by MB_DDF's install.sh."]
    return "\n".join(header + sorted(names)) + "\n"


def install_template(src, dst):
    data = src.read_bytes()
    if src.suffix == ".ps1":
        # Windows PowerShell 5.1 reads a script without a byte-order mark in the ANSI code page.
        # Exactly one mark: a template saved with one already must not end up with two.
        text = data.decode("utf-8-sig").replace("\r\n", "\n").replace("\n", "\r\n")
        require(not text.startswith("\ufeff"), f"{src.name}: more than one byte-order mark")
        data = b"\xef\xbb\xbf" + text.encode("utf-8")
    elif src.suffix == ".cmd":
        require(data.isascii(), f"{src.name}: cmd.exe scripts must be plain ASCII")
        data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", type=Path, help="new output folder")
    parser.add_argument("--sdk", type=Path, default=BASE / "sdk" / f"{SDK_DIR}.tar.xz")
    parser.add_argument("--mbddf", type=Path, default=BASE / "mb_ddf/mb_ddf-1.1.0-rk1-aarch64.tar.gz")
    parser.add_argument("--rootfs", type=Path, default=BASE / "rootfs/light.final.img.xz")
    parser.add_argument("--ninja-zip", type=Path, default=ROOT / "tmp/winsdk-inputs/ninja/ninja-win.zip")
    parser.add_argument("--ninja-license", type=Path, default=ROOT / "tmp/winsdk-inputs/ninja/COPYING")
    parser.add_argument("--gdb-source", type=Path, default=ROOT / "tmp/winsdk-inputs/gdb-src/gdb-12.1.tar.xz")
    args = parser.parse_args()
    out = args.output.resolve()
    require(not out.exists(), f"choose a new output folder: {out}")
    inputs = {"sdk": args.sdk, "mbddf": args.mbddf, "rootfs": args.rootfs,
              "ninja_zip": args.ninja_zip, "ninja_license": args.ninja_license,
              "gdb_source": args.gdb_source}
    for key, path in inputs.items():
        require(path.is_file() and sha(path) == PINNED[key], f"{path}: missing or not the expected file")

    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rk1-win-sdk-", dir=out.parent) as tmp:
        tmp = Path(tmp)
        run("tar", "-xJf", args.sdk, "-C", tmp)
        sdk_sysroot = Path(os.path.realpath(tmp / SDK_DIR / "sysroot"))
        readelf = tmp / SDK_DIR / "toolchain/bin/aarch64-openeuler-linux-gnu-readelf"
        pkg = tmp / "pkg" / NAME
        sysroot = pkg / "sysroot"
        sysroot.mkdir(parents=True)
        links = copy_sysroot(sdk_sysroot, sysroot)
        dropped = drop_case_duplicates(sysroot)
        shutil.copyfile(sysroot / "usr/lib/ld-linux-aarch64.so.1", sysroot / "usr/lib64/ld-linux-aarch64.so.1")
        # The program loader at the path the board's programs name (PT_INTERP); gdb looks for it there.
        (sysroot / "lib").mkdir()
        shutil.copyfile(sysroot / "usr/lib/ld-linux-aarch64.so.1", sysroot / "lib/ld-linux-aarch64.so.1")
        scripts = rewrite_linker_scripts(sysroot)

        mb = tmp / "mbddf"
        mb.mkdir()
        run("tar", "-xzf", args.mbddf, "-C", mb)
        bundle = mb / "mb_ddf-1.1.0-rk1-aarch64"
        for part in ("include", "lib"):
            for p in sorted((bundle / part).rglob("*")):
                if p.is_dir():
                    continue
                dst = sysroot / "usr/local" / p.relative_to(bundle)
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(os.path.realpath(p), dst)

        for src in sorted(TEMPLATES.rglob("*")):
            if src.is_file() and "__pycache__" not in src.parts:
                install_template(src, pkg / src.relative_to(TEMPLATES))
        with zipfile.ZipFile(args.ninja_zip) as z:
            (pkg / "tools/ninja.exe").write_bytes(z.read("ninja.exe"))
        shutil.copyfile(args.ninja_license, pkg / "tools/ninja-COPYING.txt")
        (pkg / "board-abi.txt").write_text(board_abi(readelf, sysroot))
        gdbserver = pkg / "board/gdbserver"
        gdbserver.parent.mkdir()
        build_gdbserver(tmp / SDK_DIR, args.gdb_source.resolve(), tmp / "gdb", gdbserver)
        abi = {}
        for line in (pkg / "board-abi.txt").read_text().splitlines():
            if line and not line.startswith("#"):
                soname, *versions = line.split()
                abi[soname] = set(versions)
        for soname, versions in needed_versions(readelf, gdbserver).items():
            missing = versions - abi.get(soname, versions)
            require(not missing, f"gdbserver needs {soname} {sorted(missing)}, not on the board")
        (pkg / "board/README.txt").write_text(
            "board/gdbserver: GNU gdbserver 12.1 for the RK1 board (tools\\debug.cmd copies it to /data/rk1-tools).\n"
            f"Built from the GNU release {GDB_URL}\n"
            f"(SHA-256 {PINNED['gdb_source']}, GNU signature checked) with the 1.0 Linux SDK\n"
            "rk1-sdk-20261128-0245, so it needs only the board's own libraries. Configure options:\n"
            f"  {' '.join(GDB_CONFIGURE)}\n"
            "Why not another gdbserver: the one in the Arm GNU Toolchain needs GLIBCXX_3.4.29 (the board has\n"
            "3.4.28); openEuler 22.03 LTS SP3's gdbserver 11.1 aborts on this kernel when a debugger connects\n"
            "(\"Unknown register tag_ctl requested\", GDB bug fixed in 11.2).\n"
            f"Licence: GPLv3+. Corresponding source code: {GDB_URL}\n")
        (pkg / "board-libs.txt").write_text(board_libs(args.rootfs, tmp))

        # Package-wide checks: Windows needs regular files, unique case-insensitive names and
        # paths short enough under D:\tc\.
        files = sorted(p for p in pkg.rglob("*") if p.is_file())
        require(not [p for p in pkg.rglob("*") if p.is_symlink()], "links left in the package")
        lower = collections.Counter(str(p.relative_to(pkg.parent)).lower() for p in pkg.rglob("*"))
        require(not [k for k, n in lower.items() if n > 1], "case collisions left in the package")
        names = [str(p.relative_to(pkg.parent)) for p in files]
        non_ascii = [n for n in names if not n.isascii()]
        require(not non_ascii, f"non-ASCII file names: {non_ascii[:5]}")
        longest = max(names, key=len)
        require(len(longest) < 200, f"path too long for Windows: {longest}")

        manifest = {
            "name": NAME,
            "description": "Windows toolchain package for RK1 / 智能实时操作系统 1.0: board sysroot and "
                           "CMake/command-line set-up for Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu "
                           "(the compiler is not included)",
            "date": datetime.date(*STAMP[:3]).isoformat(),
            "compiler": {"name": "Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu", "gcc": "11.3.1",
                         "found_through": "PATH (install folder or its bin folder) or RK1_ARM_TOOLCHAIN"},
            "board": {"glibc": "2.34", "libstdc++": "10.3.1", "max_GLIBCXX": "3.4.28",
                      "loader": "/lib/ld-linux-aarch64.so.1"},
            "inputs": {
                "sysroot": {"file": f"{SDK_DIR}.tar.xz (deliverables/irtos-1.0/sdk/)", "sha256": PINNED["sdk"]},
                "mbddf": {"file": "mb_ddf-1.1.0-rk1-aarch64.tar.gz (deliverables/irtos-1.0/mb_ddf/)",
                          "sha256": PINNED["mbddf"]},
                "rootfs": {"file": "light.final.img.xz (deliverables/irtos-1.0/rootfs/)", "sha256": PINNED["rootfs"]},
                "ninja": {"file": "https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip",
                          "sha256": PINNED["ninja_zip"]},
                "gdbserver": {"file": GDB_URL, "sha256": PINNED["gdb_source"], "configure": GDB_CONFIGURE},
            },
            "windows_changes": {
                "links_replaced_by_copies": links,
                "skipped_folder_links": sorted(SKIP),
                "dropped_case_duplicates": dropped,
                "linker_scripts_rewritten": scripts,
                "added": ["usr/lib64/ld-linux-aarch64.so.1 (copy of usr/lib/ld-linux-aarch64.so.1, "
                          "found by name from libc.so)",
                          "lib/ld-linux-aarch64.so.1 (copy, the loader path in programs; used by gdb)"],
            },
            "files": len(files) + 1,
            "bytes": sum(p.stat().st_size for p in files),
        }
        (pkg / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
        files = sorted(p for p in pkg.rglob("*") if p.is_file())

        ready = tmp / "ready"
        ready.mkdir()
        archive = ready / ZIP_NAME
        with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for p in files:
                info = zipfile.ZipInfo(str(p.relative_to(pkg.parent)).replace(os.sep, "/"), STAMP)
                info.create_system = 0
                info.external_attr = 0x20  # MS-DOS "archive" attribute: a plain file
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, p.read_bytes())
        with zipfile.ZipFile(archive) as z:
            require(z.testzip() is None and len(z.namelist()) == len(files), "ZIP read-back failed")
        shutil.copyfile(pkg / "README.md", ready / "README.md")
        shutil.copyfile(pkg / "manifest.json", ready / "manifest.json")
        (ready / "SHA256SUMS").write_text(f"{sha(archive)}  {ZIP_NAME}\n")
        os.rename(ready, out)
    print(f"{out / ZIP_NAME}: {len(files)} files, {manifest['bytes']:,} bytes unpacked")
    print((out / "SHA256SUMS").read_text().strip())


if __name__ == "__main__":
    main()
