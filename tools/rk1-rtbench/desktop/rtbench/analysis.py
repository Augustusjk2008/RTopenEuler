"""Turn a downloaded board run directory into the report data model (pure stdlib, Python 3.9+)."""
import json
import math
import statistics
from collections import Counter, defaultdict
from pathlib import Path

from . import __version__

CLASSES = ["busy", "shallow", "deep", "unknown"]
SCENARIO_ORDER = ["idle", "idle-nodeep", "cpu", "memory", "sched", "udp", "disk", "mixed", "burst"]
BASELINES = ("idle", "idle-nodeep")
BACKEND_ORDER = ["hard", "soft", "rt", "timerfd"]
SCENARIOS = {
    "idle": ("空载", "无附加压力，基线"),
    "idle-nodeep": ("空载 · 禁止深度睡眠", "空载，同时通过 /dev/cpu_dma_latency 阻止 CPU 进入深度睡眠"),
    "cpu": ("CPU 计算", "每个压力核一个计算进程，数据在一级缓存内"),
    "memory": ("内存带宽", "每个压力核持续复制大于末级缓存的缓冲区"),
    "sched": ("调度切换", "每个压力核一对线程经管道往返交接"),
    "udp": ("网络协议栈", "每个压力核在 127.0.0.1 上收发 UDP 报文"),
    "disk": ("eMMC 读写", "写入、fdatasync、读回比对 /data 上的临时文件"),
    "mixed": ("综合压力", "以上五类同时运行"),
    "burst": ("间歇突发", "五类压力按固定节奏开启与停止"),
}
BACKENDS = {
    "hard": ("硬中断定时器", "内核 hrtimer 在硬中断上下文回调，反映中断与定时器硬件路径"),
    "soft": ("内核软定时器", "内核软 hrtimer 由 ksoftirqd 执行；测试期间 ksoftirqd 提升为 SCHED_FIFO 实时线程"),
    "rt": ("实时线程", "SCHED_FIFO 用户线程以 clock_nanosleep 绝对时间唤醒，即实时应用的推荐写法"),
    "timerfd": ("实时线程 · timerfd", "SCHED_FIFO 用户线程读 timerfd；到期由 ksoftirqd 处理，测试期间同样提升为实时线程"),
}
CLASS_LABELS = {"busy": "CPU 忙", "shallow": "浅睡眠唤醒", "deep": "深度睡眠唤醒", "unknown": "未标记"}
LOAD_LABELS = {"cpu": "计算", "memory": "内存复制", "sched": "线程交接", "udp": "UDP 报文", "disk": "eMMC 事务"}


# ------------------------------------------------------------------ histogram helpers
def merge(*hists):
    out = defaultdict(int)
    for h in hists:
        for upper, count in h:
            out[upper] += count
    return out


def quantile(h, q):
    total = sum(h.values())
    if not total:
        return None
    rank = max(1, math.ceil(total * q - 1e-9))
    seen = 0
    for upper in sorted(h):
        seen += h[upper]
        if seen >= rank:
            return upper
    return max(h)


def mean(h):
    total = sum(h.values())
    return sum(u * c for u, c in h.items()) / total if total else None


def ccdf(h, points=160):
    """Survival curve as step points [x_us, P(latency > x_us)] on a log-spaced grid (P > 0 only).

    Bins are integer microsecond upper bounds; the renderer draws the final drop at the exact maximum.
    """
    total = sum(h.values())
    if not total:
        return []
    keys = sorted(h)
    lo, hi = max(1, keys[0]), max(keys[-1], 1)
    out, cum, i = [], 0, 0
    grid = sorted({max(1, int(round(lo * (hi / lo) ** (k / max(1, points - 1))))) for k in range(points)} | {hi})
    for x in grid:
        while i < len(keys) and keys[i] <= x:
            cum += h[keys[i]]
            i += 1
        p = (total - cum) / total
        if p <= 0:
            break
        if not out or out[-1][1] != p:
            out.append([x, float(f"{p:.6g}")])
    return out


def r1(v):
    return None if v is None else round(v, 1)


# ------------------------------------------------------------------ loading
def load_run(run_dir):
    run_dir = Path(run_dir)
    env = json.loads((run_dir / "env.json").read_text(encoding="utf-8"))
    plan = json.loads((run_dir / "plan.json").read_text(encoding="utf-8"))
    summary_path = run_dir / "summary.json"
    summary = json.loads(summary_path.read_text(encoding="utf-8")) if summary_path.exists() else {"status": "incomplete", "cases": []}
    cases = []
    files = sorted((run_dir / "cases").glob("*.json"))
    for f in files:
        try:
            cases.append(json.loads(f.read_text(encoding="utf-8")))
        except json.JSONDecodeError:
            continue
    events = []
    ev = run_dir / "events.jsonl"
    if ev.exists():
        for line in ev.read_text(encoding="utf-8", errors="replace").splitlines():
            try:
                events.append(json.loads(line))
            except json.JSONDecodeError:
                pass
    return env, plan, summary, cases, events


def cpu_groups(env, cpus):
    names = {c["cpu"]: c["group"] for c in env.get("cpus", [])}
    groups = defaultdict(list)
    for c in cpus:
        groups[names.get(c, "CPU")].append(c)
    order = sorted(groups, key=lambda g: min(groups[g]))
    return {g: groups[g] for g in order}


