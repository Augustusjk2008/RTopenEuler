"""Local web server: serves the UI, runs jobs, streams progress (SSE) and serves finished reports."""
import io
import json
import mimetypes
import secrets
import threading
import zipfile
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlparse

from . import __version__
from .job import EventBus, Job, JobError, plan_duration_s, probe_board, validate_plan

WEB = Path(__file__).resolve().parents[1] / "web"
TYPES = {".html": "text/html", ".js": "application/javascript", ".css": "text/css", ".json": "application/json",
         ".csv": "text/csv", ".svg": "image/svg+xml", ".png": "image/png", ".md": "text/plain", ".zip": "application/zip"}
BUNDLE = Path(__file__).resolve().parents[1] / "board-bundle"


class App:
    def __init__(self, data_dir):
        self.data_dir = Path(data_dir)
        (self.data_dir / "runs").mkdir(parents=True, exist_ok=True)
        self.token = secrets.token_urlsafe(24)
        self.bus = EventBus()
        self.job = None
        self.lock = threading.Lock()

    def manifest(self):
        try:
            return json.loads((BUNDLE / "manifest.json").read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            return None

    def reports(self):
        out = []
        for d in sorted((self.data_dir / "runs").iterdir(), reverse=True):
            a = d / "analysis.json"
            j = d / "job.json"
            if not d.is_dir():
                continue
            item = dict(id=d.name, report=(d / "report.html").exists())
            try:
                if j.exists():
                    jd = json.loads(j.read_text(encoding="utf-8"))
                    item.update(host=jd.get("ssh", {}).get("host"), label=jd.get("plan", {}).get("label"), created=jd.get("created"))
                if a.exists():
                    ad = json.loads(a.read_text(encoding="utf-8"))
                    item.update(status=ad["meta"].get("status"), kpis=ad.get("kpis"), cases=len(ad.get("cases", [])),
                                scenarios=ad["dims"]["scenarios"], backends=ad["dims"]["backends"])
            except (OSError, json.JSONDecodeError, KeyError):
                pass
            out.append(item)
        return out[:200]

    def start(self, body):
        with self.lock:
            if self.job and self.job.thread.is_alive():
                raise JobError("已有测试在运行")
            ssh = body.get("ssh") or {}
            if not ssh.get("host"):
                raise JobError("请填写板子的地址")
            if not ssh.get("password") and not ssh.get("key_path"):
                raise JobError("请填写密码或私钥文件")
            plan = validate_plan(body.get("plan") or {})
            if not self.manifest():
                raise JobError("缺少板端程序（board-bundle/manifest.json），请重新安装本工具")
            job_id = datetime.now().strftime("%Y%m%d-%H%M%S")
            self.bus = EventBus()
            self.job = Job(job_id, ssh, plan, self.data_dir, BUNDLE, self.bus)
            self.job.start()
            n, secs = plan_duration_s(plan)
            return dict(job=job_id, cases=n, estimate_s=secs)


def make_handler(app):
    class Handler(BaseHTTPRequestHandler):
        server_version = f"RK1-RTBench/{__version__}"

        def log_message(self, fmt, *args):  # keep the console quiet
            pass

        # ------------------------------------------------------------ helpers
        def _send(self, code, body, ctype="application/json; charset=utf-8", extra=None):
            data = body if isinstance(body, (bytes, bytearray)) else json.dumps(body, ensure_ascii=False).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Referrer-Policy", "no-referrer")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(data)

        def _file(self, path, download=None):
            if not path.is_file():
                return self._send(404, {"error": "not found"})
            # Fixed types first: on Windows, mimetypes reads the registry, which may map .js to text/plain
            # (browsers then refuse to run it because of nosniff).
            ctype = TYPES.get(path.suffix.lower()) or mimetypes.guess_type(path.name)[0] or "application/octet-stream"
            if ctype.startswith("text/") or ctype in ("application/javascript", "application/json"):
                ctype += "; charset=utf-8"
            extra = {"Content-Disposition": f'attachment; filename="{download}"'} if download else None
            self._send(200, path.read_bytes(), ctype, extra)

        def _authorized(self, query=None):
            tok = self.headers.get("X-RTBench-Token") or (query or {}).get("token", [None])[0]
            return bool(tok) and secrets.compare_digest(tok, app.token)

        def _body(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n > 1 << 20:
                raise JobError("请求过大")
            try:
                return json.loads(self.rfile.read(n) or b"{}")
            except json.JSONDecodeError:
                raise JobError("请求格式错误")

        # ------------------------------------------------------------ routes
        def do_GET(self):
            u = urlparse(self.path)
            q = parse_qs(u.query)
            path = unquote(u.path)
            if path in ("/", "/index.html"):
                page = (WEB / "index.html").read_text(encoding="utf-8").replace("{{TOKEN}}", app.token).replace("{{VERSION}}", __version__)
                return self._send(200, page.encode(), "text/html; charset=utf-8",
                                  {"Content-Security-Policy": "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; frame-src 'self'; script-src 'self'"})
            if path.startswith("/static/"):
                rel = Path(path[len("/static/"):])
                target = (WEB / rel).resolve()
                if WEB.resolve() not in target.parents:
                    return self._send(404, {"error": "not found"})
                return self._file(target)
            if path.startswith("/reports/"):
                parts = path.split("/")
                if len(parts) != 4 or not parts[2].replace("-", "").isdigit() and parts[2] != "probe":
                    return self._send(404, {"error": "not found"})
                run = app.data_dir / "runs" / parts[2]
                if parts[3] in ("report.html", "summary.csv", "analysis.json"):
                    return self._file(run / parts[3], download=None if parts[3] == "report.html" else f"rk1-rtbench-{parts[2]}-{parts[3]}")
                if parts[3] == "raw.zip":
                    return self._zip(run, parts[2])
                return self._send(404, {"error": "not found"})
            if path == "/api/state":
                job = app.job
                return self._send(200, dict(
                    version=__version__, bundle=app.manifest(), data_dir=str(app.data_dir), reports=app.reports(),
                    job=(dict(id=job.id, state=job.state, stage=job.stage, plan=job.plan, report=job.report_url,
                              host=job.ssh_cfg.get("host"), events=len(app.bus.events)) if job else None)))
            if path == "/api/events":
                if not self._authorized(q):
                    return self._send(403, {"error": "forbidden"})
                return self._events(int((q.get("since") or ["0"])[0]))
            return self._send(404, {"error": "not found"})

        def do_POST(self):
            if not self._authorized():
                return self._send(403, {"error": "forbidden"})
            path = urlparse(self.path).path
            try:
                if path == "/api/probe":
                    body = self._body()
                    if not (body.get("ssh") or {}).get("host"):
                        raise JobError("请填写板子的地址")
                    return self._send(200, probe_board(body["ssh"], app.data_dir, BUNDLE))
                if path == "/api/start":
                    return self._send(200, app.start(self._body()))
                if path == "/api/stop":
                    if app.job and app.job.thread.is_alive():
                        app.job.request_stop()
                        return self._send(200, {"ok": True})
                    return self._send(409, {"error": "没有正在运行的测试"})
            except JobError as e:
                return self._send(400, {"error": str(e)})
            return self._send(404, {"error": "not found"})

        def _events(self, since):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Accel-Buffering", "no")
            self.end_headers()
            bus = app.bus
            try:
                while True:
                    evs = bus.wait(since, 15)
                    if app.bus is not bus:  # a new job replaced the stream
                        self.wfile.write(b"event: reset\ndata: {}\n\n")
                        self.wfile.flush()
                        return
                    if not evs:
                        self.wfile.write(b": keep-alive\n\n")
                    for ev in evs:
                        payload = json.dumps(ev, ensure_ascii=False, separators=(",", ":"))
                        self.wfile.write(f"id: {ev['seq']}\ndata: {payload}\n\n".encode())
                        since = ev["seq"] + 1
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                return

        def _zip(self, run, name):
            raw = run / "raw"
            if not raw.is_dir():
                return self._send(404, {"error": "not found"})
            buf = io.BytesIO()
            with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
                for p in sorted(raw.rglob("*")):
                    if p.is_file():
                        z.write(p, f"rk1-rtbench-{name}/{p.relative_to(raw).as_posix()}")
                for extra in ("analysis.json", "summary.csv", "job-events.jsonl"):
                    if (run / extra).exists():
                        z.write(run / extra, f"rk1-rtbench-{name}/{extra}")
            self._send(200, buf.getvalue(), "application/zip", {"Content-Disposition": f'attachment; filename="rk1-rtbench-{name}.zip"'})

    return Handler


def serve(data_dir, host="127.0.0.1", port=8765, open_browser=True):
    app = App(data_dir)
    httpd = None
    for p in range(port, port + 20):
        try:
            httpd = ThreadingHTTPServer((host, p), make_handler(app))
            port = p
            break
        except OSError:
            continue
    if httpd is None:
        raise SystemExit(f"端口 {port}–{port + 19} 都被占用")
    httpd.daemon_threads = True
    url = f"http://{'127.0.0.1' if host in ('0.0.0.0', '') else host}:{port}/"
    print(f"RK1 实时性测试台 {__version__}：{url}  （数据目录 {app.data_dir}；Ctrl+C 退出）", flush=True)
    if open_browser:
        import webbrowser
        threading.Timer(0.6, lambda: webbrowser.open(url)).start()
    try:
        httpd.serve_forever(poll_interval=0.5)
    except KeyboardInterrupt:
        pass
    finally:
        if app.job and app.job.thread.is_alive():
            print("正在停止板上的测试……", flush=True)
            app.job.request_stop()
            app.job.thread.join(timeout=120)
        httpd.server_close()
    return app
