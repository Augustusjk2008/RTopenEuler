#!/usr/bin/env python3
"""Write a synthetic run directory in the exact format of rk1-rtbench (for analysis/report tests)."""
import json
import math
import random
import sys
from pathlib import Path

BINS = 4096 + 64 * 16


def bin_for(ns):
    us = (ns + 999) // 1000
    if us < 4096:
        return us
    g = us.bit_length() - 1 - 12
    return min(4096 + 16 * g + (us >> (g + 8)) - 16, BINS - 1)


def bin_upper(i):
    if i < 4096:
        return i
    g = (i - 4096) // 16
    return ((17 + (i - 4096) % 16) << (g + 8)) - 1


GROUP = {c: ("A55" if c < 4 else "A76") for c in range(8)}
BASE = {"hard": 2.5, "soft": 9.0, "rt": 8.0, "timerfd": 14.0}
STRESS = {"idle": (1.0, 0.0), "idle-nodeep": (1.0, 0.0), "cpu": (1.15, 0.002), "memory": (1.9, 0.01), "sched": (1.4, 0.004),
          "udp": (1.5, 0.006), "disk": (1.3, 0.004), "mixed": (2.6, 0.02), "burst": (2.2, 0.012)}


def env(isolated=()):
    iso = sorted(isolated)
    return {"tool": "rk1-rtbench", "tool_version": "1.3.0", "abi": 1, "kernel_release": "5.10.0-rk1-rt62",
            "kernel_version": "#1 SMP PREEMPT_RT 2026-12-06 09:54:00 UTC", "machine": "aarch64", "hostname": "rk1",
            "model": "RK3588 EVB7 RK1 openEuler", "realtime": "1", "cmdline": "console=ttyS2,1500000n8 root=/dev/mmcblk0p2 rootwait",
            "clocksource": "arch_sys_counter", "sched_rt_runtime_us": "950000", "sched_rt_period_us": "1000000",
            "isolated": f"{iso[0]}-{iso[-1]}" if iso else "", "isolated_cpus": iso, "nohz_full": "",
            "affinity": [c for c in range(8) if c not in iso], "irq_default_affinity": "ff",
            "online": list(range(8)), "cpus": [{"cpu": c, "part": "0xd05" if c < 4 else "0xd0b", "group": GROUP[c]} for c in range(8)],
            "cpufreq": [{"policy": "policy0", "cpus": "0 1 2 3", "governor": "performance", "cur_khz": "1296000", "max_khz": "1296000", "min_khz": "408000"},
                        {"policy": "policy4", "cpus": "4 5", "governor": "performance", "cur_khz": "1608000", "max_khz": "1608000", "min_khz": "408000"},
                        {"policy": "policy6", "cpus": "6 7", "governor": "performance", "cur_khz": "1608000", "max_khz": "1608000", "min_khz": "408000"}],
            "cpuidle": {"driver": "psci_idle", "governor": "menu", "deep_latency_us": 10, "states": [
                {"index": 0, "name": "WFI", "desc": "ARM WFI", "latency_us": 1, "residency_us": 1, "disabled": False, "class": "shallow"},
                {"index": 1, "name": "cpu-sleep", "desc": "cpu-sleep", "latency_us": 120, "residency_us": 1000, "disabled": False, "class": "deep"}]},
            "devfreq": [{"name": "dmc", "governor": "dmc_ondemand", "cur_freq": "1560000000", "min_freq": "528000000", "max_freq": "2112000000",
                         "available": "528000000 1068000000 1560000000 2112000000"},
                        {"name": "fb000000.gpu", "governor": "simple_ondemand", "cur_freq": "300000000", "min_freq": "300000000",
                         "max_freq": "1000000000", "available": "300000000 400000000 600000000 800000000 1000000000"}],
            "thermal": ["soc-thermal", "bigcore0-thermal"], "data_free_bytes": 28 << 30, "data_mounted": True,
            "module": {"present": True, "idle_tracking": True, "abi": 1}, "mem_total_kb": 3992000, "uid": 0}