# ------------------------------------------------------------------ metrics
def summarize(per_cpu_list):
    """Metrics for a set of per-CPU result objects (one CPU group, possibly several repeats)."""
    hists = {c: merge(*[p["hist"][c] for p in per_cpu_list]) for c in CLASSES}
    allh = merge(*[[(u, n) for u, n in hists[c].items()] for c in CLASSES])
    nodeep = merge(*[[(u, n) for u, n in hists[c].items()] for c in CLASSES if c != "deep"])
    n = sum(allh.values())
    nd_n = sum(nodeep.values())
    maxes = {c: max((p["class_max_ns"].get(c, 0) for p in per_cpu_list), default=0) / 1000 for c in CLASSES}
    counts = {c: sum(p["class_counts"].get(c, 0) for p in per_cpu_list) for c in CLASSES}
    wake = {}
    for c in CLASSES:
        num = sum(p.get("wake_mean_ns", {}).get(c, 0) * p["class_counts"].get(c, 0) for p in per_cpu_list)
        wake[c] = round(num / counts[c] / 1000, 2) if counts[c] and num else None
    m = dict(
        samples=n,
        p50=quantile(allh, 0.5), p90=quantile(allh, 0.9), p99=quantile(allh, 0.99),
        p999=quantile(allh, 0.999), p9999=quantile(allh, 0.9999),
        mean=r1(mean(allh)),
        max=r1(max((p["max_ns"] for p in per_cpu_list), default=0) / 1000) if n else None,
        nd_samples=nd_n,
        nd_p50=quantile(nodeep, 0.5), nd_p90=quantile(nodeep, 0.9), nd_p99=quantile(nodeep, 0.99),
        nd_p999=quantile(nodeep, 0.999), nd_p9999=quantile(nodeep, 0.9999), nd_mean=r1(mean(nodeep)),
        nd_max=r1(max((maxes[c] for c in CLASSES if c != "deep" and counts[c]), default=0)) if nd_n else None,
        skipped=sum(p["skipped"] for p in per_cpu_list),
        over_budget=sum(p["over_budget"] for p in per_cpu_list),
        dropped=sum(p["dropped"] for p in per_cpu_list),
        wrong_cpu=sum(p["wrong_cpu"] for p in per_cpu_list),
        warmup_max=r1(max((p["warmup_max_ns"] for p in per_cpu_list), default=0) / 1000),
        warmup_max_nd=r1(max((p.get("warmup_max_nodeep_ns", p["warmup_max_ns"]) for p in per_cpu_list), default=0) / 1000),
        jitter_max=r1(max((max(abs(p["jitter"]["min_ns"]), abs(p["jitter"]["max_ns"])) for p in per_cpu_list), default=0) / 1000),
        classes={c: dict(count=counts[c], share=(counts[c] / n if n else 0), p50=quantile(hists[c], 0.5),
                         p99=quantile(hists[c], 0.99), max=r1(maxes[c]) if counts[c] else None, wake_mean=wake[c])
                 for c in CLASSES},
    )
    m["deep_share"] = m["classes"]["deep"]["share"]
    m["ccdf"] = ccdf(allh)
    m["ccdf_nd"] = ccdf(nodeep)
    return m


def impact_level(base, cur):
    """Qualitative impact of a stress on the p99.9 latency (excluding deep-idle wakeups)."""
    if base is None or cur is None:
        return "n/a", None
    delta = cur - base
    ratio = cur / base if base else None
    if delta <= 3 or (ratio is not None and ratio < 1.25):
        return "none", ratio
    if ratio is not None and ratio < 2:
        return "mild", ratio
    if ratio is not None and ratio < 5:
        return "moderate", ratio
    return "severe", ratio


IMPACT_LABELS = {"none": "无明显影响", "mild": "轻度", "moderate": "中度", "severe": "严重", "n/a": "无基线"}


def fmt_us(v):
    if v is None:
        return "—"
    if v >= 1000:
        return f"{v / 1000:.2f} ms"
    return f"{v:.0f} µs" if v >= 10 else f"{v:.1f} µs".replace(".0 µs", " µs")


