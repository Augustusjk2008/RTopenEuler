#!/usr/bin/env python3
"""End-to-end with isolated CPUs: the RK1 image of batch 20261208-2102 in QEMU booted with
isolcpus=2-3, driven through the desktop server like the web page does.

Checks that the isolated CPUs are measured by every path, that the stress runs only on CPUs 0-1
with the default plan (load CPUs "auto") and also on 2-3 with "all", that the report has the
isolated / other CPU groups and the isolated-CPU finding, and that the probe and the report read
the kernel configuration.

usage: e2e_isolcpus.py OUT_DIR   (needs the venv with paramiko; about 8 minutes under emulation)
"""
import json
import re
import secrets
import statistics
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from e2e_qemu import http, shot  # noqa: E402
from qemu_vm import RK1VM  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
DESKTOP = Path(__file__).resolve().parents[1] / "desktop"
BATCH = ROOT / "tmp/rk1-20261208-2102"


def run_plan(base, token, ssh, plan, timeout=1800):
    started = json.loads(http(base + "api/start", {"ssh": ssh, "plan": plan}, token))
    events = []
    req = urllib.request.Request(f"{base}api/events?since=0&token={token}")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        for raw in r:
            raw = raw.decode().strip()
            if not raw.startswith("data: "):
                continue
            ev = json.loads(raw[6:])
            events.append(ev)
            if ev["type"] in ("stage", "log") or ev["type"] == "board_case_end":
                print("  ev:", ev["type"], str(ev.get("msg") or ev.get("stage") or f"{ev.get('index')} {ev.get('status')}")[:160], flush=True)
            if ev["type"] == "job" and ev.get("state") in ("done", "failed", "partial"):
                break
    return started, events


def util(case, cpus, online):
    idx = [online.index(c) for c in cpus]
    tel = case.get("telemetry") or []
    return round(statistics.mean(statistics.mean(t["util"][i] for i in idx) for t in tel), 1) if tel else None


