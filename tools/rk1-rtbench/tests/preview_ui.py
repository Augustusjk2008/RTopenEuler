#!/usr/bin/env python3
"""Serve the desktop UI with a synthetic event stream (no board needed), for layout review.

usage: preview_ui.py PORT [running|done] [DATA_DIR]
'running' replays the standard plan stopped at case 15 (8 cores, A55/A76); 'done' also replays the end.
"""
import json
import random
import sys
import threading
import time
import types
from http.server import ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "desktop"))
sys.path.insert(0, str(HERE))
import fake_run  # noqa: E402
from rtbench.job import EventBus  # noqa: E402
from rtbench.server import App, make_handler  # noqa: E402

SCEN = ["idle", "idle-nodeep", "cpu", "memory", "sched", "udp", "disk", "mixed", "burst"]
BACK = ["hard", "soft", "rt"]
BASE = {"hard": 4.0, "soft": 22.0, "rt": 15.0}
SCALE = {"idle": 1, "idle-nodeep": 1, "cpu": 1.1, "memory": 2.2, "sched": 1.5, "udp": 1.6, "disk": 1.3, "mixed": 3.2, "burst": 2.6}


def events(upto=15, finish=False):
    rng = random.Random(3)
    env = fake_run.env()
    plan = dict(run_id="20261207-180000", label="初次测试", scenarios=SCEN, backends=BACK, periods_us=[1000], seconds=30, repeats=1,
                warmup_s=2, warmup_ms=1000, priority=80, soft_priority=80, budget_us=0, cpus=list(range(8)), load_cpus=list(range(8)))
    t = time.time() - 600
    out = [dict(type="job", state="running", cases=27, estimate_s=1100, plan=dict(plan), host="192.168.137.100", ts=t)]
    for st in ("connecting", "checking", "uploading", "running"):
        out.append(dict(type="stage", stage=st, detail="", ts=t))
    out.append(dict(type="log", level="info", msg="板子：RK3588 EVB7 RK1 openEuler，内核 5.10.0-rk1-rt62，/data 剩余 28102 MB", ts=t))
    out.append(dict(type="board_start", cases=27, case_seconds=36, plan=plan, env=env, ts=t + 5))
    idx = 0
    last = 27 if finish else upto
    for sc in SCEN:
        for be in BACK:
            idx += 1
            if idx > last:
                break
            t += 36
            out.append(dict(type="board_case_start", index=idx, total=27, scenario=sc, backend=be, period_us=1000, repeat=1, seconds=30, ts=t))
            groups = {}
            for g, f in (("A55", 1.8), ("A76", 1.0)):
                p999 = round(BASE[be] * f * SCALE[sc] * rng.uniform(1.6, 2.2))
                mx = round(p999 * rng.uniform(1.2, 1.9), 1)
                if idx == 3 and g == "A55":
                    mx = 4020.0
                groups[g] = dict(samples=120000, p99_us=p999 - 3, p999_us=p999 + (60 if sc == "idle" else 0), nd_p99_us=p999 - 3, nd_p999_us=p999,
                                 max_us=max(mx, 150 if sc == "idle" else mx), max_nodeep_us=mx,
                                 deep=0 if sc != "idle" else 41000, skipped=0)
            if idx == upto and not finish:
                for s in range(9):
                    out.append(dict(type="board_tick", case=idx, sec=s, seconds=30, cpus=list(range(8)),
                                    max_us=[round(BASE[be] * (1.8 if c < 4 else 1) * SCALE[sc] * rng.uniform(1.4, 2.0), 1) for c in range(8)],
                                    max_nodeep_us=[round(BASE[be] * (1.8 if c < 4 else 1) * SCALE[sc] * rng.uniform(1.3, 1.9), 1) for c in range(8)],
                                    samples=[1000] * 8, deep=[0] * 8, skipped=[0] * 8, load={"sched": 410000 * (s + 1)},
                                    telemetry={"t": s + 1, "util": [100.0] * 8, "ctxt_s": 812000, "intr_s": 21000, "temp_c": {"soc-thermal": 39.8},
                                               "deep_idle_pct": [0] * 8}, ts=t + s + 1))
                break
            out.append(dict(type="board_case_end", index=idx, total=27, status="complete", error="", file="", groups=groups, ts=t + 34))
        if idx >= last:
            break
    if finish:
        out.append(dict(type="board_done", status="finished", ts=t + 40))
    return out


def main():
    port = int(sys.argv[1])
    mode = sys.argv[2] if len(sys.argv) > 2 else "running"
    data = Path(sys.argv[3]) if len(sys.argv) > 3 else Path("/tmp/rtb-preview-data")
    app = App(data)
    bus = EventBus()
    for ev in events(finish=mode == "done"):
        bus.push(ev)
    app.bus = bus
    alive = threading.Event()
    th = threading.Thread(target=alive.wait, daemon=True)
    th.start()
    app.job = types.SimpleNamespace(id="20261207-180000", state="running" if mode == "running" else "done", stage="running",
                                    plan={}, report_url=None, ssh_cfg={"host": "192.168.137.100"}, thread=th)
    httpd = ThreadingHTTPServer(("127.0.0.1", port), make_handler(app))
    httpd.daemon_threads = True
    print(f"preview on http://127.0.0.1:{port}/ ({len(bus.events)} events)", flush=True)
    httpd.serve_forever()


if __name__ == "__main__":
    main()