# ------------------------------------------------------------------ main analysis
def analyze(run_dir, meta_extra=None):
    env, plan, summary, cases, events = load_run(run_dir)
    budget = plan.get("budget_us") or 0
    measured = sorted({c for case in cases for c in case.get("cpus", [])}) or env.get("online", [])
    groups = cpu_groups(env, measured)
    group_names = list(groups) + (["all"] if len(groups) > 1 else [])
    scen_present = [s for s in SCENARIO_ORDER if any(c["scenario"] == s for c in cases)]
    back_present = [b for b in BACKEND_ORDER if any(c["backend"] == b for c in cases)]
    periods = sorted({c["period_us"] for c in cases})
    ok_cases = [c for c in cases if c.get("status") in ("complete", "interrupted") and c.get("per_cpu")]

    def cpus_of(group):
        return measured if group == "all" else groups[group]

    # cells: backend|period|group|scenario
    cells = {}
    per_cpu_cells = {}
    bucket = defaultdict(list)
    for c in ok_cases:
        bucket[(c["backend"], c["period_us"], c["scenario"])].append(c)
    for (be, per, sc), lst in bucket.items():
        for g in group_names:
            per_cpu = [case["per_cpu"][str(cpu)] for case in lst for cpu in cpus_of(g) if str(cpu) in case["per_cpu"]]
            if not per_cpu or not sum(p["samples"] for p in per_cpu):
                continue
            m = summarize(per_cpu)
            reps = []
            for case in sorted(lst, key=lambda x: x["repeat"]):
                pc = [case["per_cpu"][str(cpu)] for cpu in cpus_of(g) if str(cpu) in case["per_cpu"]]
                if pc and sum(p["samples"] for p in pc):
                    s = summarize(pc)
                    reps.append(dict(repeat=case["repeat"], index=case["index"], p99=s["p99"], p999=s["p999"], max=s["max"], nd_max=s["nd_max"]))
            m["repeats"] = reps
            m["status"] = "interrupted" if any(c["status"] != "complete" for c in lst) else "complete"
            cells[f"{be}|{per}|{g}|{sc}"] = m
        pcs = {}
        for cpu in measured:
            pc = [case["per_cpu"][str(cpu)] for case in lst if str(cpu) in case["per_cpu"]]
            if pc and sum(p["samples"] for p in pc):
                s = summarize(pc)
                pcs[str(cpu)] = dict(p99=s["p99"], p999=s["p999"], p9999=s["p9999"], max=s["max"], nd_p99=s["nd_p99"], nd_p999=s["nd_p999"],
                                     nd_p9999=s["nd_p9999"], nd_max=s["nd_max"], deep_share=s["deep_share"], skipped=s["skipped"])
        per_cpu_cells[f"{be}|{per}|{sc}"] = pcs

    # stress impact against the idle baseline (excluding deep-idle wakeups on both sides)
    impact = {}
    for be in back_present:
        for per in periods:
            for g in group_names:
                base = cells.get(f"{be}|{per}|{g}|idle")
                rows = []
                for sc in scen_present:
                    if sc == "idle":
                        continue
                    cur = cells.get(f"{be}|{per}|{g}|{sc}")
                    if not cur:
                        continue
                    level, ratio = impact_level(base and base["nd_p999"], cur["nd_p999"])
                    rows.append(dict(scenario=sc, level=level, ratio=r1(ratio) if ratio else None,
                                     base_p99=base and base["nd_p99"], p99=cur["nd_p99"],
                                     base_p999=base and base["nd_p999"], p999=cur["nd_p999"],
                                     base_max=base and base["nd_max"], max=cur["nd_max"],
                                     delta_p999=(cur["nd_p999"] - base["nd_p999"]) if base and cur["nd_p999"] is not None and base["nd_p999"] is not None else None,
                                     skipped=cur["skipped"], deep_share=cur["deep_share"]))
                impact[f"{be}|{per}|{g}"] = rows

    # timelines per case and group
    timelines = {}
    stale_first_sample = env.get("tool_version") in ("1.0.0", "1.1.0")
    for c in ok_cases:
        t = dict(index=c["index"], scenario=c["scenario"], backend=c["backend"], period=c["period_us"], repeat=c["repeat"], groups={})
        for g in group_names:
            ws = [c["per_cpu"][str(cpu)]["windows"] for cpu in cpus_of(g) if str(cpu) in c["per_cpu"]]
            if not ws:
                continue
            n = max(len(w) for w in ws)
            series = dict(max=[], max_nd=[], deep=[], skipped=[], samples=[])
            for i in range(n):
                rows = [w[i] for w in ws if i < len(w)]
                series["samples"].append(sum(r[1] for r in rows))
                series["max"].append(r1(max(r[2] for r in rows) / 1000) if any(r[1] for r in rows) else None)
                series["max_nd"].append(r1(max(r[3] for r in rows) / 1000) if any(r[1] for r in rows) else None)
                series["skipped"].append(sum(r[4] for r in rows))
                series["deep"].append(sum(r[5] for r in rows))
            t["groups"][g] = series
        tel = c.get("telemetry", [])
        online = env.get("online", [])
        idx = {cpu: i for i, cpu in enumerate(online)}
        tt = dict(t=[x["t"] for x in tel], temp=[max(x["temp_c"].values()) if x.get("temp_c") else None for x in tel],
                  ctxt=[x.get("ctxt_s") for x in tel], intr=[x.get("intr_s") for x in tel], util={}, deep_idle={}, softirq={})
        for g in group_names:
            ids = [idx[cpu] for cpu in cpus_of(g) if cpu in idx]
            if ids:
                tt["util"][g] = [r1(sum(x["util"][i] for i in ids if i < len(x["util"])) / len(ids)) for x in tel]
                tt["deep_idle"][g] = [r1(sum(x["deep_idle_pct"][i] for i in ids if i < len(x["deep_idle_pct"])) / len(ids)) for x in tel]
        for k in ("TIMER", "HRTIMER", "NET_RX", "SCHED", "RCU", "BLOCK"):
            if tel and k in tel[0].get("softirq_s", {}):
                tt["softirq"][k] = [x["softirq_s"].get(k) for x in tel]
        if stale_first_sample and tel:
            # Runners before 1.2.0 started the first interval before the probes ran (thread setup and
            # warm-up, mostly idle), so its rates and idle shares do not describe the measurement.
            for series in [tt["ctxt"], tt["intr"], *tt["util"].values(), *tt["deep_idle"].values(), *tt["softirq"].values()]:
                if series:
                    series[0] = None
        t["telemetry"] = tt
        t["loads"] = c.get("loads", {})
        timelines[str(c["index"])] = t

    # achieved load intensity per scenario
    loads = defaultdict(lambda: defaultdict(list))
    load_failures = defaultdict(set)
    for c in ok_cases:
        for kind, v in c.get("loads", {}).items():
            loads[c["scenario"]][kind].append(v)
        for f in c.get("load_failures", []):
            load_failures[c["scenario"]].add(f)
    load_table = {sc: {k: dict(per_s=r1(sum(x["per_s"] for x in v) / len(v)), unit=v[0]["unit"], workers=v[0]["workers"])
                       for k, v in kinds.items()} for sc, kinds in loads.items()}

    # outliers: the worst samples per backend/period/scenario across CPUs and repeats
    outliers = {}
    for (be, per, sc), lst in bucket.items():
        rows = []
        for case in lst:
            for cpu, p in case["per_cpu"].items():
                for t_rel, late, cls, state, wake in p.get("outliers", []):
                    rows.append(dict(cpu=int(cpu), repeat=case["repeat"], t=round(t_rel / 1e9, 3), late=r1(late / 1000),
                                     cls=cls, state=state, wake=r1(wake / 1000) if wake else None))
        rows.sort(key=lambda r: -r["late"])
        outliers[f"{be}|{per}|{sc}"] = rows[:25]
        # Isolated spike: the group's maximum (excluding deep-idle wakeups) is one sample far above the
        # rest. It stays in the statistics; the report shows when and where it happened and the next worst.
        # "Next worst" comes from the per-second non-deep maxima, which every case records for every CPU.
        for g in group_names:
            c = cells.get(f"{be}|{per}|{g}|{sc}")
            if not c or c["nd_max"] is None or not c["nd_p999"]:
                continue
            wins = []
            for case in lst:
                for cpu in cpus_of(g):
                    pc = case["per_cpu"].get(str(cpu))
                    if pc:
                        wins += [(w[3] / 1000, cpu, w[0], case["repeat"]) for w in pc.get("windows", []) if w[1]]
            if len(wins) < 2:
                continue
            wins.sort(key=lambda x: -x[0])
            top, nxt = wins[0], wins[1][0]
            if c["nd_max"] > max(5 * c["nd_p999"], c["nd_p999"] + 50) and nxt < 0.5 * top[0]:
                exact = next((r for r in rows if r["cls"] != "deep" and r["cpu"] == top[1] and abs(r["late"] - top[0]) < 1), None)
                c["spike"] = dict(late=c["nd_max"], t=exact["t"] if exact else float(top[2]), cpu=top[1], repeat=top[3],
                                  next=r1(nxt), exact_time=bool(exact))

    def warm(c, key):
        vals = [p.get(key, p.get("warmup_max_ns", 0)) for p in c.get("per_cpu", {}).values()]
        return r1(max(vals) / 1000) if vals else None

    case_list = [dict(index=c["index"], scenario=c["scenario"], backend=c["backend"], period=c["period_us"], repeat=c["repeat"],
                      status=c["status"], error=c.get("error", ""), boosted=c.get("ksoftirqd_boosted", 0),
                      deep_blocked=c.get("deep_idle_blocked", False), warmup_ms=c.get("warmup_ms"),
                      warmup_ticks=c.get("warmup_ticks"), warmup_max=warm(c, "warmup_max_ns"),
                      warmup_max_nd=warm(c, "warmup_max_nodeep_ns"))
                 for c in cases]
    for s in summary.get("cases", []):
        if s.get("status") == "skipped":
            case_list.append(dict(index=s["index"], scenario=s["scenario"], backend=s["backend"], period=s["period_us"],
                                  repeat=s["repeat"], status="skipped", error="", boosted=0, deep_blocked=False))
    case_list.sort(key=lambda x: x["index"])

    data = dict(
        schema=1,
        meta=dict(run_id=plan.get("run_id"), label=plan.get("label"), status=summary.get("status", "incomplete"),
                  budget_us=budget, plan=plan, env=env, **dict(dict(desktop_version=__version__), **(meta_extra or {}))),
        labels=dict(scenarios={k: v[0] for k, v in SCENARIOS.items()}, scenario_desc={k: v[1] for k, v in SCENARIOS.items()},
                    backends={k: v[0] for k, v in BACKENDS.items()}, backend_desc={k: v[1] for k, v in BACKENDS.items()},
                    classes=CLASS_LABELS, impact=IMPACT_LABELS, loads=LOAD_LABELS),
        dims=dict(scenarios=scen_present, backends=back_present, periods=periods, groups=group_names,
                  group_cpus={g: cpus_of(g) for g in group_names}),
        cells=cells, per_cpu=per_cpu_cells, impact=impact, timelines=timelines, loads=load_table,
        load_failures={k: sorted(v) for k, v in load_failures.items()}, outliers=outliers, cases=case_list,
    )
    data["findings"] = findings(data)
    data["kpis"] = kpis(data)
    return data


