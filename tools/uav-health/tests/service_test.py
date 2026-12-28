#!/usr/bin/env python3
"""Tests of rk1-uav-healthd and rk1-healthctl with real processes and real signals.

usage: service_test.py BIN [NAME ...]    BIN: folder with the two programs and the library; NAME: only these tests

Every test has a service of its own. They mostly wait, so four of them run at a time.
"""
import concurrent.futures
import contextlib
import fcntl
import json
import os
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

BIN = os.path.abspath(sys.argv[1])
HEALTHD, HEALTHCTL = os.path.join(BIN, "rk1-uav-healthd"), os.path.join(BIN, "rk1-healthctl")
WORK = tempfile.mkdtemp(prefix="rk1-health-service-")
ENV = {**os.environ, "LD_LIBRARY_PATH": BIN}
for name in ("RK1_UAV_HEALTH_SOCKET", "JOURNAL_STREAM", "LISTEN_FDS", "LISTEN_PID"):
    ENV.pop(name, None)
FAST = "sample_interval_ms=50\ntemperature_limit_c=0\ndata_path=\n"   # nothing but applications, noticed quickly
MAGIC, VERSION = 0x48314B52, 2
REGISTER, REPLY, QUERY, REPORT = 1, 2, 3, 4
F_ADD_SEALS, SEAL, SHRINK, GROW = 1033, 1, 2, 4
EINVAL, ENOSPC, EPROTO = 22, 28, 71

result = threading.local()   # .checks and .failures of the test that this thread runs


def check(good, text):
    result.checks += 1
    if not good:
        result.failures.append(f"  [UNEXPECTED] line {sys._getframe(1).f_lineno}: {text}")
    return good


def wait_for(condition, seconds=3.0):
    end = time.monotonic() + seconds
    while True:
        value = condition()
        if value or time.monotonic() > end:
            return value
        time.sleep(0.01)


class Service:
    """A running service with its own socket, settings and log."""

    def __init__(self, config=FAST, root="", listener=None, env=None, path=None, wait=True):
        self.folder = tempfile.mkdtemp(dir=WORK)
        self.path = path or os.path.join(self.folder, "sock")
        conf = os.path.join(self.folder, "conf")
        with open(conf, "w") as file:
            file.write(config)
        command = [HEALTHD, "--config", conf, "--socket", self.path] + (["--root", root] if root else [])
        pass_fds = ()
        before_exec = None
        if listener is not None:   # as systemd does it: descriptor 3, and the process id in the environment
            # Keep the descriptor at 3 before starting the shell. ASan can reserve high
            # descriptors, and dash rejects a redirection from those numbers.
            def before_exec():
                os.dup2(listener.fileno(), 3)
            script = 'export LISTEN_PID=$$ LISTEN_FDS=1; exec "$@"'
            command, pass_fds = ["sh", "-c", script, "sh"] + command, (listener.fileno(),)
        self.log_path = os.path.join(self.folder, "log")
        with open(self.log_path, "wb") as log:
            self.process = subprocess.Popen(command, stderr=log, env={**ENV, **(env or {})},
                                            pass_fds=(3, listener.fileno()) if listener is not None else (),
                                            preexec_fn=before_exec)
        self.pid = self.process.pid
        if wait:
            check(wait_for(lambda: self.status()[0] != 3), f"the service does not answer: {self.log()}")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGCONT)
            self.stop()

    def stop(self, how=signal.SIGTERM):
        self.process.send_signal(how)
        try:
            return self.process.wait(3)
        except subprocess.TimeoutExpired:
            check(False, f"the service does not end after signal {how}")
            self.process.kill()
            return self.process.wait()

    @contextlib.contextmanager
    def held_up(self):
        """The service does not run meanwhile, as when real-time threads take all its CPUs."""
        self.process.send_signal(signal.SIGSTOP)
        check(wait_for(lambda: self.stat()[0] == "T"), "the service does not stop")
        yield
        self.process.send_signal(signal.SIGCONT)

    def log(self):
        with open(self.log_path, "rb") as file:
            return file.read().decode(errors="replace")

    def lines(self, text):
        return [line for line in self.log().splitlines() if text in line]

    def status(self):
        """Exit status of rk1-healthctl and its report"""
        done = subprocess.run([HEALTHCTL, "status", "--json", "--socket", self.path], env=ENV, capture_output=True, timeout=10)
        return done.returncode, json.loads(done.stdout) if done.stdout else None

    def report(self):
        return self.status()[1]

    def app(self, name):
        return next((app for app in self.report()["apps"] if app["name"] == name), None)

    def fault(self, kind, source):
        return next((f for f in self.report()["faults"] if (f["fault"], f["source"]) == (kind, source)), None)

    def active(self, kind, source):
        fault = self.fault(kind, source)
        return fault is not None and fault["active"]

    def stat(self):
        """The fields of /proc/PID/stat from the state on"""
        with open(f"/proc/{self.pid}/stat") as file:
            return file.read().rpartition(")")[2].split()

    def cpu_seconds(self):
        fields = self.stat()
        return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")

    def files(self):
        """Open descriptors; the least of several counts, because a connection may just be coming to its end"""
        counts = []
        for _ in range(10):
            counts.append(len(os.listdir(f"/proc/{self.pid}/fd")))
            time.sleep(0.01)
        return min(counts)

    def resident_kib(self):
        with open(f"/proc/{self.pid}/status") as file:
            return int(re.search(r"VmRSS:\s+(\d+)", file.read()).group(1))


