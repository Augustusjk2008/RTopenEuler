#!/usr/bin/env python3
"""stall.py MODE [PROGRAM ARGS...]: run a program whose terminal gets stuck (as after Ctrl+S): from the moment it reports that it is running,
nobody reads its output and the pipe is full.
  term   3 s later SIGTERM: when are the real-time loops gone, when does the program end, with which exit code?
  hold   3 s later its thread rt-control is stopped for 3 s (hold.py; the program cannot end before that): does the watchdog still end the program?
  run    nothing else for 8 s: do the loops go on? Then the terminal is read again and SIGTERM is sent: is everything normal?"""
import fcntl, json, os, re, signal, subprocess, sys, threading, time
mode, cmd = sys.argv[1], sys.argv[2:]
r, w = os.pipe(); fcntl.fcntl(w, 1031, 4096)  # F_SETPIPE_SZ
p = subprocess.Popen(cmd, stdout=w, stderr=w)
text = b""
while b"running for" not in text and b"running, press" not in text:
    d = os.read(r, 4096)
    if not d or p.poll() is not None: sys.exit("the program did not start: " + text.decode()[-300:])
    text += d
time.sleep(1); fl = fcntl.fcntl(w, fcntl.F_GETFL); os.set_blocking(w, False); full = 0
try:
    while True: full += os.write(w, b"#")
except BlockingIOError: pass
fcntl.fcntl(w, fcntl.F_SETFL, fl)
def threads(): 
    try: return {t: open(f"/proc/{p.pid}/task/{t}/comm").read().strip() for t in os.listdir(f"/proc/{p.pid}/task")}
    except OSError: return {}
def switches(name):
    for t, n in threads().items():
        if n == name: return int(re.search(r"^voluntary_ctxt_switches:\s+(\d+)", open(f"/proc/{p.pid}/task/{t}/status").read(), re.M)[1])
    return 0
def write_blocked():  # threads that are asleep in write()
    n = []
    for t, c in threads().items():
        try: 
            if open(f"/proc/{p.pid}/task/{t}/syscall").read().split()[0] == "64": n.append(c)
        except OSError: pass
    return sorted(n)
time.sleep(3); o = {"stuck_in_write": write_blocked()}
a = switches("rt-control"); time.sleep(2); o["rt_control_cycles_per_s"] = round((switches("rt-control") - a) / 2)
def wait(limit, cond):
    t0 = time.monotonic()
    while time.monotonic() - t0 < limit:
        if cond(): return round(time.monotonic() - t0, 1)
        time.sleep(0.02)
    return None
if mode == "term":
    p.send_signal(signal.SIGTERM); t0 = time.monotonic()
    o["loops_stopped_after_s"] = wait(20, lambda: not {"rt-sensor", "rt-control"} & set(threads().values()))
    end = wait(20, lambda: p.poll() is not None); o["ended_after_s"] = None if end is None else round(time.monotonic() - t0, 1)
elif mode == "hold":
    h = subprocess.Popen([sys.executable, "/tmp/hold.py", str(p.pid), "rt-control", "3000"], stdout=subprocess.PIPE, text=True)
    o["ended_after_s"] = wait(20, lambda: p.poll() is not None); h.communicate()
else:
    time.sleep(3); out = [text]
    def read():
        while True:
            d = os.read(r, 65536)
            if not d: return
            out.append(d)
    t = threading.Thread(target=read, daemon=True); t.start(); time.sleep(2); p.send_signal(signal.SIGTERM); o["ended_after_s"] = wait(20, lambda: p.poll() is not None)
    os.close(w); t.join(5); s = b"".join(out).decode(errors="replace"); o["report"] = "Real-time report" in s
    x = re.search(r"rt-control\s+\d+\s+\d+\s+(\d+)\s+(\d+) \|.*?\|.*?\|\s+(\d+)\s+(\d+)\s+\d+", s); o["cycles_missed_heap_faults"] = list(map(int, x.groups())) if x else None
o["exit"] = p.poll()
if o["exit"] is None: p.kill(); p.wait()
if mode != "run":
    os.close(w); os.set_blocking(r, True); left = b""
    while (d := os.read(r, 65536)): left += d
    o["last_line"] = left.replace(b"#", b"").decode(errors="replace").strip().splitlines()[-1:]
print(json.dumps(o))
