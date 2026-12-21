#!/usr/bin/env python3
"""Build module-build kits for RK1 kernels: everything needed to compile an external driver (.ko)
for one exact kernel build, without the kernel source tree and without rebuilding the kernel.

    python3 tools/build_rk1_modkit.py OUT_DIR KSRC KOUT [KSRC KOUT ...]

KSRC and KOUT are the source and output trees of one kernel as left by kernel/rebuild.sh
(tmp/rk1-<ID>/kernel-src and kernel-out). OUT_DIR must not exist. Per kernel it receives
rk1-module-kit-<release>-<YYYYMMDD-HHMM>[-<tuning>].tar.xz, and once README.md, kits.json,
SHA256SUMS and validation/.

CROSS_COMPILE must name the compiler the kernels were built with (aarch64-openeuler-linux-gnu-,
GCC 12.3.1, from the RK1 SDK or the kernel toolchain). It is used to test every kit: the example
module and the RTBench module are built with the unpacked, read-only kit and compared byte for
byte with the same modules built in the full kernel tree and with the RTBench bundle.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
BATCHES = REPO / "deliverables/rk1-oe2203sp3-rt62"
RTBENCH = REPO / "tools/rk1-rtbench"
# The kernel's own host-program flags (scripts/basic/.fixdep.cmd, scripts/mod/.modpost.o.cmd).
HOSTCFLAGS = ["-Wall", "-Wmissing-prototypes", "-Wstrict-prototypes", "-O2", "-fomit-frame-pointer", "-std=gnu89"]


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def run(cmd, **kw):
    result = subprocess.run([str(c) for c in cmd], text=True, capture_output=True, **kw)
    if result.returncode:
        sys.exit(f"command failed ({result.returncode}): {' '.join(map(str, cmd))}\n{result.stdout[-4000:]}{result.stderr[-4000:]}")
    return result.stdout


def identity(ksrc, kout):
    release = (kout / "include/config/kernel.release").read_text().strip()
    compile_h = (kout / "include/generated/compile.h").read_text()
    uts = re.search(r'^#define UTS_VERSION "(.*)"$', compile_h, re.M).group(1)
    when = re.search(r" (\d{4})-(\d\d)-(\d\d) (\d\d):(\d\d):(\d\d) UTC$", uts)
    if not when:
        sys.exit(f"{kout}: uname -v has no build time: {uts}")
    y, mo, d, h, mi, s = map(int, when.groups())
    tuning = re.match(r"#\d+\+([a-z0-9+-]+) ", uts)
    tuning = tuning.group(1).replace("+", "-") if tuning else ""
    stamp = f"{y:04d}{mo:02d}{d:02d}-{h:02d}{mi:02d}"
    config = (kout / ".config").read_text()
    compiler = re.search(r'^CONFIG_CC_VERSION_TEXT="(.*)"$', config, re.M).group(1)
    for option in ("CONFIG_MODVERSIONS", "CONFIG_MODULE_SIG", "CONFIG_GCC_PLUGINS"):
        if re.search(rf"^{option}=y$", config, re.M):
            sys.exit(f"{kout}: {option}=y needs more host tools than this kit carries")
    if not re.search(r"^CONFIG_FTRACE_MCOUNT_USE_PATCHABLE_FUNCTION_ENTRY=y$", config, re.M) and \
            re.search(r"^CONFIG_FTRACE_MCOUNT_RECORD=y$", config, re.M):
        sys.exit(f"{kout}: modules would need scripts/recordmcount, which this kit does not carry")
    image = kout / "arch/arm64/boot/Image"
    return {
        "name": f"rk1-module-kit-{release}-{stamp}" + (f"-{tuning}" if tuning else ""),
        "kernel_release": release,
        "uts_version": uts,
        "build_time_utc": f"{y:04d}-{mo:02d}-{d:02d} {h:02d}:{mi:02d}:{s:02d}",
        "epoch": int(datetime.datetime(y, mo, d, h, mi, s, tzinfo=datetime.timezone.utc).timestamp()),
        "tuning": tuning or None,
        "image_sha256": sha256(image),
        "config_sha256": sha256(kout / ".config"),
        "module_symvers_sha256": sha256(kout / "Module.symvers"),
        "compiler": compiler,
        "vermagic": f"{release} SMP preempt_rt mod_unload aarch64",
    }


def batches_for(image_sha):
    """System batches whose read-back boot partition carries this kernel Image."""
    found = []
    for record in sorted(BATCHES.glob("*/validation/readback.json")):
        batch = record.parent.parent.name
        if not re.fullmatch(r"\d{8}-\d{4}", batch):
            continue
        boot = json.loads(record.read_text()).get("boot_sha256", {})
        if boot.get("Image") == image_sha:
            found.append(batch)
    return found


def walk(base, top):
    """Files and symbolic links under base/top, as paths relative to base."""
    root = base / top
    if root.is_symlink() or root.is_file():
        return [Path(top)]
    entries = []
    for folder, dirs, files in os.walk(root):
        rel = Path(folder).relative_to(base)
        for name in dirs:
            if (Path(folder) / name).is_symlink():
                entries.append(rel / name)
        entries += [rel / name for name in files]
    return entries


def collect(ksrc, kout):
    """What the kernel's own header packaging (scripts/package/builddeb) ships, merged into one tree."""
    chosen = {}
    src = [Path("Makefile")] + [p.relative_to(ksrc) for p in sorted((ksrc / "arch/arm64").glob("Makefile*"))]
    for top in ("include", "scripts"):
        src += walk(ksrc, top)
    for folder, dirs, _ in os.walk(ksrc / "arch/arm64"):
        for name in dirs:
            if name in ("include", "scripts") and not (Path(folder) / name).is_symlink():
                src += walk(ksrc, (Path(folder) / name).relative_to(ksrc))
    for rel in src:
        chosen[rel] = ksrc / rel
    obj = [Path(".config"), Path("Module.symvers"), Path("scripts/module.lds")]
    for top in ("include/config", "include/generated", "arch/arm64/include/generated"):
        obj += walk(kout, top)
    for rel in obj:
        # Dependency records of the kernel's own build (auto.conf.cmd, .<target>.cmd) list
        # build-host paths; external module builds never read them.
        if rel == Path("include/config/auto.conf.cmd") or re.fullmatch(r"\..*\.(cmd|d|tmp)", rel.name):
            continue
        chosen[rel] = kout / rel
    return chosen