def simulate(service, name, plan, *options, period=50, missed=3):
    return subprocess.Popen([HEALTHCTL, "simulate", "--socket", service.path, "--app", name, "--period-ms", str(period),
                             "--missed", str(missed), "--plan", plan, *options], env=ENV, stdout=subprocess.DEVNULL)


def header(kind, size, magic=MAGIC, version=VERSION):
    return struct.pack("<IHHII", magic, version, kind, size, 0)


def registration(name=b"raw", period=100, missed=2, startup=30000, progress=0, version=b"", **changes):
    return header(REGISTER, 160, **changes) + struct.pack("<4I64s32s32x", period, missed, startup, progress, name, version)


def make_block(size=256, seals=SEAL | SHRINK | GROW, magic=MAGIC, version=VERSION, said=256):
    fd = os.memfd_create("test", os.MFD_CLOEXEC | os.MFD_ALLOW_SEALING)
    os.ftruncate(fd, size)
    os.pwrite(fd, struct.pack("<IHH", magic, version, said)[:size], 0)
    if seals:
        fcntl.fcntl(fd, F_ADD_SEALS, seals)
    return fd


def connect(service):
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    sock.settimeout(4)
    sock.connect(service.path)
    return sock


class RawApp:
    """An application that speaks the protocol itself, so that it can do what the library never does."""

    def __init__(self, service, message=None, files=None, wait=True, **values):
        self.memfd = make_block()
        self.beats = 0
        self.sock = connect(service)
        given = [self.memfd] if files is None else files
        message = message if message is not None else registration(**values)
        if given:
            socket.send_fds(self.sock, [message], given)
        else:
            self.sock.send(message)
        self.status = self.receive() if wait else None

    def receive(self):
        """The status in the answer, None when it is no answer"""
        answer = self.sock.recv(4096)
        return struct.unpack("<i", answer[16:20])[0] if len(answer) == 32 else None

    def beat(self):
        self.beats += 1
        os.pwrite(self.memfd, struct.pack("<Q", self.beats), 64)

    def write(self, offset, value):
        os.pwrite(self.memfd, struct.pack("<I", value), offset)

    def close(self, clean=True):
        if clean:
            self.write(88, 1)
        # close() alone may come late to the service: a program that another test is just starting holds copies of all
        # descriptors of this process until it runs.
        self.sock.shutdown(socket.SHUT_RDWR)
        self.sock.close()
        os.close(self.memfd)


# ---- applications ---------------------------------------------------------------------------------------------------

def test_healthy():
    with Service() as service:
        code, report = service.status()
        check(code == 0 and report["overall"] == "healthy" and report["apps"] == [] and report["faults"] == [], report)
        check(report["service"]["protocol"] == 2 and report["service"]["sample_interval_ms"] == 50, report["service"])
        apps = [simulate(service, f"app-{i}", "run:2,close") for i in range(3)]
        check(wait_for(lambda: len(service.report()["apps"]) == 3), "three applications")
        time.sleep(1)
        code, report = service.status()
        check(code == 0 and report["active_faults"] == 0 and report["missed_heartbeats"] == 0, report)
        for app in report["apps"]:
            check(app["condition"] == "ok" and app["heartbeats"] >= 15 and app["progress"] >= 15, app)
            check(app["pid"] in [a.pid for a in apps] and app["uid"] == os.getuid(), app)
            check(app["process_age_ms"] < 5000 and app["registered_ms_ago"] < 5000, app)
            check(app["heartbeat_period_ms"] == 50 and app["allowed_missed_heartbeats"] == 3, app)
        for app in apps:
            check(app.wait(5) == 0, "end of the application")
        code, report = service.status()
        check(code == 0 and report["apps"] == [] and report["faults"] == [] and report["apps_closed"] == 3, report)


