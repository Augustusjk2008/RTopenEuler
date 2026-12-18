#!/usr/bin/env python3
"""End-to-end: RK1 image in QEMU + the desktop server, driven over HTTP exactly as the web page does.

usage: e2e_qemu.py OUT_DIR   (needs the venv with paramiko; takes ~6 minutes under emulation)

During the first run the QEMU monitor takes a card's link down for a few seconds inside a
measurement, as a cable fault would: eth0 during "CPU 计算 · 实时线程" and eth1, the debug port
that carries the SSH connection, during "eMMC 读写 · 实时线程". The runner must record both
(1.5.0) and the report must name the affected cases.
"""
import json
import re
import secrets
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from qemu_vm import RK1VM  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
DESKTOP = Path(__file__).resolve().parents[1] / "desktop"
CHROME = next(Path.home().glob(".cache/ms-playwright/chromium_headless_shell-*/chrome-headless-shell-linux64/chrome-headless-shell"), None)


def http(url, body=None, token=None, timeout=60):
    req = urllib.request.Request(url, data=json.dumps(body).encode() if body is not None else None,
                                 headers={"Content-Type": "application/json", **({"X-RTBench-Token": token} if token else {})})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def shot(url, path, height=2200, live=False):
    """Screenshot with headless Chromium. Pages holding an SSE stream never go idle: use a wall-clock stop."""
    if not CHROME:
        return
    timing = ["--timeout=9000"] if live else ["--virtual-time-budget=6000"]
    try:
        subprocess.run([str(CHROME), "--no-sandbox", "--hide-scrollbars", f"--window-size=1440,{height}", *timing,
                        f"--screenshot={path}", url], capture_output=True, timeout=90)
    except subprocess.TimeoutExpired:
        print("screenshot timed out:", url, flush=True)


