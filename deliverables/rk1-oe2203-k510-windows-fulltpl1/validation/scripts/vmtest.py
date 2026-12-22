#!/usr/bin/env python3
"""Functional tests of the full template on the board image in QEMU (VM started by vmd.py), through the project's debug.ps1.
usage: vmtest.py OUT.json [case...]"""
import json, os, re, subprocess, sys, time
from pathlib import Path
H = Path(__file__).resolve().parent
PROJ = H / "work/proj"
out = Path(sys.argv[1]); only = sys.argv[2:]
r = json.loads(out.read_text()) if out.exists() else {}
def vm(cmd, timeout=180, mode="run"):
    p = subprocess.run([str(H / "vm.sh"), mode, cmd], capture_output=True, text=True, timeout=timeout)
    return p.returncode, (p.stdout + p.stderr).replace("\r", "")
def bg(cmd, tty=False):
    return subprocess.Popen([str(H / "vm.sh"), "tty" if tty else "run", cmd], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, start_new_session=True)
def ps(*a, timeout=600):
    p = subprocess.run([str(H / "ps.sh"), str(PROJ), "debug.ps1", *a], capture_output=True, text=True, timeout=timeout)
    return p.returncode, (p.stdout + p.stderr).replace("\r", "")
def loops(t):
    m = {}
    for n in ("rt-sensor", "rt-control"):
        x = re.search(rf"{n}\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+) \|.*?\|.*?\|\s+(\d+)\s+(\d+)\s+(\d+)", t)
        if x: m[n] = dict(zip(("cpu", "prio", "cycles", "missed", "heap", "faults", "preempted"), map(int, x.groups())))
    return m
def clean(): vm("for p in $(pgrep -x rk1_app); do kill -9 $p; done; sleep 0.5; rm -f /dev/shm/*MB_DDF* /data/app/rk1_app.lock; true")
APP = "cd /data/app && "
cases = {}
def case(f): cases[f.__name__] = f; return f

@case
def deploy_and_run():
    vm("rm -rf /data/app"); clean()
    code, t = ps("-Run", "-ProgramArgs", "run 6")
    plan = {n: re.search(rf"\]\s+{n}\s+(\S+)\s+(\d+)\s+(\S+)", t) for n in ("rk1_app", "recorder", "dds-status", "dds-setpoint", "tmr-status", "dds-actuator", "rt-sensor", "rt-control")}
    return {"exit": code, "library_uploaded": "/data/app/lib/libMB_DDF.so.1" in t, "threads": {k: " ".join(v.groups()) if v else None for k, v in plan.items()},
            "loops": loops(t), "crc": re.search(r"checksums by (\w+)", t)[1], "recorded_lost": re.search(r"recorded (\d+) .*lost (\d+)", t).groups(),
            "read_back_ok": "READ-BACK FAILED" not in t, "exit_shown": "（程序退出码 0）" in t, "left_running": vm("pgrep -c rk1_app")[1].strip()}

@case
def kill9_then_restart():
    clean()
    p = bg(APP + "./rk1_app run 60"); time.sleep(12)
    vm("pkill -9 -x rk1_app"); p.communicate(timeout=60)
    code, t = vm(APP + "./rk1_app run 6")
    return {"exit": code, "segment_removed": "removed shared memory" in t, "loops": loops(t)}

@case
def kill9_while_segment_in_use():
    # the one case the start-up clean-up cannot repair: another program keeps the segment mapped
    clean()
    p = bg(APP + "./rk1_app run 60"); time.sleep(12)
    m = bg(APP + "./rk1_app monitor 0"); time.sleep(3)
    vm("for p in $(pgrep -x rk1_app); do grep -qa run /proc/$p/cmdline && kill -9 $p; done"); p.communicate(timeout=60)
    t0 = time.time(); code, t = vm(APP + "./rk1_app run 30")
    vm("pkill -9 -x rk1_app"); m.communicate(timeout=30)
    after, t2 = vm(APP + "./rk1_app run 5")
    return {"exit": code, "kept_and_named": re.findall(r"is kept, in use by: .*", t), "watchdog": re.findall(r"\[watchdog\].*", t),
            "seconds_until_exit": round(time.time() - t0, 1), "after_stopping_the_other_program": {"exit": after, "segment_removed": "removed shared memory" in t2}}