def test_crash():
    with Service() as service:
        for round_ in (1, 2):
            app = simulate(service, "navigation", "run:60,close")
            check(wait_for(lambda: service.app("navigation")), "registered")
            check(not service.active("app-exited", "navigation"), "the crash before is over")
            check(service.status()[0] == 0, "healthy again")
            app.kill()
            app.wait()
            check(wait_for(lambda: service.active("app-exited", "navigation"), 0.5), "a kill is noticed at once")
            code, report = service.status()
            check(code == 2 and report["overall"] == "fault" and report["apps"] == [], report)
            fault = service.fault("app-exited", "navigation")
            check(fault["occurrences"] == round_ and fault["pid"] == app.pid and fault["severity"] == "error", fault)
        app = simulate(service, "navigation", "run:0.2,exit")   # ends by itself, but forgets to unregister
        check(app.wait(5) == 0 and wait_for(lambda: service.active("app-exited", "navigation")), "forgot to unregister")
        for _ in range(2):                                      # orderly ends are no faults, however many
            check(simulate(service, "navigation", "run:0.2,close").wait(5) == 0, "orderly end")
        code, report = service.status()
        check(code == 0 and report["apps_closed"] == 2 and report["apps_exited"] == 3, report)


def test_terminated():
    with Service() as service:
        app = simulate(service, "camera", "run:60,close")
        check(wait_for(lambda: service.app("camera")), "registered")
        app.terminate()
        check(app.wait(3) == 0 and service.status()[0] == 0, "SIGTERM is an orderly end for a program that handles it")
        app = RawApp(service, name=b"parent")
        app.beat()
        app.write(88, 1)                                  # unregistered; a child made with fork() holds the connection
        time.sleep(0.6)
        code, report = service.status()
        check(code == 0 and report["apps"] == [] and report["faults"] == [] and report["apps_closed"] == 2, report)
        app.close()


def test_hang():
    with Service() as service:
        app = simulate(service, "control", "run:0.5,hang:1.5,run:1.5,close")
        # Every query makes the service look at the heartbeats. It must also do so when nobody asks.
        check(wait_for(lambda: service.lines("fault raised: heartbeat-stopped source=control"), 1.5), "noticed by itself")
        code, report = service.status()
        check(code == 2 and report["stopped_apps"] == 1 and service.app("control")["condition"] == "stopped", report)
        check(wait_for(lambda: not service.active("heartbeat-stopped", "control")), "the end of the hang is reported")
        check(app.wait(5) == 0, "end of the application")
        code, report = service.status()
        check(code == 0 and 25 <= report["missed_heartbeats"] <= 33, f"30 missed: {report['missed_heartbeats']}")
        check(len(service.lines("fault raised: heartbeat-stopped source=control")) == 1, service.log())
        check(len(service.lines("fault ended: heartbeat-stopped source=control")) == 1, service.log())


def test_sampling():
    # A query also samples. Wait for the automatic timer alone to notice this 700 ms beat gap.
    with Service(FAST.replace("=50", "=250")) as service:
        app = simulate(service, "deadline", "run:0.1,hang:0.6,run:1.1,close", period=100, missed=2)
        check(app.wait(5) == 0, "client finished")
        check(len(service.lines("fault raised: heartbeat-stopped source=deadline")) == 1, service.log())
        check(service.status()[0] == 0, "client recovered")


def test_hang_then_exit():
    with Service() as service:
        app = simulate(service, "control", "run:0.3,hang:60,close")
        check(wait_for(lambda: service.active("heartbeat-stopped", "control")), "the hang is reported")
        app.kill()
        app.wait()
        check(wait_for(lambda: service.active("app-exited", "control")), "the kill is reported")
        check(not service.active("heartbeat-stopped", "control"), "the hang is over")
        app = simulate(service, "control", "run:60,close")
        check(wait_for(lambda: service.status()[0] == 0), "healthy as soon as it is back")
        app.terminate()
        app.wait()


def test_same_name():
    with Service() as service:
        good = simulate(service, "worker", "run:60,close")
        bad = simulate(service, "worker", "run:0.3,hang:60,close")
        check(wait_for(lambda: service.active("heartbeat-stopped", "worker")), "the good one does not hide the bad one")
        time.sleep(0.5)
        check(service.fault("heartbeat-stopped", "worker")["pid"] == bad.pid, "which of the two")
        conditions = {app["pid"]: app["condition"] for app in service.report()["apps"]}
        check(conditions == {good.pid: "ok", bad.pid: "stopped"}, conditions)
        for app in (good, bad):
            app.terminate()
            app.wait()