# ------------------------------------------------------------------ findings
def _primary(data):
    for be in ("rt", "hard", "soft", "timerfd"):
        if be in data["dims"]["backends"]:
            return be
    return None


def kpis(data):
    d, cells = data["dims"], data["cells"]
    be = _primary(data)
    out = []
    if not be:
        return out
    per = d["periods"][0] if d["periods"] else None
    stress = [s for s in d["scenarios"] if s not in BASELINES]
    for g in [x for x in d["groups"] if x != "all"] or d["groups"]:
        worst = None
        for sc in stress or d["scenarios"]:
            c = cells.get(f"{be}|{per}|{g}|{sc}")
            if c and c["nd_max"] is not None and (worst is None or c["nd_max"] > worst[1]):
                worst = (sc, c["nd_max"])
        base = cells.get(f"{be}|{per}|{g}|idle")
        out.append(dict(group=g, backend=be, period=per, worst_scenario=worst and worst[0], worst_nd_max=worst and worst[1],
                        base_p999=base and base["nd_p999"], base_deep_share=base and base["deep_share"],
                        base_max=base and base["max"]))
    return out


def findings(data):
    d, cells, labels = data["dims"], data["cells"], data["labels"]
    out = []
    budget = data["meta"]["budget_us"]
    groups = [g for g in d["groups"] if g != "all"] or d["groups"]
    stress = [s for s in d["scenarios"] if s not in BASELINES]
    sname, bname = labels["scenarios"], labels["backends"]
    be = _primary(data)
    per0 = d["periods"][0] if d["periods"] else None

    def cell(b, per, g, sc):
        return cells.get(f"{b}|{per}|{g}|{sc}")

    # 1. worst case per timer path, excluding deep-idle wakeups (analysed separately)
    for per in d["periods"]:
        lines, worst_all = [], 0
        for b in d["backends"]:
            parts = []
            for g in groups:
                ws = [(sc, cell(b, per, g, sc)) for sc in d["scenarios"]]
                ws = [(sc, c) for sc, c in ws if c and c["nd_max"] is not None]
                if not ws:
                    continue
                sc_w, c_w = max(ws, key=lambda x: x[1]["nd_max"])
                worst_all = max(worst_all, c_w["nd_max"])
                txt = f"{g} 核最坏 {fmt_us(c_w['nd_max'])}（{sname.get(sc_w, sc_w)}"
                if c_w.get("spike"):
                    sc_n, v_n = max(((sc, _without_spike(c)) for sc, c in ws), key=lambda x: x[1])
                    txt += f"，孤立尖峰；不计孤立尖峰为 {fmt_us(v_n)}，出现在{sname.get(sc_n, sc_n)}"
                parts.append(txt + f"），P99.9 不超过 {fmt_us(max(c['nd_p999'] or 0 for _, c in ws))}")
            if parts:
                lines.append(f"{bname.get(b, b)}：" + "；".join(parts))
        if lines:
            level = ("good" if worst_all <= budget else "bad") if budget else "info"
            text = "。".join(lines) + "。统计不含深度睡眠唤醒的样本（单独分析）。"
            if budget:
                text += f" 门限 {budget} µs：{'全部满足' if worst_all <= budget else '有工况超出'}。"
            out.append(dict(level=level, title=f"各测量路径的最坏延迟 · 周期 {per} µs", text=text))

    # 2. which stress hurts the primary path most (relative to the idle baseline)
    if be and stress and per0 is not None:
        parts, worst_level = [], "none"
        order = ["none", "mild", "moderate", "severe"]
        for g in groups:
            rows = [r for r in data["impact"].get(f"{be}|{per0}|{g}", []) if r["scenario"] in stress and r["p999"] is not None]
            if not rows or rows[0]["base_p999"] is None:
                continue
            rows.sort(key=lambda r: -(r["ratio"] or 0))
            top = rows[0]
            if top["level"] in order and order.index(top["level"]) > order.index(worst_level):
                worst_level = top["level"]
            if top["level"] == "none":
                parts.append(f"{g} 核：空载 P99.9 {fmt_us(top['base_p999'])}，各压力下都没有明显升高"
                             f"（最高为{sname.get(top['scenario'])} {fmt_us(top['p999'])}）")
                continue
            calm = [sname.get(r["scenario"], r["scenario"]) for r in rows if r["level"] == "none"]
            base_c, cur_c = cell(be, per0, g, "idle"), cell(be, per0, g, top["scenario"])
            base_max = (f"{fmt_us(base_c['spike']['next'])}（不计孤立尖峰）" if base_c and base_c.get("spike")
                        else fmt_us(top["base_max"]))
            cur_max = fmt_us(top["max"]) + ("（孤立尖峰）" if cur_c and cur_c.get("spike") else "")
            txt = (f"{g} 核：空载 P99.9 {fmt_us(top['base_p999'])}，影响最大的是 {sname.get(top['scenario'])}，"
                   f"P99.9 升到 {fmt_us(top['p999'])}（×{top['ratio']:.1f}），最大值 {base_max} → {cur_max}")
            more = [r for r in rows[1:3] if r["ratio"] and r["level"] != "none"]
            if more:
                txt += "；其次是 " + "、".join(f"{sname.get(r['scenario'])}（×{r['ratio']:.1f}）" for r in more)
            if calm:
                txt += f"；无明显影响：{'、'.join(calm)}"
            parts.append(txt)
        if parts:
            level = {"severe": "bad", "moderate": "warn", "mild": "info", "none": "good"}[worst_level]
            out.append(dict(level=level, title=f"压力对{bname.get(be)}的影响", text="。".join(parts) + "。比较均以空载为基线、不含深度睡眠唤醒的样本。"))

    # 3. deep idle (primary path; the other paths show the same mechanism)
    if be and per0 is not None:
        parts, nod, strong = [], [], False
        for g in groups:
            c = cell(be, per0, g, "idle")
            if not c or not c["samples"]:
                continue
            deep, shallow = c["classes"]["deep"], c["classes"]["shallow"]
            if deep["count"] and deep["share"] >= 0.001:
                parts.append(f"{g} 核 {deep['share'] * 100:.1f}% 的样本从深度睡眠唤醒，中位 {fmt_us(deep['p50'])}、最大 {fmt_us(deep['max'])}"
                             f"（浅睡眠唤醒中位 {fmt_us(shallow['p50'])}）")
                strong = strong or (deep["p50"] or 0) - (shallow["p50"] or 0) >= 20 or (deep["max"] or 0) >= 100
                nd = cell(be, per0, g, "idle-nodeep")
                if nd:
                    nod.append(f"{g} 核 P99.9 {fmt_us(c['p999'])} → {fmt_us(nd['p999'])}、最大 {fmt_us(c['max'])} → {fmt_us(nd['max'])}")
        if parts:
            text = "空载时，" + "；".join(parts) + "。"
            if nod:
                text += "阻止深度睡眠后：" + "；".join(nod) + "。"
            shares = []
            for sc in stress:
                xs = [cell(be, per0, g, sc) for g in groups]
                xs = [x for x in xs if x]
                if xs:
                    shares.append(f"{sname.get(sc)} {sum(x['deep_share'] * x['samples'] for x in xs) / max(1, sum(x['samples'] for x in xs)) * 100:.1f}%")
            if shares:
                text += "有压力时 CPU 很少空闲，深度睡眠唤醒占比降到：" + "、".join(shares) + "。"
            if strong:
                text += "实时程序运行期间应阻止深度睡眠（见“深度睡眠的影响”一节）。"
            out.append(dict(level="warn" if strong else "info", title=f"深度睡眠 · {bname.get(be)}", text=text))
        elif any(cell(be, per0, g, "idle") for g in groups):
            out.append(_no_deep_finding(data, be, per0, groups, cell, bname))

    # 4. missed periods
    miss = []
    for k, c in cells.items():
        b, per, g, sc = k.split("|")
        if g != "all" and c["skipped"]:
            miss.append((c["skipped"], b, per, g, sc))
    if miss:
        miss.sort(reverse=True)
        txt = "；".join(f"{bname.get(b)} · {sname.get(sc)} · {g} 核 {n} 个（周期 {per} µs）" for n, b, per, g, sc in miss[:6])
        more = f"等 {len(miss)} 处" if len(miss) > 6 else ""
        out.append(dict(level="bad", title="错过的周期", text=f"有样本晚于下一个计划时刻，导致计划周期被跳过：{txt}{more}。"))
    elif cells:
        out.append(dict(level="good", title="错过的周期", text="所有工况都没有错过计划周期。"))

    # 4b. isolated spikes: kept in the statistics, explained here
    spikes = []
    for k, c in cells.items():
        b, per, g, sc = k.split("|")
        if g != "all" and c.get("spike"):
            spikes.append((c["spike"]["late"], b, per, g, sc, c["spike"]))
    if spikes:
        spikes.sort(reverse=True)
        items = []
        for late, b, per, g, sc, sp in spikes[:5]:
            if not sp.get("exact_time", True):
                when = f"第 {int(sp['t'])}–{int(sp['t']) + 1} 秒之间"
            else:
                when = "测量刚开始时" if sp["t"] < 0.1 else f"第 {sp['t']:.1f} 秒"
            items.append(f"{bname.get(b)} · {sname.get(sc)} · {g} 核 {fmt_us(late)}（{when}，CPU {sp['cpu']}，第 {sp['repeat']} 轮；其余样本最大 {fmt_us(sp['next'])}）")
        out.append(dict(level="warn", title="孤立尖峰",
                        text="以下最大值来自单个样本，远高于同组其他样本：" + "；".join(items)
                             + "。尖峰仍计入最大值。偶发尖峰对实时任务同样有影响：可在“最坏样本”与“时间线”中查看同一时刻的系统状态，必要时重复测试确认是否复现。"))

    # 4c. timer paths that expire in softirq context, against the real-time thread path
    out += _softirq_path_findings(data, be, per0, groups, stress, cell, sname, bname)
    # 4d. one CPU clearly worse than the rest of its group
    out += _noisy_cpu_findings(data, per0, groups, sname, bname)
    # 4e. many CPUs delayed at the same moment: a chip-wide event
    out += _simultaneous_findings(data, sname, bname)
    # 4f. worst samples recurring at the same point of every second
    out += _periodic_findings(data, sname, bname)

    # 5. CPU group comparison
    if len(groups) == 2 and be and per0 is not None:
        a, b2 = groups
        pairs = []
        for sc in d["scenarios"]:
            x, y = cell(be, per0, a, sc), cell(be, per0, b2, sc)
            if x and y and x["nd_p999"] and y["nd_p999"]:
                pairs.append((x["nd_p999"], y["nd_p999"]))
        if pairs:
            wa = sum(1 for x, y in pairs if x > y * 1.2)
            wb = sum(1 for x, y in pairs if y > x * 1.2)
            if wa > len(pairs) / 2:
                out.append(dict(level="info", title="大小核差异", text=f"{bname.get(be)}在 {wa}/{len(pairs)} 个工况中，{a} 核的 P99.9 比 {b2} 核高出 20% 以上。实时线程宜绑定到 {b2} 核（CPU {', '.join(map(str, d['group_cpus'][b2]))}）。"))
            elif wb > len(pairs) / 2:
                out.append(dict(level="info", title="大小核差异", text=f"{bname.get(be)}在 {wb}/{len(pairs)} 个工况中，{b2} 核的 P99.9 比 {a} 核高出 20% 以上。实时线程宜绑定到 {a} 核（CPU {', '.join(map(str, d['group_cpus'][a]))}）。"))
            else:
                out.append(dict(level="good", title="大小核差异", text=f"{a} 核与 {b2} 核的 P99.9 在多数工况中相差不到 20%。"))

    # 6. path overhead relative to the hard-interrupt path (idle, excluding deep idle)
    if "hard" in d["backends"] and per0 is not None:
        lines = []
        for other in ("rt", "soft", "timerfd"):
            if other not in d["backends"]:
                continue
            diffs = []
            for g in groups:
                hh, o = cell("hard", per0, g, "idle"), cell(other, per0, g, "idle")
                if hh and o and hh["nd_p50"] is not None and o["nd_p50"] is not None:
                    diffs.append(f"{g} 核 +{fmt_us(max(0, o['nd_p50'] - hh['nd_p50']))}")
            if diffs:
                lines.append(f"{bname.get(other)} {'、'.join(diffs)}")
        if lines:
            out.append(dict(level="info", title="中断之后的调度开销",
                            text="空载时各路径中位延迟比硬中断定时器多出：" + "；".join(lines) + "。这部分是从中断到线程开始运行的唤醒、调度与上下文切换时间。"))

    # 7. stress effectiveness and completeness
    for sc, fails in data["load_failures"].items():
        if fails:
            out.append(dict(level="warn", title=f"压力未完全生效 · {sname.get(sc, sc)}", text=f"以下压力进程报告失败：{'、'.join(fails)}。该工况的结论偏乐观。"))
    if data["meta"]["status"] != "finished":
        out.append(dict(level="warn", title="测试未全部完成", text="运行被中断或部分工况失败，报告只包含已完成的工况。"))
    return out


