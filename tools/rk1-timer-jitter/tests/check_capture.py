#!/usr/bin/env python3
"""Independently reconstruct jitter statistics from an untruncated raw capture."""
import argparse
import csv
import json
from pathlib import Path
from collections import Counter


def histogram(values):
    counts = Counter()
    for ns in values:
        u = (ns + 999) // 1000
        if u >= 4096:
            width = 1 << (u.bit_length() - 5)
            u = (u // width + 1) * width - 1
        counts[u] += 1
    return sorted(map(list, counts.items()))


def check(root):
    manifest = json.loads((root / "run.json").read_text(encoding="utf8"))
    opts = manifest["settings"]
    fully_checked = samples = 0
    for key in manifest["cases"]:
        folder = root / key
        meta = json.loads((folder/"case.json").read_text(encoding="utf8"))
        for cpu in opts["cpus"]:
            result = json.loads((folder/f"cpu-{cpu}.json").read_text())
            with (folder/f"cpu-{cpu}-samples.csv").open() as stream:
                events = [tuple(map(int, row)) for row in list(csv.reader(stream))[1:]]
            assert result["samples"] == len(events) > 0, "use --raw-limit covering all ticks"
            assert not result["dropped"] and not result["wrong_cpu"]
            period = meta["period_us"] * 1000
            start = meta["start_mono_ns"]
            next_due = start + period
            delays, diffs = [], []
            prev = None
            times = []
            skips = []
            for due, seen, count in events:
                assert due == next_due and seen >= due and count >= 1
                delay = seen - due
                delays.append(delay)
                if prev is not None:
                    diffs.append(delay-prev)
                times.append(seen-start)
                skips.append(count-1)
                prev = delay
                next_due += count*period
            assert result["samples"] + sum(skips) == result["ticks"] == opts["seconds"]*1000000//meta["period_us"]
            assert sum(skips) == result["skipped"] and len(diffs) == result["intervals"]
            assert max(delays) == result["late_max_ns"]
            assert max(diffs, default=0) == result["jitter_max_ns"]
            assert min(diffs, default=0) == result["jitter_min_ns"]
            assert histogram(delays) == result["late_hist_us"]
            assert histogram(map(abs, diffs)) == result["jitter_hist_us"]
            assert result["over_budget"] == sum(1 for x in delays if opts["budget_us"] and x>opts["budget_us"]*1000)
            assert result["jitter_over_budget"] == sum(1 for x in diffs if opts["jitter_budget_us"] and abs(x)>opts["jitter_budget_us"]*1000)
            assert sum(w[1] for w in result["windows"]) == len(events)
            for second, n, peak, _, _, _, at, _, _ in result["windows"]:
                ids = [i for i,t in enumerate(times) if min(t//1000000000,opts["seconds"]-1)==second]
                assert n == len(ids)
                if ids:
                    i = max(ids,key=lambda i:delays[i])
                    assert peak == delays[i] and at == times[i]
            fully_checked += 1; samples += len(events)
    return {"cpu_runs": fully_checked, "samples_recomputed":samples}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("run",type=Path)
    print(json.dumps(check(p.parse_args().run)))
