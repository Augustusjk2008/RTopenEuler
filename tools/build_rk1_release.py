#!/usr/bin/env python3
"""Assemble the files of a GitHub release of the RK1 system (deliverables/irtos-<version>/):

  python3 tools/build_rk1_release.py irtos-1.2 [OUT_DIR]

OUT_DIR (default deliverables/<release>) must not exist: a published folder is never written again.
For the release named in RELEASES this
  - hard-links the published files, each checked against the checksum list of the folder it comes from;
  - copies the listed documents under their release names;
  - packs the kernel source of the image batch, linux-<kernel release>-<batch>-src.tar.xz: the BSP base commit with
    the patches of the batch applied, and RK1/ with the build records of the batch. The device tree built from the
    packed archive with the host compiler must be the one of the batch;
  - writes SHA256SUMS.
The release notes (RELEASE-NOTES.md) are written by hand into the folder afterwards; they are not in SHA256SUMS.

Reproducible: the same inputs give the same bytes (tar 1.35, xz 5.4.5). The kernel step needs about 3 GB of disk
below tmp/ and 2.5 GB of memory (xz -9 with two threads; the output does not depend on the number of threads as
long as there are at least two) and takes about ten minutes. JOBS (default 3) is the make -j of the device tree.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from datetime import datetime, timezone
from pathlib import Path
from zoneinfo import ZoneInfo

REPO = Path(__file__).resolve().parents[1]
DELIVERABLES = REPO / "deliverables"
BATCHES = DELIVERABLES / "rk1-oe2203sp3-rt62"
KERNEL_GIT = REPO / "openEuler-RK3588-kernel"
XZ = ["xz", "-9", "-T2"]

# "files": (folder below deliverables/, file name). "documents": (path in the repository, or package.zip!member, release
# name, the version its title must end with). "kernel_source": the image batch whose kernel/ folder describes the kernel.
# The framework document comes out of the topic library package of the release: docs/ already holds a later version.
TOPIC_V40 = ("deliverables/rk1-oe2203sp3-rt62/20261222-0355-topic2/mbddf-topic-1.0.1.zip!"
             "mbddf-topic-1.0.1/docs/mbddf-topic-framework.md")
RELEASES = {
    # irtos-1.2 also holds rtbench-report-20261223-201329.html (board test), added by hand with its SHA256SUMS line.
    "irtos-1.2": {
        "kernel_source": "20261222-0355",
        "files": [
            ("rk1-oe2203sp3-rt62/20261222-0355", "rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-win1", "RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip"),
            ("rk1-oe2203-k510-windows-v2", "rk1-sysroot-oe2203sp3-k5.10.zip"),
            ("rk1-oe2203-k510-windows-v2", "rk1-app-template.zip"),
            ("rk1-oe2203-k510-windows-fulltpl2", "rk1-app-template-full.zip"),
            ("rk1-oe2203sp3-rt62/20261128-0245-sdk2", "rk1-sdk-20261128-0245-linux-x86_64.tar.xz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-modkit1", "rk1-module-kit-5.10.0-rk1-rt62-20261218-0335.tar.xz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-mbddf1", "mb_ddf-1.2.0-rk1-aarch64.tar.gz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-mbddf1", "MB_DDF-1.2.0-UserGuide.docx"),
            ("rk1-oe2203sp3-rt62/20261222-0355-topic2", "mbddf-topic-1.0.1.zip"),
            ("rk1-oe2203sp3-rt62/20261218-2036-rtbench1", "RK1-RTBench-1.5.0.zip"),
        ],
        "documents": [(TOPIC_V40, "MB_DDF-Topic-Framework-V4.0.md", "V4.0")],
    },
    # A pre-release: published with gh release create --prerelease; irtos-1.2 stays the current release.
    "irtos-1.2.1-beta": {
        "kernel_source": "20261225-2000",
        "files": [
            ("rk1-oe2203sp3-rt62/20261225-2000", "rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz"),
            ("rk1-oe2203sp3-rt62/20261225-2000-win1", "RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip"),
            ("rk1-oe2203sp3-rt62/20261225-2000-win2", "rk1-sysroot-oe2203sp3-k5.10.zip"),
            ("rk1-oe2203sp3-rt62/20261225-2000-win2", "rk1-app-template.zip"),
            ("rk1-oe2203sp3-rt62/20261225-2000-win2", "rk1-app-template-full.zip"),
            ("rk1-oe2203sp3-rt62/20261128-0245-sdk2", "rk1-sdk-20261128-0245-linux-x86_64.tar.xz"),
            ("rk1-oe2203sp3-rt62/20261225-2000-modkit1", "rk1-module-kit-5.10.0-rk1-rt62-20261225-0700-o2-jump-label.tar.xz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-mbddf1", "mb_ddf-1.2.0-rk1-aarch64.tar.gz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-mbddf1", "MB_DDF-1.2.0-UserGuide.docx"),
            ("rk1-oe2203sp3-rt62/20261222-0355-topic2", "mbddf-topic-1.0.1.zip"),
            ("rk1-oe2203sp3-rt62/20261225-2000-rtbench1", "RK1-RTBench-1.5.1.zip"),
        ],
        "documents": [(TOPIC_V40, "MB_DDF-Topic-Framework-V4.0.md", "V4.0")],
    },
    # A pre-release: the system of irtos-1.2.1-beta with the health service. To be assembled after the board tests of
    # section 3 of the batch README.
    "irtos-1.2.2-beta": {
        "kernel_source": "20261228-1644",
        "files": [
            ("rk1-oe2203sp3-rt62/20261228-1644", "rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz"),
            ("rk1-oe2203sp3-rt62/20261228-1644-win1", "RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip"),
            ("rk1-oe2203sp3-rt62/20261228-1644-win2", "rk1-sysroot-oe2203sp3-k5.10.zip"),
            ("rk1-oe2203sp3-rt62/20261228-1644-win2", "rk1-app-template.zip"),
            ("rk1-oe2203sp3-rt62/20261228-1644-win2", "rk1-app-template-full.zip"),
            ("rk1-oe2203sp3-rt62/20261228-1644-sdk1", "rk1-sdk-20261228-1644-linux-x86_64.tar.xz"),
            ("rk1-oe2203sp3-rt62/20261225-2000-modkit1", "rk1-module-kit-5.10.0-rk1-rt62-20261225-0700-o2-jump-label.tar.xz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-mbddf1", "mb_ddf-1.2.0-rk1-aarch64.tar.gz"),
            ("rk1-oe2203sp3-rt62/20261222-0355-mbddf1", "MB_DDF-1.2.0-UserGuide.docx"),
            ("rk1-oe2203sp3-rt62/20261222-0355-topic2", "mbddf-topic-1.0.1.zip"),
            ("rk1-oe2203sp3-rt62/20261225-2000-rtbench1", "RK1-RTBench-1.5.1.zip"),
            ("rk1-oe2203sp3-rt62/20261228-1644-uavhealth1", "rk1-uav-health-0.2.1-rk1-aarch64.tar.gz"),
        ],
        "documents": [(TOPIC_V40, "MB_DDF-Topic-Framework-V4.0.md", "V4.0")],
    },
}


def require(ok, message):
    if not ok:
        sys.exit(f"build_rk1_release.py: {message}")


def run(*command, **options):
    return subprocess.run([str(c) for c in command], check=True, **options)


def sha256(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def listed_sha256(folder, name):
    """The SHA-256 that the folder's own checksum list gives for the file."""
    for listing in ("SHA256SUMS", "SHA256SUMS.txt", name + ".sha256"):
        if (folder / listing).is_file():
            for line in (folder / listing).read_text().splitlines():
                match = re.fullmatch(r"([0-9a-f]{64}) [ *](.+)", line)
                if match and match[2] == name:
                    return match[1]
    sys.exit(f"build_rk1_release.py: no checksum of {name} in {folder}")


