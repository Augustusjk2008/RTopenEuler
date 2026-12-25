#!/usr/bin/env python3
"""The Windows package on the board image (QEMU, VM started by vmd.py):
1. programs built by the Windows tools under Wine: the package's self-test programs, a kernel-header test, the base template's project
2. the base template's debug.ps1 -Run with arguments, a project library and the installed MB_DDF
usage: pkgboard.py OUT.json"""
import json, os, re, subprocess, sys
from pathlib import Path
H = Path(__file__).resolve().parent; W = H / "wine/d/work"; PROJ = H.parent / "sp/p/base"; BUNDLE = H.parent / "out-final/mb_ddf-1.2.1-rk1-aarch64.tar.gz"
r = {}
def vm(cmd):
    p = subprocess.run([str(H / "vm.sh"), "run", cmd], capture_output=True, text=True, timeout=300); return p.returncode, re.sub(r"\x1b\[[0-9;]*m", "", p.stdout + p.stderr).replace("\r", "").strip()
def put(src, dst): subprocess.run([str(H / "vm.sh"), "put", str(src), dst], check=True); vm(f"chmod 755 {dst}")
def note(k, v): r[k] = v; print(k, json.dumps(v, ensure_ascii=False), flush=True)
vm("rm -rf /data/w /data/pkgapp; mkdir -p /data/w/app/lib /data/pkgapp"); put(BUNDLE, "/data/w/mb.tgz")
code, t = vm("cd /data/w && rm -f /dev/shm/*MB_DDF* && tar -xzf mb.tgz && cd mb_ddf-1.2.1-rk1-aarch64 && ./install.sh"); note("install.sh", {"exit": code, "output": t.splitlines()[:2]})
win = {"kheaders (gcc.exe + rk1-c.rsp)": W / "kheaders", **{f"self-test {n} (cmake.exe + ninja.exe)": W / "selftest" / n for n in ("hello-c", "hello-cxx", "cxx20", "mbddf-demo", "kheaders")}}
for i, (label, path) in enumerate(win.items()):
    put(path, f"/data/w/p{i}"); code, t = vm(f"cd /data/w && ./p{i}"); note(label, {"exit": code, "output": t.splitlines()[-2:]})
for label, d in (("Release, ninja.exe", "Release"), ("Debug, mingw32-make.exe", "mk-Debug")):
    put(W / "base/build/aarch64/app" / d / "rk1_app", "/data/w/app/rk1_app"); put(W / "base/libs/lib/libtwice.so", "/data/w/app/lib/libtwice.so.1")
    code, t = vm("cd /data/w/app && ./rk1_app a b"); note(f"base template project ({label})", {"exit": code, "output": [x for x in t.splitlines() if re.search("MB_DDF|twice|rgument|参数", x)][-4:]})
p = subprocess.run([str(H / "ps.sh"), str(PROJ), "debug.ps1", "-Run", "-RemoteDir", "/data/pkgapp", "-ProgramArgs", "one two"], capture_output=True, text=True, timeout=600)
t = re.sub(r"\x1b\[[0-9;]*m", "", p.stdout + p.stderr).replace("\r", "")
note("debug.ps1 -Run -ProgramArgs \"one two\"", {"exit": p.returncode, "output": [x.strip() for x in t.splitlines() if re.search("twice|MB_DDF|one|退出码", x)][-6:]})
note("on the board afterwards", {"files": vm("cd /data/pkgapp && ls . lib | tr '\\n' ' '")[1]})
vm("cd /data/w/mb_ddf-1.2.1-rk1-aarch64 && ./uninstall.sh; rm -rf /data/w /data/pkgapp /dev/shm/*MB_DDF*")
note("kernel faults", {"count": vm("dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault'")[1]})
Path(sys.argv[1]).write_text(json.dumps(r, ensure_ascii=False, indent=1) + "\n")
