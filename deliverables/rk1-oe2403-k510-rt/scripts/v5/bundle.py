"""Export pinned RTBench sources or package the desktop with binaries from the V5 rootfs."""
import hashlib
import json
from pathlib import Path
import re
import subprocess as sp
import sys
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

from check import RELEASE, MODULE, check, ext

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
LOCK = HERE.parents[1] / "yocto/sources-v5.lock"
PIN = next(line.split()[2] for line in LOCK.read_text().splitlines() if line.startswith("rtbench "))
PREFIX = "tools/rk1-rtbench/"
DESKTOP = PREFIX + "desktop/"


def git(*args):
    return sp.check_output(["git", "-C", REPO, *args])


def guarded_job(src):
    # Keep the upstream standard plan intact. Refuse fallback or writes to root.
    before = b"test -d /data && echo DATA_OK"
    after = b"/usr/libexec/rk1-data-ready && echo DATA_OK"
    check(src.count(before) == 1, "RTBench preflight changed")
    src = src.replace(before, after).replace("板上没有 /data 目录".encode(), "V5 数据分区未正确挂载或不可写".encode())
    i = src.index(b'        if self.board.get("module_present"):')
    j = src.index(b'    def _start_runner(self):', i)
    src = src[:i] + '''        if not mod:
            raise JobError("测试模块与运行中的 V5 内核不匹配，测试已停止")
        if self.board.get("module_present"):
            raise JobError("请先确认没有正在运行的测试，卸载旧探针后再开始")
        self._exec(f"insmod {shlex.quote(rdir + '/' + mod['file'])}", timeout=60, check=True)
        self.module_ok = self.loaded_module = True
        self.log("已加载匹配 V5 内核的 rk1_rtbench 探针")

'''.encode() + src[j:]
    compile(src, "rtbench/job.py", "exec")
    return src


def v5_help():
    guide = git("show", PIN + ":" + PREFIX + "README.md").decode()
    begin = guide.index("测量模块在测试开始时加载")
    end = guide.index("测试期间软定时器", begin)
    guide = guide[:begin] + (
        "本包用于 RK1 V5。先检查独立的 /data 已正确挂载并可写。测试前请确认旧探针已卸载。"
        "桌面端核对 uname -r 和 uname -v，内核不匹配或加载失败时停止。测试结束后卸载本次加载的探针。"
    ) + guide[end:]
    guide = re.sub(r"^\| 测量模块与内核不同 .*?$",
                   "| 测量模块与内核不同 | 测试停止。请使用与镜像同批的 V5 工具包 |",
                   guide, flags=re.M)
    return guide.encode()


def desktop_files():
    files = {"README.md": v5_help()}
    for path in git("ls-tree", "-r", "--name-only", PIN, DESKTOP).decode().splitlines():
        rel = path.removeprefix(DESKTOP)
        if rel.startswith("board-bundle/"):
            continue
        data = git("show", PIN + ":" + path)
        if rel == "rtbench/__init__.py":
            data = data.replace(b'__version__ = "1.5.0"', b'__version__ = "1.5.0-V5"')
        if rel == "web/app.js":
            data = (data.decode().replace("b.module_compatible || b.module_present",
                                          "b.module_compatible && !b.module_present")
                    .replace("b.module_present ? '已加载' : '与板上内核匹配'", "'与板上内核匹配'")
                    .replace("'与板上内核不同：只测实时线程路径，不标记睡眠状态'",
                             "b.module_present ? '请先卸载旧探针' : '内核不匹配，测试将停止'")).encode()
            check("测试将停止".encode() in data, "RTBench probe message changed")
        files[rel] = guarded_job(data) if rel == "rtbench/job.py" else data
    return files


def export_sources(dest):
    """Materialize the V5 desktop and matching board sources without building an image."""
    files = {"desktop/" + name: data for name, data in desktop_files().items()}
    for name in ("build.sh", "rtbench.cpp", "rtbench_abi.h", "kmod/Makefile", "kmod/rk1_rtbench.c"):
        files["board/" + name] = git("show", PIN + ":" + PREFIX + "board/" + name)
    dest.mkdir(parents=True, exist_ok=False)
    for name, data in files.items():
        path = dest / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        if path.suffix == ".sh" or path.name == "rk1_rtbench.py":
            path.chmod(0o755)
    print("RTBench 1.5.0-V5 sources", PIN, dest)


def main(bundle, kernel):
    image = bundle / "rockdev/rootfs.img"
    runtime = bundle / "runtime"
    runtime.mkdir(exist_ok=True)
    binaries = {"rk1-rtbench": ext(image, "/usr/bin/rk1-rtbench"),
                "rk1_rtbench-v5.ko": ext(image, MODULE)}
    for name, data in binaries.items():
        (runtime / name).write_bytes(data)
    (runtime / "rk1-rtbench").chmod(0o755)
    check((kernel / "include/config/kernel.release").read_text().strip() == RELEASE, "release")
    version = re.search(r'^#define UTS_VERSION "(.*)"', (kernel / "include/generated/compile.h").read_text(), re.M)[1]
    check((RELEASE + " (").encode() in (bundle / "base/Image").read_bytes()
          and version.encode() in (bundle / "base/Image").read_bytes(), "deployed kernel identity")
    module = "rk1_rtbench-v5.ko"
    magic = sp.check_output(["modinfo", "-F", "vermagic", runtime / module], text=True).strip()
    check(magic.startswith(RELEASE + " ") and "preempt_rt" in magic, "module vermagic")
    manifest = dict(tool="rk1-rtbench", tool_version="1.5.0", abi=1, target="rk3588-fc V5",
                    modules=[dict(file=module, kernel_release=RELEASE, kernel_uts_version=version,
                                  vermagic=magic)], source_revision=PIN,
                    files={k: hashlib.sha256(v).hexdigest() for k, v in binaries.items()})
    (runtime / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    files = desktop_files()
    for name in ("manifest.json", *binaries):
        files["board-bundle/" + name] = (runtime / name).read_bytes()
    title = "RK1-RTBench-1.5.0-V5"
    with ZipFile(bundle / (title + ".zip"), "w") as z:
        for rel, data in sorted(files.items()):
            info = ZipInfo(title + "/" + rel)
            mode = 0o755 if rel in ("start.sh", "rk1_rtbench.py", "board-bundle/rk1-rtbench") else 0o644
            info.external_attr = (0o100000 | mode) << 16
            z.writestr(info, data, compress_type=ZIP_DEFLATED)
    with ZipFile(bundle / (title + ".zip")) as z:
        check(z.testzip() is None, "ZIP integrity")
        for name, digest in manifest["files"].items():
            check(hashlib.sha256(z.read(title + "/board-bundle/" + name)).hexdigest() == digest, name)
    print("PASS", title, version, magic)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Usage: bundle.py BUNDLE KERNEL_BUILD | --sources NEW_DIRECTORY")
    if sys.argv[1] == "--sources":
        try:
            export_sources(Path(sys.argv[2]))
        except FileExistsError as error:
            raise SystemExit("Choose a new source directory: " + sys.argv[2]) from error
    else:
        main(*map(Path, sys.argv[1:]))
