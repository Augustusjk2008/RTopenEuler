#!/usr/bin/env python3
"""Functional tests of the full template on the board image in QEMU (VM started by vmd.py), through the project's debug.ps1.
usage: vmtest.py OUT.json [case...]   (environment VM=vm2: the second VM)"""
import json, os, re, subprocess, sys, time
from pathlib import Path
H = Path(__file__).resolve().parent
PROJ = H.parent / "sp/p/full"
OLD = H.parents[1] / "mbddf-1.2.0"      # the work folder of the previous version: programs built with 1.1.0 and 1.2.0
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
def stale(t):
    """the lines about stale input: how many, the shortest time between two of them, the count in the last one"""
    x = re.findall(r"(\d+):(\d+):(\d+\.\d+) \[WARN\].*sensor data is stale.*so far: (\d+)", t)
    at = [int(h) * 3600 + int(m) * 60 + float(s) for h, m, s, _ in x]
    return {"lines": len(x), "shortest_gap_s": round(min((b - a for a, b in zip(at, at[1:])), default=0), 3), "times_in_last_line": int(x[-1][3]) if x else 0}
def clean(): vm("for p in $(pgrep -x rk1_app); do kill -9 $p; done; sleep 0.5; rm -f /dev/shm/*MB_DDF* /data/app/rk1_app.lock; true")
APP = "cd /data/app && "
cases = {}
def case(f): cases[f.__name__] = f; return f

@case
def deploy_and_run():
    vm("rm -rf /data/app; rm -f /etc/mb_ddf/dds.ini"); clean()
    code, t = ps("-Run", "-ProgramArgs", "run 6")
    plan = {n: re.search(rf"\]\s+{n}\s+(\S+)\s+(\d+)\s+(\S+)", t) for n in ("rk1_app", "mbddf-log", "recorder", "dds-status", "dds-setpoint", "tmr-status", "dds-actuator", "rt-sensor", "rt-control")}
    return {"exit": code, "library_uploaded": "/data/app/lib/libMB_DDF.so.1" in t, "threads": {k: " ".join(v.groups()) if v else None for k, v in plan.items()},
            "loops": loops(t), "crc": re.search(r"checksums by (\w+)", t)[1], "recorded_lost": re.search(r"recorded (\d+) .*lost (\d+)", t).groups(),
            "read_back_ok": "READ-BACK FAILED" not in t, "exit_shown": "（程序退出码 0）" in t, "version": re.search(r"MB_DDF \S+, shared memory layout \S+", t)[0], "left_running": vm("pgrep -c rk1_app")[1].strip()}

@case
def kill9_then_restart():
    clean()
    p = bg(APP + "./rk1_app run 60"); time.sleep(12)
    vm("pkill -9 -x rk1_app"); p.communicate(timeout=60)
    code, t = vm(APP + "./rk1_app run 6")
    return {"exit": code, "segment_removed": "removed shared memory" in t, "loops": loops(t)}

@case
def kill9_while_segment_in_use():
    # the start-up clean-up must keep the segment: another program has it mapped. The killed program's callback threads waited on its topics
    clean()
    p = bg(APP + "./rk1_app run 60"); time.sleep(12)
    m = bg(APP + "./rk1_app monitor 0"); time.sleep(3)
    vm("for p in $(pgrep -x rk1_app); do grep -qa run /proc/$p/cmdline && kill -9 $p; done"); p.communicate(timeout=60)
    code, t = vm(APP + "./rk1_app run 6")
    c2, s = vm(APP + "pgrep -c rk1_app")
    vm("pkill -9 -x rk1_app"); seen = m.communicate(timeout=30)[0]
    after, t2 = vm(APP + "./rk1_app run 3")
    return {"exit": code, "kept_and_named": re.findall(r"is kept, in use by: .*", t), "watchdog": re.findall(r"\[watchdog\].*", t), "loops": loops(t),
            "monitor_still_running": s.strip() == "1", "monitor_shows_the_second_run": len(set(re.findall(r"cycles (\d+)", seen))) > 3,
            "after_stopping_the_other_program": {"exit": after, "segment_removed": "removed shared memory" in t2}}