def _without_spike(c):
    """Group maximum with an isolated spike replaced by the next-worst sample."""
    return c["spike"]["next"] if c.get("spike") else c["nd_max"]


def _no_deep_finding(data, be, per, groups, cell, bname):
    title = f"深度睡眠 · {bname.get(be)}"
    states = (data["meta"]["env"].get("cpuidle") or {}).get("states") or []
    deep = [s for s in states if s.get("class") == "deep"]
    enabled = [s for s in deep if not s.get("disabled")]
    if not deep:
        return dict(level="good", title=title, text="该平台没有深度睡眠状态，测量期间也没有从深度睡眠唤醒的样本。")
    if not enabled:
        names = "、".join(s.get("name", "?") for s in deep)
        return dict(level="good", title=title, text=f"深度睡眠状态（{names}）已被禁用，测量期间没有从深度睡眠唤醒的样本。")
    names = "、".join(s.get("name", "?") for s in enabled)
    res = min(s.get("residency_us") or 0 for s in enabled)
    lat = max(s.get("latency_us") or 0 for s in enabled)
    if res and per <= res:
        text = (f"测量期间没有从深度睡眠唤醒的样本：定时周期 {per} µs 不超过深度睡眠状态 {names} 的最短驻留时间 {res} µs，"
                f"CPU 两次唤醒之间只会进入浅睡眠。因此本次“空载 · 禁止深度睡眠”与“空载”结果相同，“深度睡眠的影响”一节没有可比较的样本。")
    else:
        text = f"测量期间没有从深度睡眠唤醒的样本（深度睡眠状态 {names}，退出延迟 {lat} µs，最短驻留 {res} µs）。"
    slow = []
    for g in groups:
        c = cell(be, per, g, "idle")
        if not c or c.get("warmup_max") is None or c["nd_max"] is None:
            continue
        ref = _without_spike(c)
        if c["warmup_max"] >= max(3 * ref, ref + 50):
            tagged = c.get("warmup_max_nd") is not None and c["warmup_max_nd"] < 0.5 * c["warmup_max"]
            slow.append((g, c["warmup_max"], ref, tagged))
    if not slow:
        return dict(level="good", title=title, text=text)
    text += ("但每个工况开头的第一次唤醒（此前 CPU 已空闲几秒）明显更慢："
             + "；".join(f"{g} 核最大 {fmt_us(w)}，测量期间最大 {fmt_us(r)}" for g, w, r, _ in slow) + "。")
    text += ("这些样本已标记为深度睡眠唤醒，" if all(t for *_, t in slow) else "这很可能就是从深度睡眠唤醒的代价，")
    suggest = 2000 if per < 2000 else per * 2
    text += (f"周期长于 {res} µs、或由外部事件触发且之前空闲的实时任务都会遇到。要测量这种情况，可在计划中加入 {suggest} µs 或更长的周期；"
             "实时程序运行期间可打开 /dev/cpu_dma_latency 写入 0 阻止深度睡眠。")
    return dict(level="warn" if max(w for _, w, _, _ in slow) >= 100 else "info", title=title, text=text)


