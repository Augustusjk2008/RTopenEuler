#!/usr/bin/env python3
"""Validate a standard RK1-RTBench V4 or V5 report and extract comparison data."""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import re

DATA_TAG = b'<script id="rtb-data" type="application/json">'
SCENARIOS = "idle idle-nodeep cpu memory sched udp disk mixed burst".split()
BACKENDS = ["hard", "soft", "rt"]
PRESET = dict(scenarios=SCENARIOS, backends=BACKENDS, periods_us=[1000], seconds=30, repeats=1,
              cpus=list(range(8)), load_cpus=list(range(8)), priority=80, soft_priority=80,
              cases=27, warmup_s=2, warmup_ms=1000, budget_us=0, memory_mib=8, io_mib=32, io_kib=64,
              io_dir="/data/rk1-rtbench/io", udp_bytes=512, on_ms=500, off_ms=500, monitor_ms=1000)


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def archive_html(raw, data, target):
    """Keep the original offline viewer and remove connection details from its JSON."""
    before, tag, rest = raw.partition(DATA_TAG)
    _, end, after = rest.partition(b"</script>")
    require(tag and end, "archiving requires an RTBench HTML report")
    meta = data["meta"]
    meta.pop("host", None)
    meta.pop("job_id", None)
    env = meta["env"]
    env["cmdline"] = re.sub(r"\bandroidboot\.serialno=\S+\s*", "", env["cmdline"])
    # Match RTBench's inline JSON escaping so a label cannot terminate the script element.
    body = (json.dumps(data, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
            .replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026"))
    result = before + tag + body.encode() + end + after
    with target.open("xb") as output:
        output.write(result)
    return result


def inspect(report, version, save_html=None):
    raw = report.read_bytes()
    body = raw.split(DATA_TAG, 1)[1].split(b"</script>", 1)[0] if DATA_TAG in raw else raw
    d = json.loads(body)
    meta = d["meta"]
    env = meta["env"]
    plan = meta["plan"]
    require(meta["status"] == "finished" and not d["load_failures"], "unfinished run or load failure")
    require(meta["desktop_version"] in ("1.5.0", "1.5.0-" + version.upper())
            and env["tool_version"] == "1.5.0", "requires RTBench 1.5.0")
    require(env["kernel_release"] == "5.10.0-openeuler-rk1-" + version and env["realtime"] == "1", "kernel")
    require(env["module"]["present"] and env["module"]["idle_tracking"] and env["module"]["abi"] == 1,
            "missing probe, idle tracking or ABI")
    thread = "ktimers" if version == "v5" else "ksoftirqd"
    require(env["timer_thread"] == thread, "unexpected timer thread")
    require({p["policy"]: int(p["max_khz"]) for p in env["cpufreq"]} ==
            {"policy0": 1296000, "policy4": 1608000, "policy6": 1608000}, "OPP limits")
    if version == "v5":
        require(env["data_mounted"], "no separate data mount")
        states = {s["name"]: s["disabled_cpus"] for s in env["cpuidle"]["states"]}
        require(states.get("cpu-sleep") == [4, 5, 6, 7] and states.get("WFI") == [], "idle policy")
    for k, expected in PRESET.items():
        require(plan.get(k) == expected, "standard preset mismatch: " + k)
    combinations = set(itertools.product(SCENARIOS, BACKENDS))
    require(len(d["cases"]) == len(combinations) and
            {(c["scenario"], c["backend"]) for c in d["cases"]} == combinations and
            {c["index"] for c in d["cases"]} == set(range(1, 28)), "missing/duplicate cases")
    require(not d["links"]["overrun"], "link monitor overrun")
    changes = 0
    down = 0
    for case in d["cases"]:
        require(case["period"] == 1000 and case["repeat"] == 1 and case["status"] == "complete"
                and not case["error"] and case["warmup_ms"] == 1000, "incomplete case")
        if case["backend"] == "soft":
            require(case["boosted"] == 8 and case["timer_thread"] == thread, "soft priority")
        if case["scenario"] == "idle-nodeep":
            require(case["deep_blocked"], "idle-nodeep inactive")
        nic, = [n for n in d["links"]["cases"][str(case["index"])] if n["name"] == "eth0"]
        require(nic["at_start"] == "up", "GMAC1 down at start")
        changes += nic["changes"]
        down += nic["down_s"]
    result = {}
    for sc, be in sorted(combinations):
        per_cpu = d["per_cpu"][f"{be}|1000|{sc}"]
        require(set(per_cpu) == set(map(str, range(8))), f"missing CPU in {be}.{sc}")
        for cluster in ("A55", "A76"):
            cell = d["cells"][f"{be}|1000|{cluster}|{sc}"]
            require(cell["status"] == "complete" and not cell["dropped"] and not cell["wrong_cpu"],
                    f"bad samples in {cluster}.{be}.{sc}")
            # A late warm-up tick can cross into the measurement interval.
            # RTBench assigns all its elapsed periods to warm-up.
            short = 120000 - cell["samples"] - cell["skipped"]
            require(cell["samples"] > 0 and short <= 4 * int(cell["warmup_max"] / 1000), "short sample set")
            row = {k: cell[k] for k in ("samples", "skipped", "p999", "max")}
            if short > 0:
                row["unaccounted_periods"] = short
            result[f"{cluster}.{be}.{sc}"] = row
    if save_html:
        raw = archive_html(raw, d, save_html)
        report = save_html
    return dict(report=report.name, sha256=hashlib.sha256(raw).hexdigest(), version=version, run_id=meta["run_id"],
                kernel_release=env["kernel_release"], kernel_version=env["kernel_version"],
                desktop=meta["desktop_version"], timer_thread=thread, cases=27,
                seconds=30, samples=sum(row["samples"] for row in result.values()),
                skipped=sum(row["skipped"] for row in result.values()), data_mounted=env["data_mounted"],
                eth0_changes=changes, eth0_down_seconds=down, cells_us=result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--version", choices=("v4", "v5"), default="v5")
    parser.add_argument("--save-html", type=Path, help="save a new HTML copy without host, job ID or board serial")
    args = parser.parse_args()
    try:
        stats = inspect(args.report, args.version, args.save_html)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.error(str(error))
    print(json.dumps(stats, indent=2))
    if stats["eth0_changes"] or stats["eth0_down_seconds"]:
        raise SystemExit("GMAC1 link events during the test")