def main():
    out = Path(sys.argv[1]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    password = secrets.token_urlsafe(12) + "Aa3!"
    # e2e_qemu.py OUT [IMAGE INITRD|- ROOTFS]; the default is the 20261207-1327 release (with initrd).
    kout = ROOT / "tmp/rk1-20261207-1327/kernel-build/out"
    image, initrd, rootfs = (sys.argv[2:5] if len(sys.argv) >= 5 else
                             (kout / "arch/arm64/boot/Image", ROOT / "tmp/rk1-20261207-1327/rootfs/initrd.img",
                              ROOT / "tmp/rk1-20261207-1327/rootfs/rootfs.img"))
    vm = RK1VM(image, initrd, rootfs, password, log=out / "serial.log")
    t0 = time.time()
    vm.start()
    print(f"guest up in {time.time() - t0:.0f} s; SSH on 127.0.0.1:{vm.port}", flush=True)
    port = 18765
    srv = subprocess.Popen([sys.executable, str(DESKTOP / "rk1_rtbench.py"), "--no-browser", "--port", str(port), "--data", str(out / "data")],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    result = {}
    try:
        line = srv.stdout.readline()
        print("server:", line.strip(), flush=True)
        base = re.search(r"http://[0-9.]+:\d+/", line).group(0)
        page = http(base).decode()
        token = re.search(r'name="rtb-token" content="([^"]+)"', page).group(1)
        ssh = dict(host="127.0.0.1", port=vm.port, username="root", password=password)
        probe = json.loads(http(base + "api/probe", {"ssh": ssh}, token))
        print("probe:", json.dumps(probe, ensure_ascii=False)[:400], flush=True)
        result["probe_ok"] = probe.get("ok")
        bad = json.loads(http(base + "api/probe", {"ssh": dict(ssh, password="wrong")}, token))
        result["bad_password_rejected"] = not bad.get("ok")
        try:
            http(base + "api/start", {"ssh": ssh, "plan": {}}, "not-the-token")
            result["csrf_rejected"] = False
        except urllib.error.HTTPError as e:
            result["csrf_rejected"] = e.code == 403
        plan = dict(scenarios=["idle", "idle-nodeep", "cpu", "disk"], backends=["hard", "soft", "rt"], periods_us=[1000],
                    seconds=4, repeats=1, warmup_s=1, label="QEMU 端到端测试")
        started = json.loads(http(base + "api/start", {"ssh": ssh, "plan": plan}, token))
        print("start:", started, flush=True)
        # follow the SSE stream like the page does
        events = []
        done = threading.Event()

        def follow():
            req = urllib.request.Request(f"{base}api/events?since=0&token={token}")
            with urllib.request.urlopen(req, timeout=1800) as r:
                for raw in r:
                    raw = raw.decode().strip()
                    if raw.startswith("data: "):
                        ev = json.loads(raw[6:])
                        events.append(ev)
                        if ev["type"] in ("stage", "log") or ev["type"].startswith("board_case"):
                            msg = ev.get("msg") or ev.get("stage") or f"{ev['type']} {ev.get('index')} {ev.get('status', '')}"
                            print("  ev:", ev["type"], str(msg)[:160], flush=True)
                        if ev["type"] == "job" and ev.get("state") in ("done", "failed", "partial"):
                            done.set()
                            return
        th = threading.Thread(target=follow, daemon=True)
        th.start()
        # Link faults: (scenario, backend) -> QEMU netdev. The measurement starts about 3.5 s after
        # case_start (load warm-up 1 s, probe lead 1.4 s, probe warm-up 1 s) and lasts 4 s.
        faults = {("cpu", "rt"): "other", ("disk", "rt"): "dbg"}
        pulled = []

        def pull(netdev):
            time.sleep(4.0)
            vm.set_link(netdev, False)
            pulled.append((netdev, "off", time.time()))
            time.sleep(2.0)
            vm.set_link(netdev, True)
            pulled.append((netdev, "on", time.time()))
        started_faults = set()
        shot_taken = False
        while not done.wait(0.5):
            for e in list(events):
                key = (e.get("scenario"), e.get("backend"))
                if e["type"] == "board_case_start" and key in faults and key not in started_faults:
                    started_faults.add(key)
                    threading.Thread(target=pull, args=(faults[key],), daemon=True).start()
            if not shot_taken and sum(1 for e in events if e["type"] == "board_case_end") >= 3:
                shot(base, str(out / "app-running.png"), live=True)
                shot_taken = True
            if time.time() - t0 > 2400:
                raise RuntimeError("timeout")
        final = [e for e in events if e["type"] == "job"][-1]
        rep = [e for e in events if e["type"] == "report"]
        ticks_ts = [e["ts"] for e in events if e["type"] == "board_tick"]
        done_ts = [e["ts"] for e in events if e["type"] == "board_done"]
        # progress must stream while the board runs, not arrive in one burst at the end
        result["streamed"] = bool(ticks_ts and done_ts and done_ts[0] - ticks_ts[0] > 20)
        pid_logs = [e["msg"] for e in events if e["type"] == "log" and "PID" in e.get("msg", "")]
        result["runner_pid_logged"] = pid_logs[:1]
        result.update(state=final["state"], events=len(events), report=rep[0]["url"] if rep else None,
                      cases_ended=sum(1 for e in events if e["type"] == "board_case_end"),
                      ticks=sum(1 for e in events if e["type"] == "board_tick"),
                      failed_cases=[(e["index"], e["error"]) for e in events if e["type"] == "board_case_end" and e["status"] != "complete"])
        links = [e for e in events if e["type"] == "board_link"]
        result["link_events"] = [(e["ifname"], e["state"], e.get("why"), e.get("control")) for e in links]
        result["links_pulled"] = [(n, st) for n, st, _ in pulled]
        if rep:
            html = http(base + rep[0]["url"].lstrip("/")).decode()
            result["report_bytes"] = len(html)
            m = re.search(r'<script[^>]*id="rtb-data"[^>]*>(.*?)</script>', html, re.S)
            data = json.loads(m.group(1)) if m else {}
            down = {f"{c['scenario']}|{c['backend']}": c.get("link_down") for c in data.get("cases", []) if c.get("link_down")}
            finding = [f for f in data.get("findings", []) if f["title"] == "测试期间网口断开"]
            result["report_link_down"] = down
            result["report_link_finding"] = finding[0]["text"] if finding else None
            ports = {i["name"]: i for i in (data.get("links") or {}).get("interfaces", [])}
            result["links_ok"] = bool(
                set(down) == {"cpu|rt", "disk|rt"} and down["cpu|rt"].get("eth0", 0) > 0 and down["disk|rt"].get("eth1", 0) > 0
                and ports.get("eth1", {}).get("control") and not ports.get("eth0", {}).get("control")
                and finding and "eth1（电脑经此网口连接板子）" in finding[0]["text"]
                and ("eth0", "down", "carrier", False) in result["link_events"] and ("eth1", "down", "carrier", True) in result["link_events"])
            csv = http(base + f"reports/{rep[0]['run']}/summary.csv").decode("utf-8-sig")
            result["csv_rows"] = len(csv.splitlines()) - 1
            z = http(base + f"reports/{rep[0]['run']}/raw.zip")
            result["zip_bytes"] = len(z)
            shot(base, str(out / "app-result.png"), live=True)
            shot(base + rep[0]["url"].lstrip("/"), str(out / "report.png"), 9000)
        # Stop: a long second run is stopped after its first progress tick and must leave a partial report.
        plan2 = dict(scenarios=["idle", "cpu"], backends=["rt"], periods_us=[1000], seconds=40, repeats=1, warmup_s=1, label="停止测试")
        json.loads(http(base + "api/start", {"ssh": ssh, "plan": plan2}, token))
        ev2, stopped = [], False
        req = urllib.request.Request(f"{base}api/events?since=0&token={token}")
        with urllib.request.urlopen(req, timeout=900) as r:
            for raw in r:
                raw = raw.decode().strip()
                if not raw.startswith("data: "):
                    continue
                ev = json.loads(raw[6:])
                ev2.append(ev)
                if ev["type"] == "board_tick" and not stopped:
                    http(base + "api/stop", {}, token)
                    stopped = True
                if ev["type"] == "job" and ev.get("state") in ("done", "failed", "partial"):
                    break
        done2 = [e for e in ev2 if e["type"] == "board_done"]
        result["stop"] = dict(final=ev2[-1].get("state"), board=done2[0]["status"] if done2 else None,
                              report=bool([e for e in ev2 if e["type"] == "report"]))
        result["stop_ok"] = result["stop"] == dict(final="partial", board="interrupted", report=True)
        # Host key changed (board reflashed): refused by default, accepted when the user ticks the box.
        import paramiko
        kh = out / "data" / "known_hosts"
        kh.write_text(f"[127.0.0.1]:{vm.port} ssh-rsa {paramiko.RSAKey.generate(2048).get_base64()}\n")
        refused = json.loads(http(base + "api/probe", {"ssh": ssh}, token))
        accepted = json.loads(http(base + "api/probe", {"ssh": dict(ssh, accept_new_host_key=True)}, token))
        again = json.loads(http(base + "api/probe", {"ssh": ssh}, token))
        result["hostkey"] = dict(refused=not refused.get("ok") and "主机密钥" in refused.get("error", ""),
                                 accepted=bool(accepted.get("ok")), remembered=bool(again.get("ok")))
        st = json.loads(http(base + "api/state"))
        result["history"] = len(st["reports"])
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=30)
        except subprocess.TimeoutExpired:
            srv.kill()
        vm.stop()
    result["kernel_faults"] = vm.kernel_faults()
    result["ok"] = bool(result.get("probe_ok") and result.get("bad_password_rejected") and result.get("csrf_rejected")
                        and result.get("state") == "done" and result.get("report") and not result["kernel_faults"]
                        and not result.get("failed_cases") and result.get("streamed") and result.get("stop_ok", True)
                        and result.get("links_ok")
                        and all(result.get("hostkey", {}).values()))
    (out / "result.json").write_text(json.dumps(result, ensure_ascii=False, indent=1))
    print(json.dumps(result, ensure_ascii=False, indent=1))
    sys.exit(0 if result["ok"] else 1)


if __name__ == "__main__":
    main()