def stage(kit, ksrc, kout, ident, files):
    tree = kit / "kernel"
    present = {p.as_posix() for p in files}
    folders = {parent.as_posix() for p in files for parent in p.parents}
    skipped_links = []
    for rel, source in sorted(files.items()):
        target = tree / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        if source.is_symlink():
            # Keep links that stay inside the kit (e.g. dt-bindings aliases); drop the ones into
            # parts of the source tree the kit leaves out (scripts/dtc/include-prefixes/*).
            link = os.readlink(source)
            resolved = os.path.normpath((rel.parent / link).as_posix())
            if os.path.isabs(link) or (resolved not in present and resolved not in folders):
                skipped_links.append(rel.as_posix())
                continue
            os.symlink(link, target)
        else:
            shutil.copyfile(source, target)
            if source.stat().st_mode & 0o111:
                target.chmod(0o755)
    # Host programs that external module builds run. The kernel's own were linked against this
    # build host's C library (modpost needs GLIBC_2.38); static copies run on any x86-64 Linux.
    maps = [f"-ffile-prefix-map={ksrc}/=", f"-ffile-prefix-map={kout}/="]
    run(["gcc", *HOSTCFLAGS, *maps, "-static", "-s", "-o", tree / "scripts/basic/fixdep",
         ksrc / "scripts/basic/fixdep.c"])
    run(["gcc", *HOSTCFLAGS, *maps, "-I", kout / "scripts/mod", "-static", "-s", "-o", tree / "scripts/mod/modpost",
         *(ksrc / "scripts/mod" / f for f in ("modpost.c", "file2alias.c", "sumversion.c"))])
    write_kit_files(kit, ident)
    return skipped_links