# ---- kernel source -------------------------------------------------------------------------------------------------

README = """\
RK1 智能实时操作系统 {batch} 的内核源码

本目录之外的部分是打完补丁的完整内核源码：
  底本   openEuler rockchip-kernel，分支 openEuler-22.03-LTS-RK3588，提交 {base}
         （https://atomgit.com/openeuler/rockchip-kernel ，镜像 https://gitee.com/openeuler/rockchip-kernel）
  补丁   patches/{first}–{last}，按文件名顺序已全部打上
本目录（RK1/）是构建记录，不参与编译：
  config        本批内核的 .config
  rt.fragment   在 openeuler_rk3588_defconfig 上合并的配置片段
{tuning}  rebuild.sh    项目内的完整编译脚本（需要 git 仓库形式的底本，见脚本）
  KERNELRELEASE {release}；内核版本串 {uts}
  SHA256SUMS    DTB、config、补丁等的 SHA-256；{compare} 为与 {compared} 的比对

只编译设备树（任意主机 gcc 即可）：
  mkdir out && cp RK1/config out/.config
  make O=out ARCH=arm64 CROSS_COMPILE= olddefconfig
  make O=out ARCH=arm64 CROSS_COMPILE= rockchip/{dtb}
  结果应与 RK1/SHA256SUMS 中的 {dtb} 一致。
编译外部驱动不需要本源码，用与镜像配套的驱动模块编译包（rk1-module-kit-{release}-{kit}）。
重新编译整个内核需要 aarch64 交叉编译器，并设置 KBUILD_BUILD_TIMESTAMP='{stamp}'、
{version}KBUILD_BUILD_USER=rk1、KBUILD_BUILD_HOST=builder（见 rebuild.sh），内核版本串才与本批镜像相同。
"""


