"""Offline policy checks using the V5 scripts and a locally built RTBench ZIP."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import Mock
from zipfile import ZipFile


def fsck_policy(work):
    # Keep the production exit-code handling. No fsck, reboot or device access.
    src = (Path(__file__).resolve().parents[2] /
           "yocto/meta-rk3588-fc/recipes-core/rk1-v5/files/rk1-fsck").read_text()
    policy = src[src.index('case "$rc" in'):]
    sh = work / "status"
    sh.write_text('set -eu\nsystemctl() { echo "$*"; }\n' + policy)
    for volume in ("root", "data"):
        for code in (0, 1, 2, 3, 4, 5, 8, 16, 32, 128):
            res = subprocess.run(["sh", sh, volume], capture_output=True, text=True,
                                 env=dict(os.environ, rc=str(code)))
            reboot = volume == "root" and code in (2, 3)
            expected = "--no-block --job-mode=replace-irreversibly start reboot.target" if reboot else ""
            if res.returncode != int(code not in (0, 1)) or res.stdout.strip() != expected:
                raise ValueError((volume, code, res))
    print("PASS 20 root/data filesystem check decisions")


def module_policy(archive, work):
    # Import the exact desktop package the operator will use, without SSH.
    root = "RK1-RTBench-1.5.0-V5"
    sys.path.insert(0, str(archive.resolve() / root))
    from rtbench.job import Job, JobError

    with ZipFile(archive) as z:
        for name in ("manifest.json", "rk1-rtbench", "rk1_rtbench-v5.ko"):
            (work / name).write_bytes(z.read(root + "/board-bundle/" + name))
    module, = json.loads((work / "manifest.json").read_text())["modules"]
    for case in ("match", "release", "build", "busy", "insmod"):
        board = dict(kernel_release=module["kernel_release"] if case != "release" else "other",
                     kernel_version=module["kernel_uts_version"] if case != "build" else "other",
                     module_present=case == "busy")

        def execute(command, **kwargs):
            if command.startswith("insmod "):
                if not kwargs.get("check") or case not in ("match", "insmod"):
                    raise ValueError("unsafe module load")
                if case == "insmod":
                    raise JobError("simulated load failure")
            return 0, "", ""

        job = SimpleNamespace(board=board, set_stage=Mock(), bundle_dir=work, log=Mock(), _exec=execute,
                              plan=dict(backends=["hard", "soft", "rt"]), loaded_module=False)
        try:
            Job._deploy(job)
        except JobError:
            if case == "match" or job.module_ok or job.loaded_module:
                raise
        else:
            if case != "match" or not job.module_ok or not job.loaded_module:
                raise ValueError("unexpected deployment " + case)
        if job.plan["backends"] != ["hard", "soft", "rt"]:
            raise ValueError("a benchmark path was removed")
    print("PASS 5 desktop module checks, all standard backends retained")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        fsck_policy(Path(tmp))
        module_policy(Path(sys.argv[1]), Path(tmp))