BUILD_MODULE = r"""#!/usr/bin/env bash
# Build an external kernel module (driver) for the RK1 kernel of this kit:
#   ./build-module.sh MODULE_DIR [TARGET...]     TARGET defaults to modules; clean removes the output
# Load the RK1 SDK first (source <SDK>/environment-setup.sh), or set CROSS_COMPILE to the GCC
# the kernel was built with (KIT.json, "compiler"). The kit itself is only read.
set -euo pipefail
uts='@UTS@'
kit=$(cd -- "$(dirname -- "$0")" && pwd -P)
if [[ $# -lt 1 || $1 == -h || $1 == --help ]]; then sed -n 2,5p "$0"; exit 2; fi
[[ -d $1 ]] || { echo "not a directory: $1" >&2; exit 2; }
mod=$(cd -- "$1" && pwd -P)
shift
case "$kit$mod" in *[[:space:]]*) echo "the kit and module paths must not contain spaces" >&2; exit 2 ;; esac
[[ -f $mod/Kbuild || -f $mod/Makefile ]] || { echo "$mod needs a Kbuild or Makefile with obj-m := <name>.o" >&2; exit 2; }
: "${CROSS_COMPILE:?load the RK1 SDK first: source <SDK>/environment-setup.sh}"
want=$(sed -n 's/^CONFIG_CC_VERSION_TEXT="\(.*\)"$/\1/p' "$kit/kernel/.config")
have=$("${CROSS_COMPILE}gcc" --version 2>/dev/null | head -n 1 || true)
if [[ $have != "$want" ]]; then
    echo "compiler mismatch: the kernel was built with '$want', ${CROSS_COMPILE}gcc is '${have:-missing}'" >&2
    exit 1
fi
targets=("$@")
(( ${#targets[@]} )) || targets=(modules)
make -C "$kit/kernel" M="$mod" ARCH=arm64 CROSS_COMPILE="$CROSS_COMPILE" "${targets[@]}"
if [[ " ${targets[*]} " == *" modules "* ]]; then
    find "$mod" -name '*.ko' -newer "$kit/KIT.json" | sort | while read -r ko; do
        echo "built ${ko#"$mod"/}: load it only on a board where 'uname -v' prints: $uts"
    done
fi
"""

HELLO_C = r"""// SPDX-License-Identifier: GPL-2.0
// Smallest external module for RK1: logs the kernel it was loaded into.
#include <linux/init.h>
#include <linux/module.h>
#include <linux/utsname.h>

static int __init rk1_hello_init(void)
{
	pr_info("rk1_hello: loaded into %s %s\n", init_utsname()->release, init_utsname()->version);
	return 0;
}

static void __exit rk1_hello_exit(void)
{
	pr_info("rk1_hello: unloaded\n");
}

module_init(rk1_hello_init);
module_exit(rk1_hello_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RK1 module-build kit example");
"""

HELLO_MAKEFILE = """# make             build rk1_hello.ko with the kit this example came with (KIT=... for another one)
# make clean       remove the build output
KIT ?= $(abspath $(dir $(lastword $(MAKEFILE_LIST)))../..)
all:
\t$(KIT)/build-module.sh $(CURDIR)
clean:
\t$(KIT)/build-module.sh $(CURDIR) clean
.PHONY: all clean
"""


