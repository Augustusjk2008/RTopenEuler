#!/usr/bin/env python3
"""Exercise passwd + PAM login on an ephemeral copy; never print credentials."""
import crypt
import os
from pathlib import Path
import pty
import secrets
import select
import subprocess
import time

root = Path("/tmp/rk1-enrollment")
subprocess.run(["cp", "-a", "/work/light.stage", str(root)], check=True)
for name in ("null", "urandom", "random", "zero", "tty"):
    node = root / "dev" / name
    node.touch()
    subprocess.run(["mount", "--bind", "/dev/" + name, str(node)], check=True)
(root / "dev/pts").mkdir(exist_ok=True)
subprocess.run(["mount", "--bind", "/dev/pts", str(root / "dev/pts")], check=True)
subprocess.run(["mount", "--bind", "/proc", str(root / "proc")], check=True)
password = secrets.token_urlsafe(28) + "Aa3!"
def interact(command, script):
    pid, fd = pty.fork()
    if pid == 0:
        os.execvp("chroot", ["chroot", str(root), *command])
    try:
        stream = b""
        for prompt, reply in script:
            end = time.monotonic() + 15
            while prompt.lower() not in stream.lower():
                if time.monotonic() >= end:
                    raise RuntimeError("expected prompt did not appear: " + repr(prompt))
                if select.select([fd], [], [], 0.25)[0]:
                    try:
                        stream += os.read(fd, 4096)
                    except OSError as err:
                        state = os.waitid(os.P_PID, pid, os.WEXITED | os.WNOHANG | os.WNOWAIT)
                        if state is None:
                            time.sleep(0.05)
                            continue
                        raise RuntimeError(f"target ended ({state.si_status}) before {prompt!r}") from err
            stream = stream[stream.lower().index(prompt.lower()) + len(prompt):]
            if reply is not None:
                os.write(fd, reply.encode() + b"\n")
    finally:
        os.close(fd)
        os.waitpid(pid, 0)

def shadow():
    return next(line.split(":")[1] for line in (root / "etc/shadow").read_text().splitlines()
                if line.startswith("root:"))
assert shadow().startswith(("!", "*"))
interact(["/usr/bin/passwd", "root"], [(b"new password:", password), (b"new password:", password),
                                      (b"success", None)])
encoded = shadow()
assert not encoded.startswith(("!", "*")) and crypt.crypt(password, encoded) == encoded
# A PTY substitutes for the physical UART. Avoid logging shell output or password material.
interact(["/bin/login", "root"], [(b"password:", password), (b"#", "printf 'RK1-%s-OK\\n' IMLOGIN"),
                                 (b"RK1-IMLOGIN-OK", None)])
print("PASS locked release account, interactive target passwd, PAM /bin/login on disposable PTY")
