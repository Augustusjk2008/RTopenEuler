#!/usr/bin/env python3
"""Adds the health service's client library to the RK1 Linux SDK.

usage: build_rk1_health_sdk.py BUNDLE BATCH OUT [--base SDK_FOLDER]

BUNDLE: rk1-uav-health-VERSION-rk1-aarch64.tar.gz, next to its SHA256SUMS. BATCH: the build ID that names the SDK, for
example 20261227-0355. OUT: a new folder, for example deliverables/rk1-oe2203sp3-rt62/20261227-0355-sdk1; it gets the
archive, a copy of its README.md and SHA256SUMS. Everything else in the archive stays as in the base SDK. The finished
archive is unpacked and has to compile programs with the library. Needs xz, tar and CMake 3.13 or newer (CMAKE or PATH).
The result is reproducible.
"""
import argparse
import copy
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RELEASES = ROOT / "deliverables/rk1-oe2203sp3-rt62"
BASE_NAME = "rk1-sdk-20261128-0245-linux-x86_64"
TRIPLE = "aarch64-openeuler-linux-gnu"
DATE = 1798243200                    # 2026-12-26 00:00:00 UTC, of the files that are new or changed; never in the future

# What the programs of the check need besides the example of the health service's README
STUBS = """static int cycles;
static int keep_running(void) { return cycles < 3; }
static void wait_for_next_period(void) { }
static void do_control_work(void) { ++cycles; }
"""
CXX_PROGRAM = """#include <rk1/uav_health.h>
#include <iostream>
int main()
{
    rk1_health_client_options_t options;
    rk1_health_client_options_init(&options);
    rk1_health_client_t *health = rk1_health_client_open(&options);
    rk1_health_heartbeat(health);
    std::cout << rk1_health_client_status(health) << '\\n';
    rk1_health_client_close(health);
}
"""


def require(good, message):
    if not good:
        raise SystemExit(f"build_rk1_health_sdk.py: {message}")