@case
def signals():
    res = {}
    for sig in ("INT", "TERM", "HUP"):
        clean()
        p = bg(APP + "./rk1_app; echo code=$?"); time.sleep(12)
        t0 = time.time(); vm(f"pkill -{sig} -x rk1_app"); t = p.communicate(timeout=60)[0]
        code, t2 = vm(APP + "./rk1_app run 3")
        res[sig] = {"exit": re.search(r"code=(\d+)", t)[1], "report": "Real-time report" in t, "message": re.search(r"stopping: .*", t)[0],
                    "next_run_exit": code}
    clean()
    p = bg(APP + "./rk1_app; echo code=$?", tty=True); time.sleep(12)
    p.stdin.write("\x03"); p.stdin.flush(); t = p.communicate(timeout=60)[0]
    res["Ctrl+C on the terminal"] = {"exit": re.search(r"code=(\d+)", t)[1], "report": "Real-time report" in t}
    clean()
    p = bg(APP + "./rk1_app", tty=True); time.sleep(12); os.killpg(p.pid, 9); p.wait(); time.sleep(5)
    res["SSH connection lost"] = {"left_running": vm("pgrep -c rk1_app")[1].strip(), "log": vm("grep -c 'stopping: Hangup\\|Real-time report' /data/app/rk1_app.log")[1].strip()}
    return res

@case
def stop_time():
    clean()
    bg(APP + "./rk1_app"); time.sleep(12)
    code, t = vm("p=$(pgrep -x rk1_app); s=$(date +%s%N); kill $p; while [ -d /proc/$p ]; do sleep 0.02; done; echo $(( ($(date +%s%N)-s)/1000000 ))")
    return {"ms_from_SIGTERM_to_exit": int(t.split()[-1]), "script_waits_ms": 3000}

@case
def other_processes():
    clean()
    p = bg(APP + "./rk1_app run 22"); time.sleep(11)
    c1, s = vm(APP + "./rk1_app set 45"); c2, m = vm(APP + "./rk1_app monitor 4"); c3, b = vm(APP + "./rk1_app set nonsense; ./rk1_app frobnicate 2>&1 | head -1")
    t = p.communicate(timeout=90)[0]
    c4, d = vm(APP + "./rk1_app dump rk1_app.sdl 100 3 2>/dev/null")
    rec = json.loads(d)
    md5 = vm("cd /data/app && md5sum rk1_app.sdl | cut -d' ' -f1")[1].strip()
    return {"set": [c1, s.strip()], "monitor": [c2, m.splitlines()[:7], m.splitlines()[-1] if m else ""], "seen_by_main": re.findall(r"new target 45 deg from process \d+", t),
            "usage": b.strip(), "dump": [c4, len(rec), sorted(rec[0])], "md5_matches_md5sum": md5 in t}

@case
def monitor_killed_many_times():
    clean()
    p = bg(APP + "./rk1_app run 25"); time.sleep(11)
    for _ in range(5):
        m = bg(APP + "./rk1_app monitor 0"); time.sleep(1.2); vm("for p in $(pgrep -x rk1_app); do grep -qa monitor /proc/$p/cmdline && kill -9 $p; done"); m.communicate(timeout=30)
    t = p.communicate(timeout=90)[0]
    return {"main_exit": p.returncode, "loops": loops(t)}

@case
def only_one_instance():
    clean()
    p = bg(APP + "./rk1_app run 25"); time.sleep(11)
    code, t = vm(APP + "./rk1_app run 3")
    p.communicate(timeout=90)
    return {"second_exit": code, "message": re.findall(r"\[ERROR\].*", t), "first_exit": p.returncode}

@case
def ordinary_user():
    clean()
    vm("rm -rf /data/user /tmp/rk1_app.lock /tmp/_MB_DDF*; mkdir -p /data/user/lib; cp /data/app/rk1_app /data/user/; cp /data/app/lib/* /data/user/lib/; chown -R nobody /data/user")
    code, t = vm("cd /data/user && runuser -u nobody -- ./rk1_app run 5")
    vm("rm -f /dev/shm/*MB_DDF* /tmp/rk1_app.lock /tmp/_MB_DDF*")
    return {"exit": code, "warnings": sorted(set(re.sub(r"^.*?\] ", "", x) for x in re.findall(r"\[(?:WARN|ERROR)\].*", t)))[:8]}

@case
def started_from_another_directory():
    clean()
    vm("rm -f /data/app/rk1_app.sdl /root/rk1_app.log* /root/rk1_app.sdl")
    code, t = vm("cd /root && /data/app/rk1_app run 3")
    files = vm("ls /data/app/rk1_app.log /data/app/rk1_app.log.1 /data/app/rk1_app.sdl /root/rk1_app.log /root/rk1_app.sdl 2>&1")[1]
    return {"exit": code, "record_path": re.findall(r"recorded \d+ control cycles to (\S+)", t), "files": files.strip().splitlines()}

for name, f in cases.items():
    if only and name not in only: continue
    t0 = time.time()
    try: r[name] = f()
    except Exception as e: r[name] = {"EXCEPTION": repr(e)[:600]}
    r[name]["took_s"] = round(time.time() - t0); out.write_text(json.dumps(r, ensure_ascii=False, indent=1) + "\n")
    print(name, json.dumps(r[name], ensure_ascii=False, indent=1), flush=True)
clean()