@case
def realtime_threads_write_nothing():
    # rt-control logs stale input (rt-sensor is held several times); which threads call write()? then the same run without a break
    clean(); subprocess.run([str(H / "vm.sh"), "put", str(H / "hold.py"), str(H / "writes.sh"), "/tmp"], check=True)
    vm("sh /tmp/writes.sh start")
    p = bg(APP + "./rk1_app run 22 & p=$!; echo pid=$p; wait $p; echo code=$?"); time.sleep(11)
    pid = vm("pgrep -x rk1_app")[1].strip()
    held = vm(f"python3 /tmp/hold.py {pid} rt-sensor 20 60 60")[1].strip()
    t = p.communicate(timeout=90)[0]
    w = dict((n, int(c)) for n, c in (x.split() for x in vm(f"sh /tmp/writes.sh stop {pid}")[1].splitlines()))
    log = vm("cat /data/app/rk1_app.log")[1]
    return {"exit": re.search(r"code=(\d+)", t)[1], "held": held, "stale_lines": stale(log), "write_calls_by_thread": w,
            "from_realtime_threads": sum(w.get(n, 0) for n in ("rt-sensor", "rt-control", "dds-actuator", "tmr-status")), "loops": loops(t)}

@case
def watchdog_ends_a_stuck_program():
    clean(); subprocess.run([str(H / "vm.sh"), "put", str(H / "hold.py"), "/tmp"], check=True)
    p = bg(APP + "./rk1_app run 60; echo code=$?"); time.sleep(12)
    t0 = time.time(); held = vm("python3 /tmp/hold.py $(pgrep -x rk1_app) rt-control 8000")[1].strip()
    t = p.communicate(timeout=60)[0]; dt = round(time.time() - t0, 1)
    code, t2 = vm(APP + "./rk1_app run 3")
    return {"exit": re.search(r"code=(\d+)", t)[1], "watchdog": re.findall(r"\[watchdog\].*", t), "next_run": {"exit": code, "segment_removed": "removed shared memory" in t2}}

@case
def program_with_mbddf_1_1_0_running():
    # the published template (fulltpl1, MB_DDF 1.1.0) runs its monitor: its segment has the old layout and is in use
    clean(); vm("rm -rf /data/old; mkdir -p /data/old/lib")
    subprocess.run([str(H / "vm.sh"), "put", str(OLD / "arm/rk1_app-1.1.0"), "/data/old/old_app"], check=True)
    subprocess.run([str(H / "vm.sh"), "put", str(OLD / "v110/mb_ddf-1.1.0-rk1-aarch64/lib/libMB_DDF.so.1.1.0"), "/data/old/lib/libMB_DDF.so.1"], check=True)
    o = bg("cd /data/old && chmod +x old_app && ./old_app set 5 && ./old_app monitor 0"); time.sleep(8)
    t0 = time.time(); code, t = vm(APP + "./rk1_app run 5"); dt = round(time.time() - t0, 1)
    vm("pkill -x old_app; sleep 1; pkill -9 -x old_app"); old = o.communicate(timeout=30)[0]
    after, t2 = vm(APP + "./rk1_app run 5")
    vm("rm -rf /data/old")
    return {"old_program": old.splitlines()[:2], "exit": code, "seconds": dt, "messages": [re.sub(r"^\S+ \S+ ", "", x) for x in t.splitlines() if re.search("in use by|ERROR|watchdog", x)],
            "after_stopping_it": {"exit": after, "segment_removed": "removed shared memory" in t2, "loops": loops(t2)}}