def batch_time(batch):
    """A batch ID is its New Zealand time; files in the archive carry that moment."""
    local = datetime.strptime(batch, "%Y%m%d-%H%M").replace(tzinfo=ZoneInfo("Pacific/Auckland"))
    return local.astimezone(timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")


def kernel_facts(batch):
    kernel = BATCHES / batch / "kernel"
    rebuild = (kernel / "rebuild.sh").read_text()
    base = re.search(r"^base=([0-9a-f]{40})$", rebuild, re.M)
    stamp = re.search(r"KBUILD_BUILD_TIMESTAMP='(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d UTC)'", rebuild)
    require(base and stamp, f"{kernel}/rebuild.sh: no base commit or build timestamp")
    patches = sorted((kernel / "patches").glob("*.patch"))
    require(patches and [p.name[:4] for p in patches] == [f"{n:04d}" for n in range(1, len(patches) + 1)],
            f"{kernel}/patches are not numbered 0001, 0002, ...")
    # The tuning options of the batch are in uname -v and in the name of its module-build kit, as in rebuild.sh.
    tuning = []
    if (kernel / "TUNING").is_file():
        for line in (kernel / "TUNING").read_text().splitlines():
            tuning += [] if line.startswith("#") else line.split()
    for option in tuning:
        require((kernel / "tuning" / f"{option}.cfg").is_file(), f"{kernel}/tuning/{option}.cfg is missing")
    version = "+".join(["1", *tuning])
    dtbs = [p.name for p in kernel.glob("*.dtb")]
    require(len(dtbs) == 1, f"{kernel} must hold one device tree")
    compared = re.match(r"# Kernel outputs compared with (\d{8}-\d{4})\b", (kernel / "compare.tsv").read_text())
    require(compared, f"{kernel}/compare.tsv does not name the batch it compares with")
    return {
        "batch": batch, "kernel": kernel, "base": base[1], "stamp": stamp[1], "patches": patches, "dtb": dtbs[0],
        "release": (kernel / "KERNELRELEASE").read_text().strip(), "uts": f"#{version} SMP PREEMPT_RT {stamp[1]}",
        "kit": "-".join([datetime.strptime(stamp[1], "%Y-%m-%d %H:%M:%S UTC").strftime("%Y%m%d-%H%M"), *tuning]),
        "tuning": tuning, "version": f"KBUILD_BUILD_VERSION='{version}'、" if tuning else "",
        "compared": compared[1], "dtb_sha256": listed_sha256(kernel, dtbs[0]),
    }


def kernel_tree(facts, top):
    """The patched kernel tree with RK1/ in the new folder top."""
    kernel = facts["kernel"]
    os.umask(0o002)   # files 0664, folders and programs 0775, as git writes them in a work tree
    top.mkdir()
    archive = subprocess.Popen(["git", "-C", str(KERNEL_GIT), "archive", "--format=tar", facts["base"]],
                               stdout=subprocess.PIPE)
    run("tar", "-x", "-C", top, stdin=archive.stdout)
    require(archive.wait() == 0, "git archive of the base commit failed")
    # top is below this repository: without the ceiling, git apply would take the patch paths as paths of this
    # repository and skip them without an error. The reverse check proves that each patch is really in the tree.
    env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(top.parent))
    for patch in facts["patches"]:
        run("git", "apply", "--whitespace=nowarn", patch, cwd=top, env=env)
        run("git", "apply", "--check", "--reverse", "--whitespace=nowarn", patch, cwd=top, env=env)
    require(not (top / ".git").exists() and not (top / "RK1").exists(), "unexpected .git or RK1 in the kernel tree")
    records = top / "RK1"
    names = []
    for path in sorted(kernel.rglob("*")):
        rel = path.relative_to(kernel)
        if path.is_dir() or rel.parts[0] == "logs" or path.suffix == ".dtb":
            continue
        (records / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, records / rel)
        names.append(rel.as_posix())
    diffs = [n for n in names if re.fullmatch(r"[a-z]+-diff-\d{8}-\d{4}\.txt", n)]
    chosen = f"本批选用 {'、'.join(facts['tuning'])}" if facts["tuning"] else "本批没有选用（TUNING 为空）"
    tuning = f"  TUNING、tuning/  可选的调优配置片段；{chosen}\n" if "TUNING" in names else ""
    (records / "README.txt").write_text(README.format(
        first=facts["patches"][0].name[:4], last=facts["patches"][-1].name[:4], tuning=tuning,
        compare="、".join(["compare.tsv"] + diffs), **{k: facts[k] for k in
                                                     ("batch", "base", "release", "uts", "compared", "dtb", "kit", "stamp", "version")}),
        encoding="utf-8")
    for path in [records, *records.rglob("*")]:
        path.chmod(0o775 if path.is_dir() or path.name == "rebuild.sh" else 0o664)


