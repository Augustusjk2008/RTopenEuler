#!/usr/bin/env python3
"""Summarize rt-tests 2.3 cyclictest JSON, keeping upper-tail overflows visible."""
import argparse
from collections import Counter
import json
from pathlib import Path


def summary(bins, samples, maximum, limit):
    if samples <= 0 or sum(bins.values()) > samples or maximum < max(bins, default=0):
        raise ValueError("invalid counts or maximum")
    if any(k < 0 or k >= limit or value <= 0 for k, value in bins.items()):
        raise ValueError("invalid histogram bin")
    missing = samples - sum(bins.values())
    if (maximum >= limit) != bool(missing):
        raise ValueError("maximum is inconsistent with out-of-range count")
    result = {"samples": samples, "overflow_samples": missing, "max_us": maximum}
    for label, per_mille in (("p99_us", 990), ("p99_9_us", 999)):
        rank = (samples * per_mille + 999) // 1000
        seen = 0
        result[label] = f">={limit}"
        for latency, count in sorted(bins.items()):
            seen += count
            if seen >= rank:
                result[label] = latency
                break
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("json_file", type=Path)
    parser.add_argument("--limit-us", type=int, default=10000, help="same bound as cyclictest --histogram")
    args = parser.parse_args()
    run = json.loads(args.json_file.read_text())
    if run["return_code"] != 0 or run["resolution_in_ns"] != 0 or len(run["thread"]) != run["num_threads"]:
        raise ValueError("expected successful cyclictest result in microseconds with all threads")
    merged = Counter()
    total = maximum = 0
    cpus = {}
    for thread in run["thread"].values():
        cpu = thread["cpu"]
        if cpu in cpus or cpu < 0:
            raise ValueError("expected one pinned thread per CPU")
        bins = Counter({int(k): v for k, v in thread["histogram"].items()})
        cpus[cpu] = summary(bins, thread["cycles"], thread["max"], args.limit_us)
        merged.update(bins)
        total += thread["cycles"]
        maximum = max(maximum, thread["max"])
    print(json.dumps({"cpu": cpus, "all": summary(merged, total, maximum, args.limit_us)}, indent=2))


if __name__ == "__main__":
    main()