def case(idx, sc, be, per, rep, seconds, rng, spike=None, isolated=()):
    ticks = seconds * 1_000_000 // per
    n = min(ticks, 30000)
    scale, tail = STRESS[sc]
    per_cpu = {}
    for cpu in range(8):
        hist = {c: [0] * BINS for c in ("busy", "shallow", "deep", "unknown")}
        cmax = dict.fromkeys(hist, 0)
        ccount = dict.fromkeys(hist, 0)
        g = 1.8 if GROUP[cpu] == "A55" else 1.0
        # isolated CPUs carry no stress process: only shared caches and memory slow them down
        scale, tail = (1 + (STRESS[sc][0] - 1) * 0.3, STRESS[sc][1] * 0.2) if cpu in isolated else STRESS[sc]
        if sc == "idle":
            mix = (0.05, 0.55, 0.40) if per >= 1000 else (0.05, 0.85, 0.10)
        elif sc == "idle-nodeep":
            mix = (0.05, 0.95, 0.0)
        else:
            mix = (0.85, 0.14, 0.01)
        windows = [[s, 0, 0, 0, 0, 0, 0] for s in range(seconds)]
        mx = 0
        skipped = 0
        outl = []
        for i in range(n):
            r = rng.random()
            cls = "busy" if r < mix[0] else ("shallow" if r < mix[0] + mix[1] else "deep")
            base = BASE[be] * g * (scale if cls == "busy" else 1)
            lat = rng.lognormvariate(math.log(base), 0.25)
            if cls == "deep":
                lat += rng.uniform(95, 130) * (1.1 if GROUP[cpu] == "A55" else 1.0)
            if rng.random() < tail:
                lat *= rng.uniform(3, 12)
            if be in ("soft", "timerfd") and sc in ("udp", "mixed") and rng.random() < 0.0005:
                lat += rng.uniform(150, 900)
            ns = int(lat * 1000)
            hist[cls][bin_for(ns)] += 1
            ccount[cls] += 1
            cmax[cls] = max(cmax[cls], ns)
            mx = max(mx, ns)
            sec = min(seconds - 1, int(i * seconds / n))
            w = windows[sec]
            w[1] += 1
            w[2] = max(w[2], ns)
            if cls != "deep":
                w[3] = max(w[3], ns)
            if cls == "deep":
                w[5] += 1
            if ns > per * 1000:
                k = ns // (per * 1000)
                skipped += k
                w[4] += k
            outl.append((ns, int(i * seconds / n * 1e9), cls))
        if spike and spike == (sc, be, cpu):  # one isolated sample right at the start of the measurement
            ns = 4_020_000
            hist["busy"][bin_for(ns)] += 1
            ccount["busy"] += 1
            cmax["busy"] = max(cmax["busy"], ns)
            mx = max(mx, ns)
            windows[0][1] += 1
            windows[0][2] = max(windows[0][2], ns)
            windows[0][3] = max(windows[0][3], ns)
            skipped += 4
            outl.append((ns, 2_000_000, "busy"))
            n += 1
        outl.sort(reverse=True)
        per_cpu[str(cpu)] = {
            "samples": n, "skipped": skipped, "dropped": 0, "wrong_cpu": 0, "over_budget": 0, "warmup_samples": -(-1_000_000 // per),
            "warmup_max_ns": int(rng.uniform(110, 140) * 1000), "warmup_max_nodeep_ns": int(BASE[be] * g * rng.uniform(1.5, 2.5) * 1000), "max_ns": mx,
            "class_counts": ccount, "class_max_ns": cmax,
            "wake_mean_ns": {"busy": 0, "shallow": int(BASE[be] * g * 800), "deep": int((BASE[be] * g + 110) * 1000), "unknown": 0},
            "hist": {c: [[bin_upper(i), v] for i, v in enumerate(h) if v] for c, h in hist.items()},
            "jitter": {"intervals": n - 1, "min_ns": -mx // 2, "max_ns": mx // 2, "hist": [[1, n - 1]]},
            "windows": windows,
            "outliers": [[t, ns, cls, 1 if cls == "deep" else (0 if cls == "shallow" else -1), 0 if cls == "busy" else ns // 2] for ns, t, cls in outl[:32]],
        }
    tel = []
    for s in range(seconds):
        busy = 3.0 if sc.startswith("idle") else (min(100, 30 * scale + rng.uniform(0, 8)))
        tel.append({"t": s + 1, "util": [round(busy + rng.uniform(-2, 2), 1) for _ in range(8)], "ctxt_s": int(2000 + 30000 * (sc in ("sched", "mixed", "burst"))),
                    "intr_s": 9000, "softirq_s": {"TIMER": 800, "HRTIMER": 16000, "NET_RX": 40000 if sc in ("udp", "mixed") else 5, "SCHED": 900, "RCU": 400, "BLOCK": 300},
                    "temp_c": {"soc-thermal": round(34 + 6 * scale + s * 0.05, 1)}, "freq_mhz": {"policy0": 1296, "policy4": 1608, "policy6": 1608},
                    "deep_idle_pct": [round(60 if sc == "idle" else (0 if sc != "idle" else 0) + rng.uniform(0, 3), 1) for _ in range(8)]})
    loads = {}
    kinds = {"cpu": ["cpu"], "memory": ["memory"], "sched": ["sched"], "udp": ["udp"], "disk": ["disk"],
             "mixed": ["cpu", "memory", "sched", "udp", "disk"], "burst": ["cpu", "memory", "sched", "udp", "disk"]}.get(sc, [])
    units = {"cpu": "MiB", "memory": "MiB", "sched": "round trips", "udp": "packets", "disk": "transactions"}
    rates = {"cpu": 9200, "memory": 6100, "sched": 410000, "udp": 230000, "disk": 380}
    for k in kinds:
        loads[k] = {"workers": 1 if k == "disk" else 8, "unit": units[k], "per_s": rates[k] * (0.5 if sc == "burst" else 1) * rng.uniform(0.95, 1.05)}
    return {"schema": 1, "index": idx, "scenario": sc, "backend": be, "period_us": per, "repeat": rep, "seconds": seconds, "warmup_ticks": -(-1_000_000 // per), "warmup_ms": 1000,
            "status": "complete", "error": "", "priority": 80, "soft_priority": 80 if be in ("soft", "timerfd") else 0,
            "ksoftirqd_boosted": 8 if be in ("soft", "timerfd") else 0, "deep_idle_blocked": sc == "idle-nodeep", "budget_us": 0,
            "start_mono_ns": 1, "measure_start_ns": 2, "measure_end_ns": 3, "cpus": list(range(8)),
            "load_cpus": [c for c in range(8) if c not in isolated],
            "loads": loads, "load_failures": [], "per_cpu": per_cpu, "telemetry": tel}


def main(out, seconds=20, periods=(1000,), repeats=1, scenarios=None, backends=None, spike=None, isolated=()):
    out = Path(out)
    (out / "cases").mkdir(parents=True, exist_ok=True)
    rng = random.Random(7)
    scenarios = scenarios or ["idle", "idle-nodeep", "cpu", "memory", "sched", "udp", "disk", "mixed", "burst"]
    backends = backends or ["hard", "soft", "rt", "timerfd"]
    plan = {"run_id": "20261207-170000", "label": "RK1 样例数据（合成）", "scenarios": scenarios, "backends": backends, "periods_us": list(periods),
            "seconds": seconds, "repeats": repeats, "warmup_s": 2, "warmup_ms": 1000, "priority": 80, "soft_priority": 80, "budget_us": 0,
            "cpus": list(range(8)), "load_cpus": [c for c in range(8) if c not in isolated], "memory_mib": 8, "io_dir": "/data/rk1-rtbench/io", "io_kib": 64, "io_mib": 32,
            "udp_bytes": 512, "on_ms": 500, "off_ms": 500, "monitor_ms": 1000, "cases": 0}
    summary = []
    idx = 1
    for rep in range(1, repeats + 1):
        for per in periods:
            for sc in scenarios:
                for be in backends:
                    c = case(idx, sc, be, per, rep, seconds, rng, spike, isolated)
                    name = f"{idx:03d}-{sc}-{be}-{per}us-r{rep}.json"
                    (out / "cases" / name).write_text(json.dumps(c))
                    summary.append({"index": idx, "file": "cases/" + name, "scenario": sc, "backend": be, "period_us": per, "repeat": rep, "status": "complete"})
                    idx += 1
    plan["cases"] = len(summary)
    e = env(isolated)
    if isolated:
        e["cmdline"] += f" isolcpus={e['isolated']} irqaffinity=0,4-7"
    (out / "env.json").write_text(json.dumps(e))
    (out / "plan.json").write_text(json.dumps(plan))
    (out / "summary.json").write_text(json.dumps({"schema": 1, "run_id": plan["run_id"], "status": "finished", "cases": summary}))
    (out / "events.jsonl").write_text("")
    return out


if __name__ == "__main__":
    main(sys.argv[1])