def test_reported():
    with Service() as service:
        app = simulate(service, "sensor", "run:0.3,bits:60,close")
        check(wait_for(lambda: service.active("app-fault-bits", "sensor")), "fault bits")
        code, report = service.status()
        check(code == 1 and report["overall"] == "degraded" and service.app("sensor")["fault_bits"] == 5, report)
        check(service.fault("app-fault-bits", "sensor")["detail"] == 5, "which bits")
        app.terminate()
        app.wait()
        for step, kind, code in (("degraded", "app-degraded", 1), ("failed", "app-failed", 2)):
            app = simulate(service, "sensor", f"run:0.2,{step}:60,close")
            check(wait_for(lambda: service.active(kind, "sensor")), kind)
            check(service.status()[0] == code, step)
            app.terminate()
            app.wait()
        app = simulate(service, "sensor", "run:0.2,stall:60,close", "--progress-ms", "300")
        check(wait_for(lambda: service.active("progress-stalled", "sensor")), "no progress")
        app.terminate()
        app.wait()
        app = simulate(service, "sensor", "hang:60,close", "--startup-ms", "300")
        check(wait_for(lambda: service.active("startup-timeout", "sensor")), "no first heartbeat")
        app.terminate()
        app.wait()
        raw = RawApp(service, name=b"stranger")
        raw.write(80, 12345)   # a state that the library does not let through
        check(wait_for(lambda: service.active("app-failed", "stranger")), "a state that does not exist")
        raw.close()
        check(service.status()[0] == 0, service.log())


# ---- the service is held up, restarted, or there twice --------------------------------------------------------------

def test_held_up():
    with Service() as service:
        good = simulate(service, "good", "run:60,close")
        bad = simulate(service, "bad", "run:0.6,hang:60,close")
        check(wait_for(lambda: len(service.report()["apps"]) == 2), "registered")
        service.process.send_signal(signal.SIGSTOP)
        start = time.monotonic()
        done = subprocess.run([HEALTHCTL, "status", "--socket", service.path], env=ENV, capture_output=True, timeout=10)
        waited = time.monotonic() - start
        check(done.returncode == 3 and b"does not answer" in done.stderr and 1.9 < waited < 3, f"{done} {waited}")
        start = time.monotonic()
        late = simulate(service, "late", "run:60,close")   # starts while the service does not answer
        time.sleep(1)
        service.process.send_signal(signal.SIGCONT)
        check(wait_for(lambda: service.app("late")), "registered later")
        time.sleep(0.5)
        check(service.lines("source=good") == [], "an application that kept beating is not accused")
        check(service.active("heartbeat-stopped", "bad"), "one that stopped is")
        for app in (good, bad, late):
            app.terminate()
            app.wait()


def test_order():
    """epoll reports what happened while the service was held up in any order. Here a new connection or the timer always
    comes first, and the end of an application, which was earlier, last."""
    slow = FAST.replace("=50", "=1000")                   # so that the timer stays out of it
    with Service(slow) as service:                        # a crash, and the application is started again
        old = RawApp(service, name=b"navigation")
        with service.held_up():
            silent = connect(service)
            old.close(clean=False)
            new = RawApp(service, name=b"navigation", wait=False)
        check(new.receive() == 0, "registered again")
        code, report = service.status()
        fault = service.fault("app-exited", "navigation")
        check(code == 0 and fault["occurrences"] == 1 and not fault["active"], f"the crash is noticed, and over: {fault}")
        check(len(report["apps"]) == 1 and report["apps_exited"] == 1, "the new one is not taken for the old one")
        silent.close()
        new.close()
    with Service() as service:                            # an orderly end
        app = RawApp(service, name=b"done", period=200)
        app.beat()
        check(wait_for(lambda: service.app("done")["heartbeats"] == 1), "a heartbeat")
        with service.held_up():
            time.sleep(0.1)
            app.close()
            time.sleep(0.8)
        check(service.status()[0] == 0 and service.report()["faults"] == [], f"no fault: {service.log()}")
    with Service(slow) as service:                        # all places are taken until one application ends
        apps = [RawApp(service, name=b"app-%d" % i, period=60000) for i in range(64)]
        with service.held_up():
            silent = connect(service)
            apps[7].close(clean=False)
            new = RawApp(service, name=b"new", wait=False)
        check(new.receive() == 0, "a place that is free")
        with service.held_up():
            another = connect(service)
            apps[9].close(clean=False)
            question = connect(service)
            question.send(header(QUERY, 16))
        count = struct.unpack("<I", question.recv(100000)[40:44])[0]
        check(count == 63, f"{count} applications in the report, one of 64 had ended before the question")
    with Service(slow) as service:                        # an end that comes alone is noticed at once, not at the next look
        for name in ("one", "two", "three"):              # at most two of the three can happen to meet the timer
            RawApp(service, name=name.encode()).close(clean=False)
            check(wait_for(lambda: service.lines(f"app-exited source={name} "), 0.45), f"{name} is noticed at once")