def tar_command(folder, name, mtime):
    """tar that writes the folder to its output the same way every time."""
    return ["tar", "-C", str(folder), "--sort=name", "--owner=0", "--group=0", "--numeric-owner", f"--mtime={mtime}",
            "--format=gnu", "-cf", "-", name]


def pack(top, archive, mtime):
    env = dict(os.environ, LC_ALL="C")
    with open(archive, "wb") as out:
        tar = subprocess.Popen(tar_command(top.parent, top.name, mtime), stdout=subprocess.PIPE, env=env)
        run(*XZ, "-c", stdin=tar.stdout, stdout=out, env=env)
        require(tar.wait() == 0, "tar failed")


def check_device_tree(facts, archive, folder):
    """Unpack the archive and follow its RK1/README.txt: the device tree must be the one of the batch."""
    folder.mkdir()
    run("tar", "-C", folder, "-xJf", archive)
    top = folder / f"linux-{facts['release']}"
    for record in ("SHA256SUMS", "README.txt", "config"):
        require((top / "RK1" / record).is_file(), f"RK1/{record} is not in the archive")
    (top / "out").mkdir()
    shutil.copyfile(top / "RK1/config", top / "out/.config")
    env = {"PATH": os.environ["PATH"], "HOME": os.environ.get("HOME", "/"), "LC_ALL": "C"}
    make = ["make", "-C", top, "O=out", "ARCH=arm64", "CROSS_COMPILE="]
    with open(folder / "dtb-build.log", "wb") as log:
        for goal in (["olddefconfig"], [f"-j{int(os.environ.get('JOBS', '3'))}", f"rockchip/{facts['dtb']}"]):
            done = subprocess.run([str(c) for c in make + goal], env=env, stdout=log, stderr=subprocess.STDOUT)
            require(done.returncode == 0, f"make {goal[-1]} failed, see {folder}/dtb-build.log")
    built = sha256(top / "out/arch/arm64/boot/dts/rockchip" / facts["dtb"])
    require(built == facts["dtb_sha256"], f"the device tree built from the archive is {built}, "
                                          f"the batch has {facts['dtb_sha256']}")
    return built


