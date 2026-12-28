#!/usr/bin/env python3
"""Tests the health service on the RK1 board: what tests on a PC and in a virtual machine cannot show.

usage: python3 board_test.py check [--link INTERFACE]
       python3 board_test.py latency [--rtbench FILE] [--rounds N] [--seconds N]

check    About a minute: the installed service, its readings against those of the board, and what it says when simulated
         applications crash, hang and stall and when it is restarted and stopped itself. Then the two test programs next to
         this script. --link INTERFACE also asks you to pull and plug the cable of that port.
latency  About an hour, unattended: RTBench measurements with the service off and on, with 8 applications, and with
         restarts of the service during the measurement. Every round has all five, each time in another order, so that
         slow changes such as the temperature do not favour one of them. A line of the result is marked when the service
         makes it worse in every round. Needs the program rk1-rtbench: the RTBench desktop tool leaves it below
         /data/rk1-rtbench with its first test, or name it with --rtbench.

Run it as root on the board. It changes the settings of the service for some seconds and puts them back, and it leaves the
service running. Applications that are registered are not touched. The results also go to /data/rk1-health-test.
Exit status: 0 everything as expected, 1 something is not, 2 the test could not run.
"""
import argparse
import contextlib
import json
import math
import os
import signal
import statistics
import subprocess
import sys
import time
from pathlib import Path

SERVICE, SOCKET = "rk1-uav-health.service", "rk1-uav-health.socket"
CONFIG = Path("/etc/rk1/uav-health.conf")
RESULTS = Path("/data/rk1-health-test")


class CannotRun(Exception):
    pass


def run(*command, timeout=120):
    return subprocess.run([str(part) for part in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=timeout)


def report():
    """The report as a dictionary, or None when the service does not answer"""
    done = subprocess.run(["rk1-healthctl", "status", "--json"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=30)
    return json.loads(done.stdout) if done.returncode <= 2 and done.stdout else None


def wait_for(condition, seconds, pause=0.05):
    end = time.monotonic() + seconds
    while True:
        value = condition()
        if value or time.monotonic() > end:
            return value
        time.sleep(pause)


def app(name):
    return next((a for a in (report() or {"apps": []})["apps"] if a["name"] == name), None)


def active(source):
    """Names of the faults of this source that have not ended"""
    current = report()
    if current is None:
        raise CannotRun("no health report to check for faults")
    return {f["fault"] for f in current["faults"] if f["source"] == source and f["active"]}


def systemctl(*args):
    done = run("systemctl", *args)
    if done.returncode != 0:
        raise CannotRun(f"systemctl {' '.join(args)} failed: {done.stdout.strip()}")
    return done.stdout.strip()


def show(unit, name):
    return systemctl("show", "-p", name, "--value", unit)


def main_pid():
    pid = show(SERVICE, "MainPID")
    if not pid.isdecimal() or int(pid) <= 1:
        raise CannotRun(f"{SERVICE} has no running main process (MainPID={pid})")
    return int(pid)


def restart():
    systemctl("restart", SERVICE)
    if not wait_for(report, 10):
        raise CannotRun("no health report after restart")
    return main_pid()


def service(on):
    """Both units: with the socket alone the next connection would start the service again"""
    systemctl("start" if on else "stop", SOCKET, SERVICE)
    expected = "active" if on else "inactive"
    if any(show(unit, "ActiveState") != expected for unit in (SOCKET, SERVICE)) or (on and not wait_for(report, 10)):
        raise CannotRun(f"could not verify that both health units are {expected}")


@contextlib.contextmanager
def restoring():
    """Defer further interrupts while putting settings and units back."""
    previous = signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT, signal.SIGTERM, signal.SIGHUP})
    try:
        yield
    finally:
        signal.pthread_sigmask(signal.SIG_SETMASK, previous)


def cpu_seconds(pid):
    fields = Path(f"/proc/{pid}/stat").read_text().rpartition(")")[2].split()
    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