def main():
    out = Path(sys.argv[1]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    password = secrets.token_urlsafe(12) + "Aa3!"
    kout = BATCH / "kernel-build/out"
    vm = RK1VM(kout / "arch/arm64/boot/Image", BATCH / "rootfs/initrd.img", BATCH / "rootfs/rootfs.img", password,
               smp=4, log=out / "serial.log", append="isolcpus=2-3")
    t0 = time.time()
    vm.start()
    print(f"guest up in {time.time() - t0:.0f} s", flush=True)
    srv = subprocess.Popen([sys.executable, str(DESKTOP / "rk1_rtbench.py"), "--no-browser", "--port", "18775", "--data", str(out / "data")],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    r = {}
    try:
        line = srv.stdout.readline()
        base = re.search(r"http://[0-9.]+:\d+/", line).group(0)
        token = re.search(r'name="rtb-token" content="([^"]+)"', http(base).decode()).group(1)
        ssh = dict(host="127.0.0.1", port=vm.port, username="root", password=password)
        probe = json.loads(http(base + "api/probe", {"ssh": ssh}, token))
        b = probe.get("board", {})
        r["probe"] = dict(ok=probe.get("ok"), isolated=b.get("isolated"), nproc=b.get("nproc"), module=b.get("module_compatible"),
                          kconfig_source=(b.get("kconfig") or {}).get("source"), kconfig_debug=b.get("kconfig_debug"))
        print("probe:", r["probe"], flush=True)

        # 1. default plan: measure all online CPUs, stress on the CPUs that are not isolated
        plan = dict(scenarios=["idle", "cpu", "mixed"], backends=["hard", "rt"], periods_us=[1000], seconds=6, repeats=1,
                    warmup_s=1, label="QEMU 隔离核测试（isolcpus=2-3）")
        _, ev = run_plan(base, token, ssh, plan)
        job = ev[-1]
        run_id = next(e["run"] for e in ev if e["type"] == "report")
        run = out / "data/runs" / run_id
        a = json.loads((run / "analysis.json").read_text(encoding="utf-8"))
        env, pl = a["meta"]["env"], a["meta"]["plan"]
        cases = [json.loads(f.read_text()) for f in sorted((run / "raw/cases").glob("*.json"))]
        cpu_case = next(c for c in cases if c["scenario"] == "cpu" and c["backend"] == "rt")
        iso_find = [f for f in a["findings"] if f["title"] == "隔离核"]
        r["default"] = dict(
            state=job.get("state"), isolated_cpus=env.get("isolated_cpus"), affinity=env.get("affinity"),
            plan_cpus=pl.get("cpus"), plan_load_cpus=pl.get("load_cpus"),
            groups=a["dims"]["groups"], group_cpus={g: a["dims"]["group_cpus"][g] for g in ("isolated", "housekeeping") if g in a["dims"]["group_cpus"]},
            isolated_samples={f"{c['backend']}/{c['scenario']}": [c["per_cpu"].get(str(x), {}).get("samples", 0) for x in (2, 3)] for c in cases},
            cpu_case_load_cpus=cpu_case.get("load_cpus"), cpu_workers=(cpu_case.get("loads", {}).get("cpu") or {}).get("workers"),
            util_cpu_case={"0-1": util(cpu_case, [0, 1], env["online"]), "2-3": util(cpu_case, [2, 3], env["online"])},
            kpis=[k.get("label") for k in a["kpis"]], isolation_finding=iso_find[0]["text"] if iso_find else None,
            kconfig_finding=next((f["text"] for f in a["findings"] if f["title"] == "内核调试选项"), None),
            kconfig_source=((a["meta"].get("board") or {}).get("kconfig") or {}).get("source"),
            devfreq=[d.get("name") for d in env.get("devfreq", [])])
        print(json.dumps(r["default"], ensure_ascii=False, indent=1), flush=True)
        shot(base + f"reports/{run_id}/report.html", str(out / "report-isolcpus.png"), 9000)

        # 2. stress on every CPU, isolated ones included
        plan2 = dict(plan, scenarios=["idle", "cpu"], backends=["rt"], seconds=4, load_cpus="all", label="压力也放到隔离核")
        _, ev2 = run_plan(base, token, ssh, plan2)
        run2 = out / "data/runs" / next(e["run"] for e in ev2 if e["type"] == "report")
        a2 = json.loads((run2 / "analysis.json").read_text(encoding="utf-8"))
        c2 = next(json.loads(f.read_text()) for f in sorted((run2 / "raw/cases").glob("*.json")) if "-cpu-" in f.name)
        f2 = [f for f in a2["findings"] if f["title"] == "隔离核"]
        r["load_all"] = dict(state=ev2[-1].get("state"), plan_load_cpus=a2["meta"]["plan"].get("load_cpus"),
                             cpu_case_load_cpus=c2.get("load_cpus"), util_2_3=util(c2, [2, 3], a2["meta"]["env"]["online"]),
                             finding_mentions_load_on_isolated=bool(f2 and "压力进程也运行在隔离核" in f2[0]["text"]))
        print(json.dumps(r["load_all"], ensure_ascii=False, indent=1), flush=True)
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=30)
        except subprocess.TimeoutExpired:
            srv.kill()
        vm.stop()
    r["kernel_faults"] = vm.kernel_faults()
    d, la = r.get("default", {}), r.get("load_all", {})
    checks = dict(
        probe=r["probe"]["ok"] and r["probe"]["isolated"] == "2-3" and r["probe"]["nproc"] == 4 and r["probe"]["module"]
        and r["probe"]["kconfig_source"] == "/proc/config.gz" and r["probe"]["kconfig_debug"] == {"heavy": [], "light": []},
        default_run=d.get("state") == "done" and d.get("isolated_cpus") == [2, 3] and d.get("affinity") == [0, 1],
        isolated_measured=d.get("plan_cpus") == [0, 1, 2, 3] and all(min(v) > 1000 for v in d.get("isolated_samples", {}).values()),
        stress_off_isolated=d.get("plan_load_cpus") == [0, 1] and d.get("cpu_case_load_cpus") == [0, 1] and d.get("cpu_workers") == 2
        and d["util_cpu_case"]["0-1"] > 80 and d["util_cpu_case"]["2-3"] < 40,
        report_groups=d.get("group_cpus") == {"isolated": [2, 3], "housekeeping": [0, 1]} and (d.get("kpis") or [None])[0] == "隔离核"
        and bool(d.get("isolation_finding")) and "isolcpus=2-3" in d["isolation_finding"],
        kernel_config=d.get("kconfig_source") == "/proc/config.gz" and bool(d.get("kconfig_finding")),
        stress_on_all=la.get("state") == "done" and la.get("cpu_case_load_cpus") == [0, 1, 2, 3] and (la.get("util_2_3") or 0) > 80
        and la.get("finding_mentions_load_on_isolated"),
        no_kernel_faults=not r["kernel_faults"])
    r["checks"], r["ok"] = checks, all(checks.values())
    (out / "result.json").write_text(json.dumps(r, ensure_ascii=False, indent=1))
    print(json.dumps(dict(checks=checks, ok=r["ok"]), ensure_ascii=False, indent=1))
    sys.exit(0 if r["ok"] else 1)


if __name__ == "__main__":
    main()