def kit_readme(ident, batches):
    name = ident["name"]
    used = "、".join(batches) if batches else "（交付目录中尚无使用此内核的批次）"
    return f"""# RK1 驱动模块编译包 {name}

**文档目的**　在 x86-64 Linux 电脑上为一个确定的 RK1 内核编译外部驱动模块（`.ko`），不需要内核源码树，也不需要重新编译内核。

**适用读者**　为 RK1 编写或移植内核驱动的开发人员。

**主要内容**　本包对应的内核、编译前提、编译方法、上板前的核对、包内文件。

## 1. 本包对应的内核

| 项目 | 值 |
|---|---|
| `uname -r` | `{ident['kernel_release']}` |
| `uname -v` | `{ident['uts_version']}` |
| 内核 `Image` 的 SHA-256 | `{ident['image_sha256']}` |
| 使用这个内核的系统批次 | {used} |
| 编译器 | `{ident['compiler']}` |
| 模块版本标识（vermagic） | `{ident['vermagic']}` |

所有 RK1 内核的 `uname -r` 都是 `{ident['kernel_release']}`，模块版本标识也相同，所以内核不会拒绝为另一个内核编译的模块；而不同内核的数据结构布局可能不同，装错会破坏内存。装载前一定按第 4 节核对 `uname -v`。

## 2. 编译前提

- x86-64 Linux 电脑，有 bash 和 GNU make。包里的 `fixdep`、`modpost` 是静态链接的，与电脑上的 C 库版本无关。
- RK1 SDK（`rk1-sdk-20261128-0245`）中的交叉编译器：`source <SDK>/environment-setup.sh` 之后，`CROSS_COMPILE` 为 `aarch64-openeuler-linux-gnu-`。编译器必须与内核相同（上表），`build-module.sh` 会先核对。
- 编译包和驱动源码放在不含空格的路径下，内核的构建脚本会按空格拆分路径。

## 3. 编译

```bash
tar -xJf {name}.tar.xz
source ~/rk1-sdk-20261128-0245-linux-x86_64/environment-setup.sh
cp -r {name}/example/rk1_hello ~/rk1_hello
{name}/build-module.sh ~/rk1_hello          # 得到 ~/rk1_hello/rk1_hello.ko
{name}/build-module.sh ~/rk1_hello clean    # 清除编译产物
```

驱动目录中要有 `Kbuild` 或 `Makefile`，写明 `obj-m := 模块名.o`（多个源文件时再写 `模块名-y := a.o b.o`）。`build-module.sh` 核对编译器后执行下面的命令，也可以直接使用：

```bash
make -C {name}/kernel M=$HOME/rk1_hello ARCH=arm64 CROSS_COMPILE=$CROSS_COMPILE modules
```

`kernel/` 目录只被读取，编译产物都写在驱动目录中，同一个编译包可供多人、多个驱动共用。

## 4. 上板

```bash
uname -v                 # 必须与第 1 节的 uname -v 完全相同
insmod rk1_hello.ko
dmesg | tail -n 1        # rk1_hello: loaded into {ident['kernel_release']} {ident['uts_version']}
rmmod rk1_hello
```

重新烧写会替换根分区，驱动文件请存放在 `/data`。换成另一个内核（`uname -v` 不同）的镜像后，用该内核的编译包重新编译驱动。

## 5. 包内文件

| 路径 | 内容 |
|---|---|
| `kernel/` | 已配置、已准备好的内核树：`.config`、`Module.symvers`、内核头文件、生成的头文件、模块链接脚本 `scripts/module.lds`、kbuild 脚本，以及静态链接的 `scripts/basic/fixdep` 和 `scripts/mod/modpost` |
| `build-module.sh` | 编译脚本：核对编译器和路径后调用 kbuild |
| `example/rk1_hello/` | 最小示例模块，装载时在内核日志中写出所在内核的版本 |
| `KIT.json` | 本包对应的内核标识和摘要 |
"""


def write_kit_files(kit, ident):
    (kit / "README.md").write_text(kit_readme(ident, ident["batches"]), encoding="utf-8")
    info = {k: v for k, v in ident.items() if k not in ("name", "epoch")}
    (kit / "KIT.json").write_text(json.dumps({"kit": ident["name"], **info}, indent=2, ensure_ascii=False) + "\n",
                                  encoding="utf-8")
    script = kit / "build-module.sh"
    script.write_text(BUILD_MODULE.replace("@UTS@", ident["uts_version"]))
    script.chmod(0o755)
    hello = kit / "example/rk1_hello"
    hello.mkdir(parents=True)
    (hello / "rk1_hello.c").write_text(HELLO_C)
    (hello / "Kbuild").write_text("obj-m := rk1_hello.o\n")
    (hello / "Makefile").write_text(HELLO_MAKEFILE)


def pack(kit, out, epoch):
    """Reproducible tar.xz: sorted entries, fixed time, owner 0, normalised permissions."""
    entries = sorted([Path(".")] + [p.relative_to(kit) for p in kit.rglob("*")], key=lambda p: p.as_posix())
    with tarfile.open(out, "w:xz", preset=6, format=tarfile.PAX_FORMAT) as tar:
        for rel in entries:
            path = kit / rel
            info = tarfile.TarInfo(kit.name if rel == Path(".") else f"{kit.name}/{rel.as_posix()}")
            info.mtime, info.uid, info.gid, info.uname, info.gname = epoch, 0, 0, "", ""
            st = path.lstat()
            if stat.S_ISLNK(st.st_mode):
                info.type, info.linkname, info.mode = tarfile.SYMTYPE, os.readlink(path), 0o777
                tar.addfile(info)
            elif stat.S_ISDIR(st.st_mode):
                info.type, info.mode = tarfile.DIRTYPE, 0o755
                tar.addfile(info)
            else:
                info.size, info.mode = st.st_size, 0o755 if st.st_mode & 0o111 else 0o644
                with open(path, "rb") as f:
                    tar.addfile(info, f)
    return len(entries)