@case
def together_with_mbddf_1_2_0():
    # the published template fulltpl2 with its MB_DDF 1.2.0 next to the new program: the same layout, both work in one segment
    clean(); vm("rm -rf /data/old; mkdir -p /data/old/lib")
    subprocess.run([str(H / "vm.sh"), "put", str(OLD / "sp/p/full/build/aarch64/app/Release/rk1_app"), "/data/old/old_app"], check=True)
    subprocess.run([str(H / "vm.sh"), "put", str(OLD / "sp/p/full/libs/lib/libMB_DDF.so.1"), "/data/old/lib/libMB_DDF.so.1"], check=True); vm("chmod +x /data/old/old_app")
    p = bg(APP + "./rk1_app run 22"); time.sleep(11)                     # the new program creates the segment, the old one sets and reads
    c1, s = vm("cd /data/old && ./old_app set 45"); c2, m = vm("cd /data/old && ./old_app monitor 3"); t = p.communicate(timeout=90)[0]
    a = {"exit": p.returncode, "set": [c1, s.strip()], "seen_by_main": re.findall(r"new target 45 deg from process \d+", t), "monitor": [c2, len(set(re.findall(r"cycles (\d+)", m)))], "loops": loops(t),
         "main_tail": t.splitlines()[-30:], "monitor_text": m.splitlines()[:14], "host_load": open("/proc/loadavg").read().split()[:3]}
    clean(); o = bg("cd /data/old && ./old_app run 25"); time.sleep(11)   # the other way round
    c3, s3 = vm(APP + "./rk1_app set 45"); c4, m4 = vm(APP + "./rk1_app monitor 3"); t3 = o.communicate(timeout=90)[0]; vm("rm -rf /data/old")
    return {"segment_created_by_1.2.1": a, "segment_created_by_1.2.0": {"exit": o.returncode, "set": [c3, s3.strip()], "seen_by_main": re.findall(r"new target 45 deg from process \d+", t3), "monitor": [c4, len(set(re.findall(r"cycles (\d+)", m4)))]},
            "refused": len(re.findall("version mismatch", s + m + t + s3 + m4 + t3)),
            "old_tail": t3.splitlines()[-30:], "monitor_text_new": m4.splitlines()[:14]}

def mix_timeline(old):
    # the first half of together_with_mbddf_1_2_0 with times: the new program alone for 11 s, then set 45 and monitor 3 by the
    # program of fulltpl2 (MB_DDF 1.2.0, old=True) or by this one (old=False), then alone again; missed periods second by second
    clean(); vm("rm -rf /data/old; mkdir -p /data/old/lib")
    subprocess.run([str(H / "vm.sh"), "put", str(OLD / "sp/p/full/build/aarch64/app/Release/rk1_app"), "/data/old/old_app"], check=True)
    subprocess.run([str(H / "vm.sh"), "put", str(OLD / "sp/p/full/libs/lib/libMB_DDF.so.1"), "/data/old/lib/libMB_DDF.so.1"], check=True); vm("chmod +x /data/old/old_app")
    p = bg(APP + "./rk1_app run 22"); time.sleep(11)
    cli = "cd /data/old && ./old_app" if old else APP + "./rk1_app"
    a = vm("date +%T.%3N")[1].strip(); vm(cli + " set 45"); vm(cli + " monitor 3"); b = vm("date +%T.%3N")[1].strip()
    t = p.communicate(timeout=90)[0]; vm("rm -rf /data/old")
    tl = re.findall(r"(\d\d:\d\d:\d\d)\.\d+ \[INFO\] angle .*\| missed (\d+)", t)
    return {"clients": "fulltpl2 (MB_DDF 1.2.0)" if old else "this program", "clients_from_to": [a, b], "missed_by_second": [f"{x} {y}" for x, y in tl],
            "loops": loops(t), "host_load": open("/proc/loadavg").read().split()[:3]}

@case
def mix_old_clients(): return mix_timeline(True)

@case
def mix_new_clients(): return mix_timeline(False)