def _softirq_path_findings(data, be, per, groups, stress, cell, sname, bname):
    """Soft hrtimer and timerfd expire in softirq context; compare them with the real-time thread path."""
    out = []
    if per is None:
        return out
    for b in ("soft", "timerfd"):
        if b not in data["dims"]["backends"] or b == be:
            continue
        rows = [(g, sc, cell(b, per, g, sc)) for g in groups for sc in stress]
        rows = [r for r in rows if r[2] and r[2]["nd_p999"] is not None]
        if not rows:
            continue
        rows.sort(key=lambda r: -r[2]["nd_p999"])
        g, sc, c = rows[0]
        base = cell(b, per, g, "idle")
        ref = cell(be, per, g, sc) if be else None
        severe = c["nd_p999"] >= 1000 or bool(base and base["nd_p999"] and c["nd_p999"] >= 20 * base["nd_p999"] and c["nd_p999"] >= 200)
        worse = bool(ref and ref["nd_p999"] and c["nd_p999"] >= 5 * ref["nd_p999"] and c["nd_p999"] - ref["nd_p999"] >= 50)
        if not (severe or worse):
            continue
        text = f"{bname.get(b)}在 {g} 核 · {sname.get(sc)} 下 P99.9 {fmt_us(c['nd_p999'])}、最大 {fmt_us(c['nd_max'])}"
        text += f"，错过 {c['skipped']} 个周期" if c["skipped"] else ""
        text += f"（空载 P99.9 {fmt_us(base['nd_p999'])}）" if base and base["nd_p999"] is not None else ""
        if ref and ref["nd_p999"] is not None:
            text += f"；同一压力下{bname.get(be)} P99.9 {fmt_us(ref['nd_p999'])}、最大 {fmt_us(ref['nd_max'])}"
        more = [f"{g2} 核 · {sname.get(sc2)} {fmt_us(c2['nd_p999'])}" for g2, sc2, c2 in rows[1:4] if c2["nd_p999"] >= max(200, 0.1 * c["nd_p999"])]
        if more:
            text += "。P99.9 偏高的还有：" + "、".join(more)
        text += ("。软定时器、timerfd、POSIX 定时器与 setitimer 都在软中断中到期。PREEMPT_RT 上软中断由 ksoftirqd 或关闭过软中断的普通任务执行；"
                 "普通任务在关闭软中断的区段内被抢占时，挂起的定时器软中断要等它重新运行，ksoftirqd 的实时优先级帮不上忙，同一核上的普通任务越多等得越久，"
                 "这很可能就是原因。实时程序应在 SCHED_FIFO 线程中用 clock_nanosleep 定时（即“实时线程”路径），不要依赖 timerfd、POSIX 定时器或信号定时；"
                 "驱动中的周期任务应使用硬中断上下文的 hrtimer。")
        out.append(dict(level="bad" if severe else "warn", title=f"{bname.get(b)}在压力下的表现", text=text))
    return out


