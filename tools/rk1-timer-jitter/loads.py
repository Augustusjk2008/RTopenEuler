"""Local workload processes. Counters advance only when an operation completes."""
import hashlib
import os
from pathlib import Path
import re
import signal
import select
import socket
import termios
import threading
import time

UNITS = {"cpu": "MiB 哈希", "memory": "MiB 复制", "disk": "次同步写及回读",
         "sched": "次线程往返", "udp": "个本机 UDP 包", "uart": "字节校验回环"}


def watched(source):
    if source.startswith("disk:"):
        _, device, column = source.split(":")
        idx = {"read_sectors": 2, "write_sectors": 6}[column]
        value = Path("/sys/class/block", device, "stat").read_text().split()[idx]
    elif source.startswith("uart:"):
        _, tty, which = source.split(":")
        port = re.fullmatch(r"ttyS(\d+)", tty)
        if not port or which not in ("tx", "rx"):
            raise ValueError("watch uses uart:ttyS1:rx or uart:ttyS1:tx")
        rows = Path("/proc/tty/driver/serial").read_text().splitlines()
        row = next((r for r in rows if r.split(":", 1)[0].strip() == port[1]), "")
        match = re.search(r"\b" + which + r":(\d+)", row)
        if not match:
            raise ValueError(f"missing serial counter {source}")
        value = match[1]
    else:
        if not os.path.isabs(source):
            raise ValueError(f"expected absolute counter path: {source}")
        value = Path(source).read_text().strip()
    n = int(value)
    if n < 0:
        raise ValueError(f"negative counter: {source}")
    return n


def active_ns(start, end, epoch, on_ms, off_ms):
    """Integral of the common square-wave load envelope."""
    period = (on_ms + off_ms) * 1000000
    on = on_ms * 1000000

    def integral(t):
        cycles, phase = divmod(max(0, t - epoch), period)
        return cycles * on + min(phase, on)
    return integral(end) - integral(start)


def make_step(kind, opt, scratch, resources, stop):
    if kind == "cpu":
        block = b"j" * (1 << 20)

        def compute():
            hashlib.sha256(block).digest()
            return 1
        return compute
    if kind == "memory":
        size = opt["memory_mib"] << 20
        a = bytearray(b"M") * size
        b = bytearray(b"N") * size

        def copy():
            nonlocal a, b
            b[:] = a
            a, b = b, a
            return opt["memory_mib"]
        return copy
    if kind == "disk":
        size = opt["io_kib"] * 1024
        slots = (opt["io_mib"] << 20) // size
        fd = os.open(scratch, os.O_CREAT | os.O_EXCL | os.O_RDWR, 0o600)
        resources.append(lambda: os.close(fd))
        body = b"D" * (size - 8)
        index = 0

        def io():
            nonlocal index
            data = index.to_bytes(8, "little") + body
            offset = (index % slots) * size
            if os.pwrite(fd, data, offset) != size:
                raise OSError("short test file write")
            os.fdatasync(fd)
            if os.pread(fd, size, offset) != data:
                raise OSError("test file readback mismatch")
            index += 1
            return 1
        return io
    if kind == "udp":
        receiver = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        resources.extend([receiver.close, sender.close])
        receiver.settimeout(2)
        receiver.bind(("127.0.0.1", 0))
        sender.connect(receiver.getsockname())
        packet = b"U" * opt["udp_bytes"]

        def packet_io():
            sender.send(packet)
            if receiver.recv(len(packet)) != packet:
                raise OSError("loopback UDP mismatch")
            return 1
        return packet_io
    if kind == "uart":
        speed = getattr(termios, "B" + str(opt["baud"]), None)
        if speed is None:
            raise ValueError("unsupported UART baud rate")
        fd = os.open(opt["uart_device"], os.O_RDWR | os.O_NONBLOCK | os.O_NOCTTY)
        resources.append(lambda: os.close(fd))
        original = termios.tcgetattr(fd)
        resources.append(lambda: termios.tcsetattr(fd, termios.TCSANOW, original))
        attrs = termios.tcgetattr(fd)
        attrs[:6] = [0, 0, termios.CS8 | termios.CLOCAL | termios.CREAD, 0, speed, speed]
        attrs[6][termios.VMIN] = attrs[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
        termios.tcflush(fd, termios.TCIOFLUSH)
        pattern = bytes(range(256)) * (1 + opt["uart_bytes"] // 256)
        sequence = 0

        def uart_loop():
            nonlocal sequence
            payload = (sequence.to_bytes(8, "little") + pattern)[:opt["uart_bytes"]]
            sent, received = 0, bytearray()
            deadline = time.monotonic() + 2 + 12 * len(payload) / opt["baud"]
            while len(received) < len(payload):
                if stop.is_set():
                    return 0
                if time.monotonic() > deadline:
                    raise TimeoutError("UART loopback timed out")
                rd, wr, _ = select.select([fd], [fd] if sent < len(payload) else [], [], 0.05)
                if wr:
                    sent += os.write(fd, payload[sent:])
                if rd:
                    received.extend(os.read(fd, len(payload) - len(received)))
            if received != payload:
                raise OSError("UART loopback payload mismatch")
            sequence += 1
            return len(payload)
        return uart_loop
    a, b = socket.socketpair()
    resources.extend([a.close, b.close])
    a.settimeout(3)

    def echo():
        try:
            while b.recv(1):
                b.sendall(b"x")
        except OSError:
            pass
    threading.Thread(target=echo, daemon=True).start()

    def handoff():
        a.sendall(b"x")
        if a.recv(1) != b"x":
            raise OSError("scheduler ping-pong closed")
        return 1
    return handoff


def worker(kind, cpu, opt, burst, scratch, ready, epoch, stop, counter, errfile):
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, signal.SIG_DFL)
    resources = []
    try:
        os.sched_setaffinity(0, {cpu})
        os.sched_setscheduler(0, os.SCHED_OTHER, os.sched_param(0))
        step = make_step(kind, opt, scratch, resources, stop)
        ready.set()
        while not epoch.value and not stop.wait(0.01):
            pass
        # Duty is applied per 50 ms slice; burst envelopes are shared across workers.
        while not stop.is_set():
            now = time.monotonic_ns()
            origin = epoch.value
            if now < origin:
                stop.wait(min((origin - now) / 1e9, 0.05))
                continue
            limit = now + 50000000
            if burst:
                cycle = (opt["on_ms"] + opt["off_ms"]) * 1000000
                phase = (now - origin) % cycle
                left = opt["on_ms"] * 1000000 - phase
                if left <= 0:
                    stop.wait(min((cycle - phase) / 1e9, 0.05))
                    continue
                limit = min(limit, now + left)
            active = (limit - now) * (opt["cpu_pct"] if kind == "cpu" else 100) // 100
            count = 0
            while time.monotonic_ns() < now + active:
                count += step()
            with counter.get_lock():
                counter.value += count
            if kind == "cpu" and opt["cpu_pct"] < 100:
                stop.wait(max(0, (limit - time.monotonic_ns()) / 1e9))
    except BaseException as exc:
        Path(errfile).write_text(f"{type(exc).__name__}: {exc}\n")
        raise
    finally:
        for close in reversed(resources):
            close()
