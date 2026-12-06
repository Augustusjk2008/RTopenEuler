#!/usr/bin/env python3
"""Run or render an RK1 timer-jitter experiment. Target runtime: Python 3.9+."""
import argparse
import contextlib
import itertools
import json
import math
import multiprocessing as mp
import os
from pathlib import Path
import re
import selectors
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
DEFAULT = dict(seconds=10, periods_us=[1000], backends=["hard", "user"], cpus="allowed",
               load_cpus="allowed", priority=80, mlock=True, budget_us=0, jitter_budget_us=0, raw_limit=0,
               repeats=1, warmup=1, workers=0, cpu_pct=100, memory_mib=16, io_dir="/var/tmp",
               io_mib=8, io_kib=16, udp_bytes=256, on_ms=500, off_ms=500,
               uart_device="", baud=115200, uart_bytes=256, monitor_ms=250)
LOADS = ["cpu", "memory", "sched", "udp", "disk"]
CASES = {"idle": {"loads": []}, **{s: {"loads": [s]} for s in LOADS},
         "mixed": {"loads": LOADS}, "burst": {"loads": LOADS, "burst": True}}
LIMITS = {"seconds": (1, 86400), "priority": (0, 99), "budget_us": (0, 86400000000),
          "raw_limit": (0, 1000000), "repeats": (1, 1000), "warmup": (0, 3600),
          "workers": (0, 256), "cpu_pct": (1, 100), "memory_mib": (1, 2048),
          "io_mib": (1, 4096), "io_kib": (1, 1024), "udp_bytes": (1, 65507),
          "on_ms": (1, 3600000), "off_ms": (1, 3600000), "jitter_budget_us": (0, 86400000000),
          "baud": (1, 4000000), "uart_bytes": (8, 65536), "monitor_ms": (100, 5000)}


def read(path, default=""):
    try:
        return Path(path).read_text(encoding="utf-8", errors="replace").strip().strip("\0")
    except OSError:
        return default


def write_json(path, value):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    temp.replace(path)


def cpu_list(spec):
    allowed = set(os.sched_getaffinity(0))
    if spec == "allowed":
        return sorted(allowed)
    if not isinstance(spec, str) or not re.fullmatch(r"\d+(-\d+)?(,\d+(-\d+)?)*", spec):
        raise ValueError(f"invalid CPU set {spec!r}")
    cpus = set()
    for token in spec.split(","):
        first, _, last = token.partition("-")
        a, b = int(first), int(last or first)
        if not 0 <= a <= b < 1024:
            raise ValueError(f"invalid CPU range {token}")
        cpus.update(range(a, b + 1))
    if not cpus.issubset(allowed):
        raise ValueError(f"CPU set {spec} exceeds allowed CPUs {sorted(allowed)}")
    return sorted(cpus)