def leaks(kit):
    """Paths of the build host must not end up in a deliverable."""
    needles = {str(REPO).encode(), str(Path.home()).encode()}
    hits = []
    for path in kit.rglob("*"):
        if path.is_file() and not path.is_symlink():
            data = path.read_bytes()
            if any(n in data for n in needles):
                hits.append(str(path.relative_to(kit)))
    return hits


def modinfo(cross, ko, scratch):
    raw = scratch / (ko.name + ".modinfo")
    run([cross + "objcopy", "-O", "binary", "--only-section=.modinfo", ko, raw])
    info = {}
    for item in raw.read_bytes().split(b"\0"):
        if b"=" in item:
            key, value = item.decode().split("=", 1)
            info.setdefault(key, value)
    return info


def stripped(cross, ko, out):
    run([cross + "strip", "--strip-debug", "-o", out, ko])
    return sha256(out)


def validate(tar_path, ident, ksrc, kout, cross, scratch):
    """Unpack the kit read-only, build the example and the RTBench module with it and in the full tree."""
    result = {"kit": ident["name"], "uts_version": ident["uts_version"]}
    unpacked = scratch / "unpacked"
    unpacked.mkdir()
    with tarfile.open(tar_path) as tar:
        tar.extractall(unpacked, filter="tar")
    kit = unpacked / ident["name"]
    for p in [kit, *kit.rglob("*")]:
        if not p.is_symlink():
            p.chmod(p.stat().st_mode & ~0o222)
    try:
        env = dict(os.environ, CROSS_COMPILE=cross)
        for tool in ("scripts/basic/fixdep", "scripts/mod/modpost"):
            dyn = run(["readelf", "-d", kit / "kernel" / tool])
            if "NEEDED" in dyn or "INTERP" in run(["readelf", "-l", kit / "kernel" / tool]):
                sys.exit(f"{tool} is not statically linked")
        result["host_tools_static"] = True
        cases = [("rk1_hello", kit / "example/rk1_hello")]
        bundle_sha = None
        manifest = RTBENCH / "desktop/board-bundle/manifest.json"
        if manifest.is_file():
            data = json.loads(manifest.read_text())
            for m in data["modules"]:
                if m["kernel_uts_version"] == ident["uts_version"]:
                    bundle_sha = data["files"][m["file"]]
                    result["rtbench_bundle"] = {"tool_version": data["tool_version"], "file": m["file"],
                                                "sha256": bundle_sha}
        cases.append(("rk1_rtbench", RTBENCH / "board/kmod"))
        for name, source in cases:
            built = {}
            for how in ("kit", "full_tree"):
                moddir = scratch / f"{name}-{how}" / source.name
                shutil.copytree(source, moddir)
                if name == "rk1_rtbench":  # same layout as tools/rk1-rtbench/board/build.sh: kmod/ + ../rtbench_abi.h
                    shutil.copyfile(RTBENCH / "board/rtbench_abi.h", moddir.parent / "rtbench_abi.h")
                for p in [moddir, *moddir.rglob("*")]:  # the copy of a read-only kit is the user's own
                    p.chmod(p.stat().st_mode | 0o200)
                if how == "kit":
                    log = run(["bash", kit / "build-module.sh", moddir], env=env)
                else:
                    log = run(["make", "-s", "-C", ksrc, f"O={kout}", f"M={moddir}", "ARCH=arm64",
                               f"CROSS_COMPILE={cross}", "modules"], env=env)
                ko = moddir / f"{name}.ko"
                info = modinfo(cross, ko, scratch)
                if info.get("vermagic", "").strip() != ident["vermagic"] or info.get("name") != name:
                    sys.exit(f"{name} built with the {how}: unexpected modinfo {info}")
                built[how] = stripped(cross, ko, scratch / f"{name}-{how}.ko")
                if how == "kit":
                    if ident["uts_version"] not in log:
                        sys.exit("build-module.sh did not report the kernel identity")
            case = {"vermagic": ident["vermagic"], "kit_sha256": built["kit"], "full_tree_sha256": built["full_tree"],
                    "kit_equals_full_tree": built["kit"] == built["full_tree"]}
            if name == "rk1_rtbench" and bundle_sha:
                # Extra evidence: the module the RTBench bundle ships (and loads) for this kernel.
                case["equals_rtbench_bundle"] = built["kit"] == bundle_sha
            if not case["kit_equals_full_tree"]:
                sys.exit(f"{name}: the kit does not reproduce the full-tree module: {case}")
            result[name] = case
        # Every file and folder of the kit was read-only during the builds, so they wrote nothing into it.
        result["kit_read_only_during_builds"] = True
        return result
    finally:
        for p in [kit, *kit.rglob("*")]:
            if not p.is_symlink():
                p.chmod(p.stat().st_mode | 0o200)