def _noisy_cpu_findings(data, per, groups, sname, bname):
    """A CPU whose P99.9 or maximum stands out from the rest of its group in most scenarios."""
    if per is None:
        return []
    d = data["dims"]
    hits = defaultdict(lambda: defaultdict(list))
    counted = defaultdict(int)
    for b in d["backends"]:
        for sc in d["scenarios"]:
            cc = data["per_cpu"].get(f"{b}|{per}|{sc}") or {}
            if cc:
                counted[b] += 1
            for g in groups:
                cpus = d["group_cpus"].get(g, [])
                if len(cpus) < 3:
                    continue
                for cpu in cpus:
                    me = cc.get(str(cpu))
                    others = [cc[str(o)] for o in cpus if o != cpu and str(o) in cc]
                    if not me or len(others) < 2 or me.get("nd_p999") is None or me.get("nd_max") is None:
                        continue
                    med = statistics.median(o["nd_p999"] for o in others if o.get("nd_p999") is not None)
                    top = max(o["nd_max"] for o in others if o.get("nd_max") is not None)
                    cand = []
                    if me["nd_p999"] >= max(1.5 * med, med + 10):
                        cand.append((sc, "P99.9", me["nd_p999"], "中位", med))
                    if me["nd_max"] >= max(2 * top, top + 20):
                        cand.append((sc, "最大", me["nd_max"], "最大", top))
                    if cand:  # one entry per scenario: the more striking of the two
                        hits[cpu][b].append(max(cand, key=lambda x: x[2] / max(1e-9, x[4])))
    items, worst = [], 0
    for cpu in sorted(hits):
        for b, lst in hits[cpu].items():
            if len(lst) < max(2, math.ceil(counted[b] / 2)):
                continue
            ex = sorted(lst, key=lambda x: -(x[2] / max(1e-9, x[4])))[:2]
            worst = max(worst, max(x[2] for x in lst))
            items.append((cpu, f"CPU {cpu}：{bname.get(b)}在 {len(lst)}/{counted[b]} 个工况中明显高于同组其他核（"
                          + "；".join(f"{sname.get(sc)} {k} {fmt_us(v)}，其他核{k2} {fmt_us(r)}" for sc, k, v, k2, r in ex) + "）"))
    if not items:
        return []
    text = "。".join(t for _, t in items) + "。"
    if any(cpu == 0 for cpu, _ in items):
        text += ("设备中断（eMMC、网口、串口等）默认都送到 CPU 0，相应的中断线程和软中断也在 CPU 0 上运行。实时任务宜避开 CPU 0，"
                 "或把设备中断改到非实时核（/proc/irq/N/smp_affinity_list，或内核参数 irqaffinity=）。")
    if any(cpu != 0 for cpu, _ in items):
        text += "其他核可查看 /proc/interrupts 中由它处理的中断，以及在它上面运行的其他任务。"
    return [dict(level="warn" if worst >= 100 else "info", title="个别核偏高", text=text)]


