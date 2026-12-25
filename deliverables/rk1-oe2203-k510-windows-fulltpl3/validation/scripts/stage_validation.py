#!/usr/bin/env python3
"""Collect the test records of the Windows packages with MB_DDF 1.2.1 into validation/ of
deliverables/rk1-oe2203-k510-windows-v3 (sysroot package, base template) and -fulltpl3 (full template),
with the repository path replaced by $REPO. Both folders must not exist yet; README.md is written by hand.
usage: stage_validation.py"""
import hashlib, re, shutil, subprocess
from pathlib import Path

H = Path(__file__).resolve().parent          # tmp/mbddf-1.2.1/tpl
W = H.parent                                 # tmp/mbddf-1.2.1
REPO = H.parents[2]
SP = W / "sp"
V3 = REPO / "deliverables/rk1-oe2203-k510-windows-v3/validation"
FT3 = REPO / "deliverables/rk1-oe2203-k510-windows-fulltpl3/validation"


def scrub(text):
    text = text.replace(str(REPO), "$REPO")
    text = re.sub(r"\x1b\[[0-9;]*m", "", text)  # colour codes of the Logger
    assert Path.home().name not in text, "private path left"
    return text


def put(out, src, name):
    dst = out / name
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text(scrub(Path(src).read_text(errors="replace")))


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


for d in (V3, FT3):
    assert not d.exists(), d
    d.mkdir(parents=True)

# ---- sysroot package and base template (rk1-oe2203-k510-windows-v3)
put(V3, SP / "changes.txt", "changes.txt")
put(V3, SP / "out/sysroot-selftest.log", "sysroot-selftest.log")
for kind in ("debug", "release"):
    put(V3, SP / f"out/base-{kind}.log", f"template-{kind}.log")
    put(V3, SP / f"out/base-cmake-3.13.5-{kind}.log", f"template-cmake-3.13.5-{kind}.log")
put(V3, SP / "out/published-base-release.log", "published-template-release.log")
put(V3, SP / "out/published-full-release.log", "published-full-template-release.log")
(V3 / "package-replaced.txt").write_text(scrub(
    "Projects made with the published packages (rk1-oe2203-k510-windows-v2, MB_DDF 1.2.0), built, then the sysroot package replaced by\n"
    "this one (src/sp/upgrade.sh): objects built and programs linked by each build.ps1 debug.\n\n"
    + (SP / "upg-1.txt").read_text() + "\n" + (SP / "upg-2.txt").read_text()))
put(V3, H / "wine-pkg.log", "wine-windows-tools.log")
put(V3, H / "pkgboard.json", "qemu-board-test.json")
for s in ("pkgtest.sh", "upgrade.sh", "compare.py", "make-proj.sh", "b.sh", "env.sh"):
    put(V3, SP / s, f"src/sp/{s}")
for s in ("pkgboard.py", "wine-prep.sh", "wine-run.sh", "wine-pkg.sh", "vmd.py", "vm.sh", "ps.sh", "vm-pkg.sh", "stage_validation.py"):
    put(V3, H / s, f"src/tpl/{s}")

# ---- full template (rk1-oe2203-k510-windows-fulltpl3)
put(FT3, H / "vmtest.json", "vmtest.json")
for i in (1, 2):
    put(FT3, H / f"mixed-{i}.json", f"vmtest-mixed-{i}.json")
    put(FT3, H / f"mixtl-{i}.json", f"vmtest-mixtl-{i}.json")
put(FT3, H / "gdbtest.json", "gdbtest.json")
put(FT3, H / "gdb.log", "gdb.log")
put(FT3, H / "gateway-vm.txt", "gateway.txt")
put(FT3, H / "deploy-off.txt", "deploy-off.txt")
put(FT3, H / "build-old-sysroot.log", "build-old-sysroot.log")
put(FT3, H / "build-loop.log", "build-endless-loop.log")
put(FT3, H / "wine-build.log", "wine-build.log")
for kind in ("debug", "release"):
    put(FT3, SP / f"out/full-{kind}.log", f"build-{kind}.log")
    put(FT3, SP / f"out/full-cmake-3.13.5-{kind}.log", f"build-cmake-3.13.5-{kind}.log")