def config(args):
    doc = json.loads(args.config.read_text(encoding="utf-8")) if args.config else {}
    if not isinstance(doc, dict) or set(doc) - {"settings", "scenarios"}:
        raise ValueError("config expects settings and/or scenarios")
    options = {**DEFAULT, **doc.get("settings", {})}
    if set(options) != set(DEFAULT):
        raise ValueError(f"unknown settings: {set(options) - set(DEFAULT)}")
    for key in DEFAULT:
        value = getattr(args, key, None)
        if value is not None:
            options[key] = value
    for key, (low, high) in LIMITS.items():
        n = options[key]
        if type(n) is not int or not low <= n <= high:
            raise ValueError(f"{key} must be an integer in [{low}, {high}]")
    if type(options["mlock"]) is not bool or not isinstance(options["io_dir"], str):
        raise ValueError("mlock expects boolean, io_dir expects directory name")
    for key in ("periods_us", "backends"):
        vals = options[key]
        if not isinstance(vals, list) or not vals or len(set(vals)) != len(vals):
            raise ValueError(f"{key} must be a nonempty list of distinct values")
    if any(type(p) is not int or not 50 <= p <= 1000000 for p in options["periods_us"]):
        raise ValueError("periods_us must lie in [50,1000000]")
    if set(options["backends"]) - {"hard", "soft", "user"}:
        raise ValueError("available backends: hard,soft,user")
    options["cpus"] = cpu_list(options["cpus"])
    options["load_cpus"] = cpu_list(options["load_cpus"])
    cases = {**CASES, "uart": {"loads": ["uart"]}, **doc.get("scenarios", {})}
    chosen = args.scenarios.split(",") if args.scenarios else list(CASES)
    if len(set(chosen)) != len(chosen):
        raise ValueError("duplicate scenario")
    for name in chosen:
        if not re.fullmatch(r"[\w-]{1,64}", name) or name not in cases:
            raise ValueError(f"unknown or invalid scenario {name}")
        case = cases[name]
        if not isinstance(case, dict) or set(case) - {"loads", "burst", "watch", "commands"}:
            raise ValueError(f"invalid scenario {name}")
        kinds = case.get("loads", [])
        if not isinstance(kinds, list) or set(kinds) - set(LOADS + ["uart"]) or len(kinds) != len(set(kinds)):
            raise ValueError(f"{name}: invalid loads")
        if "uart" in kinds and not os.path.isabs(options["uart_device"]):
            raise ValueError(f"{name}: set --uart-device to a loopback fixture")
        if type(case.get("burst", False)) is not bool or not isinstance(case.get("watch", {}), dict):
            raise ValueError(f"{name}: invalid burst/watch")
        for label, w in case.get("watch", {}).items():
            if (not label or not isinstance(w, dict) or set(w) - {"source", "unit", "min_per_s"}
                    or not isinstance(w.get("source"), str) or not isinstance(w.get("unit", ""), str)):
                raise ValueError(f"{name}: invalid watched counter {label}")
            minimum = w.get("min_per_s", 0)
            if type(minimum) not in (int, float) or not math.isfinite(minimum) or minimum < 0:
                raise ValueError(f"{name}: invalid minimum rate")
        commands = case.get("commands", [])
        if not isinstance(commands, list) or any(not isinstance(c, list) or not c
                or any(not isinstance(a, str) or not a for a in c) for c in commands):
            raise ValueError(f"{name}: commands expects an array of argv arrays")
        if commands and not case.get("watch"):
            raise ValueError(f"{name}: add an activity counter to verify external work")
    return options, {name: cases[name] for name in chosen}


def environment():
    return dict(model=read("/proc/device-tree/model") or os.uname().machine,
                kernel=os.uname().release, arch=os.uname().machine, realtime=read("/sys/kernel/realtime"),
                os_release=read("/etc/os-release"), cmdline=read("/proc/cmdline"),
                tainted=read("/proc/sys/kernel/tainted"),
                online=read("/sys/devices/system/cpu/online"), allowed=sorted(os.sched_getaffinity(0)),
                isolated=read("/sys/devices/system/cpu/isolated"),
                clocksource=read("/sys/devices/system/clocksource/clocksource0/current_clocksource"),
                monotonic_resolution_ns=round(time.clock_getres(time.CLOCK_MONOTONIC)*1e9),
                network=sorted(p.name for p in Path("/sys/class/net").glob("*")),
                disks=sorted(p.name for p in Path("/sys/class/block").glob("*") if not p.name.startswith("loop")),
                governors={p.parent.name: read(p) for p in Path("/sys/devices/system/cpu/cpufreq").glob("policy*/scaling_governor")},
                build=json.loads(read(HERE / "build.json", "{}")))


def telemetry():
    thermals = {}
    for p in Path("/sys/class/thermal").glob("thermal_zone*/temp"):
        v = read(p)
        if v.lstrip("-").isdigit():
            thermals[p.parent.name] = int(v)
    freq = {}
    for p in Path("/sys/devices/system/cpu/cpufreq").glob("policy*/scaling_cur_freq"):
        v = read(p)
        if v.isdecimal():
            freq[p.parent.name] = int(v)
    return {"temp_mC": thermals, "freq_kHz": freq, "loadavg": os.getloadavg()[0]}


class Interrupted(Exception):
    pass


def interrupted(signum, frame):
    raise Interrupted(f"signal {signum}")


def stop_command(proc):
    # All descendants of an external foreground command share its process group.
    with contextlib.suppress(ProcessLookupError):
        os.killpg(proc.pid, signal.SIGTERM)
    try:
        proc.wait(timeout=1)
    except subprocess.TimeoutExpired:
        pass
    with contextlib.suppress(ProcessLookupError):
        os.killpg(proc.pid, signal.SIGKILL)
    proc.wait()