def folder_readme(folder, kits):
    rows = "\n".join(
        f"| `{k['file']}` | `{k['uts_version']}` | {'、'.join(k['batches']) or '—'} |" for k in kits)
    checks = "\n".join(
        f"| `{k['kit']}` | {'通过' if k['validation']['rk1_hello']['kit_equals_full_tree'] else '未通过'} | "
        + ("与测试台 " + k['validation']['rtbench_bundle']['tool_version'] + " 随附的 `"
           + k['validation']['rtbench_bundle']['file'] + "` 逐字节相同"
           if k['validation']['rk1_rtbench'].get('equals_rtbench_bundle') else "与完整内核树中编译的结果逐字节相同")
        + " |" for k in kits)
    first = kits[0]["kit"]
    return f"""# RK1 驱动模块编译包（{folder}）

**文档目的**　为 RK1 的内核提供驱动模块编译包：在 x86-64 Linux 电脑上编译外部驱动（`.ko`），不需要内核源码树，也不必重新编译内核。

**适用读者**　编写或移植 RK1 内核驱动的开发人员。

**主要内容**　按板上的内核选包、编译、上板前的核对、包内文件、已做的检查。

## 1. 按板上的内核选包

在板上运行 `uname -v`，选 `uname -v` 完全相同的一个包：

| 编译包 | `uname -v` | 使用这个内核的系统批次 |
|---|---|---|
{rows}

所有 RK1 内核的 `uname -r` 都是 `5.10.0-rk1-rt62`，模块版本标识（vermagic）也相同，内核不会拒绝为另一个内核编译的模块；而不同内核的数据结构布局可能不同，装错会破坏内存。所以按 `uname -v` 选包，装载前再核对一次。

## 2. 编译

需要 x86-64 Linux、bash、GNU make 和 RK1 SDK（`rk1-sdk-20261128-0245`）中的交叉编译器。包内的 `fixdep`、`modpost` 为静态链接，不依赖电脑上的 C 库版本。编译包和驱动源码放在不含空格的路径下。

```bash
tar -xJf {first}.tar.xz
source ~/rk1-sdk-20261128-0245-linux-x86_64/environment-setup.sh
cp -r {first}/example/rk1_hello ~/rk1_hello
{first}/build-module.sh ~/rk1_hello          # 得到 ~/rk1_hello/rk1_hello.ko
```

驱动目录中要有 `Kbuild` 或 `Makefile`，写明 `obj-m := 模块名.o`。`build-module.sh` 先核对编译器与内核所用的是否相同，再执行 `make -C <编译包>/kernel M=<驱动目录> ARCH=arm64 CROSS_COMPILE=$CROSS_COMPILE modules`；编译包只被读取，产物都写在驱动目录中。详细说明见各包内的 `README.md`。

## 3. 上板

```bash
uname -v             # 与所用编译包的 uname -v 完全相同
insmod rk1_hello.ko
dmesg | tail -n 1    # rk1_hello: loaded into 5.10.0-rk1-rt62 <uname -v>
rmmod rk1_hello
```

重新烧写会替换根分区，驱动文件请存放在 `/data`。

## 4. 包内文件

| 路径 | 内容 |
|---|---|
| `kernel/` | 已配置、已准备好的内核树：`.config`、`Module.symvers`、内核头文件、生成的头文件、模块链接脚本、kbuild 脚本，以及静态链接的 `fixdep`、`modpost` |
| `build-module.sh` | 编译脚本，先核对编译器和路径 |
| `example/rk1_hello/` | 最小示例模块 |
| `README.md`、`KIT.json` | 使用说明；对应的内核标识和摘要 |

本目录的 `kits.json` 列出每个包对应的内核标识、内核 `Image` 摘要和使用它的系统批次，`SHA256SUMS` 为全部文件的校验值。

## 5. 已做的检查

每个包解开后设为只读，用与内核相同的编译器（`{kits[0]['compiler']}`，RK1 SDK 中的就是这一版）分别编译示例模块 `rk1_hello` 和实时性测试台的测量模块 `rk1_rtbench`，再在原来的完整内核构建树中编译同样的源码，去掉调试信息后比较：

| 编译包 | `rk1_hello` 与完整内核树的结果 | `rk1_rtbench` |
|---|---|---|
{checks}

两种模块的 vermagic 都是 `5.10.0-rk1-rt62 SMP preempt_rt mod_unload aarch64`；编译过程没有改动包内任何文件；`fixdep`、`modpost` 为静态链接；包内不含构建电脑的路径。记录见 `validation/`。
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out_dir", type=Path)
    parser.add_argument("trees", nargs="+", type=Path, help="KSRC KOUT pairs")
    args = parser.parse_args()
    if len(args.trees) % 2:
        parser.error("kernel trees come in KSRC KOUT pairs")
    out = args.out_dir.resolve()
    if out.exists():
        sys.exit(f"output folder exists (published outputs are never overwritten): {out}")
    cross = os.environ.get("CROSS_COMPILE")
    if not cross:
        sys.exit("set CROSS_COMPILE (source the RK1 SDK's environment-setup.sh)")
    have = run([cross + "gcc", "--version"]).splitlines()[0]
    pairs = [(args.trees[i].resolve(), args.trees[i + 1].resolve()) for i in range(0, len(args.trees), 2)]
    idents = []
    for ksrc, kout in pairs:
        ident = identity(ksrc, kout)
        if ident["compiler"] != have:
            sys.exit(f"{kout}: built with '{ident['compiler']}', but {cross}gcc is '{have}'")
        if any(i["name"] == ident["name"] for i, _, _ in idents):
            sys.exit(f"two kernels give the kit name {ident['name']}")
        ident["batches"] = batches_for(ident["image_sha256"])
        idents.append((ident, ksrc, kout))
    work = Path(tempfile.mkdtemp(prefix="rk1-modkit-"))
    try:
        partial = out.with_name(out.name + ".partial")
        if partial.exists():
            shutil.rmtree(partial)
        (partial / "validation").mkdir(parents=True)
        kits = []
        for ident, ksrc, kout in idents:
            print(f"== {ident['name']}  ({ident['uts_version']})", flush=True)
            kit = work / ident["name"]
            kit.mkdir()
            files = collect(ksrc, kout)
            skipped = stage(kit, ksrc, kout, ident, files)
            leaked = leaks(kit)
            if leaked:
                sys.exit(f"build-host paths found in {leaked[:5]}")
            tar_path = partial / (ident["name"] + ".tar.xz")
            entries = pack(kit, tar_path, ident["epoch"])
            scratch = work / (ident["name"] + ".test")
            scratch.mkdir()
            check = validate(tar_path, ident, ksrc, kout, cross, scratch)
            check.update(entries=entries, skipped_symlinks=skipped, build_host_paths=leaked,
                         compiler=have, tested_utc=datetime.datetime.now(datetime.timezone.utc)
                         .strftime("%Y-%m-%dT%H:%M:%SZ"))
            (partial / "validation" / (ident["name"] + ".json")).write_text(json.dumps(check, indent=2) + "\n")
            kits.append({"file": tar_path.name, "kit": ident["name"], "sha256": sha256(tar_path),
                         "bytes": tar_path.stat().st_size,
                         **{k: v for k, v in ident.items() if k not in ("name", "epoch")}, "validation": check})
            print(f"   {tar_path.name}: {tar_path.stat().st_size:,} bytes, {entries} entries; "
                  f"rk1_hello and rk1_rtbench reproduced", flush=True)
        (partial / "kits.json").write_text(json.dumps(
            [{k: v for k, v in kit.items() if k != "validation"} for kit in kits], indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8")
        (partial / "README.md").write_text(folder_readme(out.name, kits), encoding="utf-8")
        names = sorted(p.relative_to(partial).as_posix() for p in partial.rglob("*") if p.is_file())
        (partial / "SHA256SUMS").write_text("".join(f"{sha256(partial / n)}  {n}\n" for n in names))
        partial.rename(out)
        print(f"kits in {out}")
    finally:
        for p in work.rglob("*"):
            if not p.is_symlink():
                p.chmod(p.stat().st_mode | 0o200)
        shutil.rmtree(work)


if __name__ == "__main__":
    main()