def test_restart():
    listener = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    path = os.path.join(WORK, "systemd.sock")
    listener.bind(path)
    listener.listen(64)
    first = Service(listener=listener, path=path)
    check(not os.path.exists(os.path.join(first.folder, "sock")), "uses the socket that it is given")
    app = simulate(first, "navigation", "run:60,close")
    check(wait_for(lambda: first.app("navigation")), "registered")
    time.sleep(1.2)
    check(first.stop() == 0, "SIGTERM is an orderly end")
    check(first.lines("fault") == [] and first.lines("unregistered") == [], first.log())
    check(os.path.exists(path), "the socket belongs to systemd")
    early = simulate(first, "early", "run:60,close")   # connects while no service runs
    time.sleep(0.3)
    with Service(listener=listener, path=path) as second:
        check(wait_for(lambda: len(second.report()["apps"]) == 2, 1), "both are there, one of them again")
        time.sleep(0.5)
        code, report = second.status()
        check(code == 0 and report["faults"] == [] and report["missed_heartbeats"] == 0, report)
        check(second.app("navigation")["heartbeats"] > 25, "goes on counting")
        second.stop(signal.SIGKILL)
        time.sleep(0.2)
        with Service(listener=listener, path=path) as third:
            check(wait_for(lambda: len(third.report()["apps"]) == 2, 2), "after a crash of the service as well")
            for one in (app, early):
                one.terminate()
                check(one.wait(3) == 0, "end of the application")
            check(third.status()[0] == 0 and third.report()["apps_closed"] == 2, third.log())
    listener.close()


def test_two_instances():
    with Service() as service:
        app = simulate(service, "navigation", "run:60,close")
        check(wait_for(lambda: service.app("navigation")), "registered")
        second = Service(path=service.path, wait=False)
        check(second.process.wait(3) == 1 and second.lines("another instance"), second.log())
        check(service.app("navigation") is not None and service.status()[0] == 0, "the first one is not disturbed")
        app.terminate()
        app.wait()
        service.stop(signal.SIGKILL)
        check(os.path.exists(service.path), "left behind")
        with Service(path=service.path) as again:
            check(again.status()[0] == 0, "a socket that was left behind is replaced")
            check(os.stat(again.path).st_mode & 0o777 == 0o666, "every user may connect")
            check(again.stop() == 0 and not os.path.exists(again.path), "removes its own socket")
    note = os.path.join(WORK, "note")
    with open(note, "w") as file:
        file.write("not a socket")
    wrong = Service(path=note, wait=False)
    check(wrong.process.wait(3) == 1 and open(note).read() == "not a socket", "never removes a file")


# ---- programs that do not keep to the protocol ----------------------------------------------------------------------

def test_strange_connections():
    with Service() as service:
        app = simulate(service, "good", "run:60,close")
        check(wait_for(lambda: service.app("good")), "registered")
        files = service.files()
        for _ in range(100):
            connect(service).close()                      # says nothing at all
        messages = [b"", b"x", b"x" * 15, b"x" * 16, b"x" * 160, b"x" * 100000, header(99, 16), header(QUERY, 17) + b"x",
                    header(QUERY, 16)[:12], header(REPLY, 32) + bytes(16), registration()[:100], registration() + b"x",
                    header(QUERY, 16, magic=1), header(REPORT, 16)]
        for message in messages:
            with connect(service) as sock:
                sock.send(message)
                try:
                    answer = sock.recv(100000)
                except ConnectionResetError:              # closed without reading the rest
                    answer = b""
                check(answer == b"", f"{message[:20]!r}: {answer[:40]!r}")
        with connect(service) as sock:                    # another version of the protocol gets an answer
            sock.send(header(QUERY, 16, version=1))
            answer = sock.recv(100)
            check(struct.unpack("<IHHIIi", answer[:20]) == (MAGIC, VERSION, REPLY, 32, 0, -EPROTO), answer)
        idle = [connect(service) for _ in range(40)]      # more than may wait at once
        start = time.monotonic()
        check(service.status()[0] == 0 or wait_for(lambda: service.status()[0] == 0, 4), "others are served all the same")
        check(time.monotonic() - start < 4, "in reasonable time")
        before = service.cpu_seconds()
        time.sleep(1)
        used = service.cpu_seconds() - before
        check(used < 0.05, f"{used} s of CPU time in one second")
        for sock in idle:
            check(sock.recv(10) == b"", "a connection that says nothing is closed")
            sock.close()
        check(service.files() == files, f"{service.files()} descriptors, {files} before")
        with connect(service) as sock:                    # a registered application that keeps sending
            socket.send_fds(sock, [registration(name=b"noisy")], [make_block()])
            check(sock.recv(100)[16:20] == bytes(4), "registered")
            sock.setblocking(False)
            try:
                for _ in range(10000):
                    sock.send(b"x" * 100)
            except BlockingIOError:
                pass
            before = service.cpu_seconds()
            time.sleep(1)
            used = service.cpu_seconds() - before
            check(used < 0.05, f"{used} s of CPU time in one second")
            check(service.app("noisy") is not None, "it stays registered")
        check(wait_for(lambda: service.active("app-exited", "noisy")), "its end is noticed all the same")
        check(service.app("good")["condition"] == "ok" and service.lines("source=good") == [], "nobody else suffers")
        app.terminate()
        app.wait()


