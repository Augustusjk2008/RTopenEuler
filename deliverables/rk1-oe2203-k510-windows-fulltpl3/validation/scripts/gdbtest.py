#!/usr/bin/env python3
"""The F5 path with the Windows gdb.exe (Wine): the project's debug.ps1 starts gdbserver on the board image; gdb.exe gets the
commands of the generated launch.json; the program is the one the Windows compiler built."""
import json, os, re, secrets, socket, subprocess, sys, time
from pathlib import Path
H = Path(__file__).resolve().parent; W = H / "wine/d"; PROJ = W / "work/proj"; V = H.parent / "vm"
ARM = next(H.parents[1].glob("arm-gnu-11.3/windows/*mingw*")); PKG = str(H.parent / "sp/install/rk1-sysroot")
port = json.loads((V / "vm.json").read_text())["port"]
def vm(cmd): return subprocess.run([str(H / "vm.sh"), "run", cmd], capture_output=True, text=True, timeout=120).stdout
def ps(*a): return subprocess.run([str(H / "ps.sh"), str(PROJ), "debug.ps1", *a], capture_output=True, text=True, timeout=600)
with socket.socket() as s: s.bind(("127.0.0.1", 0)); lport = s.getsockname()[1]
tunnel = subprocess.Popen(["ssh", "-N", "-i", str(V / "home/.ssh/id_ed25519"), "-o", f"UserKnownHostsFile={V / 'home/.ssh/known_hosts'}", "-o", "IdentitiesOnly=yes", "-p", str(port), "-L", f"127.0.0.1:{lport}:127.0.0.1:2345", "root@127.0.0.1"])
def gdb(steps, timeout=300):
    """steps: gdb commands, or numbers = seconds to wait before the next command"""
    pfx = f"/home/wine/p-{secrets.token_hex(4)}"
    script = (f'export WINEPREFIX={pfx}; wineboot -i >/dev/null 2>&1; ln -sfn /mnt/d "$WINEPREFIX/dosdevices/d:"; echo READY; '
              f'wine "$@"; rc=$?; wineserver -k 2>/dev/null; rm -rf {pfx}; exit $rc')
    p = subprocess.Popen(["docker", "run", "--rm", "-i", "--network", "host", "-v", f"{W}:/mnt/d", "-v", f"{ARM}:/mnt/d/Program Files (x86)/Arm GNU Toolchain aarch64-none-linux-gnu/11.3 rel1:ro",
        "-v", f"{H / 'wine-home'}:/home/wine", "--user", f"{os.getuid()}:{os.getgid()}", "-e", "HOME=/home/wine", "-e", "WINEDEBUG=-all", "rk1-wine-test:20261203", "bash", "-c", script, "bash",
        r"D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1\bin\aarch64-none-linux-gnu-gdb.exe", "-nx", "-q"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    p.stdout.readline()
    for s in steps:
        if isinstance(s, (int, float)): time.sleep(s); continue
        p.stdin.write(s + "\n"); p.stdin.flush()
    return p.communicate(timeout=timeout)[0].replace("\r", "")
def setup():
    cfg = json.loads((PROJ / ".vscode/launch.json").read_text().split("\n", 1)[1])["configurations"][0]
    c = [x["text"] for x in cfg["setupCommands"] if not x["text"].startswith("-")]
    c = [x.replace(PKG, "D:/tc/rk1-sysroot").replace(str(PROJ), "D:/work/proj").replace(":D:/", ";D:/") for x in c]
    return ["set confirm off", *c, "file D:/work/proj/build/aarch64/app/Debug/rk1_app", f"target remote 127.0.0.1:{lport}"]
r = {}
try:
    vm("pkill -9 -x rk1_app; rm -f /dev/shm/*MB_DDF*")
    p = ps("-NoBuild"); r["debug.ps1"] = {"exit": p.returncode, "listening": "Listening on port" in p.stdout}
    # the program runs until it is told to stop: SIGINT from a second session after the breakpoints
    import threading
    threading.Timer(105, lambda: vm("kill -INT $(pgrep -x rk1_app)")).start()
    o = gdb([*setup(), "break main", "continue", 12, "tbreak app::MotorLoop::on_command", "continue", 25, "next", "info threads", "print *command", "bt 2", 6,
             "tbreak app::MotorLoop::control", "continue", 12, "print sample_", "print setpoint_deg_", "info sharedlibrary", "tbreak app::print_report", "continue", 60,
             "print report.control.cycles", "print report.control.missed", "continue", 10, "quit"])
    (H / "gdb.log").write_text(o)
    r["gdb.exe"] = {"stopped_in_main": bool(re.search(r"Breakpoint 1, main \(", o)), "stopped_in_callback": bool(re.search(r"Temporary breakpoint \d+, app::MotorLoop::on_command", o)),
        "threads_seen": sorted(set(re.findall(r'"([\w-]+)"', o))), "command_in_callback": (re.search(r"= \{t_sample_ns = [^}]*torque = [^}]*\}", o) or [None])[0],
        "sample_in_control": (re.search(r"= \{t_sample_ns = [^}]*reserved = [^}]*\}", o) or [None])[0],
        "stopped_in_control": bool(re.search(r"Temporary breakpoint \d+, app::MotorLoop::control", o)), "mb_ddf_symbols": bool(re.search(r"Yes .*libMB_DDF\.so\.1", o)),
        "cycles_and_missed": re.findall(r"\$\d+ = (\d+)\n", o)[-2:], "exited_normally": "exited normally" in o}
    log = vm("cat /tmp/rk1-gdbserver.log"); r["watchdog_false_alarm"] = "[watchdog]" in log; r["report_printed"] = "Real-time report" in log
    # stop button: the debugger kills the program while its callback threads wait; then a normal run
    ps("-NoBuild"); o = gdb([*setup(), "tbreak app::StatusReporter::on_setpoint", "continue", 30, "kill", "quit"])
    p = ps("-Run", "-NoBuild", "-ProgramArgs", "run 5")
    r["run_after_debugger_kill"] = {"killed": "killed" in o, "exit": p.returncode, "segment_removed": "removed shared memory" in p.stdout, "report": "Real-time report" in p.stdout}
finally:
    tunnel.terminate()
Path(sys.argv[1]).write_text(json.dumps(r, ensure_ascii=False, indent=1) + "\n"); print(json.dumps(r, ensure_ascii=False, indent=1))
