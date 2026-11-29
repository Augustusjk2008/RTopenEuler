#!/usr/bin/env python3
"""Assemble a relocatable Linux-hosted C/C++ SDK for RK1 release 20261128-0245."""
import argparse
import csv
import hashlib
import os
from pathlib import Path
import platform
import shutil
import stat
import subprocess
import tempfile
from urllib.parse import urlsplit

from rk1_userspace import newc_entries, require


ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "deliverables/rk1-oe2203sp3-rt62/20261128-0245"
ASSETS = Path(__file__).resolve().parent / "rk1-sdk"
TRIPLE = "aarch64-openeuler-linux-gnu"
NAME = "rk1-sdk-20261128-0245-linux-x86_64"
BUILDER = "sha256:6d547165c1a6dab57fd84ce7e55ed161d91212d8b9ce743db263999051aab3f2"
TOOLCHAIN_SHA = "0449e58257fa888d0ed959fc5d0cf30964cc3aa193d9715d66fc973016e08b5f"
KEY_SHA = "006e79d37c10e74c24df6d07c4efc4176515cec009daa5ed493b06f5b6ef39c1"
# Same linker script as the original toolchain's libgcc_s.so. GCC 12 calls the
# outline-atomics helpers (__aarch64_ldadd4_acq_rel, ...) that only libgcc.a
# provides; SP3's libgcc_s.so.1 does not export them, so -shared links need both.
LIBGCC_S_SCRIPT = """/* GNU ld script
   Use the shared library, but some functions are only in
   the static library.  */
GROUP ( libgcc_s.so.1 -lgcc )
"""


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def prepare_rpms(work, release, cache, offline):
    lock = ASSETS / "sdk.lock.tsv"
    with lock.open() as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    pool = work / "rpms"
    pool.mkdir()
    shutil.copyfile(lock, work / "sdk.lock.tsv")
    extras = []
    for row in rows:
        name = Path(urlsplit(row["URL"]).path).name
        src = release / "rootfs/rpms" / name
        if not src.is_file():
            extras.append(name)
            src = cache / name
        if src.is_file():
            shutil.copyfile(src, pool / name)
        elif offline:
            raise ValueError(f"offline build needs {name} in {cache}")
    if not offline:
        run("python3", release / "rootfs/tools/fetch.py", work, "--profiles", "sdk")
    for row in rows:
        f = pool / Path(urlsplit(row["URL"]).path).name
        require(f.stat().st_size == int(row["BYTES"]) and sha(f) == row["SHA256"], f"RPM differs from lock: {f.name}")
    return extras


def unpack_rpms(work, release, log):
    key = release / "rootfs/RPM-GPG-KEY-openEuler"
    require(sha(key) == KEY_SHA, "unexpected openEuler signing key")
    if subprocess.run(["docker", "image", "inspect", BUILDER], stdout=subprocess.DEVNULL,
                      stderr=subprocess.DEVNULL).returncode:
        archive = release / "baseline/offline/rootfs-builder-images.tar.zst"
        sums = (release / "rebuild/inputs.sha256").read_text().splitlines()
        require(f"{sha(archive)}  {archive.relative_to(release)}" in sums, "incorrect archived build container")
        run("bash", "-o", "pipefail", "-c", 'zstd -dc -- "$1" | docker image load', "load-sdk-builder", archive)
    cpios = work / "cpios"
    cpios.mkdir()
    script = """
set -euo pipefail
export LC_ALL=C
rpm --dbpath /tmp/sdk-keys --initdb
rpm --dbpath /tmp/sdk-keys --import /sp3-key
cd /rpms
for archive in *.rpm; do
    result=$(rpmkeys --dbpath /tmp/sdk-keys -Kv "$archive")
    grep -Eq 'Signature, key ID [[:xdigit:]]+: OK' <<< "$result"
    rpmkeys --dbpath /tmp/sdk-keys --checksig "$archive"
    rpm2cpio "$archive" > "/out/$archive.cpio"
done
"""
    with log.open("w") as output:
        run("docker", "run", "--rm", "--pull=never", "--network", "none", "--read-only", "--tmpfs", "/tmp",
            "--user", f"{os.getuid()}:{os.getgid()}", "-v", f"{work / 'rpms'}:/rpms:ro",
            "-v", f"{key}:/sp3-key:ro", "-v", f"{cpios}:/out", "--entrypoint", "/bin/bash", BUILDER,
            "-c", script, stdout=output)
    return cpios