def test_blocks():
    with Service() as service:
        files = service.files()
        pipe = os.pipe()
        plain = os.open(os.path.join(WORK, "plain"), os.O_RDWR | os.O_CREAT)
        os.ftruncate(plain, 256)
        cases = {"nothing": [], "a pipe": [pipe[0]], "an ordinary file": [plain], "no seals": [make_block(seals=0)],
                 "may shrink": [make_block(seals=SEAL | GROW)], "too short": [make_block(size=128)],
                 "empty": [make_block(size=0)], "too long": [make_block(size=4096)], "other magic": [make_block(magic=1)],
                 "other version": [make_block(version=3)], "other size inside": [make_block(said=128)]}
        for name, given in cases.items():
            app = RawApp(service, files=given)
            check(app.status == -EINVAL, f"{name}: {app.status}")
            app.close()
            check(service.process.poll() is None, f"{name}: the service is gone")
        two = RawApp(service, files=[make_block(), pipe[0]], name=b"two")
        check(two.status == 0, "a second descriptor does no harm")
        two.close()
        good = RawApp(service, name=b"good")
        check(good.status == 0, "a good block is accepted")
        try:
            os.ftruncate(good.memfd, 0)                   # reading behind the end would kill the service
            check(False, "a registered block can be shortened")
        except PermissionError:
            pass
        os.ftruncate(cases["no seals"][0], 0)
        time.sleep(0.2)
        good.write(88, 1)
        good.close()
        check(wait_for(lambda: service.report()["apps"] == []), "gone")
        check(service.files() == files, f"{service.files()} descriptors, {files} before")


def test_wrong_registrations():
    with Service() as service:
        for values in ({"period": 0}, {"period": 60001}, {"missed": 0}, {"missed": 101}, {"startup": 99},
                       {"startup": 3600001}, {"progress": 3600001}, {"name": b""}):
            app = RawApp(service, **values)
            check(app.status == -EINVAL, f"{values}: {app.status}")
            app.close()
        for values in ({"period": 1, "missed": 1, "startup": 100}, {"period": 60000, "missed": 100, "startup": 3600000},
                       {"progress": 3600000}):
            app = RawApp(service, **values)
            check(app.status == 0, f"{values}: {app.status}")
            app.close()
        check(service.report()["faults"] == [], service.log())


def test_names():
    names = {b"plain": "plain", "导航-1".encode(): "导航-1", b'quote"back\\slash': 'quote"back\\slash',
             b"line\nbreak\x1b[31m": "line?break?[31m", b"\xff\xfe\x80": "???", b"cut\xe5\xaf": "cut??",
             b"\xc2\x85": "??", b"half\xed\xa0\x80": "half???", b"\xf0\x9f\x9a\x81": "\U0001F681", b"x" * 64: "x" * 63,
             "长".encode() * 21 + b"\xe9": "长" * 21}
    with Service() as service:
        apps = [RawApp(service, name=name, version=b"\x07v") for name in names]
        report = service.report()
        check([app["name"] for app in report["apps"]] == list(names.values()), [app["name"] for app in report["apps"]])
        check(all(app["version"] == "?v" for app in report["apps"]), "versions as well")
        text = subprocess.run([HEALTHCTL, "--socket", service.path], env=ENV, capture_output=True, check=True).stdout
        for output in (service.log(), text.decode()):
            check(re.search(r"[\x00-\x09\x0b-\x1f\x7f-\x9f]", output) is None, "no control characters")
        for app in apps:
            app.close(clean=False)
        check(wait_for(lambda: service.report()["active_faults"] == len(names)), "a fault for each")