def run_case(folder, opt, profile, meta):
    from loads import UNITS, active_ns, watched, worker
    ctx = mp.get_context("fork")
    stop = ctx.Event()
    epoch = ctx.Value("Q", 0)
    workers, commands, probes, logs = [], [], {}, []
    watchers = profile.get("watch", {})
    units = {}
    faults = set()
    tmp = None
    prev = None
    positive = set()
    stalled_ns = {}
    step_ns = opt["monitor_ms"] * 1000000
    start = end = 0

    def logfile(name):
        f = (folder / name).open("w")
        logs.append(f)
        return f

    def check_children():
        for label, proc, _, _ in workers:
            if proc.exitcode is not None:
                raise RuntimeError(f"load {label} exited {proc.exitcode}: {read(folder / (label + '.error'))}")
        for idx, proc in enumerate(commands):
            if proc.poll() is not None:
                raise RuntimeError(f"external command {idx} ended early ({proc.returncode})")

    def activity(stream):
        nonlocal prev
        now = time.monotonic_ns()
        counts = {k: cnt.value for k, _, cnt, _ in workers}
        counts.update({k: watched(w["source"]) for k, w in watchers.items()})
        delta, interval = {}, 0
        envelope = None
        if prev:
            last, old = prev
            interval = (now - last) / 1e9
            actual_active = max(0, min(now, end) - max(last, start))
            builtin_active = actual_active
            if profile.get("burst"):
                builtin_active = active_ns(max(last,start), min(now,end), epoch.value,
                                           opt["on_ms"], opt["off_ms"]) if actual_active else 0
                if actual_active:
                    envelope = 100 * builtin_active / actual_active
            if counts and (now - last) > 2 * step_ns + 250000000:
                faults.add("压力采集间隔过长，部分时间窗缺少证据")
            for k, n in counts.items():
                delta[k] = n - old[k]
                if delta[k] < 0:
                    faults.add(f"{k}: counter reset")
                if delta[k] > 0 and actual_active:
                    positive.add(k)
                active = actual_active if k in watchers else builtin_active
                stalled_ns[k] = 0 if delta[k] > 0 else stalled_ns.get(k, 0) + active
                if stalled_ns[k] >= 1000000000:
                    faults.add(f"{k}: no progress in an active window")
                if k in watchers and actual_active >= .8 * min(step_ns, end - start):
                    if delta[k] / interval < watchers[k].get("min_per_s", 0):
                        faults.add(f"{k}: below configured minimum rate")
        elif counts and now - start > step_ns + 250000000:
            faults.add("压力观测开始晚于测量窗口")
        row = dict(t_s=(now-start)/1e9, dt_s=interval, counts=counts, delta=delta,
                   envelope_pct=envelope, **telemetry())
        stream.write(json.dumps(row, separators=(",", ":")) + "\n")
        stream.flush()
        prev = (now, counts)

    try:
        if "disk" in profile.get("loads", []):
            tmp = tempfile.TemporaryDirectory(prefix="rk1-jitter-", dir=opt["io_dir"])
        n = 0
        for kind in profile.get("loads", []):
            copies = (opt["workers"] or len(opt["load_cpus"])) if kind == "cpu" else 1
            for i in range(copies):
                cpu = opt["load_cpus"][n % len(opt["load_cpus"])]
                n += 1
                label = f"{kind}-{i}@{cpu}"
                if label in watchers:
                    raise ValueError(f"duplicate counter name {label}")
                cnt, ready = ctx.Value("Q", 0), ctx.Event()
                scratch = str(Path(tmp.name) / "blocks") if tmp and kind == "disk" else None
                proc = ctx.Process(target=worker, args=(kind, cpu, opt, profile.get("burst", False),
                                     scratch, ready, epoch, stop, cnt, folder/(label + ".error")), daemon=True)
                proc.start()
                workers.append((label, proc, cnt, ready))
                units[label] = UNITS[kind]
        for k, w in watchers.items():
            units[k] = w.get("unit", "计数")
        for i, cmd in enumerate(profile.get("commands", [])):
            log = logfile(f"external-{i}.log")
            commands.append(subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=log,
                                             stderr=subprocess.STDOUT, start_new_session=True))
        with selectors.DefaultSelector() as sel:
            for cpu in opt["cpus"]:
                cmd = [HERE/"jitter-probe", meta["backend"], cpu, meta["period_us"], opt["seconds"],
                       opt["priority"], int(opt["mlock"]), opt["budget_us"], opt["jitter_budget_us"], opt["raw_limit"]]
                p = subprocess.Popen([str(v) for v in cmd], cwd=folder, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=logfile(f"cpu-{cpu}.log"), text=True)
                probes[cpu] = p
                sel.register(p.stdout, selectors.EVENT_READ, cpu)
            limit = time.monotonic() + 30
            while sel.get_map() or any(not r.is_set() for _, _, _, r in workers):
                check_children()
                if time.monotonic() > limit:
                    raise RuntimeError("probe/load startup timed out")
                for key, _ in sel.select(0.05):
                    if key.fileobj.readline().strip() != "READY":
                        raise RuntimeError(f"CPU {key.data} startup: {read(folder/f'cpu-{key.data}.log')}")
                    sel.unregister(key.fileobj)

        for w in watchers.values():
            watched(w["source"])
        load_start = time.monotonic_ns() + 1000000000
        start = load_start + opt["warmup"] * 1000000000
        end = start + opt["seconds"] * 1000000000
        meta.update(start_mono_ns=start, activity_units=units,
                    tainted_before=read("/proc/sys/kernel/tainted"))
        write_json(folder/"case.json", meta)
        for p in probes.values():
            p.stdin.write(f"{start}\n"); p.stdin.close()
        with selectors.DefaultSelector() as sel:
            for cpu, p in probes.items():
                sel.register(p.stdout, selectors.EVENT_READ, cpu)
            while sel.get_map():
                if time.monotonic_ns() >= load_start:
                    raise RuntimeError("probes did not arm before the common workload epoch")
                for key, _ in sel.select(0.05):
                    if key.fileobj.readline().strip() != "ARMED":
                        raise RuntimeError(f"CPU {key.data} arm: {read(folder/f'cpu-{key.data}.log')}")
                    sel.unregister(key.fileobj)
        epoch.value = load_start
        with (folder/"activity.jsonl").open("x") as stream:
            # Anchor the counter baseline at the start of measurement, after warm-up.
            while (remaining := (start-time.monotonic_ns())/1e9) > 0:
                check_children()
                time.sleep(min(remaining, 0.1))
            activity(stream)
            target = start
            while target < end:
                target = min(target + step_ns, end)
                while (remaining := (target-time.monotonic_ns())/1e9) > 0:
                    check_children()
                    for cpu, p in probes.items():
                        if p.poll() not in (None, 0):
                            raise RuntimeError(f"CPU {cpu}: {read(folder/f'cpu-{cpu}.log')}")
                    time.sleep(min(remaining, 0.25))
                check_children()
                activity(stream)
                target = max(target, min(end, start + ((prev[0] - start) // step_ns) * step_ns))
        raw_rows = min(opt["raw_limit"], opt["seconds"] * 1000000 // meta["period_us"])
        wait_until = time.monotonic() + 30 + raw_rows * len(probes) * 64 / (1 << 20)
        for cpu, p in probes.items():
            if p.wait(timeout=max(0.1, wait_until - time.monotonic())):
                raise RuntimeError(f"CPU {cpu}: {read(folder/f'cpu-{cpu}.log')}")
        faults.update(f"{k}: no measured progress" for k in units if k not in positive)
        for cpu in opt["cpus"]:
            data = json.loads((folder/f"cpu-{cpu}.json").read_text(encoding="utf-8"))
            if data["wrong_cpu"]:
                faults.add(f"CPU {cpu}: observed {data['wrong_cpu']} timestamps on another CPU")
            if data["dropped"] or not data["samples"]:
                faults.add(f"CPU {cpu}: missing callback samples ({data['dropped']} dropped)")
        meta["tainted_after"] = read("/proc/sys/kernel/tainted")
        for value in (meta["tainted_before"], meta["tainted_after"]):
            if value.isdigit() and int(value) & ((1 << 7) | (1 << 14)):
                faults.add("内核记录过 Oops 或 soft lockup，请核对本次启动的内核日志")
        meta["status"] = "incomplete" if faults else "complete"
        meta["notes"] = sorted(faults)
    finally:
        stop.set()
        for p in probes.values():
            if p.poll() is None:
                p.kill()
            p.wait()
            if p.stdin: p.stdin.close()
            p.stdout.close()
        for p in commands:
            stop_command(p)
        for _, p, _, _ in workers:
            p.join(0.4)
            if p.is_alive():
                p.kill(); p.join()
        for f in logs:
            f.close()
        if tmp:
            tmp.cleanup()


def run(args):
    from report import render
    opts, cases = config(args)
    if not (HERE/"jitter-probe").is_file():
        raise ValueError("use the SDK-built kit containing jitter-probe")
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as lock:
        lock.bind("\0rk1-timer-jitter-suite")
        root = args.output.resolve() if args.output else Path(tempfile.mkdtemp(prefix="rk1-jitter-", dir="/var/tmp"))
        if args.output: root.mkdir(parents=True, exist_ok=False)
        print(f"结果目录 {root}", flush=True)
        manifest = dict(schema=1, label=args.label, timestamp=time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                        environment=environment(), settings=opts, scenarios=cases, cases=[], status="running")
        write_json(root/"run.json", manifest)
        owned = False
        aborted = False
        try:
            if set(opts["backends"]) - {"user"} and not Path("/dev/rk1-hrjitter").exists():
                if Path("/sys/module/rk1_hrjitter").exists():
                    raise RuntimeError("module loaded but /dev/rk1-hrjitter missing")
                # The kernel has no module versioning, so a probe built for
                # another kernel build would load anyway: compare exactly.
                built = json.loads(read(HERE/"build.json", "{}")).get("kernel_uts_version")
                if built and built != os.uname().version:
                    raise RuntimeError(f"rk1_hrjitter.ko was built for kernel '{built}', "
                                       f"running '{os.uname().version}'; use the kit built for this image "
                                       "or --backends user")
                subprocess.run(["insmod", str(HERE/"rk1_hrjitter.ko")], check=True)
                owned = True
                for _ in range(50):
                    if Path("/dev/rk1-hrjitter").exists(): break
                    time.sleep(0.02)
            matrix = itertools.product(range(1, opts["repeats"]+1), opts["periods_us"], cases, opts["backends"])
            for idx, (rep, period, scenario, backend) in enumerate(matrix, 1):
                key = f"{idx:03d}-{scenario}-{backend}-{period}us"
                folder = root/key
                folder.mkdir()
                meta = dict(name=scenario, backend=backend, period_us=period, repeat=rep, status="running",
                            activity_units={}, notes=[])
                write_json(folder/"case.json", meta)
                manifest["cases"].append(key)
                write_json(root/"run.json", manifest)
                print(f"[{idx}] {scenario} / {backend} / {period} µs", flush=True)
                try:
                    run_case(folder, opts, cases[scenario], meta)
                except (KeyboardInterrupt, Interrupted) as exc:
                    meta.update(status="interrupted", notes=[str(exc) or "interrupted"])
                    raise
                except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
                    meta.update(status="incomplete", notes=[str(exc)])
                finally:
                    write_json(folder/"case.json", meta)
                print(f"  {meta['status']} {'; '.join(meta['notes'])}", flush=True)
        except (KeyboardInterrupt, Interrupted, OSError, RuntimeError, subprocess.SubprocessError) as exc:
            aborted = True
            manifest["error"] = str(exc) or "interrupted"
        finally:
            if owned:
                p = subprocess.run(["rmmod", "rk1_hrjitter"], capture_output=True, text=True)
                if p.returncode:
                    manifest["cleanup_error"] = p.stderr
                    aborted = True
            manifest["status"] = "interrupted" if aborted else "finished"
            write_json(root/"run.json", manifest)
            status = render(root)
            print(f"{root/'report.html'}", flush=True)
        return 2 if aborted else status


def main():
    ap = argparse.ArgumentParser(description="RK1 定时器抖动台架")
    sub = ap.add_subparsers(dest="action", required=True)
    p = sub.add_parser("run", help="采集并生成离线报表")
    p.add_argument("--config", type=Path)
    p.add_argument("--output", type=Path, help="新的结果目录")
    p.add_argument("--label", default="", help="板号、接线与本轮用途")
    p.add_argument("--scenarios", help="逗号分隔的工况名")
    p.add_argument("--backends", type=lambda s: s.split(","), help="hard,soft,user")
    p.add_argument("--periods-us", type=lambda s: [int(x) for x in s.split(",")])
    for k in LIMITS:
        p.add_argument("--"+k.replace("_","-"), type=int, help=f"默认 {DEFAULT[k]}")
    for k in ("cpus","load_cpus","io_dir","uart_device"):
        p.add_argument("--"+k.replace("_","-"), help=f"默认 {DEFAULT[k]}")
    p.add_argument("--mlock", dest="mlock", action="store_true", default=None)
    p.add_argument("--no-mlock", dest="mlock", action="store_false")
    report = sub.add_parser("report", help="从原始结果重新生成 HTML 和 CSV")
    report.add_argument("directory", type=Path)
    sub.add_parser("list", help="显示内置工况、CPU 和设备")
    args = ap.parse_args()
    if args.action == "report":
        from report import render
        return render(args.directory)
    if args.action == "list":
        print(json.dumps({"scenarios": CASES, "opt_in": {"uart": {"loads": ["uart"]}}, "defaults": DEFAULT, "system": environment()}, ensure_ascii=False, indent=2))
        return 0
    signal.signal(signal.SIGTERM, interrupted)
    return run(args)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, TypeError, KeyError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"错误：{error}", file=sys.stderr)
        sys.exit(2)