def make_sysroot(cpios, root):
    files = {}
    for archive in sorted(cpios.glob("*.cpio")):
        entries = newc_entries(archive.read_bytes())
        if archive.name.startswith("filesystem-"):
            require(entries["/lib"][1] == b"usr/lib" and entries["/lib64"][1] == b"usr/lib64", "unexpected SP3 layout")
        for name, (mode, data) in entries.items():
            if not (stat.S_ISLNK(mode) or stat.S_ISREG(mode)):
                continue
            # Both /lib* directories are aliases in this target's filesystem RPM.
            if name.startswith(("/lib/", "/lib64/")):
                name = "/usr" + name
            if not (name.startswith(("/usr/include/", "/usr/lib64/", "/usr/lib/gcc/", "/usr/lib/pkgconfig/",
                                     "/usr/share/pkgconfig/", "/usr/share/licenses/"))
                    or name == "/usr/lib/ld-linux-aarch64.so.1"):
                continue
            path = root / name.lstrip("/")
            require(path not in files or files[path] == (mode, data), f"conflicting SDK input at {name}")
            files[path] = (mode, data)
    # Materialize files before symlinks, keeping target-absolute links inside this SDK.
    for path, (mode, data) in sorted(files.items(), key=lambda item: stat.S_ISLNK(item[1][0])):
        path.parent.mkdir(parents=True, exist_ok=True)
        if stat.S_ISLNK(mode):
            target = data.decode()
            if target.startswith("/"):
                target = os.path.relpath(root / target.lstrip("/"), path.parent)
            path.symlink_to(target)
        else:
            path.write_bytes(data)
            path.chmod(stat.S_IMODE(mode) & 0o777)
    (root / "lib").symlink_to("usr/lib")
    (root / "lib64").symlink_to("usr/lib64")
    libs = root / "usr/lib64"
    signed_cxx = root / "usr/lib/gcc/aarch64-linux-gnu/10.3.1/libstdc++.so"
    require(signed_cxx.resolve(strict=True) == libs / "libstdc++.so.6.0.28", "unexpected SP3 C++ runtime")
    (libs / "libstdc++.so").symlink_to(os.path.relpath(signed_cxx, libs))
    require((libs / "libgcc_s.so.1").resolve(strict=True).is_file(), "missing SP3 libgcc_s.so.1")
    (libs / "libgcc_s.so").write_text(LIBGCC_S_SCRIPT)