def test_places():
    with Service() as service:
        apps = [RawApp(service, name=b"app-%d" % i, period=200) for i in range(64)]
        stop = threading.Event()

        def beat():
            while not stop.wait(0.1):
                for app in apps:
                    app.beat()
        beating = threading.Thread(target=beat)
        beating.start()
        extra = RawApp(service, name=b"extra")
        check(all(app.status == 0 for app in apps) and extra.status == -ENOSPC, extra.status)
        extra.close()
        before = service.cpu_seconds()
        time.sleep(1.5)
        used = service.cpu_seconds() - before
        code, report = service.status()
        check(code == 0 and len(report["apps"]) == 64, report["overall"])
        check(used < 0.06, f"{used} s of CPU time in 1.5 s for 64 applications")
        stop.set()
        beating.join()
        apps.pop(20).close()
        again = RawApp(service, name=b"extra")
        check(again.status == 0, "a place that became free")
        apps.append(again)
        for app in apps:
            app.close(clean=False)
        check(wait_for(lambda: service.report()["active_faults"] == 64), "64 crashes at once")
        size = service.resident_kib()
        refused = 0
        for i in range(1500):
            app = RawApp(service, name=b"job-%d" % i)
            refused += app.status != 0
            app.close(clean=False)
        check(refused == 0, f"{refused} refused although nobody else is there")
        check(wait_for(lambda: service.report()["apps_exited"] == 1564), "all of them were noticed")
        report = service.report()
        check(len(report["faults"]) == 256, len(report["faults"]))
        if "RK1_HEALTH_SANITIZER" not in os.environ:      # sanitizers keep freed memory
            check(service.resident_kib() < size + 300 and size < 8192, f"{size} KiB, now {service.resident_kib()} KiB")


# ---- the board, settings and output ---------------------------------------------------------------------------------

def test_board():
    root = os.path.join(WORK, "root")

    def write(path, text):
        path = os.path.join(root, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + ".new", "w") as file:
            file.write(text)
        os.rename(path + ".new", path)
    write("sys/class/thermal/thermal_zone0/temp", "90000\n")
    write("sys/class/net/eth0/carrier", "1\n")
    write("sys/class/net/eth0/carrier_down_count", "4\n")
    with Service("temperature_limit_c=80\ndata_path=\nlinks=eth0\nwrong=1\n", root=root) as board, \
            Service("data_path=/dev/shm\ndata_min_free_mib=100000000\n") as disk:
        check(len(board.lines("(ignored)")) == 1 and "wrong=1" in board.lines("(ignored)")[0], board.log())
        report = board.report()
        check(report["system"]["temperature_millicelsius"] == 90000 and report["system"]["links_watched"] == 1, report)
        check(report["service"]["sample_interval_ms"] == 250 and report["system"]["data_state"] == "not-watched", report)
        check(disk.report()["system"]["data_state"] == "ok" and disk.report()["system"]["data_total_bytes"] > 0, "storage")
        check(wait_for(lambda: board.active("temperature-high", "temperature"), 5), "too hot")
        check(board.status()[0] == 1, "a warning")
        check(wait_for(lambda: disk.active("data-low-space", "/dev/shm"), 5), "little space")
        write("sys/class/thermal/thermal_zone0/temp", "-3000\n")
        write("sys/class/net/eth0/carrier", "0\n")
        write("sys/class/net/eth0/carrier_down_count", "5\n")
        check(wait_for(lambda: board.active("link-down", "eth0"), 3), "the link is down")
        check(wait_for(lambda: not board.active("temperature-high", "temperature"), 3), "cool again")
        check(board.status()[0] == 2 and board.report()["system"]["temperature_millicelsius"] == -3000, "an error")
        write("sys/class/net/eth0/carrier", "1\n")
        check(wait_for(lambda: board.status()[0] == 0, 6), "the link is back")
        check(disk.report()["system"]["cpu_permille"] > 0 or disk.report()["system"]["memory_used_permille"] > 0, "load")


