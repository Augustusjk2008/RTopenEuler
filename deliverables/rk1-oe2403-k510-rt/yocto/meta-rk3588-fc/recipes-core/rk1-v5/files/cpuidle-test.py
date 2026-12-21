#!/usr/bin/env python3
"""Exercise rk1-cpuidle on a simulated RK1 sysfs (4 Cortex-A55 + 4 Cortex-A76 cores,
idle states WFI and cpu-sleep) with the shipped and with edited configurations.

usage: cpuidle-test.py   (prints one JSON object; exit status 0 when every case passes)
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
MIDR = {"a55": "0x00000000412fd050", "a76": "0x00000000414fd0b0"}
STATES = [("WFI", 1), ("cpu-sleep", 220)]


def make_sysfs(root):
    for cpu in range(8):
        base = root / f"devices/system/cpu/cpu{cpu}"
        ident = base / "regs/identification"
        ident.mkdir(parents=True)
        (ident / "midr_el1").write_text(MIDR["a55" if cpu < 4 else "a76"] + "\n")
        for index, (name, latency) in enumerate(STATES):
            state = base / f"cpuidle/state{index}"
            state.mkdir(parents=True)
            (state / "name").write_text(name + "\n")
            (state / "latency").write_text(f"{latency}\n")
            (state / "disable").write_text("0\n")


def disabled(root):
    """CPUs whose state1 (cpu-sleep) is disabled; state0 (WFI) must never change."""
    out = []
    for cpu in range(8):
        state = root / f"devices/system/cpu/cpu{cpu}/cpuidle"
        if (state / "state0/disable").read_text().strip() != "0":
            raise AssertionError(f"WFI was disabled on cpu{cpu}")
        if (state / "state1/disable").read_text().strip() == "1":
            out.append(cpu)
    return out


def run(root, conf_text, conf_path):
    conf_path.write_text(conf_text)
    env = {"PATH": "/usr/bin:/bin", "RK1_SYSFS": str(root), "RK1_CPUIDLE_CONF": str(conf_path)}
    p = subprocess.run(["bash", str(HERE / "rk1-cpuidle")], env=env, capture_output=True, text=True)
    return p.returncode, p.stdout, p.stderr


def main():
    shipped = (HERE / "cpuidle.conf").read_text()
    cases = [  # (label, configuration, exit status, CPUs without cpu-sleep afterwards)
        ("shipped default", shipped, 0, [4, 5, 6, 7]),
        ("all", "NO_DEEP_SLEEP_CPUS=all\n", 0, list(range(8))),
        ("none restores", "NO_DEEP_SLEEP_CPUS=none\n", 0, []),
        ("numbers and range", "NO_DEEP_SLEEP_CPUS=0,4-7\n", 0, [0, 4, 5, 6, 7]),
        ("type and number", "NO_DEEP_SLEEP_CPUS='a55 6'\n", 0, [0, 1, 2, 3, 6]),
        ("leading zero", "NO_DEEP_SLEEP_CPUS=05\n", 0, [5]),
        ("missing CPU keeps state", "NO_DEEP_SLEEP_CPUS=8\n", 1, [5]),
        ("bad word keeps state", "NO_DEEP_SLEEP_CPUS=big\n", 1, [5]),
        ("reversed range keeps state", "NO_DEEP_SLEEP_CPUS=7-4\n", 1, [5]),
        ("bad threshold keeps state", "NO_DEEP_SLEEP_CPUS=all\nDEEP_LATENCY_US=x\n", 1, [5]),
        ("high threshold touches nothing", "NO_DEEP_SLEEP_CPUS=all\nDEEP_LATENCY_US=500\n", 0, [5]),
        ("shipped default again", shipped, 0, [4, 5, 6, 7]),
    ]
    results, ok = [], True
    with tempfile.TemporaryDirectory(prefix="rk1-cpuidle-") as tmp:
        root, conf = Path(tmp) / "sys", Path(tmp) / "cpuidle.conf"
        make_sysfs(root)
        for label, text, want_rc, want in cases:
            rc, out, err = run(root, text, conf)
            got = disabled(root)
            passed = rc == want_rc and got == want
            ok = ok and passed
            results.append({"case": label, "exit": rc, "no_deep_sleep": got, "pass": passed,
                            "output": (out + err).strip().splitlines()})
    report = {"cases": results, "result": "pass" if ok else "fail"}
    print(json.dumps(report, indent=1, ensure_ascii=False))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