def _simultaneous_findings(data, sname, bname):
    """Worst samples on most CPUs within the same millisecond: something stalled the whole chip."""
    cpus_all = data["dims"]["group_cpus"].get("all") or next(iter(data["dims"]["group_cpus"].values()), [])
    if len(cpus_all) < 4:
        return []
    need = max(3, math.ceil(0.75 * len(cpus_all)))
    events = []
    for key, lst in data["outliers"].items():
        b, per, sc = key.split("|")
        rows = sorted(lst, key=lambda r: (r["repeat"], r["t"]))
        used = set()
        for i, r in enumerate(rows):
            if i in used or r["t"] < 0.1:
                continue
            grp = [j for j, x in enumerate(rows) if j not in used and x["repeat"] == r["repeat"] and abs(x["t"] - r["t"]) <= 0.0015]
            cpus = {rows[j]["cpu"] for j in grp}
            if len(cpus) >= need:
                used.update(grp)
                lates = [rows[j]["late"] for j in grp]
                events.append((b, per, sc, r["repeat"], r["t"], len(cpus), min(lates), max(lates)))
    if not events:
        return []
    by_case = defaultdict(list)
    for b, per, sc, rep, t, n, lo, hi in events:
        by_case[(b, per, sc)].append((rep, t, n, lo, hi))
    parts = []
    for (b, per, sc), ev in sorted(by_case.items(), key=lambda kv: -max(e[4] for e in kv[1])):
        reps = len({e[0] for e in ev}) > 1
        parts.append(f"{sname.get(sc)} · {bname.get(b)}" + (f"（周期 {per} µs）" if len(data["dims"]["periods"]) > 1 else "") + "："
                     + "、".join(f"{'第 %d 轮 ' % e[0] if reps else ''}第 {e[1]:.2f} 秒 {e[2]} 个核 {fmt_us(e[3])}–{fmt_us(e[4])}"
                                 for e in sorted(ev, key=lambda e: (e[0], e[1]))[:4]))
    text = (f"有 {len(events)} 次在同一毫秒内 {need} 个以上的核同时出现较大延迟：" + "；".join(parts[:4]) + "。"
            "所有核同时受影响，说明是整个芯片范围的事件，而不是某个核上的调度问题；常见原因是 DDR 或总线变频（切换期间所有核的访存暂停），"
            "或全局同步操作（例如修改内核代码时让所有核同步）。可查看 /sys/class/devfreq/ 下各设备（DDR 通常名为 dmc）的 governor 与 trans_stat，"
            "把 DDR 固定在一个频率后重测确认。")
    return [dict(level="warn", title="多核同时出现的延迟", text=text)]


def _periodic_findings(data, sname, bname):
    """Most of a case's worst samples at the same point of every second: a once-per-second activity."""
    tel_phase = {}
    for t in data["timelines"].values():
        ts = [x for x in (t.get("telemetry") or {}).get("t", []) if x is not None]
        if ts:
            tel_phase[(t["backend"], str(t["period"]), t["scenario"], t["repeat"])] = statistics.median(x % 1.0 for x in ts)
    found = []
    for key, lst in data["outliers"].items():
        b, per, sc = key.split("|")
        if sc == "burst":  # the burst load itself switches on and off every second
            continue
        by_rep = defaultdict(list)
        for x in lst:
            if x["t"] >= 0.1:
                by_rep[x["repeat"]].append(x)
        for rep, xs in by_rep.items():
            if len(xs) < 10:
                continue
            bins = Counter(int((x["t"] % 1.0) * 50) for x in xs)  # 20 ms bins, paired with the next one
            best = max(range(50), key=lambda k: bins[k] + bins[(k + 1) % 50])
            members = [x for x in xs if int((x["t"] % 1.0) * 50) in (best, (best + 1) % 50)]
            secs = {int(x["t"]) for x in members}
            if len(members) < 0.6 * len(xs) or len(secs) < 5:
                continue
            ang = [2 * math.pi * (x["t"] % 1.0) for x in members]
            phase = (math.atan2(sum(map(math.sin, ang)), sum(map(math.cos, ang))) / (2 * math.pi)) % 1.0
            tp = tel_phase.get((b, per, sc, rep))
            sampling = tp is not None and min(abs(phase - tp), 1 - abs(phase - tp)) <= 0.03
            cpus = Counter(x["cpu"] for x in members)
            found.append(dict(b=b, sc=sc, n=len(members), of=len(xs), phase=phase, sampling=sampling,
                              cpus=[c for c, _ in cpus.most_common(2)], lo=min(x["late"] for x in members), hi=max(x["late"] for x in members)))
    if not found:
        return []
    found.sort(key=lambda f: -f["n"] / f["of"])
    items = [f"{bname.get(f['b'])} · {sname.get(f['sc'])} {f['n']}/{f['of']} 个（CPU {'、'.join(map(str, f['cpus']))}，"
             f"每秒第 {f['phase']:.2f} 秒前后，{fmt_us(f['lo'])}–{fmt_us(f['hi'])}）" for f in found[:6]]
    text = "以下工况中，最坏的样本大多出现在每秒的同一时刻，来自每秒运行一次的活动：" + "；".join(items) + "。"
    samp = [f for f in found if f["sampling"]]
    if samp:
        text += ("其中 " + "、".join(f"{bname.get(f['b'])} · {sname.get(f['sc'])}" for f in samp)
                 + " 与本工具每秒一次的系统状态采样同时，可能是采样本身造成的。")
    if len(samp) < len(found):
        text += ("其余与本工具的采样时刻不同，来自系统中其他每秒一次的活动，例如内核的实时带宽定时器"
                 "（/proc/sys/kernel/sched_rt_runtime_us 不为 -1 时每秒运行）、温度轮询或其他程序。")
    return [dict(level="info", title="每秒一次的周期性延迟", text=text)]


def summary_csv(data):
    lines = ["backend,period_us,group,scenario,samples,p50_us,p99_us,p999_us,p9999_us,max_us,nodeep_p999_us,nodeep_max_us,deep_share,skipped,over_budget"]
    for k, c in sorted(data["cells"].items()):
        be, per, g, sc = k.split("|")
        vals = [be, per, g, sc, c["samples"], c["p50"], c["p99"], c["p999"], c["p9999"], c["max"], c["nd_p999"], c["nd_max"],
                round(c["deep_share"], 5), c["skipped"], c["over_budget"]]
        lines.append(",".join("" if v is None else str(v) for v in vals))
    return "\n".join(lines) + "\n"
