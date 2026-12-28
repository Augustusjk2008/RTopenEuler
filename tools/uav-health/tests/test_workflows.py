"""Host regressions for board_test.py and package integration. No board or root privileges required."""
import contextlib
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import unittest
from unittest.mock import Mock, call, patch

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parents[1]


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


board = load(HERE / "board_test.py")
sdk = load(TOOLS / "build_rk1_health_sdk.py")


class BoardChecks(unittest.TestCase):
    def setUp(self):
        self.stack = contextlib.ExitStack()
        self.addCleanup(self.stack.close)
        self.folder = Path(self.stack.enter_context(tempfile.TemporaryDirectory()))
        self.control = self.stack.enter_context(patch.object(board, "run"))
        self.stack.enter_context(patch.object(board, "CONFIG", self.folder / "config"))
        self.stack.enter_context(patch.object(board, "report", return_value={"apps": [], "faults": []}))

    def test_restore_during_entry_and_body(self):
        original = b"temperature_limit_c = 85\r\n"
        for where in ("restart", "test"):
            board.CONFIG.write_bytes(original)
            with patch.object(board, "restart", side_effect=[SystemExit(2) if where == "restart" else 12, 13]) as restart:
                with self.assertRaises(SystemExit):
                    with board.settings(temperature_limit_c=5):
                        self.assertIn(b"temperature_limit_c=5", board.CONFIG.read_bytes())
                        raise SystemExit(2)
                self.assertEqual(restart.call_count, 2)
                self.assertEqual(board.CONFIG.read_bytes(), original)

    def test_restore_failure_propagates(self):
        board.CONFIG.write_bytes(b"links=\n")
        with patch.object(board, "restart", side_effect=[12, board.CannotRun("failed to restart")]):
            with self.assertRaises(board.CannotRun):
                with board.settings(links="eth2"):
                    pass
        self.assertEqual(board.CONFIG.read_bytes(), b"links=\n")

    def mock_runner(self):
        self.stack.enter_context(patch.object(board, "Simulated", return_value=contextlib.nullcontext(Mock())))
        self.stack.enter_context(patch.object(board, "app", return_value={"heartbeats": 1}))
        self.stack.enter_context(patch.object(board, "check"))
        self.stack.enter_context(patch.object(board.os, "kill", side_effect=AssertionError("raw signal")))
        return self.stack.enter_context(patch.object(board, "service"))

    def test_no_signal_after_failed_restart(self):
        self.mock_runner()
        for rc, pid in ((1, "123"), (0, "0"), (0, ""), (0, "12")):
            self.control.reset_mock()
            self.control.return_value = subprocess.CompletedProcess([], rc, stdout="")
            with patch.object(board, "show", side_effect=["12", pid]), self.assertRaises(board.CannotRun):
                board.check_restarts()
            self.control.assert_called_once_with("systemctl", "restart", board.SERVICE)

    def test_missing_registration_is_a_failed_check(self):
        """The applications of a broken library are a result, not a test that could not run: the other checks go on."""
        service = self.mock_runner()
        self.control.return_value = subprocess.CompletedProcess([], 0, stdout="")
        with patch.object(board, "app", side_effect=[{"heartbeats": 1}] + [None] * 10), patch.object(board.time, "sleep"), \
                patch.object(board, "wait_for", side_effect=lambda condition, *_: condition()), \
                patch.object(board, "show", side_effect=["12", "13", "inactive", "inactive"]):
            board.check_restarts()
        verdicts = {args[0]: bool(args[1]) for args, _ in board.check.call_args_list}
        self.assertEqual(verdicts, {
            "an application registers again after a restart": False, "a killed service comes back": False,
            "switched off it stays off, the application runs on": False, "not one heartbeat was held up meanwhile": False,
            "it unregisters in an orderly way": True})
        self.assertEqual(service.call_args_list, [call(False), call(True)])

    def test_stop_is_undone_on_interruption(self):
        service = self.mock_runner()
        self.control.return_value = subprocess.CompletedProcess([], 0, stdout="")
        with patch.object(board, "show", side_effect=["12", "13", "14"]), \
                patch.object(board.time, "sleep", side_effect=KeyboardInterrupt), self.assertRaises(KeyboardInterrupt):
            board.check_restarts()
        self.control.assert_called_with("systemctl", "kill", "--kill-who=main", "--signal=SIGKILL", board.SERVICE)
        self.assertEqual(service.call_args_list, [call(False), call(True)])

    def test_restart_measurement_requires_success_and_clients(self):
        runner = Mock()
        runner.poll.return_value = None
        runner.wait.side_effect = subprocess.TimeoutExpired("benchmark", 1)
        self.control.return_value = subprocess.CompletedProcess([], 1, stdout="failed")
        with self.assertRaises(board.CannotRun):
            board.run_benchmark(runner, 2, [], True, 123, {})
        self.control.return_value = subprocess.CompletedProcess([], 0, stdout="")
        with patch.object(board, "wait_for", return_value=False), self.assertRaisesRegex(board.CannotRun, "progress"):
            board.run_benchmark(runner, 2, [Mock()], True, 123, {})

    def benchmark(self, pid, restarts, looks=6, replaced=True, start_offset_ns=0):
        """Runs run_benchmark() against a simulated board; returns the programs started while RTBench measures"""
        client = Mock()
        client.name, client.process.pid = "client", 100
        client.process.poll.return_value = None
        state = {"pid": pid, "start": 1000, "beats": 0}
        started = []

        def run(*command, timeout=120):
            started.append(command)
            if command[1] == "restart":
                state.update(pid=state["pid"] + replaced, start=time.monotonic_ns() // 1000 + start_offset_ns // 1000 + 1)
                time.sleep(0.001)
            values = {"MainPID": state["pid"], "ActiveEnterTimestampMonotonic": state["start"],
                      "ActiveState": "active" if state["pid"] else "inactive"}
            names = [value for option, value in zip(command, command[1:]) if option == "-p"]
            lines = [str(values[name]) if "--value" in command else f"{name}={values[name]}" for name in names]
            return subprocess.CompletedProcess(command, 0, stdout="\n".join(lines) + "\n")

        def report():
            started.append(("rk1-healthctl",))
            state["beats"] += 1
            return {"apps": [dict(name="client", pid=100, condition="ok", heartbeats=state["beats"])]} if state["pid"] else None

        runner = Mock(returncode=0)
        runner.wait.side_effect = subprocess.TimeoutExpired("benchmark", 1)
        polls = iter(range(looks + 1))

        def poll():
            if next(polls) < looks:
                return None
            started.append("end")
            return 0
        runner.poll.side_effect = poll
        with patch.object(board, "run", side_effect=run), patch.object(board, "report", side_effect=report):
            activations, checkpoints = board.run_benchmark(runner, 25, [client], restarts, pid, {})
        self.assertEqual(len(checkpoints), looks if pid else 0)
        self.assertEqual(len(activations), looks // 2 if restarts else 0)
        return started[:started.index("end")]

    def test_the_same_programs_run_with_the_service_off_and_on(self):
        """What the test itself starts during a measurement must not look like an effect of the service"""
        off, on, restarts = self.benchmark(0, False), self.benchmark(123, False), self.benchmark(123, True)
        self.assertEqual(off, on)
        self.assertEqual(len(off), 6 * 2)
        self.assertEqual([command for command in restarts if command[1:2] != ("restart",)], on)
        self.assertEqual(restarts.count(("systemctl", "restart", board.SERVICE)), 3)

    def test_restart_must_give_a_new_service(self):
        with self.assertRaisesRegex(board.CannotRun, "restart did not replace"):
            self.benchmark(123, True, replaced=False)
        with self.assertRaisesRegex(board.CannotRun, "restart did not replace"):   # it has failed since and was started again
            self.benchmark(123, True, start_offset_ns=10**10)

    def test_service_must_stay_off(self):
        client = Mock()
        client.process.poll.return_value = None
        runner = Mock()
        runner.poll.return_value = None
        runner.wait.side_effect = subprocess.TimeoutExpired("benchmark", 1)
        with self.assertRaisesRegex(board.CannotRun, "stay off"):
            board.run_benchmark(runner, 25, [client], False, 0, {})

    def test_clients_must_advance(self):
        client = Mock()
        client.name = "client"
        client.process.pid = 100
        client.process.poll.return_value = None
        previous = {}
        app = dict(name="client", pid=100, condition="ok", heartbeats=10)
        board.report.return_value = {"apps": [app]}
        self.assertTrue(board.registered_clients([client], previous))
        self.assertFalse(board.registered_clients([client], previous))
        app.update(condition="stopped", heartbeats=11)
        self.assertFalse(board.registered_clients([client], previous))
        app.update(condition="ok")
        self.assertTrue(board.registered_clients([client], previous))

    def test_restart_must_be_in_the_measurement_window(self):
        (self.folder / "env.json").write_text('{"cpus":[{"cpu":0,"group":"A55"}]}')
        cases = self.folder / "cases"
        cases.mkdir()
        times = []
        for i, scenario in enumerate(board.SCENARIOS):
            times.append(i * 100)
            case = dict(status="complete", scenario=scenario, measure_start_ns=times[-1], measure_end_ns=times[-1] + 50,
                        loads={kind: dict(workers=1, per_s=10) for kind in board.LOADS[scenario]}, load_failures=[],
                        per_cpu={"0": dict(hist={"rt": [[5, 20]]}, max_ns=5000, skipped=0)})
            (cases / f"{scenario}.json").write_text(json.dumps(case))
        self.assertEqual(len(board.read_cases(self.folder, times)), len(times))
        samples = [{"before_ns": t + k, "after_ns": t + k + 1} for t in times for k in (10, 20)]
        self.assertEqual(len(board.read_cases(self.folder, times, samples)), len(times))
        for missed in (samples[:4] + samples[6:], samples[:4] + samples[5:]):
            with self.assertRaises(board.CannotRun):
                board.read_cases(self.folder, checkpoints=missed)
        for missing in ([], times[:-1], [t + 50 for t in times]):
            with self.assertRaises(board.CannotRun):
                board.read_cases(self.folder, missing)
        for bad in ({"load_failures": ["udp@0"]}, {"loads": {}}, {"loads": {"udp": {"workers": 1, "per_s": 0}}}):
            udp = cases / "udp.json"
            good = json.loads(udp.read_text())
            udp.write_text(json.dumps({**good, **bad}))
            with self.assertRaises(board.CannotRun):
                board.read_cases(self.folder, times)
            udp.write_text(json.dumps(good))


class Packages(unittest.TestCase):
    def test_driver_instructions(self):
        batch = "20261228-1644"
        text = sdk.new_readme("rk1-sdk-" + batch + "-linux-x86_64", batch, Path("example.tar.gz"), "0.2.1")
        self.assertIn("uname -v", text)
        self.assertIn(batch + "/validation/modkit.json", text)
        self.assertIn("build-module.sh", text)
        self.assertIn('--base "$PWD/tmp/rk1-sdk-build"', text)
        self.assertNotIn("tmp/rk1-20261128-0245", text)
        self.assertNotIn("modinfo -F vermagic", text)
        self.assertNotIn("所属部门", text)

    def test_published_checksum_and_inheritance(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tools = root / "tools"
            tools.mkdir()
            script = tools / "build_rk1_batch.sh"
            shutil.copyfile(TOOLS / script.name, script)
            # prepare extracts mtools with dpkg-deb. Only the choice of bundle is exercised here.
            stub = tools / "dpkg-deb"
            stub.write_text("#!/bin/sh\nexit 0\n")
            stub.chmod(0o755)
            batches = root / "deliverables/rk1-oe2203sp3-rt62"
            base = batches / "20260101-0000"
            for folder in ("kernel/patches", "rootfs/rpms", "rootfs/base-src"):
                (base / folder).mkdir(parents=True)
            for file in ("kernel/rt.fragment", "kernel/KERNELRELEASE", "kernel/rebuild.sh", "rootfs/test.lock.tsv"):
                (base / file).touch()
            archive = batches / "example-uavhealth1/rk1-uav-health-test.tar.gz"
            archive.parent.mkdir()
            archive.write_bytes(b"test")
            sums = archive.parent / "SHA256SUMS"
            first, second = (batches / name for name in ("20260101-0100", "20260101-0200"))

            def prepare(parent, target, *args):
                return subprocess.run(["bash", script, "--from", parent.name, "--id", target.name, *args, "prepare"],
                                      cwd=root, capture_output=True, text=True,
                                      env={**os.environ, "PATH": f"{tools}:{os.environ['PATH']}"})

            for bad in (None, "0" * 64):
                if bad:
                    sums.write_text(f"{bad}  {archive.name}\n")
                done = prepare(base, first, "--uav-health", archive)
                self.assertNotEqual(done.returncode, 0, done.stdout)
                self.assertFalse(first.exists())
            sums.write_text(f"{hashlib.sha256(archive.read_bytes()).hexdigest()}  {archive.name}\n")
            self.assertEqual(prepare(base, first, "--uav-health", archive).returncode, 0)
            self.assertEqual(prepare(first, second).returncode, 0)
            record = "rootfs/uav-health.json"
            self.assertEqual((first / record).read_bytes(), (second / record).read_bytes())
            archive.write_bytes(b"changed")
            sums.write_text(f"{hashlib.sha256(archive.read_bytes()).hexdigest()}  {archive.name}\n")
            self.assertNotEqual(prepare(first, batches / "20260101-0300").returncode, 0)


if __name__ == "__main__":
    unittest.main()
