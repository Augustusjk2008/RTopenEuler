#!/usr/bin/env python3
"""hold.py PID THREAD MILLISECONDS [TIMES [PAUSE_MS]]: stop one thread of a running program for a while (ptrace); the others go on."""
import ctypes, os, sys, time
libc = ctypes.CDLL(None, use_errno=True)
libc.ptrace.argtypes = [ctypes.c_long, ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p]; libc.ptrace.restype = ctypes.c_long
DETACH, SEIZE, INTERRUPT, WALL = 17, 0x4206, 0x4207, 0x40000000
def pt(req, tid):
    if libc.ptrace(req, tid, None, None) < 0: raise OSError(ctypes.get_errno(), f"ptrace {req:#x}")
pid, name, ms = int(sys.argv[1]), sys.argv[2], float(sys.argv[3]); times = int(sys.argv[4]) if len(sys.argv) > 4 else 1
pause = float(sys.argv[5]) if len(sys.argv) > 5 else 0
tid = next(int(t) for t in os.listdir(f"/proc/{pid}/task") if open(f"/proc/{pid}/task/{t}/comm").read().strip() == name)
held = 0
for _ in range(times):
    try:
        pt(SEIZE, tid); pt(INTERRUPT, tid); os.waitpid(tid, WALL)
        time.sleep(ms / 1000); held += 1; pt(DETACH, tid)
    except OSError as e:
        print("the program ended while", name, "was held" if held else "was to be held", "-", e); break
    time.sleep(pause / 1000)
print("held", name, held, "times for", ms, "ms")
