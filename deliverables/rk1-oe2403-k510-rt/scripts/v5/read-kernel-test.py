"""Read the 4 KiB records written by our QEMU initramfs. No hardware metrics."""
import base64
import itertools
import json
import mmap
from pathlib import Path
import re
import runpy
import sys
import tarfile

preset = runpy.run_path(str(Path(__file__).with_name("check-report.py")))["PRESET"]


def require(ok, message):
    if not ok:
        raise ValueError(message)


def read_ram(path, output):
    with path.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as mem:
        # The virtual kernel has no PL011 console. The initramfs stores its
        # short progress log and its archive in page-aligned tmpfs files.
        logs = [m.start() for m in re.finditer(b"RK1-started\n", mem) if m.start() % 4096 == 0]
        require(logs, "guest did not start")
        progress = max((mem[pos:pos+4096].split(b"\0", 1)[0] for pos in logs), key=len)
        output.joinpath("progress.log").write_bytes(progress)
        print(progress.decode(errors="replace"))
        chunks = {}
        for hit in re.finditer(rb"RK1-RTB-([0-9]{8})\|", mem):
            pos = hit.start()
            if pos % 4096 or mem[pos+4095] != 10:
                continue
            chunks[int(hit[1])] = mem[pos+17:pos+4095].rstrip(b" ")
        require(chunks and set(chunks) == set(range(len(chunks))), "incomplete guest archive")
        raw = base64.b64decode(b"".join(chunks[i] for i in range(len(chunks))), validate=True)
        archive = output / "virtual.tar.gz"
        archive.write_bytes(raw)
        require(all(f"ktimers/{i}\n".encode() in progress for i in range(8)), "missing ktimers")
        require(b"Probe loaded\n" in progress and b"Probe unloaded\n" in progress and
                b"RK1-finished\n" in progress, "module load/unload")
        return archive


def verify(archive):
    with tarfile.open(archive) as tar:
        def get(name):
            return json.load(tar.extractfile("virtual/" + name))

        env, plan, summary = map(get, ("env.json", "plan.json", "summary.json"))
        require(env["kernel_release"] == "5.10.0-openeuler-rk1-v5" and env["realtime"] == "1" and
                env["timer_thread"] == "ktimers" and env["tool_version"] == "1.5.0", "kernel or runner")
        mod = env["module"]
        require(mod["present"] and mod["idle_tracking"] and mod["abi"] == 1, "module capabilities")
        for key, expected in preset.items():
            require(plan[key] == expected, "standard plan " + key)
        pairs = list(itertools.product(preset["scenarios"], preset["backends"]))
        require(summary["status"] == "finished" and len(summary["cases"]) == len(pairs), "incomplete run")
        checks = []
        for i, (item, (sc, be)) in enumerate(zip(summary["cases"], pairs), 1):
            case = get(item["file"])
            ok = (case["index"] == i and case["scenario"] == sc and case["backend"] == be and
                  case["status"] == item["status"] == "complete" and not case["error"] and
                  not case["load_failures"] and case["seconds"] == 30 and case["period_us"] == 1000 and
                  case["measure_end_ns"] - case["measure_start_ns"] == 30000000000 and
                  all(load["per_s"] > 0 for load in case["loads"].values()) and
                  set(case["per_cpu"]) == set(map(str, range(8))) and
                  all(cpu["samples"] > 0 and not cpu["dropped"] and not cpu["wrong_cpu"] and
                      30000 - cpu["samples"] - cpu["skipped"] <= cpu["warmup_max_ns"] // 1000000
                      for cpu in case["per_cpu"].values()))
            if be == "soft":
                ok = ok and case["timer_thread"] == "ktimers" and case["ksoftirqd_boosted"] == 8
            if sc == "idle-nodeep":
                ok = ok and case["deep_idle_blocked"]
            counts = {key: sum(cpu[key] for cpu in case["per_cpu"].values())
                      for key in ("samples", "skipped", "dropped", "wrong_cpu")}
            checks.append(dict(scenario=sc, backend=be, passed=ok, status=case["status"],
                               error=case["error"], load_failures=case["load_failures"], **counts))
        errors = re.findall(rb"(?:BUG:|WARNING: CPU:|Oops:|Kernel panic)[^\n]*",
                            tar.extractfile("virtual/dmesg.log").read())
        result = dict(platform="QEMU virt, 8 virtual A76, tmpfs, functional checks only",
                      kernel=env["kernel_release"], version=env["tool_version"], timer_thread=env["timer_thread"],
                      seconds=plan["seconds"], period_us=plan["periods_us"][0], module=mod,
                      samples=sum(c["samples"] for c in checks), skipped=sum(c["skipped"] for c in checks),
                      kernel_errors=[e.decode(errors="replace") for e in errors],
                      passed=sum(c["passed"] for c in checks), cases=checks)
        (archive.parent / "virtual-checks.json").write_text(json.dumps(result, indent=2) + "\n")
        require(not errors and result["passed"] == 27, "see virtual-checks.json")
        print("PASS 27/27 virtual standard cases, 8 ktimers, probe load and unload. No board timings.")


if __name__ == "__main__":
    verify(read_ram(*map(Path, sys.argv[1:])))
