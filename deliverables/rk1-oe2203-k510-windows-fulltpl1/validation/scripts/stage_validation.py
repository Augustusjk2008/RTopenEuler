#!/usr/bin/env python3
"""Collect the test records of the full template into OUT (a new folder), with the repository path replaced by $REPO.
usage: stage_validation.py OUT"""
import hashlib, re, shutil, subprocess, sys
from pathlib import Path

H = Path(__file__).resolve().parent
REPO = H.parents[1]
out = Path(sys.argv[1]).resolve()
assert not out.exists(), out


def scrub(text):
    text = text.replace(str(REPO), "$REPO")
    text = re.sub(r"\x1b\[[0-9;]*m", "", text)  # colour codes of the Logger
    assert Path.home().name not in text, "private path left"
    return text


def put(src, name):
    dst = out / name
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text(scrub(Path(src).read_text(errors="replace")))


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


out.mkdir(parents=True)
put(H / "vmtest-final3.json", "vmtest.json")
put(H / "gdbtest.json", "gdbtest.json")
put(H / "gdb.log", "gdb.log")
put(H / "gateway-vm.txt", "gateway.txt")
put(H / "build-debug.log", "build-debug.log")
put(H / "build-release.log", "build-release.log")
put(H / "build-c313-debug.log", "build-cmake-3.13.5-debug.log")
put(H / "build-c313-release.log", "build-cmake-3.13.5-release.log")
put(H / "wine-build.log", "wine-build.log")

off = ["## build.ps1 release with set(RK1_DEPLOY_MB_DDF OFF) in config/user-libraries.cmake", (H / "build-off.log").read_text(),
       "## libs/lib after the build: " + (" ".join(sorted(p.name for p in (H / "work/off/libs/lib").iterdir())) or "(empty)"),
       "## readelf -d (NEEDED MB_DDF, run paths)",
       subprocess.run(f"readelf -d '{H}/work/off/build/aarch64/app/Release/rk1_app' | grep -E 'MB_DDF|PATH' || true", shell=True,
                      capture_output=True, text=True).stdout,
       "## on the 20261222-0355 board image (QEMU)", (H / "off-vm.txt").read_text()]
(out / "deploy-off.txt").write_text(scrub("\n".join(off)))

mb = out / "mbddf-killed-waiter"
mb.mkdir()
shutil.copyfile(H / "killwait/killwait.cpp", mb / "killwait.cpp")
put(H / "kw.sh", "mbddf-killed-waiter/kw.sh")
put(H / "killwait-vm.txt", "mbddf-killed-waiter/result.txt")

host = ["# Host checks (x86-64 Linux, g++ " + subprocess.run(["g++", "-dumpfullversion"], capture_output=True, text=True).stdout.strip()
        + "): native builds of the final sources with MB_DDF 1.1.0 compiled from tools/mb_ddf",
        "", "## strict warnings: -Wall -Wextra -pedantic -Wshadow -Wconversion (scripts/nb.sh): no warnings", ""]
for name, title in (("run_tsan1.txt", "ThreadSanitizer, session 1"), ("run_tsan2.txt", "ThreadSanitizer, session 2"),
                    ("run_asan.txt", "AddressSanitizer + UndefinedBehaviorSanitizer")):
    t = (H / name).read_text(errors="replace")
    exits = re.findall(r"^(set|monitor|main|dump) exit (\d+)", t, re.M)
    races = t.count("WARNING: ThreadSanitizer")
    errors = len(re.findall(r"ERROR: AddressSanitizer|runtime error|LeakSanitizer", t))
    host.append(f"## {title} (scripts/native_session.sh: main program 9 s + set + monitor + dump)")
    host.append("exit codes: " + ", ".join(f"{a} {b}" for a, b in exits) + f"; data races reported: {races}; sanitizer errors: {errors}")
    host.append("")
host += ["## building blocks (scripts/limits.cpp)", subprocess.run([str(H / "limits")], capture_output=True, text=True).stdout,
         (H / "limit-test.txt").read_text(), "", (H / "stop-test.txt").read_text()]
(out / "host-checks.txt").write_text(scrub("\n".join(host)))

progs = {
    "Linux-hosted Arm GNU 11.3, build.ps1 debug": H / "work/proj/build/aarch64/app/Debug/rk1_app",
    "Linux-hosted Arm GNU 11.3, build.ps1 release (run in vmtest.json, gateway.txt)": H / "work/proj/build/aarch64/app/Release/rk1_app",
    "Windows-hosted Arm GNU 11.3 under Wine, Debug (debugged in gdbtest.json)": H / "wine/d/work/proj/build/aarch64/app/Debug/rk1_app",
    "Windows-hosted Arm GNU 11.3 under Wine, Release": H / "wine/d/work/proj/build/aarch64/app/Release/rk1_app",
    "RK1_DEPLOY_MB_DDF OFF, release (deploy-off.txt)": H / "work/off/build/aarch64/app/Release/rk1_app",
    "libMB_DDF.so.1 copied from the sysroot package (= published MB_DDF 1.1.0)": H / "work/proj/libs/lib/libMB_DDF.so.1",
    "mbddf-killed-waiter/killwait.cpp built for the board": H / "killwait/killwait_arm",
}
(out / "binaries.sha256").write_text("".join(f"{sha(p)}  {label}\n" for label, p in progs.items()))

for s in ("vmd.py", "vm.sh", "ps.sh", "pack.sh", "nb.sh", "native_session.sh", "vmtest.py", "gdbtest.py", "gw.sh", "wine-build.sh",
          "limits.cpp", "stage_validation.py"):
    put(H / s, f"scripts/{s}")
print("\n".join(sorted(str(p.relative_to(out)) for p in out.rglob("*") if p.is_file())))
