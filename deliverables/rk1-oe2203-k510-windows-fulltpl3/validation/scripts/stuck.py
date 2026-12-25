#!/usr/bin/env python3
"""stuck.py PROGRAM (on the board image): its terminal is stuck, then SIGTERM; 3 s later gdbserver attaches on port 2345; prints the exit code"""
import fcntl, os, signal, subprocess, sys, time
r, w = os.pipe(); fcntl.fcntl(w, 1031, 4096)
p = subprocess.Popen([sys.argv[1], "run", "0"], stdout=w, stderr=w, cwd="/data/dbg")
text = b""
while b"running, press" not in text and b"running for" not in text: text += os.read(r, 4096)
time.sleep(1); fl = fcntl.fcntl(w, fcntl.F_GETFL); os.set_blocking(w, False)
try:
    while True: os.write(w, b"#")
except BlockingIOError: pass
fcntl.fcntl(w, fcntl.F_SETFL, fl); time.sleep(3)
p.send_signal(signal.SIGTERM); t0 = time.monotonic(); time.sleep(3)
print("threads left:", sorted(open(f"/proc/{p.pid}/task/{t}/comm").read().strip() for t in os.listdir(f"/proc/{p.pid}/task")), flush=True)
g = subprocess.Popen(["/data/dbg/gdbserver", "--once", "--attach", "127.0.0.1:2345", str(p.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
print("exit code", p.wait(timeout=90), "after", round(time.monotonic() - t0, 1), "s (includes the time the debugger held it)")
