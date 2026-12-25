#!/usr/bin/env python3
"""hostsum.py OUT.txt: the summary of the records that hostval.sh left in hostval/."""
import re, statistics, sys
from pathlib import Path
H = Path(__file__).resolve().parent / "hostval"
def text(n): return re.sub(r"\x1b\[[0-9;]*m", "", (H / f"{n}.txt").read_text(errors="replace"))
def reports(t): return len(re.findall(r"WARNING: ThreadSanitizer|ERROR: (?:Address|Leak)Sanitizer|runtime error:", t))
out = ["# Host checks of the MB_DDF 1.2.1 source: x86-64 Linux, g++ 13.3.0, 12 CPUs", "# (hostval.sh; the PC was busy with other work, so the longest delays of ordinary programs mean little)", ""]
def part(title, rows, keep):
    out.append("## " + title)
    for label, name in rows:
        t = text(name); out.append(label)
        for l in t.splitlines():
            if re.search(keep, l): out.append("    " + l.strip())
        out.append(f"    reports of the sanitizer: {reports(t)}" if label.startswith(("tsan", "asan")) else f"    {t.splitlines()[-1]}")
        if label.startswith(("tsan", "asan")): out.append(f"    {t.splitlines()[-1]}")
    out.append("")
part("functional suite (mbddf_selftest), ordinary user", [("native", "func-native"), ("tsan", "func-tsan"), ("asan", "func-asan")], r"RESULT|FAIL")
part("functional suite with real-time priorities (rtbox.sh: root in a container); only then test 25 checks the priority inheritance", [("native", "func-rt-native"), ("tsan", "func-rt-tsan"), ("asan", "func-rt-asan")], r"RESULT|FAIL")
t = text("func-nopi"); n = len(re.findall("priority inheritance unsupported", t))
part(f"functional suite when the kernel refuses every priority-inheritance futex call (lock/nopi.c): {n} warnings, the locks then work as in 1.2.0", [("native", "func-nopi")], r"RESULT|FAIL")
part("the new test must fail on the library without priority inheritance: the final self-test with the 1.2.0 library, real-time priorities", [("1.2.0", "neg-v120")], r"RESULT|FAIL|waited")
part("programs that wait or publish are killed at random moments for 20 s; one waiter without a timeout and one publisher must not notice (stress/stress.cpp wait)", [("native", "kill-native"), ("tsan", "kill-tsan"), ("asan", "kill-asan")], r"^(OK|FAIL)")
part("a reader blocked without a timeout: unsubscribed by another thread, shared by two threads, its slot reused, its thread cancelled (unsub/unsub.cpp)", [("native", "unsub-native"), ("asan", "unsub-asan")], r"rounds")
part("the write lock: nine processes publish to one topic without pause, six of them are killed at random moments and started again; three survivors and a reader must not notice, nobody may keep an inherited priority (lock/lockstress.cpp), ordinary user",
     [("native", "lock-native"), ("tsan", "lock-tsan"), ("asan", "lock-asan")], r"^(OK|FAIL)")
part("the same with SCHED_FIFO priorities 0 (ordinary), 10-40 (rtbox.sh); the three numbers of the survivors are for the priorities 0, 20 and 40", [("native", "lock-rt-native"), ("tsan", "lock-rt-tsan"), ("asan", "lock-rt-asan")], r"^(OK|FAIL)")
part("the same with half of the processes on 1.2.0", [("1.2.1 and 1.2.0, ordinary user", "mixed-user"), ("1.2.1 and 1.2.0, real-time priorities, memory created by 1.2.1", "mixed-rt"),
     ("1.2.1 and 1.2.0, real-time priorities, memory created by 1.2.0", "mixed-rt-2"), ("only 1.2.0, real-time priorities", "mixed-old")], r"^(OK|FAIL)")
part("many threads log at once, with and without the topic lock, while others change settings and flush; every line comes out once or is counted as dropped (stress/stress.cpp log)",
     [("native, with fork()", "log-native2"), ("native, normal threads write directly", "log-native"), ("tsan", "log-tsan")], r"^(OK|FAIL)")
part("the program ends with 100 lines in the queue (stress/exitlog.cpp)", [("native", "exit-native"), ("native, no DDSCore: no output thread was started", "exit-native2"), ("tsan", "exit-tsan"), ("asan", "exit-asan")], r"runs,")
r = {}
for v, p, s, m, us, ms, k in re.findall(r"^(1\.2\.\d) +(\d) publishers, +(\d+) B: +(\d+) messages/s, +([\d.]+) us of processor time each, longest publish +([\d.]+) ms(.*)$", text("perf"), re.M):
    r.setdefault((bool(k.strip()), int(p), int(s)), {}).setdefault(v, []).append((int(m), float(us)))
out.append("## how many messages 1, 2 and 4 processes publish to ONE topic (lock/contend.cpp, ordinary priority, three runs each in turn): lowest - highest total per second")
out.append(f"    {'':42}{'1.2.0':>24}{'1.2.1':>24}")
for (paced, p, s), d in sorted(r.items()):
    rng = lambda x: f"{min(a for a, _ in x):,} - {max(a for a, _ in x):,}"
    out.append(f"    {p} publisher{'s' if p > 1 else ' '}, {s:>4} B, {'1000/s each' if paced else 'without pause':<16}{rng(d['1.2.0']):>24}{rng(d['1.2.1']):>24}")
one = r[(False, 1, 64)]; out.append(f"    processor time of one publish() of 64 B with one publisher: 1.2.0 {statistics.median(u for _, u in one['1.2.0']):.2f} us, 1.2.1 {statistics.median(u for _, u in one['1.2.1']):.2f} us (median)")
Path(sys.argv[1]).write_text("\n".join(out) + "\n"); print("\n".join(out))
