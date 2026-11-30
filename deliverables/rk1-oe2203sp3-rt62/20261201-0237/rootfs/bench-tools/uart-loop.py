#!/usr/bin/python3
"""Round-trip a fixed pattern on one physically looped-back serial test port."""
import argparse
import binascii
import json
import os
import select
import sys
import termios
import time
import tty

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("device")
parser.add_argument("--baud", type=int, default=115200)
args = parser.parse_args()
if os.path.realpath(args.device) in {"/dev/console", "/dev/ttyS0"}:
    parser.error("use a dedicated loopback port; ttyS0 is the RK1 console")
speed = getattr(termios, "B%d" % args.baud, None)
if speed is None:
    parser.error("unsupported baud")
fd = os.open(args.device, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
old = termios.tcgetattr(fd)
payload = bytes(range(256))
received = bytearray()
try:
    tty.setraw(fd)
    attrs = termios.tcgetattr(fd)
    attrs[2] = (attrs[2] | termios.CLOCAL | termios.CREAD) & ~termios.CRTSCTS
    attrs[4:6] = [speed, speed]
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIOFLUSH)
    sent = 0
    deadline = time.monotonic() + 2 + 12 * len(payload) / args.baud
    while len(received) < len(payload) and time.monotonic() < deadline:
        readable, writable, _ = select.select([fd], [fd] if sent < len(payload) else [], [], max(0, deadline-time.monotonic()))
        if writable:
            sent += os.write(fd, payload[sent:])
        if readable:
            chunk = os.read(fd, len(payload)-len(received))
            if not chunk:
                break
            received.extend(chunk)
finally:
    termios.tcsetattr(fd, termios.TCSANOW, old)
    os.close(fd)
print(json.dumps(dict(device=args.device, baud=args.baud, tx=sent, rx=len(received),
                      tx_crc32="%08x" % binascii.crc32(payload[:sent]),
                      rx_crc32="%08x" % binascii.crc32(received), match=received == payload)))
sys.exit(received != payload)