host = ["# Host checks (x86-64 Linux, g++ " + subprocess.run(["g++", "-dumpfullversion"], capture_output=True, text=True).stdout.strip()
        + "): native builds of the final sources with MB_DDF 1.2.1 compiled from tools/mb_ddf", ""]
warn = sum(len(re.findall(r"warning:", (H / f"nb-{k}.log").read_text(errors="replace"))) for k in ("native", "tsan", "asan"))
host += [f"## strict warnings: -Wall -Wextra -pedantic -Wshadow -Wconversion (scripts/nb.sh, native, tsan and asan builds): {warn} warnings", ""]
for name, title in (("run_tsan1.txt", "ThreadSanitizer, session 1"), ("run_tsan2.txt", "ThreadSanitizer, session 2"),
                    ("run_asan.txt", "AddressSanitizer + UndefinedBehaviorSanitizer")):
    t = (H / name).read_text(errors="replace")
    exits = re.findall(r"^(set|monitor|main|dump) exit (\d+)", t, re.M)
    races = t.count("WARNING: ThreadSanitizer")
    errors = len(re.findall(r"ERROR: AddressSanitizer|runtime error|LeakSanitizer", t))
    host.append(f"## {title} (scripts/native_session.sh: main program 9 s + set + monitor + dump"
                + ("; TSAN_OPTIONS=report_thread_leaks=0)" if "Thread" in title else ")"))
    host.append("exit codes: " + ", ".join(f"{a} {b}" for a, b in exits) + f"; data races reported: {races}; sanitizer errors: {errors}")
    host.append("")
host += ["## building blocks (scripts/limits.cpp)", (H / "limits.txt").read_text(errors="replace"), "", (H / "misc-host.txt").read_text(errors="replace")]
(FT3 / "host-checks.txt").write_text(scrub("\n".join(host)))

zipf = REPO / "deliverables/rk1-oe2203-k510-windows-fulltpl3/rk1-app-template-full.zip"
progs = {
    "rk1-app-template-full.zip (the delivered file, unpacked for the builds below)": zipf,
    "Linux-hosted Arm GNU 11.3, build.ps1 debug": SP / "p/full/build/aarch64/app/Debug/rk1_app",
    "Linux-hosted Arm GNU 11.3, build.ps1 release (run in vmtest.json, vmtest-mixed-*.json, gateway.txt)": SP / "p/full/build/aarch64/app/Release/rk1_app",
    "the same project with an endless loop in rt-control, release (vmtest.json: endless_loop_in_a_realtime_thread)": SP / "p/loop/build/aarch64/app/Release/rk1_app",
    "Windows-hosted Arm GNU 11.3 under Wine, Debug (debugged in gdbtest.json)": H / "wine/d/work/proj/build/aarch64/app/Debug/rk1_app",
    "Windows-hosted Arm GNU 11.3 under Wine, Release": H / "wine/d/work/proj/build/aarch64/app/Release/rk1_app",
    "libMB_DDF.so.1 copied from the sysroot package (= MB_DDF 1.2.1 of 20261225-2000-mbddf1)": SP / "p/full/libs/lib/libMB_DDF.so.1",
}
lines = [f"{sha(p)}  {label}\n" for label, p in progs.items()]
off = re.search(r"## SHA-256 of the program: ([0-9a-f]{64})", (H / "deploy-off.txt").read_text())[1]   # off.sh removes that build afterwards
lines.insert(-1, f"{off}  RK1_DEPLOY_MB_DDF OFF, release (deploy-off.txt; the hash off.sh recorded before it removed the build)\n")
(FT3 / "binaries.sha256").write_text("".join(lines))

for s in ("vmd.py", "vm.sh", "ps.sh", "nb.sh", "native_session.sh", "misc-host.sh", "vmtest.py", "run-vmtest.sh", "hold.py", "stall.py",
          "stuck.py", "where.sh", "writes.sh", "gdbtest.py", "gw.sh", "off.sh", "loop-proj.sh", "wine-prep.sh", "wine-run.sh",
          "wine-build.sh", "limits.cpp", "vm-all.sh", "vm-mixed.sh", "vm-mixtl.sh", "stage_validation.py"):
    put(FT3, H / s, f"scripts/{s}")
for d in (V3, FT3):
    print(d)
    print("\n".join("  " + str(p.relative_to(d)) for p in sorted(d.rglob("*")) if p.is_file()))
