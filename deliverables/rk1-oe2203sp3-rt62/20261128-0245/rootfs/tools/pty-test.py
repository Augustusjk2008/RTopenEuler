#!/usr/bin/python3
"""A software-only echo fixture checks timeout, framing configuration and payload verification."""
import os
import pty
import select
import subprocess
import time

master, slave = pty.openpty()
process = subprocess.Popen(["/usr/local/bin/uart-loop.py", os.ttyname(slave)])
deadline = time.monotonic() + 10
try:
    while process.poll() is None and time.monotonic() < deadline:
        if select.select([master], [], [], 0.2)[0]:
            os.write(master, os.read(master, 4096))
    if process.wait(timeout=2):
        raise SystemExit("target PTY test failed")
finally:
    if process.poll() is None:
        process.kill()
        process.wait()
    os.close(master)
    os.close(slave)