def test_settings():
    good, bad = os.path.join(WORK, "good.conf"), os.path.join(WORK, "bad.conf")
    with open(good, "w") as file:
        file.write("links = eth0,can0\r\ntemperature_limit_c = 70\r\n")
    with open(bad, "w") as file:
        file.write("sample_interval_ms=5\nlinks=eth1\n")
    done = subprocess.run([HEALTHD, "--check-config", good], capture_output=True, text=True)
    check(done.returncode == 0 and "links=eth0,can0\n" in done.stdout and "temperature_limit_c=70\n" in done.stdout, done)
    done = subprocess.run([HEALTHD, "--check-config", bad], capture_output=True, text=True)
    check(done.returncode == 1 and "bad.conf:1: value not allowed" in done.stderr and "links=eth1\n" in done.stdout, done)
    shipped = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "packaging", "uav-health.conf")
    if os.path.exists(shipped):
        done = subprocess.run([HEALTHD, "--check-config", shipped], capture_output=True, text=True)
        check(done.returncode == 0 and done.stdout == "sample_interval_ms=250\ntemperature_limit_c=85\ndata_path=/data\n"
              "data_min_free_mib=1024\nlinks=\n", done)
    for arguments in (["--nonsense", "x"], ["--config"], ["x"]):
        check(subprocess.run([HEALTHD, *arguments], capture_output=True).returncode == 2, arguments)
    check(subprocess.run([HEALTHD, "--help"], capture_output=True).returncode == 0, "help")


def test_output():
    with Service() as service:
        for arguments in (["nonsense"], ["status", "--plan", "run:1"], ["--socket"], ["simulate", "--plan", "run"],
                          ["simulate", "--plan", "close,run:1"], ["simulate", "--plan", "jump:1"], ["simulate", "--json"],
                          ["simulate", "--period-ms", "0"], ["simulate", "--period-ms", "x"], ["simulate", "--app", ""]):
            done = subprocess.run([HEALTHCTL, *arguments], env=ENV, capture_output=True, text=True)
            check(done.returncode == 64 and done.stderr.startswith("usage:"), f"{arguments}: {done}")
        done = subprocess.run([HEALTHCTL, "--help"], env=ENV, capture_output=True, text=True)
        check(done.returncode == 0 and done.stdout.startswith("usage:"), "help")
        app = simulate(service, "导航", "run:0.3,hang:60,close")
        check(wait_for(lambda: service.active("heartbeat-stopped", "导航")), "hangs")
        done = subprocess.run([HEALTHCTL], env={**ENV, "RK1_UAV_HEALTH_SOCKET": service.path}, capture_output=True, text=True)
        check(done.returncode == 2 and done.stdout.startswith("RK1 health: FAULT, 1 active fault ("), done.stdout)
        check(re.search(r"^  导航 +\d+  stopped .* ago +50 ms ", done.stdout, re.M), done.stdout)
        check(re.search(r"^  heartbeat-stopped +导航 .* ACTIVE$", done.stdout, re.M), done.stdout)
        app.kill()
        app.wait()
        done = subprocess.run([HEALTHCTL, "--socket", os.path.join(WORK, "none")], env=ENV, capture_output=True, text=True)
        check(done.returncode == 3 and "No such file" in done.stderr and done.stdout == "", done)


def test_journal():
    """The journal gets the priority in front of each line, everybody else gets the name of the program."""
    path = os.path.join(WORK, "journal")
    for named in (True, False):
        with open(path, "wb") as log:
            info = os.fstat(log.fileno())
            stream = f"{info.st_dev}:{info.st_ino if named else info.st_ino + 1}"
            sock = os.path.join(WORK, "journal.sock")
            process = subprocess.Popen([HEALTHD, "--socket", sock], stderr=log, env={**ENV, "JOURNAL_STREAM": stream})
            check(wait_for(lambda: os.path.exists(sock)), "started")
            process.terminate()
            process.wait()
        first = open(path).readline()
        check(first.startswith("<6>version " if named else "rk1-uav-healthd: version "), first)


def run(name, function):
    result.checks, result.failures, start = 0, [], time.monotonic()
    try:
        function()
    except Exception as error:   # a broken service may break anything here
        check(False, f"{type(error).__name__}: {error}")
    print("\n".join([*result.failures, f"{name:22} {'FAILED' if result.failures else 'ok'} "
                                       f"({time.monotonic() - start:.1f} s)"]), flush=True)
    return result.checks, len(result.failures)


def main():
    tests = {name[5:].replace("_", "-"): function for name, function in globals().items() if name.startswith("test_")}
    chosen = sys.argv[2:] or list(tests)
    # Service() hands descriptor 3 to the service as systemd does. It has to be open whenever a program is started, but
    # the cases run in threads and open and close files all the time: keep one that nobody else gets.
    try:
        os.fstat(3)
    except OSError:
        os.dup2(os.open(os.devnull, os.O_RDONLY), 3)
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        results = list(pool.map(lambda name: run(name, tests[name]), chosen))
    subprocess.run(["rm", "-rf", WORK], check=True)
    failures = sum(failed for _, failed in results)
    print(f"{sum(count for count, _ in results)} checks, {failures} unexpected")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