def sha256(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def published(path):
    """The file, if the checksum list next to it has it"""
    sums = path.parent / "SHA256SUMS"
    require(path.is_file() and sums.is_file(), f"{path} and its SHA256SUMS are needed")
    require(f"{sha256(path)}  {path.name}" in sums.read_text().splitlines(), f"{path} differs from its SHA256SUMS")
    return path


def new_readme(name, batch, bundle, version):
    """Use the maintained driver instructions even when the base archive predates the module kits."""
    text = (ROOT / "docs/rk1-cross-sdk.md").read_text(encoding="utf-8")
    short = ".".join(version.split(".")[:2])
    text, count = re.subn(r"(?m)^\*\*主要内容\*\*.*$",
                          f"**主要内容**　为批次 `{batch}` 安装 SDK、编译 C/C++ 程序、接入健康服务、重建 SDK 和编译内核驱动。", text)
    require(count == 1, "docs/rk1-cross-sdk.md needs one 主要内容 line")
    library = f"""## 4. 让健康服务看护应用

SDK 带健康服务 {version} 的客户端库：`rk1/uav_health.h`、`rk1/uav_health_protocol.h`、`libRK1_UAV_Health.so` 和 CMake 包 `RK1UAVHealth`，都在 sysroot 的 `usr/local` 下。接口、约定和一个完整的例子见安装包 `{bundle.name}` 里的 `README.md`。批次 `{batch}` 的镜像预装了服务和库，其他镜像用这个安装包安装。

```bash
"$CC" -O2 app.c -I"$RK1_SYSROOT/usr/local/include" -lRK1_UAV_Health -o app
```

CMake 工程在 `CMakeLists.txt` 里写下面两行，配置时照常指定 `rk1-toolchain.cmake`：

```cmake
find_package(RK1UAVHealth {short} REQUIRED)
target_link_libraries(app PRIVATE RK1::UAVHealth)
```

## 5. 如何从原材料构建 SDK
"""
    rebuild = f"""最后加入健康服务的客户端库。脚本需要 CMake 3.13 或更新版本。下例使用在线构建的目录，离线构建时将最后一行的目录改为 `"$PWD/tmp/rk1-sdk-offline-build"`。省略 `--base` 时使用仓库中已归档的 `20261128-0245-sdk2`。

```bash
python3 tools/build_rk1_health_sdk.py \\
  deliverables/rk1-oe2203sp3-rt62/{batch}-uavhealth1/{bundle.name} {batch} "$PWD/tmp/rk1-health-sdk" \\
  --base "$PWD/tmp/rk1-sdk-build"
```

## 如果要编译内核驱动

批次 `{batch}` 对应的驱动模块编译包和内核版本串见仓库的 `deliverables/rk1-oe2203sp3-rt62/{batch}/validation/modkit.json`。请先核对板上的 `uname -v` 与记录中的 `uts_version` 完全一致。
"""
    checked = """## 这版怎样验证

构建脚本把成品解压到新目录，用命令行和 CMake 编译使用健康服务客户端库的 C 和 C++ 程序，核对架构和依赖，并确认其余文件与 `20261128-0245-sdk2` 相同。编译器和系统库的验证沿用那一版：

"""
    for old, new in (
            (f"sdk={BASE_NAME}\n", f"sdk={name}\n"),
            ("## 4. 如何从原材料构建 SDK\n", library),
            ("## 如果要编译内核驱动\n", rebuild),
            ("## 这版怎样验证\n\n", checked)):
        require(text.count(old) == 1, f"docs/rk1-cross-sdk.md has changed: {old!r}")
        text = text.replace(old, new)
    require(text.count(BASE_NAME) == 0, "the README still names the base SDK's archive")
    require("build-module.sh" in text and "KWORK=" not in text, "expected module kit instructions")
    return text.rstrip("\n") + f"\n- {batch[:4]}-{batch[4:6]}-{batch[6:8]}　加入健康服务 {version} 的头文件、客户端库和 CMake 包（批次 `{batch}`）。\n"


def client_library(bundle):
    """Members of the bundle that belong into the sysroot: (TarInfo, data), and the bundle's version and README"""
    top = bundle.name[:-len(".tar.gz")] + "/"
    with tarfile.open(bundle) as archive:
        version = json.load(archive.extractfile(top + "manifest.json"))["version"]
        readme = archive.extractfile(top + "README.md").read().decode()
        members = [(member.name[len(top):], member, archive.extractfile(member).read() if member.isreg() else None)
                   for member in archive if member.name.startswith(top + "usr/local")]
    library, package = "lib64/libRK1_UAV_Health.so", "lib64/cmake/RK1UAVHealth"
    files = {"include/rk1/uav_health.h", "include/rk1/uav_health_protocol.h", f"{library}.{version}",
             f"{package}/RK1UAVHealthConfig.cmake", f"{package}/RK1UAVHealthConfigVersion.cmake"}
    links = {library, f"{library}.{'.'.join(version.split('.')[:2])}"}
    require({path for path, member, _ in members if member.isreg()} == {f"usr/local/{file}" for file in files} and
            {path for path, member, _ in members if member.issym()} == {f"usr/local/{link}" for link in links} and
            all(member.isreg() or member.isdir() or (member.issym() and "/" not in member.linkname) for _, member, _ in members),
            f"{bundle}: other files below usr/local than the client library")
    return members, version, readme


def write_archive(base, target, name, readme, added):
    """Copies the base archive with another top folder, a new README and the added members at the end"""
    with target.open("wb") as file:
        compressor = subprocess.Popen(["xz", "-T2", "-6"], stdin=subprocess.PIPE, stdout=file)
        with tarfile.open(base) as old, tarfile.open(fileobj=compressor.stdin, mode="w|", format=tarfile.GNU_FORMAT) as new:
            for member in old:
                data = old.extractfile(member) if member.isreg() else None
                info = copy.copy(member)
                require(member.name == BASE_NAME or member.name.startswith(BASE_NAME + "/"), f"unexpected name {member.name}")
                info.name = name + member.name[len(BASE_NAME):]
                if member.islnk():
                    require(member.linkname.startswith(BASE_NAME + "/"), f"unexpected link {member.linkname}")
                    info.linkname = name + member.linkname[len(BASE_NAME):]
                if member.name == f"{BASE_NAME}/README.md":
                    info.size, info.mtime, data = len(readme), DATE, io.BytesIO(readme)
                new.addfile(info, data)
            for path, member, data in added:
                info = copy.copy(member)
                info.name, info.mtime = f"{name}/sysroot/{path}", DATE
                new.addfile(info, io.BytesIO(data) if data is not None else None)
        compressor.stdin.close()
        require(compressor.wait() == 0, "xz failed")


def contents(archive, top):
    """Everything in an archive that matters, by the path below its top folder"""
    result = {}
    with tarfile.open(archive) as tar:
        for member in tar:
            path = member.name[len(top) + 1:]
            require(path not in result, f"{archive}: {path} twice")
            link = member.linkname[len(top) + 1:] if member.islnk() else member.linkname
            digest = hashlib.file_digest(tar.extractfile(member), "sha256").hexdigest() if member.isreg() else None
            result[path] = (member.type, member.mode, member.uid, member.gid, member.mtime, link, digest)
    return result


def try_out(archive, name, readme, version, work, cmake):
    """Unpacks the archive like a user and compiles programs with the library"""
    def run(*command):
        done = subprocess.run([str(part) for part in command], capture_output=True, text=True, cwd=work)
        require(done.returncode == 0, f"{' '.join(map(str, command))}\n{done.stdout}{done.stderr}")
        return done.stdout
    run("tar", "-xJf", archive, "-C", work)
    sdk = work / name
    soname = f"libRK1_UAV_Health.so.{'.'.join(version.split('.')[:2])}"
    example = re.search(r"^```c\n(.*?)^```$", readme, re.M | re.S)
    require(example, "the README of the health service has no example")
    (work / "app.c").write_text(STUBS + example[1])
    (work / "app.cpp").write_text(CXX_PROGRAM)
    (work / "CMakeLists.txt").write_text(f"""cmake_minimum_required(VERSION 3.13)
project(check LANGUAGES C CXX)
find_package(RK1UAVHealth {'.'.join(version.split('.')[:2])} REQUIRED)
add_executable(cmake-c app.c)
add_executable(cmake-cxx app.cpp)
target_link_libraries(cmake-c PRIVATE RK1::UAVHealth)
target_link_libraries(cmake-cxx PRIVATE RK1::UAVHealth)
""")
    flags = ("-O2", "-Wall", "-Wextra", "-Werror", "-D_GNU_SOURCE", f"-I{sdk}/sysroot/usr/local/include")
    tool = sdk / "toolchain/bin" / TRIPLE
    run(f"{tool}-gcc", "-std=c11", *flags, "app.c", "-lRK1_UAV_Health", "-o", "plain-c")
    run(f"{tool}-g++", "-std=c++17", *flags, "app.cpp", "-lRK1_UAV_Health", "-o", "plain-cxx")
    run(cmake, "-S", work, "-B", work / "build", f"-DCMAKE_TOOLCHAIN_FILE={sdk}/rk1-toolchain.cmake", "-DCMAKE_C_FLAGS=-Wall -Werror")
    run(cmake, "--build", work / "build", "--parallel", "2")
    for program in ("plain-c", "plain-cxx", "build/cmake-c", "build/cmake-cxx"):
        require("AArch64" in run(f"{tool}-readelf", "-hW", program), f"{program} is not for AArch64")
        dynamic = run(f"{tool}-readelf", "-dW", program)
        require(f"[{soname}]" in dynamic, f"{program} does not use {soname}")
        paths = re.findall(r"\((?:RPATH|RUNPATH)\).*\[(.*)\]", dynamic)
        require(all(path == "/usr/local/lib64" for path in paths), f"{program} looks for libraries in {paths}")
        print(f"{program}: ok, needs", *re.findall(r"\(NEEDED\).*\[(.*)\]", dynamic))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("batch")
    parser.add_argument("out", type=Path)
    parser.add_argument("--base", type=Path, default=RELEASES / "20261128-0245-sdk2")
    args = parser.parse_args()
    args.out = args.out.absolute()
    require(re.fullmatch(r"20\d{6}-[0-2]\d[0-5]\d", args.batch), f"not a build ID: {args.batch}")
    require(not args.out.exists(), f"choose a new folder: {args.out}")
    cmake = os.environ.get("CMAKE") or shutil.which("cmake")
    require(cmake, "no cmake in PATH; set CMAKE")
    base, bundle = published(args.base / f"{BASE_NAME}.tar.xz"), published(args.bundle)
    added, version, health_readme = client_library(bundle)
    name = f"rk1-sdk-{args.batch}-linux-x86_64"

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rk1-health-sdk-", dir=args.out.parent) as temporary:
        work = Path(temporary)
        (work / "ready").mkdir()
        archive, readme = work / "ready" / f"{name}.tar.xz", work / "ready/README.md"

        readme.write_text(new_readme(name, args.batch, bundle, version), encoding="utf-8")
        write_archive(base, archive, name, readme.read_bytes(), added)

        before, after = contents(base, BASE_NAME), contents(archive, name)
        new = {f"sysroot/{path}" for path, _, _ in added}
        require(after.keys() - before.keys() == new and not before.keys() - after.keys(), "other files than intended")
        require({path for path in before if before[path] != after[path]} == {"README.md"}, "other changes than intended")
        print(f"{archive.name}: {len(before)} files and folders of the base SDK unchanged but README.md, {len(new)} new")
        (work / "check").mkdir()
        try_out(archive, name, health_readme, version, work / "check", cmake)
        (work / "ready/SHA256SUMS").write_text("".join(f"{sha256(file)}  {file.name}\n" for file in (archive, readme)))
        (work / "ready").rename(args.out)
    print(f"{args.out}: health service {version}\n{(args.out / 'SHA256SUMS').read_text()}", end="")


if __name__ == "__main__":
    main()
