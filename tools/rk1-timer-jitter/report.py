"""Build a portable HTML report and machine-readable tables from completed or partial runs."""
import csv
from collections import Counter
import html
import json
import math
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
NAMES = {"hard": "硬中断回调", "soft": "软中断回调", "user": "用户态唤醒"}
FIELDS = ["scenario", "backend", "period_us", "repeat", "cpu", "status", "samples",
          "skipped", "dropped", "over_budget", "jitter_over_budget", "p99_us", "p999_us", "late_max_us",
          "jitter_p999_us", "jitter_min_us", "jitter_max_us"]
STATES = {"recorded": "已测 · 未设门限", "pass": "符合门限", "fail": "超出门限",
          "incomplete": "数据不完整", "interrupted": "已中断"}


def percentile(hist, permille):
    total = sum(hist.values())
    if not total:
        return None
    rank = (total * permille + 999) // 1000
    seen = 0
    for upper, count in sorted(hist.items()):
        seen += count
        if seen >= rank:
            return upper


def metrics(late, jitter, samples, skipped, dropped, over, jitter_over, maximum, jmin, jmax):
    return dict(samples=samples, skipped=skipped, dropped=dropped, over_budget=over,
                jitter_over_budget=jitter_over, p99_us=percentile(late, 990), p999_us=percentile(late, 999),
                late_max_us=maximum / 1000 if samples else None, jitter_p999_us=percentile(jitter, 999),
                jitter_min_us=jmin / 1000 if jmin is not None else None,
                jitter_max_us=jmax / 1000 if jmax is not None else None)


def grouped_windows(rows, stride):
    points = []
    for i in range(0, len(rows), stride):
        chunk = rows[i:i + stride]
        active = [r for r in chunk if r[1]]
        peak = max(active, key=lambda r: r[2]) if active else None
        points.append([i, peak[2]/1000 if peak else None,
                       max((r[3]/1000 for r in active if r[7]), default=None),
                       peak[6]/1e9 if peak else None])
    return points


def activity_series(folder, units, stride, duration, notes):
    out = {k: [] for k in units}
    spans = {}
    path = folder / "activity.jsonl"
    if not path.exists():
        notes.append("缺少压力时间记录")
        return out, {}
    first = last = None
    totals = Counter()
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            try:
                r = json.loads(line)
            except json.JSONDecodeError:
                notes.append("压力记录有截断行")
                continue
            if set(r["counts"]) != set(units) or (last is not None and r["t_s"] <= last):
                notes.append("压力记录的计数器或时间戳不一致")
                break
            if first is None: first = r["t_s"]
            last = r["t_s"]
            dt = r["dt_s"]
            if dt <= 0: continue
            mid = max(0, r["t_s"] - dt / 2)
            slot = int(mid / stride)
            bin_ = spans.setdefault(slot, {"seconds": 0, "time_sum": 0, "sums": {}, "aux": {}})
            bin_["seconds"] += dt
            bin_["time_sum"] += mid * dt
            sums, aux = bin_["sums"], bin_["aux"]
            for k, v in r["delta"].items():
                sums[k] = sums.get(k, 0) + v
                totals[k] += v
            aux["系统 1 分钟负载"] = r["loadavg"]
            if r.get("envelope_pct") is not None: aux["计划开启 (%)"] = r["envelope_pct"]
            for k, v in r["temp_mC"].items(): aux[k + " °C"] = max(aux.get(k + " °C", -300), v/1000)
            for k, v in r["freq_kHz"].items(): aux[k + " MHz"] = v/1000
    for _, bin_ in sorted(spans.items()):
        t = bin_["time_sum"] / bin_["seconds"]
        for k, v in bin_["sums"].items(): out[k].append([t, v/bin_["seconds"]])
        for k, v in bin_["aux"].items(): out.setdefault(k, []).append([t, v])
    if first is None or last + .002 < duration or last <= first:
        notes.append("压力记录未覆盖测量结束时刻")
    return out, dict(totals)