@case
def endless_loop_in_a_realtime_thread():
    # a copy of the project whose rt-control never returns from its 6000th cycle; the kernel does not limit real-time threads
    clean(); vm("rm -rf /data/loop; mkdir -p /data/loop/lib; cp /data/app/lib/* /data/loop/lib/")
    subprocess.run([str(H / "vm.sh"), "put", str(H.parent / "sp/p/loop/build/aarch64/app/Release/rk1_app"), "/data/loop/rk1_app"], check=True)
    limit = vm("cat /proc/sys/kernel/sched_rt_runtime_us")[1].strip(); clk = vm("getconf CLK_TCK")[1].strip()
    p = bg("cd /data/loop && chmod +x rk1_app && ./rk1_app run 60; echo code=$?")
    busy = vm("""python3 - <<'E'
import os, time
def pid():
    for d in filter(str.isdigit, os.listdir('/proc')):
        try:
            if open(f'/proc/{d}/comm').read().strip() == 'rk1_app': return int(d)
        except OSError: pass
def rt(p):
    for t in os.listdir(f'/proc/{p}/task'):
        s = open(f'/proc/{p}/task/{t}/stat').read(); n = s[s.index('(') + 1:s.rindex(')')]; f = s[s.rindex(')') + 2:].split()
        if n == 'rt-control': return int(f[11]) + int(f[12]), int(f[36]), int(f[37]), int(f[38])
    return 0, 0, 0, 0
t0 = time.time(); best = (0, 0, 0, 0); q = None; gap = 0; last = time.time()
while time.time() - t0 < 60:
    q = q or pid()
    try:
        if q:
            a = rt(q); time.sleep(0.5); b = rt(q); best = max(best, (b[0] - a[0], *b[1:]))
        else: time.sleep(0.1)
    except OSError: break
    now = time.time(); gap = max(gap, now - last); last = now
print('ticks used by rt-control in 0.5 s: %d; CPU, priority, policy: %d %d %d; longest pause of this ordinary process: %.2f s' % (*best, gap))
E""")[1].strip()
    t = p.communicate(timeout=60)[0]; vm("rm -rf /data/loop"); code, t2 = vm(APP + "./rk1_app run 3")
    return {"sched_rt_runtime_us": limit, "exit": re.search(r"code=(\d+)", t)[1], "watchdog": re.findall(r"\[watchdog\].*", t), "while_it_looped": busy, "ticks_per_s": clk,
            "next_run": {"exit": code, "segment_removed": "removed shared memory" in t2}, "kernel_log": vm("dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault|throttling'")[1].strip()}

@case
def signals():
    res = {}
    for sig in ("INT", "TERM", "HUP"):
        clean()
        p = bg(APP + "./rk1_app; echo code=$?"); time.sleep(12)
        t0 = time.time(); vm(f"pkill -{sig} -x rk1_app"); t = p.communicate(timeout=60)[0]
        code, t2 = vm(APP + "./rk1_app run 3")
        res[sig] = {"exit": re.search(r"code=(\d+)", t)[1], "report": "Real-time report" in t, "message": re.search(r"stopped: .*", t)[0],
                    "next_run_exit": code}
    clean()
    p = bg(APP + "./rk1_app; echo code=$?", tty=True); time.sleep(12)
    p.stdin.write("\x03"); p.stdin.flush(); t = p.communicate(timeout=60)[0]
    res["Ctrl+C on the terminal"] = {"exit": re.search(r"code=(\d+)", t)[1], "report": "Real-time report" in t}
    clean()
    p = bg(APP + "./rk1_app", tty=True); time.sleep(12); os.killpg(p.pid, 9); p.wait(); time.sleep(5)
    res["SSH connection lost"] = {"left_running": vm("pgrep -c rk1_app")[1].strip(), "log": vm("grep -c 'stopped: Hangup\\|Real-time report' /data/app/rk1_app.log")[1].strip()}
    return res

@case
def terminal_stuck():
    # nobody reads the program's output any more, as after Ctrl+S (stall.py); hold.py stops rt-control in one of the runs
    clean(); subprocess.run([str(H / "vm.sh"), "put", str(H / "hold.py"), str(H / "stall.py"), "/tmp"], check=True)
    res = {}
    for key, mode in (("terminal_recovers", "run"), ("SIGTERM", "term"), ("rt_control_hangs", "hold")):
        res[key] = json.loads(vm(APP + f"python3 /tmp/stall.py {mode} ./rk1_app run 0")[1].strip().splitlines()[-1]); clean()
    code, t = vm(APP + "./rk1_app run 3")
    return {**res, "next_run_exit": code}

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