class Simulated:
    """An application played by rk1-healthctl; it ends with the block"""
    def __init__(self, name, plan, period_ms=100, *options):
        self.name = name
        self.process = subprocess.Popen(["rk1-healthctl", "simulate", "--app", name, "--period-ms", str(period_ms), "--plan", plan, *options],
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.process.terminate()   # it unregisters
        self.process.wait(10)


@contextlib.contextmanager
def settings(**values):
    """Other settings for the length of the block"""
    before = CONFIG.read_bytes()
    text = before.decode()
    for key, value in values.items():
        text += f"\n{key}={value}\n"   # last setting wins, including with whitespace in the original
    try:
        CONFIG.write_text(text)
        restart()
        yield
    finally:
        with restoring():
            CONFIG.write_bytes(before)
            if CONFIG.read_bytes() != before:
                raise CannotRun(f"could not restore {CONFIG}")
            restart()


# ---- check ----------------------------------------------------------------------------------------------------------

results = []


def check(name, good, detail=""):
    results.append({"check": name, "ok": bool(good), "detail": str(detail)})
    print(f"{'ok    ' if good else 'FAILED'}  {name}{f'  ({detail})' if detail != '' else ''}", flush=True)


def check_service():
    check("both units are enabled and run", all(show(u, "UnitFileState") == "enabled" and show(u, "ActiveState") == "active" for u in (SERVICE, SOCKET)))
    pid = main_pid()
    status = dict(line.split(":\t", 1) for line in Path(f"/proc/{pid}/status").read_text().splitlines() if ":\t" in line)
    check("runs on CPUs 1 to 3 only, never on a Cortex-A76", status["Cpus_allowed_list"].strip() == "1-3", status["Cpus_allowed_list"].strip())
    check("ordinary priority, nice 10", os.sched_getscheduler(pid) == os.SCHED_OTHER and os.getpriority(os.PRIO_PROCESS, pid) == 10)
    check("one thread, little memory, no privileges", status["Threads"].strip() == "1" and int(status["VmRSS"].split()[0]) < 8192 and
          int(status["CapEff"], 16) == 0, f"{status['VmRSS'].strip()} resident")
    check("does not use MB_DDF", "MB_DDF" not in Path(f"/proc/{pid}/maps").read_text())
    before, start = cpu_seconds(pid), time.monotonic()
    time.sleep(10)
    used = (cpu_seconds(pid) - before) / (time.monotonic() - start) * 100
    check("uses less than 1 % of one CPU", used < 1, f"{used:.2f} %")


def zones():
    values = []
    for zone in Path("/sys/class/thermal").glob("thermal_zone*/temp"):
        try:
            values.append(int(zone.read_text()) / 1000)
        except (OSError, ValueError):
            pass
    return values


def check_readings():
    system = report()["system"]
    measured, shown = zones(), system["temperature_millicelsius"]
    check("temperature is that of the hottest sensor", measured and shown is not None and abs(shown / 1000 - max(measured)) <= 5 and 5 < max(measured) < 120,
          f"report {'none' if shown is None else shown / 1000} C, sensors {' '.join(f'{v:.1f}' for v in measured) or 'none'}")
    space = os.statvfs("/data")
    total, free = space.f_blocks * space.f_frsize, space.f_bavail * space.f_frsize
    check("/data is its own partition and is measured", os.path.ismount("/data") and system["data_state"] == "ok" and
          system["data_total_bytes"] == total and abs(system["data_free_bytes"] - free) < 64 << 20,
          f"{system['data_state']}, {system['data_free_bytes'] / 2**30:.1f} of {system['data_total_bytes'] / 2**30:.1f} GiB free")
    memory = {line.split(":")[0]: int(line.split()[1]) for line in Path("/proc/meminfo").read_text().splitlines()}
    used = 1000 * (memory["MemTotal"] - memory["MemAvailable"]) / memory["MemTotal"]
    check("memory in use", abs(system["memory_used_permille"] - used) < 50, f"{system['memory_used_permille'] / 10} %")
    # The same way with a limit that is certainly passed: from the sensor and the partition to a fault, and back.
    if shown is not None:
        with settings(temperature_limit_c=max(1, int(shown / 1000) - 10)):
            check("a lower limit gives temperature-high", wait_for(lambda: "temperature-high" in active("temperature"), 8))
    with settings(data_min_free_mib=(system["data_free_bytes"] >> 20) + 1000):
        check("a higher limit gives data-low-space", wait_for(lambda: "data-low-space" in active("/data"), 8))
    time.sleep(4)                  # long enough for a fault to be reported
    check("no fault with the normal limits", not active("temperature") and not active("/data"), " ".join(sorted(active("temperature") | active("/data"))))


def check_applications():
    name = "board-test"
    check("the log can be rotated", run("journalctl", "--rotate").returncode == 0)   # what follows has to be in the new one
    with Simulated(name, "run:1,kill"):
        check("a crash is reported", wait_for(lambda: active(name) == {"app-exited"}, 8))
    errors = run("journalctl", "-b", "-u", SERVICE, "-p", "err", "-o", "cat", "--no-pager", "-n", "20").stdout
    check("and is in the journal as an error", f"fault raised: app-exited source={name}" in errors)
    with Simulated(name, "run:2,close") as back:
        check("it is over when the application is back", wait_for(lambda: app(name) and not active(name), 8))
        back.process.wait(15)
    check("an orderly end is no fault", not active(name) and not app(name))
    with Simulated(name, "run:1,hang:3,run:20,close"):
        check("a hang is reported", wait_for(lambda: active(name) == {"heartbeat-stopped"}, 8))
        check("it is over when heartbeats come again", wait_for(lambda: app(name) and app(name)["condition"] == "ok" and not active(name), 8))
    with Simulated(name, "run:1,stall:20,close", 100, "--progress-ms", "1000"):
        check("work that does not go on is reported", wait_for(lambda: active(name) == {"progress-stalled"}, 8))
    check("no fault is left behind", wait_for(lambda: not active(name), 8))


def check_restarts():
    name = "board-test-runner"
    with Simulated(name, "run:100000,close") as runner:
        registered = wait_for(lambda: app(name), 8)
        if not registered:
            raise CannotRun("runner did not register")
        first, start = registered["heartbeats"], time.monotonic()
        try:
            original = main_pid()
            old = restart()
            if old == original:
                raise CannotRun("restart did not replace the daemon")
            check("an application registers again after a restart", wait_for(lambda: app(name), 5) and not active(name))
            # Target the unit even if the process exits between inspection and delivery.
            systemctl("kill", "--kill-who=main", "--signal=SIGKILL", SERVICE)
            recovered = wait_for(lambda: app(name) and main_pid() != old, 10)
            check("a killed service comes back", recovered and not active(name))
            service(False)
            time.sleep(7)              # longer than the longest pause between two attempts of the library
            off = show(SERVICE, "ActiveState"), show(SOCKET, "ActiveState")
            check("switched off it stays off, the application runs on", off == ("inactive", "inactive") and runner.process.poll() is None)
        finally:
            with restoring():
                service(True)
        there = wait_for(lambda: app(name), 10)
        beats, expected = (there or {"heartbeats": 0})["heartbeats"] - first, (time.monotonic() - start) * 10
        check("not one heartbeat was held up meanwhile", there and not active(name) and abs(beats - expected) < 10, f"{beats} heartbeats, {expected:.0f} expected")
    check("it unregisters in an orderly way", wait_for(lambda: not app(name), 5) and not active(name))


def check_programs():
    for name in ("health_logic_test", "health_client_test"):
        program = Path(__file__).resolve().parent / name
        if not program.exists():
            print(f"        {name} is not next to this script and does not run")
            continue
        done = run(program, timeout=300)
        check(name, done.returncode == 0, done.stdout.strip().splitlines()[-1] if done.stdout.strip() else "no output")
        if done.returncode != 0:
            print(done.stdout)


def check_link(interface):
    port = Path("/sys/class/net") / interface
    if not port.exists():
        check(f"{interface} is there", False, "this system has " + " ".join(sorted(p.name for p in port.parent.iterdir())))
        return
    if run("cat", port / "carrier").stdout.strip() != "1":
        check(f"{interface} is connected", False, "connect the cable and start again")
        return
    here = os.environ.get("SSH_CONNECTION", "").split()[2:3]
    if here and here[0] in run("ip", "-o", "addr", "show", "dev", interface).stdout:
        check(f"{interface} can be pulled", False, "you are connected through this port; use another one, or the serial console")
        return
    with settings(links=interface):
        check(f"{interface} is watched", wait_for(lambda: (report() or {"system": {"links_watched": 0}})["system"]["links_watched"] == 1 and not active(interface), 10))
        print(f"\n>>> Pull the cable of {interface} now, within 60 s. The console and the other ports are not affected.\n", flush=True)
        check("the lost connection is reported", wait_for(lambda: active(interface) == {"link-down"}, 60))
        print(f"\n>>> Plug it in again, within 60 s.\n", flush=True)
        check("and is over when the cable is back", wait_for(lambda: not active(interface), 60))


def command_check(options):
    if not wait_for(report, 5):
        raise CannotRun("the health service does not answer; see systemctl status rk1-uav-health")
    check_service()
    check_readings()
    check_applications()
    check_restarts()
    check_programs()
    if options.link:
        check_link(options.link)
    complaints = [line for line in run("dmesg").stdout.splitlines() if "rk1-uav" in line or "rk1-health" in line]
    check("no kernel message about the service", not complaints, " | ".join(complaints[:3]))
    time.sleep(4)
    print("\n" + run("rk1-healthctl").stdout)
    failed = [r["check"] for r in results if not r["ok"]]
    print(f"{len(results)} checks, {len(failed)} failed{': ' + '; '.join(failed) if failed else ''}")
    return {"checks": results, "report": report()}, not failed


# ---- latency --------------------------------------------------------------------------------------------------------

# Name: service on, applications, restarts during the measurement
SETUPS = {
    "off": (False, 0, False),
    "on": (True, 0, False),
    "off+8": (False, 8, False),
    "on+8": (True, 8, False),
    "on+8+restarts": (True, 8, True),
}
# Compared are setups that differ in nothing but the service: run_benchmark() looks at all setups with applications in the
# same way, also with the service off, because the programs it starts take time on the CPUs as well.
PAIRS = (("off", "on", "no application"),
         ("off+8", "on+8", "8 applications"),
         ("off+8", "on+8+restarts", "8 applications, service restarted during the measurements"))
SCENARIOS = ("idle", "memory", "udp", "mixed")
LOADS = {"idle": set(), "memory": {"memory"}, "udp": {"udp"},
         "mixed": {"cpu", "memory", "sched", "udp", "disk"}}


def find_rtbench(given):
    found = [given] if given else sorted(Path("/data/rk1-rtbench").glob("bin-*/rk1-rtbench"), key=lambda path: path.stat().st_mtime)
    if not found or not os.access(found[-1], os.X_OK):
        raise CannotRun("no rk1-rtbench: run one test with the RTBench desktop tool (it leaves the program below /data/rk1-rtbench), or copy "
                        "board-bundle/rk1-rtbench of its zip to the board, chmod +x it and name it with --rtbench")
    return found[-1]


def quantile(histogram, share):
    """As RTBench does it: buckets of 1 us, rounded up"""
    rank, seen = max(1, math.ceil(sum(histogram.values()) * share - 1e-9)), 0
    for upper in sorted(histogram):
        seen += histogram[upper]
        if seen >= rank:
            return upper
    return None


def read_cases(folder, restarts=None, checkpoints=None):
    """{(scenario, CPU group): (P99.9 in us, highest in us, missed periods)}"""
    groups = {cpu["cpu"]: cpu["group"] for cpu in json.loads((folder / "env.json").read_text())["cpus"]}
    values = {}
    for file in sorted((folder / "cases").glob("*.json")):
        case = json.loads(file.read_text())
        if case["status"] != "complete":
            raise CannotRun(f"RTBench: {case['scenario']}: {case['status']} {case['error']}")
        loads = case.get("loads", {})
        if (case.get("load_failures") or set(loads) != LOADS.get(case["scenario"]) or
                any(load["workers"] <= 0 or load["per_s"] <= 0 for load in loads.values())):
            raise CannotRun(f"RTBench load missing or failed in {file}")
        if restarts is not None and not any(case["measure_start_ns"] <= at < case["measure_end_ns"] for at in restarts):
            raise CannotRun(f"no verified service restart during {case['scenario']} in {folder}")
        if checkpoints is not None:
            # Each successful checkpoint has strictly newer counters for every simulator.
            # Require both observations completely inside the case, excluding warmup and teardown.
            inside = sum(case["measure_start_ns"] <= c["before_ns"] <= c["after_ns"] < case["measure_end_ns"]
                         for c in checkpoints)
            if inside < 2:
                raise CannotRun(f"client progress not verified during {case['scenario']} in {folder}")
        for group in sorted(set(groups.values())):
            cpus = [data for cpu, data in case["per_cpu"].items() if groups[int(cpu)] == group]
            histogram = {}
            for upper, count in (pair for data in cpus for kind in data["hist"].values() for pair in kind):
                histogram[upper] = histogram.get(upper, 0) + count
            values[case["scenario"], group] = (quantile(histogram, 0.999), max(d["max_ns"] for d in cpus) / 1000, sum(d["skipped"] for d in cpus))
    if {scenario for scenario, _ in values} != set(SCENARIOS):
        raise CannotRun(f"RTBench has not measured everything, see {folder}")
    return values


def registered_clients(clients, previous, checkpoints=None):
    """A successful checkpoint requires every simulator to have made progress since the last."""
    before = time.monotonic_ns()
    current = report()
    if not current:
        return False
    seen = {(a["name"], a["pid"]): a["heartbeats"] for a in current["apps"] if a["condition"] == "ok"}
    for client in clients:
        key = client.name, client.process.pid
        if client.process.poll() is not None or seen.get(key, 0) <= previous.get(key, 0):
            return False
    previous.update(seen)
    if checkpoints is not None:
        checkpoints.append({"before_ns": before, "after_ns": time.monotonic_ns(),
                            "heartbeats": {c.name: seen[c.name, c.process.pid] for c in clients}})
    return True


def instance():
    """(main PID, start in ns of CLOCK_MONOTONIC as RTBench uses it, state) of the service, from one program"""
    text = systemctl("show", "-p", "MainPID", "-p", "ActiveEnterTimestampMonotonic", "-p", "ActiveState", SERVICE)
    values = dict(line.split("=", 1) for line in text.splitlines() if "=" in line)
    return int(values["MainPID"]), int(values["ActiveEnterTimestampMonotonic"]) * 1000, values["ActiveState"]


def run_benchmark(runner, seconds, clients, restarts, pid, previous):
    """Keep the checks in the calling thread so a failed restart invalidates this measurement."""
    end = time.monotonic() + len(SCENARIOS) * (seconds + 60)
    activations, checkpoints = [], []
    watch = bool(clients) or restarts
    while runner.poll() is None:
        left = end - time.monotonic()
        if left <= 0:
            raise CannotRun("RTBench timed out")
        try:
            runner.wait(min(seconds / 4, left) if watch else left)
        except subprocess.TimeoutExpired:
            if not watch or time.monotonic() >= end:
                raise CannotRun("RTBench timed out")
            # One report and one question to systemd each time, whatever the setup. Only a restart comes on top.
            if not pid:
                if report() or instance()[2] != "inactive":
                    raise CannotRun("the service did not stay off")
                continue
            replacing = restarts and len(checkpoints) % 2 == 0
            if replacing:
                begun = time.monotonic_ns()
                systemctl("restart", SERVICE)
                done = time.monotonic_ns()
            if not wait_for(lambda: registered_clients(clients, previous, checkpoints), 10, 0.5):
                raise CannotRun("the progress of the simulated applications could not be verified")
            now, at, state = instance()
            if state != "active" or (now == pid) == replacing or (replacing and not begun <= at <= done):
                raise CannotRun("restart did not replace the daemon" if replacing else "the daemon was lost during the measurement")
            if replacing:
                pid = now
                activations.append(at)
    if runner.returncode != 0:
        raise CannotRun("RTBench has failed, see stdout.txt")
    if any(c.process.poll() is not None for c in clients):
        raise CannotRun("one of the simulated applications exited early")
    if pid and (main_pid() != pid or not wait_for(lambda: registered_clients(clients, previous), 2)):
        raise CannotRun("the daemon or a registration was lost during the measurement")
    if not pid and any(show(unit, "ActiveState") != "inactive" for unit in (SOCKET, SERVICE)):
        raise CannotRun("the service did not stay off")
    return activations, checkpoints


def measure(rtbench, setup, seconds, folder):
    on, apps, restarts = SETUPS[setup]
    service(on)
    with contextlib.ExitStack() as stack:
        clients = [stack.enter_context(Simulated(f"board-test-{i}", "run:1000000,close", 10)) for i in range(apps)]
        previous = {}
        if on and not wait_for(lambda: registered_clients(clients, previous), 10):
            raise CannotRun("the simulated applications have not registered")
        pid = main_pid() if on else 0
        before, start = cpu_seconds(pid) if on else 0, time.monotonic()
        (folder / "io").mkdir(parents=True)
        with open(folder / "stdout.txt", "wb") as out:
            runner = subprocess.Popen([str(rtbench), "run", "--out", str(folder), "--label", f"health service {setup}", "--scenarios", ",".join(SCENARIOS),
                                       "--backends", "rt", "--periods-us", "1000", "--seconds", str(seconds), "--io-dir", str(folder / "io")],
                                      stdout=out, stderr=subprocess.STDOUT)
        try:
            activations, checkpoints = run_benchmark(runner, seconds, clients, restarts, pid, previous)
        finally:
            if runner.poll() is None:
                runner.terminate()
                runner.wait(30)
        load = None if not on or restarts else (cpu_seconds(pid) - before) / (time.monotonic() - start) * 100
    if on and apps:
        (folder / "health.json").write_text(json.dumps({"active_mono_ns": activations, "checkpoints": checkpoints}) + "\n")
    return read_cases(folder, activations if restarts else None, checkpoints if on and apps else None), load, len(activations)


def worse(before, after):
    """Whether it is worse every time: by more than 1 us (a step of the histogram) and 1 % in the middle, and the best round
    after is worse than the worst round before. Measurements of the same thing differ, too: with 6 rounds each, two that are
    alike look like this once in 900 comparisons."""
    middle = statistics.median(before)
    return statistics.median(after) - middle > max(1.0, middle * 0.01) and min(after) > max(before)


def compare(rounds):
    """Lines of the tables, and whether the service makes no difference that repeats"""
    lines, good = [], True
    for old, new, title in PAIRS:
        lines += ["", f"{title}: service off -> on   (us, medians of {len(rounds)} rounds)",
                  f"  {'scenario':<8} {'CPUs':<4} {'P99.9':>17}{'':8} {'highest per round':>19}{'':8} {'highest of all':>17} {'missed periods':>16}"]
        for key in sorted(rounds[0][old], key=lambda k: (SCENARIOS.index(k[0]), k[1])):
            before, after = ([one[setup][key] for one in rounds] for setup in (old, new))
            marks, line = [], f"  {key[0]:<8} {key[1]:<4}"
            for name, index in (("P99.9", 0), ("highest", 1)):
                a, b = [v[index] for v in before], [v[index] for v in after]
                x, y = statistics.median(a), statistics.median(b)
                line += f" {x:>7.0f} -> {y:<6.0f} {round((y - x) / x * 100):>+5d} %"
                if worse(a, b):
                    marks.append(name)
            missed = sum(v[2] for v in before), sum(v[2] for v in after)
            if missed[1] > missed[0]:
                marks.append("missed")
            line += f" {max(v[1] for v in before):>7.0f} -> {max(v[1] for v in after):<6.0f} {missed[0]:>6} -> {missed[1]:<6}"
            lines.append((line + (f"  <-- {', '.join(marks)}" if marks else "")).rstrip())
            good = good and not marks
    return lines, good


def command_latency(options):
    rtbench = find_rtbench(options.rtbench)
    if run("pgrep", "-x", "rk1-rtbench").returncode == 0:
        raise CannotRun("a test with RTBench is running")
    if not wait_for(report, 5):
        raise CannotRun("the health service does not answer; see systemctl status rk1-uav-health")
    names, rounds, loads = list(SETUPS), [], {}
    folder = RESULTS / time.strftime("latency-%Y%m%d-%H%M%S")
    minutes = options.rounds * len(names) * len(SCENARIOS) * (options.seconds + 6) / 60
    print(f"{options.rounds} rounds of {len(names)} runs, {options.seconds} s for each of {', '.join(SCENARIOS)}: about {minutes:.0f} minutes. Results in {folder}", flush=True)
    others = [a["name"] for a in report()["apps"]]
    if others:
        print(f"registered applications keep running and are part of every measurement: {', '.join(others)}", flush=True)
    try:
        for number in range(options.rounds):
            values = {}
            for setup in names[number % len(names):] + names[:number % len(names)]:
                values[setup], load, restarts = measure(rtbench, setup, options.seconds, folder / f"round{number + 1}-{setup}")
                if load is not None:
                    loads.setdefault(setup, []).append(load)
                worst = max(value[1] for value in values[setup].values())
                print(f"{time.strftime('%H:%M:%S')}  round {number + 1}  {setup:<14} highest {worst:.0f} us{f', {restarts} restarts' if restarts else ''}", flush=True)
            rounds.append(values)
    finally:
        with restoring():
            service(True)
    lines, good = compare(rounds)
    lines += ["", "CPU time of the service, of one CPU: " + ", ".join(f"{setup} {statistics.mean(v):.2f} %" for setup, v in loads.items()),
              "", "good: no line is marked, the service makes no difference that repeats" if good else
              "look at the lines with <--. Repeat the test: what comes from the service is marked again, what comes by chance is not."]
    if options.rounds < 5:
        lines.append("With fewer than 5 rounds many marks come by chance.")
    print("\n".join(lines))
    (folder / "table.txt").write_text("\n".join(lines) + "\n")
    plain = [{setup: {f"{s}/{g}": v for (s, g), v in values.items()} for setup, values in one.items()} for one in rounds]
    return {"rtbench": str(rtbench), "seconds": options.seconds, "rounds": plain, "cpu_percent": loads, "table": lines}, good


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, usage=argparse.SUPPRESS)
    commands = parser.add_subparsers(dest="command", required=True)
    one = commands.add_parser("check")
    one.add_argument("--link")
    two = commands.add_parser("latency")
    two.add_argument("--rtbench", type=Path)
    two.add_argument("--rounds", type=int, default=6)
    two.add_argument("--seconds", type=int, default=25)
    options = parser.parse_args()
    for number in (signal.SIGTERM, signal.SIGHUP):               # end in an orderly way, so that everything is put back
        if signal.getsignal(number) != signal.SIG_IGN:          # nohup
            signal.signal(number, lambda *_: sys.exit(2))
    try:
        if os.geteuid() != 0:
            raise CannotRun("run it as root")
        if options.command == "latency" and (options.rounds < 1 or options.seconds < 1):
            raise CannotRun("--rounds and --seconds must be at least 1")
        data, good = (command_check if options.command == "check" else command_latency)(options)
    except (CannotRun, OSError, ValueError, subprocess.TimeoutExpired) as reason:
        print(f"board_test.py: {reason}", file=sys.stderr)
        return 2
    data["uname"] = " ".join(os.uname())
    data["ok"] = good
    RESULTS.mkdir(parents=True, exist_ok=True)
    file = RESULTS / f"{options.command}-{time.strftime('%Y%m%d-%H%M%S')}.json"
    file.write_text(json.dumps(data, indent=1, ensure_ascii=False) + "\n")
    print(f"written: {file}")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