def install_compiler(sdk, release, cpios):
    archive = release / "baseline/offline/openeuler-cross-toolchain.tar.zst"
    require(sha(archive) == TOOLCHAIN_SHA, "unexpected cross compiler archive")
    top = "openeuler_gcc_arm64le"
    gcc_dir = f"lib64/gcc/{TRIPLE}/12.3.1"
    skip = [f"{TRIPLE}/sysroot", f"{TRIPLE}/lib64", f"{TRIPLE}/include/c++", f"{TRIPLE}/debug-root",
            f"{gcc_dir}/include-fixed/pthread.h", f"{gcc_dir}/finclude", f"{gcc_dir}/libcaf_single.a",
            f"bin/{TRIPLE}-gfortran", f"libexec/gcc/{TRIPLE}/12.3.1/f951"]
    run("tar", "--zstd", "-xf", archive, "-C", sdk, "--no-same-owner",
        *(f"--exclude={top}/{p}" for p in skip))
    tc = sdk / "toolchain"
    (sdk / top).rename(tc)
    for directory, _, _ in os.walk(tc):
        path = Path(directory)
        path.chmod(path.stat().st_mode | stat.S_IWUSR)
    target = tc / TRIPLE
    sysroot = target / "sysroot"
    make_sysroot(cpios, sysroot)
    (sdk / "sysroot").symlink_to(sysroot.relative_to(sdk))
    (target / "lib64").symlink_to("sysroot/usr/lib64")
    # This GCC 12 driver searches its own versioned include paths. Redirect both
    # those paths and its target-triplet subdirectory to the actual SP3 headers.
    hdr = sysroot / "usr/include/c++/10.3.1"
    require((hdr / "aarch64-linux-gnu/bits/c++config.h").is_file(), "missing SP3 libstdc++ headers")
    (hdr / TRIPLE).symlink_to("aarch64-linux-gnu")
    search = target / "include/c++"
    search.mkdir()
    (search / "12.3.1").symlink_to(os.path.relpath(hdr, search))
    # The upstream driver defaults to /lib64/ld-linux-aarch64.so.1. SP3 ships
    # its LP64 interpreter in /lib. Keep GCC's other shared/static link modes.
    specs = run(tc / "bin" / f"{TRIPLE}-gcc", "-dumpspecs", capture_output=True, text=True).stdout
    glibc_loader = "/lib%{mabi=lp64:64}%{mabi=ilp32:ilp32}/ld-linux-aarch64"
    require(specs.count(glibc_loader) == 1, "unexpected GCC dynamic loader spec")
    # A default specs file must include the driver's expanded libgcc rules as
    # well: omitting them loses shared exception unwinding when linking C++.
    (tc / gcc_dir / "specs").write_text(specs.replace(glibc_loader, "/lib%{mabi=ilp32:ilp32}/ld-linux-aarch64"))
    for p in sysroot.rglob("*"):
        if p.is_symlink():
            require(p.resolve(strict=True).is_relative_to(sysroot), f"SDK link leaves sysroot: {p}")


def compile_examples(sdk, work):
    bindir = sdk / "toolchain/bin"
    sysroot = (sdk / "sysroot").resolve()
    macros = run(bindir / f"{TRIPLE}-g++", "-x", "c++", "-dM", "-E", "-",
                 input="#include <features.h>\n#include <bits/c++config.h>\n",
                 capture_output=True, text=True).stdout.splitlines()
    for setting in ("__GLIBC__ 2", "__GLIBC_MINOR__ 34", "_GLIBCXX_RELEASE 10"):
        require("#define " + setting in macros, f"SDK headers differ from SP3: {setting}")
    for tool, crt in (("gcc", "crt1.o"), ("g++", "libstdc++.so"), ("gcc", "libgcc_s.so")):
        compiler = bindir / f"{TRIPLE}-{tool}"
        path = run(compiler, f"-print-file-name={crt}", capture_output=True, text=True).stdout.strip()
        require(Path(path).is_absolute() and Path(path).resolve(strict=True).is_relative_to(sysroot),
                f"compiler chose a non-SDK {crt}: {path}")
    for source, tool, flags in (("hello.c", "gcc", []), ("hello.cpp", "g++", ["-std=c++17", "-pthread"])):
        exe = work / (source + ".elf")
        run(bindir / f"{TRIPLE}-{tool}", "-O2", *flags, sdk / "examples" / source, "-o", exe)
        elf = exe.read_bytes()
        require(elf.startswith(b"\x7fELF\x02\x01") and elf[18:20] == b"\xb7\x00", f"{source}: not AArch64")
        interp = run(bindir / f"{TRIPLE}-readelf", "-lW", exe, capture_output=True, text=True).stdout
        require("Requesting program interpreter: /lib/ld-linux-aarch64.so.1" in interp, f"{source}: wrong loader")
    # A shared library using atomics must link with -z defs and stay usable from a program.
    (work / "atomics.cpp").write_text(
        "#include <atomic>\n#include <memory>\n"
        "static std::atomic<unsigned long> hits{0};\n"
        "unsigned long bump() { auto one = std::make_shared<int>(1); return hits.fetch_add(*one) + 1; }\n")
    (work / "use-atomics.cpp").write_text("unsigned long bump();\nint main() { return bump() == 1 ? 0 : 1; }\n")
    gxx = bindir / f"{TRIPLE}-g++"
    run(gxx, "-O2", "-fPIC", "-shared", "-Wl,-z,defs", work / "atomics.cpp", "-o", work / "libatomics.so")
    run(gxx, "-O2", work / "use-atomics.cpp", "-L", work, "-latomics", "-o", work / "use-atomics.elf")
    undefined = run(bindir / f"{TRIPLE}-nm", "-D", "--undefined-only", work / "libatomics.so",
                    capture_output=True, text=True).stdout
    require("__aarch64_" not in undefined, "shared library still needs libgcc helper functions")


