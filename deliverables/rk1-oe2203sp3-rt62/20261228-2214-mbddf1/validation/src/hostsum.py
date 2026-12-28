#!/usr/bin/env python3
"""hostsum.py OUT.txt: the summary of the records that hostval.sh left in hostval/."""
import re, statistics, sys
from pathlib import Path
H = Path(__file__).resolve().parent / "hostval"
def text(n): return re.sub(r"\x1b\[[0-9;]*m", "", (H / f"{n}.txt").read_text(errors="replace"))
def reports(t): return len(re.findall(r"WARNING: ThreadSanitizer|ERROR: (?:Address|Leak)Sanitizer|runtime error:", t))
out = ["# Host checks of the MB_DDF 1.2.2 source: x86-64 Linux, g++ 13.3.0, 12 CPUs", "# (hostval.sh; the PC was busy with other work, so the longest delays of ordinary programs mean little)", ""]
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
part("programs that wait or publish are killed at random moments for 20 s; one waiter without a timeout and one publisher must not notice (stress/stress.cpp wait)", [("native", "kill-native"), ("tsan", "kill-tsan"), ("asan", "kill-asan")], r"^(OK|FAIL)")
part("a reader blocked without a timeout: unsubscribed by another thread, shared by two threads, its slot reused, its thread cancelled (unsub/unsub.cpp)", [("native", "unsub-native"), ("asan", "unsub-asan")], r"rounds")
part("the write lock: nine processes publish to one topic without pause, six of them are killed at random moments and started again; three survivors and a reader must not notice, nobody may keep an inherited priority (lock/lockstress.cpp), ordinary user",
     [("native", "lock-native"), ("tsan", "lock-tsan"), ("asan", "lock-asan")], r"^(OK|FAIL)")
part("the same with SCHED_FIFO priorities 0 (ordinary), 10-40 (rtbox.sh); the three numbers of the survivors are for the priorities 0, 20 and 40", [("native", "lock-rt-native"), ("tsan", "lock-rt-tsan"), ("asan", "lock-rt-asan")], r"^(OK|FAIL)")
part("the same with half of the processes on 1.2.0", [("1.2.2 and 1.2.0, ordinary user", "mixed-user"), ("1.2.2 and 1.2.0, real-time priorities, memory created by 1.2.2", "mixed-rt"),
     ("1.2.2 and 1.2.0, real-time priorities, memory created by 1.2.0", "mixed-rt-2"), ("only 1.2.0, real-time priorities", "mixed-old")], r"^(OK|FAIL)")
part("many threads log at once, with and without the topic lock, while others change settings and flush; every line comes out once or is counted as dropped (stress/stress.cpp log)",
     [("native, with fork()", "log-native2"), ("native, normal threads write directly", "log-native"), ("tsan", "log-tsan")], r"^(OK|FAIL)")
part("the program ends with 100 lines in the queue (stress/exitlog.cpp)", [("native", "exit-native"), ("native, no DDSCore: no output thread was started", "exit-native2"), ("tsan", "exit-tsan"), ("asan", "exit-asan")], r"runs,")
O = Path(__file__).resolve().parent / "out"
def rec(n): return re.sub(r"\x1b\[[0-9;]*m", "", (O / f"{n}.txt").read_text(errors="replace")).splitlines()
out.append("## new test 26 must fail on the library without the correction (func.sh with other libraries under the final self-test)")
for label, n in (("released 1.2.1 (test 02 compares the version)", "neg-121"), ("only the first of the two corrections", "neg-step1"), ("a draft that took damaged messages for overwritten ones", "neg-draft")):
    out.append(label); out += ["    " + l.strip() for l in rec(n) if re.search(r"FAIL|RESULT|0 although|damaged: |never pauses:", l)]
out += ["", "## the whole functional suite repeated", *("    " + l for l in rec("rep")), ""]
out += ["## poll0.cpp with 1.2.2: 4,000 overruns, 4,000 new subscribers, a writer that never pauses", *("    " + l for l in rec("final-poll0")), ""]
out += ["## race.cpp: a reader that cannot keep up with a writer that never pauses, 3 s each; base = 1.2.1, final = 1.2.2", *("    " + l for l in rec("final-compare") if "collect2" not in l and "cannot find" not in l), ""]
Path(sys.argv[1]).write_text("\n".join(out) + "\n"); print("\n".join(out))