def render(root):
    root = Path(root)
    run = json.loads((root/"run.json").read_text(encoding="utf-8"))
    if run["schema"] != 1:
        raise ValueError("unknown data schema")
    opt = run["settings"]
    stride = max(1, math.ceil(opt["seconds"] / 600))
    cases, rows, all_notes = [], [], []
    for key in run["cases"]:
        folder = root / key
        meta = json.loads((folder/"case.json").read_text(encoding="utf-8"))
        notes = list(meta.get("notes", []))
        case = dict(key=key, name=meta["name"], backend=meta["backend"], period=meta["period_us"],
                    repeat=meta["repeat"], cores={}, notes=notes, units=meta.get("activity_units", {}))
        late, jitter = Counter(), Counter()
        samples = skipped = dropped = over = jitter_over = peak = 0
        jmin = jmax = None
        for cpu in opt["cpus"]:
            path = folder/f"cpu-{cpu}.json"
            try:
                data = json.loads(path.read_text(encoding="utf-8"))
            except (FileNotFoundError, json.JSONDecodeError):
                notes.append(f"CPU {cpu} 缺少完整结果")
                continue
            lh, jh = Counter(dict(data["late_hist_us"])), Counter(dict(data["jitter_hist_us"]))
            n = data["samples"]
            if (sum(lh.values()) != n or sum(jh.values()) != data["intervals"]
                    or n + data["skipped"] + data["dropped"] != data["ticks"]
                    or data["cpu"] != cpu or data["ticks"] != opt["seconds"] * 1000000 // case["period"]
                    or data["dropped"] or data["wrong_cpu"] or n == 0):
                notes.append(f"CPU {cpu} 计数不全")
            lo, hi = (data["jitter_min_ns"], data["jitter_max_ns"]) if jh else (None, None)
            m = metrics(lh, jh, n, data["skipped"], data["dropped"], data["over_budget"],
                        data["jitter_over_budget"], data["late_max_ns"], lo, hi)
            case["cores"][str(cpu)] = dict(metrics=m, windows=grouped_windows(data["windows"], stride),
                                         late=sorted(lh.items()), jitter=sorted(jh.items()))
            late.update(lh); jitter.update(jh)
            samples += n; skipped += data["skipped"]; dropped += data["dropped"]; over += data["over_budget"]
            jitter_over += data["jitter_over_budget"]
            peak = max(peak, data["late_max_ns"])
            if jh:
                jmin = lo if jmin is None else min(jmin, lo)
                jmax = hi if jmax is None else max(jmax, hi)
        case["all"] = metrics(late, jitter, samples, skipped, dropped, over, jitter_over, peak, jmin, jmax)
        activity_stride = max(opt["monitor_ms"]/1000, opt["seconds"]/600)
        case["activity"], case["activity_totals"] = activity_series(
            folder, case["units"], activity_stride, opt["seconds"], notes)
        if meta["status"] == "interrupted":
            status = "interrupted"
        elif meta["status"] != "complete" or notes or not (folder/"activity.jsonl").exists():
            status = "incomplete"
        elif not (opt["budget_us"] or opt["jitter_budget_us"]):
            status = "recorded"
        else:
            status = "fail" if over or jitter_over or skipped else "pass"
        case["status"] = status
        for cpu, m in [("all", case["all"])] + [(c, x["metrics"]) for c, x in case["cores"].items()]:
            rows.append(dict(scenario=case["name"], backend=case["backend"], period_us=case["period"],
                             repeat=case["repeat"], cpu=cpu, status=status, **m))
        cases.append(case)
        all_notes.extend(f"{key} · {n}" for n in notes)
    for k in ("error", "cleanup_error"):
        if run.get(k): all_notes.append(run[k])
    with (root/"summary.csv.tmp").open("w", newline="", encoding="utf-8-sig") as f:
        writer = csv.DictWriter(f, FIELDS)
        writer.writeheader(); writer.writerows(rows)
    (root/"summary.csv.tmp").replace(root/"summary.csv")

    def esc(x): return html.escape(str(x))
    def number(x): return "—" if x is None else f"{x:,.3f}".rstrip("0").rstrip(".") if isinstance(x,float) else f"{x:,}"
    table = []
    for c in cases:
        m = c["all"]
        table.append('<tr>' + ''.join(f'<td>{esc(v)}</td>' for v in
                     (c["name"], NAMES[c["backend"]], c["period"], c["repeat"],
                      number(m["p99_us"]), number(m["p999_us"]), number(m["late_max_us"]),
                      number(m["jitter_p999_us"]), number(m["skipped"]), number(m["over_budget"]), number(m["jitter_over_budget"]),
                      STATES[c["status"]])) + '</tr>')
    total = sum(c["all"]["samples"] for c in cases)
    missed = sum(c["all"]["skipped"] for c in cases)
    measured = [c["all"]["late_max_us"] for c in cases if c["all"]["samples"]]
    valid = sum(c["status"] in ("recorded","pass","fail") for c in cases)
    errors = run["status"] != "finished" or valid != len(cases) or not cases
    failed = any(c["status"] == "fail" for c in cases)
    status = "采集不完整" if errors else "有工况超过门限" if failed else "已完成采集"
    env = run["environment"]
    settings = f'{opt["seconds"]} s / 工况 · CPU {",".join(map(str,opt["cpus"]))} · ' + (f'FIFO {opt["priority"]}' if opt["priority"] else '普通调度')
    bundle = dict(cases=cases, budget=opt["budget_us"], jitterBudget=opt["jitter_budget_us"],
                  duration=opt["seconds"], stride=stride, backends=NAMES, status=STATES)
    data = json.dumps(bundle, ensure_ascii=False, separators=(",", ":"), allow_nan=False).replace("<","\\u003c")
    js = (HERE/"vendor/chart.umd.js").read_text(encoding="utf-8").split("//# sourceMappingURL=")[0]
    text = (HERE/"report.html").read_text(encoding="utf-8")
    tokens = dict(TITLE=esc(run.get("label") or env["model"]), MODEL=esc(env["model"]), KERNEL=esc(env["kernel"]),
                  DATE=esc(run["timestamp"]), SETTINGS=esc(settings), STATE=status, TOTAL=number(total),
                  MAX=number(max(measured, default=None)), MISSED=number(missed), VALID=f"{valid} / {len(cases)}",
                  TABLE="".join(table), NOTES="".join(f"<li>{esc(n)}</li>" for n in all_notes),
                  NOTEOPEN="open" if all_notes else "", DATA=data, LIB=js,
                  BUDGET=f'{opt["budget_us"]} µs' if opt["budget_us"] else "未设置",
                  JBUDGET=f'{opt["jitter_budget_us"]} µs' if opt["jitter_budget_us"] else "未设置")
    text = re.sub(r'@@([A-Z]+)@@', lambda m: tokens[m[1]], text)
    tmp = root/"report.html.tmp"
    tmp.write_text(text, encoding="utf-8")
    tmp.replace(root/"report.html")
    return 2 if errors else 3 if failed else 0