def make_archive(archive, directory, members):
    run("tar", "--sort=name", "--format=gnu", "--mtime=@1795787100", "--owner=0", "--group=0",
        "--numeric-owner", "--mode=u+rwX,go+rX,go-w", "-I", "xz -T2 -6", "-cf", archive, "-C", directory, *members)


def build(work, release, cache, offline, output):
    require(not os.path.lexists(output), f"use a new output directory: {output}")
    require(platform.system() == "Linux" and platform.machine() == "x86_64", "build host must be x86-64 Linux")
    ready = work / "publish"
    ready.mkdir()
    extras = prepare_rpms(work, release, cache, offline)
    cpios = unpack_rpms(work, release, ready / "rpm-signatures.txt")
    sdk = work / NAME
    sdk.mkdir()
    install_compiler(sdk, release, cpios)
    for name in ("environment-setup.sh", "rk1-toolchain.cmake", "sdk.lock.tsv"):
        shutil.copyfile(ASSETS / name, sdk / name)
    shutil.copytree(ASSETS / "examples", sdk / "examples")
    guide = ROOT / "docs/rk1-cross-sdk.md"
    shutil.copyfile(guide, sdk / "README.md")
    shutil.copyfile(guide, ready / "README.md")
    compile_examples(sdk, work)
    bundle = ready / (NAME + ".tar.xz")
    make_archive(bundle, work, [NAME])
    extra_dir = work / "extra" / "rpms"
    extra_dir.mkdir(parents=True)
    for n in sorted(extras):
        shutil.copyfile(work / "rpms" / n, extra_dir / n)
    supplements = ready / "rk1-sdk-extra-devel-rpms.tar.xz"
    make_archive(supplements, extra_dir.parent, ["rpms"])
    shutil.copyfile(ASSETS / "sdk.lock.tsv", ready / "sdk.lock.tsv")
    with (ready / "SHA256SUMS").open("w") as f:
        for p in (bundle, supplements, ready / "sdk.lock.tsv", ready / "rpm-signatures.txt", ready / "README.md"):
            f.write(f"{sha(p)}  {p.name}\n")
    os.rename(ready, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new SDK delivery directory")
    parser.add_argument("--release", type=Path, default=BASE, help="RK1 Linux batch 20261128-0245")
    parser.add_argument("--rpm-cache", type=Path, default=ROOT / "tmp/rk1-sdk-rpms",
                        help="optional directory containing the additional SP3 development RPMs")
    parser.add_argument("--offline", action="store_true", help="require release/cache RPMs; skip network fetches")
    args = parser.parse_args()
    out = args.output.parent.resolve() / args.output.name
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rk1-sdk-", dir=out.parent) as temp:
        build(Path(temp), args.release.resolve(), args.rpm_cache.resolve(), args.offline, out)
    print(out / (NAME + ".tar.xz"))