def kernel_source(batch, stage, work):
    facts = kernel_facts(batch)
    archive = stage / f"linux-{facts['release']}-{batch}-src.tar.xz"
    print(f"kernel source: base {facts['base'][:8]} + {len(facts['patches'])} patches -> {archive.name}", flush=True)
    top = work / f"linux-{facts['release']}"
    kernel_tree(facts, top)
    pack(top, archive, batch_time(batch))
    shutil.rmtree(top)
    built = check_device_tree(facts, archive, work / "check")
    print(f"    {facts['dtb']} built from the archive: {built} (as in the batch)", flush=True)
    return archive


def document(path, version):
    """The bytes of a document, whose title must name the version."""
    package, _, member = path.partition("!")
    if member:
        with zipfile.ZipFile(REPO / package) as archive:
            content = archive.read(member)
    else:
        content = (REPO / path).read_bytes()
    title = content.decode("utf-8").split("\n", 1)[0]
    require(title.startswith("# ") and title.endswith(" " + version), f"{path} is not {version}: {title}")
    return content


# ---- the release folder ----------------------------------------------------------------------------------------------

def main():
    require(len(sys.argv) in (2, 3) and sys.argv[1] in RELEASES,
            f"usage: build_rk1_release.py RELEASE [OUT_DIR]   (releases: {', '.join(RELEASES)})")
    name, release = sys.argv[1], RELEASES[sys.argv[1]]
    out = Path(sys.argv[2]).resolve() if len(sys.argv) == 3 else DELIVERABLES / name
    stage = out.parent / f".{out.name}.partial"
    require(not out.exists() and not stage.exists(), f"{out} or {stage} exists: a release folder is never rebuilt")

    files = []   # (source, release name, checksum expected), or (content, release name, None) for a document
    for folder, file in release["files"]:
        source = DELIVERABLES / folder / file
        require(source.is_file(), f"missing: {source}")
        files.append((source, file, listed_sha256(source.parent, file)))
    for path, file, version in release["documents"]:
        files.append((document(path, version), file, None))
    names = [file for _, file, _ in files]
    require(len(set(names)) == len(names), "two files of the release have the same name")

    stage.mkdir(parents=True)
    work = Path(tempfile.mkdtemp(prefix=f"release-{name}-", dir=REPO / "tmp"))
    try:
        sums = {}
        for source, file, expected in files:
            if expected is None:
                (stage / file).write_bytes(source)   # the content of a document
            else:
                os.link(source, stage / file)
            sums[file] = sha256(stage / file)
            require(expected in (None, sums[file]), f"{source} is not the file of its checksum list")
        archive = kernel_source(release["kernel_source"], stage, work)
        sums[archive.name] = sha256(archive)
        with open(stage / "SHA256SUMS", "w") as listing:
            for file in sorted(sums, key=lambda n: (n.lower(), n)):
                listing.write(f"{sums[file]}  {file}\n")
        os.rename(stage, out)
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)
        raise
    finally:
        shutil.rmtree(work, ignore_errors=True)
    for file in sorted(sums, key=lambda n: (n.lower(), n)):
        print(f"{(out / file).stat().st_size:>12,}  {sums[file][:16]}  {file}")
    print(f"{out}: {len(sums)} files and SHA256SUMS. Write RELEASE-NOTES.md there.")


if __name__ == "__main__":
    main()
