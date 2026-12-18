"""One test job: connect over SSH, deploy the board bundle to /data, run, stream progress, fetch, analyse."""
import gzip
import hashlib
import json
import posixpath
import shlex
import socket
import stat
import threading
import time
import traceback
from datetime import datetime
from pathlib import Path

import paramiko

from . import __version__
from .analysis import KCONFIG_KEYS, analyze, kconfig_debug, summary_csv
from .report import build_report

REMOTE_ROOT = "/data/rk1-rtbench"
SCENARIOS = ["idle", "idle-nodeep", "cpu", "memory", "sched", "udp", "disk", "mixed", "burst"]
BACKENDS = ["hard", "soft", "rt", "timerfd"]


class JobError(Exception):
    pass


class EventBus:
    """Append-only event log with blocking readers (one per browser stream)."""

    def __init__(self):
        self.events = []
        self.cond = threading.Condition()

    def push(self, ev):
        ev = dict(ev)
        ev.setdefault("ts", time.time())
        with self.cond:
            ev["seq"] = len(self.events)
            self.events.append(ev)
            self.cond.notify_all()

    def wait(self, since, timeout):
        with self.cond:
            if len(self.events) <= since:
                self.cond.wait(timeout)
            return self.events[since:]


def _sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def validate_plan(p):
    def ints(v, lo, hi, name):
        try:
            x = int(v)
        except (TypeError, ValueError):
            raise JobError(f"{name} 不是整数")
        if not lo <= x <= hi:
            raise JobError(f"{name} 应在 {lo}–{hi} 之间")
        return x

    scen = [s for s in p.get("scenarios", []) if s in SCENARIOS]
    back = [b for b in p.get("backends", []) if b in BACKENDS]
    if not scen or not back:
        raise JobError("至少选择一个压力工况和一种测量路径")
    periods = sorted({ints(x, 50, 1000000, "周期") for x in p.get("periods_us", [1000])})
    plan = dict(scenarios=scen, backends=back, periods_us=periods,
                seconds=ints(p.get("seconds", 30), 1, 86400, "每个工况的秒数"),
                repeats=ints(p.get("repeats", 1), 1, 100, "重复轮数"),
                warmup_s=ints(p.get("warmup_s", 2), 0, 600, "压力预热秒数"),
                probe_warmup_ms=ints(p.get("probe_warmup_ms", 1000), 0, 60000, "测量预热毫秒数"),
                priority=ints(p.get("priority", 80), 1, 99, "实时优先级"),
                soft_priority=ints(p.get("soft_priority", 80), 0, 99, "定时器软中断线程优先级"),
                budget_us=ints(p.get("budget_us", 0), 0, 1000000000, "延迟门限"),
                memory_mib=ints(p.get("memory_mib", 8), 1, 2048, "内存缓冲区"),
                cpus=str(p.get("cpus", "all") or "all").strip(), load_cpus=str(p.get("load_cpus", "auto") or "auto").strip(),
                label=str(p.get("label", ""))[:200])
    # all: every online CPU, isolated ones included; auto: the online CPUs that are not isolated
    # (all of them when nothing is isolated); or a list such as 4-7 or 0,2,4
    for k in ("cpus", "load_cpus"):
        if plan[k] not in ("all", "auto") and not all(t.replace("-", "", 1).isdigit() for t in plan[k].split(",")):
            raise JobError(f"CPU 列表格式不对：{plan[k]}（例：all、auto、4-7、0,2,4）")
    return plan


def module_for(manifest, release, version):
    """The bundle's kernel module built for exactly this kernel (uname -r, uname -v), or None."""
    return next((m for m in manifest.get("modules", [])
                 if m["kernel_release"] == release and m["kernel_uts_version"] == version), None)


def plan_duration_s(plan):
    n = len(plan["scenarios"]) * len(plan["backends"]) * len(plan["periods_us"]) * plan["repeats"]
    return n, int(n * (plan["seconds"] + plan["warmup_s"] + plan.get("probe_warmup_ms", 1000) / 1000 + 3))


class Job:
    def __init__(self, job_id, ssh, plan, data_dir, bundle_dir, bus):
        self.id = job_id
        self.ssh_cfg = ssh
        self.plan = plan
        self.data_dir = Path(data_dir)
        self.bundle_dir = Path(bundle_dir)
        self.bus = bus
        self.client = None
        self.stage = "pending"
        self.state = "running"
        self.stop_requested = False
        self.remote_pid = None
        self.loaded_module = False
        self.run_dir_local = self.data_dir / "runs" / job_id
        self.remote_out = f"{REMOTE_ROOT}/runs/{job_id}"
        self.report_url = None
        self.board = {}
        self.thread = threading.Thread(target=self._main, name=f"job-{job_id}", daemon=True)
        self.log_file = None

    # ------------------------------------------------------------ plumbing
    def emit(self, type_, **kw):
        ev = dict(type=type_, job=self.id, **kw)
        self.bus.push(ev)
        if self.log_file:
            self.log_file.write(json.dumps(ev, ensure_ascii=False) + "\n")
            self.log_file.flush()

    def log(self, msg, level="info"):
        self.emit("log", level=level, msg=msg, origin="desktop")

    def set_stage(self, stage, detail=""):
        self.stage = stage
        self.emit("stage", stage=stage, detail=detail)

    def start(self):
        self.thread.start()

    def request_stop(self):
        self.stop_requested = True
        self.log("已请求停止：板上正在结束当前工况并保存已完成的数据")
        if self.remote_pid:
            try:
                self._exec(f"kill -TERM {int(self.remote_pid)} 2>/dev/null || true", timeout=20)
            except Exception as e:  # noqa: BLE001 - reported to the user
                self.log(f"发送停止信号失败：{e}", "warn")

    # ------------------------------------------------------------ SSH
    def _connect(self):
        cfg = self.ssh_cfg
        known = self.data_dir / "known_hosts"
        client = paramiko.SSHClient()
        if known.exists():
            client.load_host_keys(str(known))
        port = int(cfg.get("port") or 22)
        entry = cfg["host"] if port == 22 else f"[{cfg['host']}]:{port}"
        if cfg.get("accept_new_host_key") and entry in client.get_host_keys():
            # The board was reflashed: forget its old key; the policy records the new one.
            del client.get_host_keys()[entry]
            self.log(f"按要求忘记 {entry} 原来的主机密钥")
        policy = _TrustPolicy(known, log=self.log)
        client.set_missing_host_key_policy(policy)
        kw = dict(hostname=cfg["host"], port=port, username=cfg.get("username") or "root",
                  timeout=15, banner_timeout=30, auth_timeout=30, allow_agent=False, look_for_keys=False)
        if cfg.get("key_path"):
            kw["key_filename"] = cfg["key_path"]
            if cfg.get("passphrase"):
                kw["passphrase"] = cfg["passphrase"]
        else:
            kw["password"] = cfg.get("password") or ""
        try:
            client.connect(**kw)
        except paramiko.BadHostKeyException:
            raise JobError("板子的 SSH 主机密钥与上次记录的不同（重新烧写后会这样）。确认是同一块板后，勾选“接受新的主机密钥”再试。")
        except paramiko.AuthenticationException:
            raise JobError("SSH 认证失败。连续输错 3 次会锁定 root 60 秒。密码登录只在调试网口地址 192.168.137.100 上开放，其他地址需用公钥。")
        except (socket.timeout, OSError, paramiko.SSHException) as e:
            raise JobError(f"无法连接 {kw['hostname']}:{kw['port']}：{e}")
        tr = client.get_transport()
        tr.set_keepalive(10)
        if policy.changed:
            known.parent.mkdir(parents=True, exist_ok=True)
            client.save_host_keys(str(known))
            policy.changed = False
        self.client = client
        return client

    def _exec(self, cmd, timeout=120, check=False):
        if not self.client or not self.client.get_transport() or not self.client.get_transport().is_active():
            self._connect()
        try:
            _, out, err = self.client.exec_command(cmd, timeout=timeout)
            # Read first: reads honour the channel timeout, recv_exit_status() alone would wait forever.
            o = out.read().decode(errors="replace")
            e = err.read().decode(errors="replace")
            rc = out.channel.recv_exit_status()
        except (socket.timeout, TimeoutError):
            raise JobError(f"板上命令 {timeout} 秒内没有完成：{cmd[:120]}")
        if check and rc:
            raise JobError(f"板上命令失败（{rc}）：{cmd}\n{e.strip() or o.strip()}")
        return rc, o, e

    def _exec_bytes(self, cmd, timeout=60):
        """Like _exec, but stdout as bytes (binary files such as /proc/config.gz)."""
        if not self.client or not self.client.get_transport() or not self.client.get_transport().is_active():
            self._connect()
        try:
            _, out, err = self.client.exec_command(cmd, timeout=timeout)
            o = out.read()
            err.read()
            rc = out.channel.recv_exit_status()
        except (socket.timeout, TimeoutError):
            raise JobError(f"板上命令 {timeout} 秒内没有完成：{cmd[:120]}")
        return rc, o

    def _kernel_config(self):
        """Selected kernel options from /proc/config.gz or /boot/config-RELEASE; None when neither exists."""
        text, source = None, None
        _, raw = self._exec_bytes("cat /proc/config.gz 2>/dev/null; true")
        if raw[:2] == b"\x1f\x8b":
            try:
                text, source = gzip.decompress(raw).decode(errors="replace"), "/proc/config.gz"
            except (OSError, EOFError):
                text = None
        if text is None:
            path = f"/boot/config-{self.board.get('kernel_release', '')}"
            _, raw = self._exec_bytes(f"cat {shlex.quote(path)} 2>/dev/null; true")
            if b"CONFIG_" in raw[:65536]:
                text, source = raw.decode(errors="replace"), path
        if text is None:
            return None
        values = {}
        for line in text.splitlines():
            if line.startswith("CONFIG_"):
                k, _, v = line.partition("=")
                values[k[7:]] = v.strip().strip('"')
            elif line.startswith("# CONFIG_") and line.endswith(" is not set"):
                values[line[9:-11]] = "n"
        return dict(source=source, values={k: values[k] for k in KCONFIG_KEYS if k in values})

    def _reconnect(self, deadline):
        delay = 2
        while time.time() < deadline:
            try:
                if self.client:
                    self.client.close()
            except Exception:  # noqa: BLE001
                pass
            try:
                self._connect()
                self.log("SSH 已重新连接")
                return True
            except JobError as e:
                self.log(f"重连失败：{e}；{delay} 秒后再试", "warn")
                time.sleep(delay)
                delay = min(delay * 2, 30)
        return False

    # ------------------------------------------------------------ stages
    def _preflight(self):
        self.set_stage("checking", "检查板子环境")
        rc, out, _ = self._exec("id -u; uname -r; uname -v; cat /proc/device-tree/model 2>/dev/null | tr -d '\\0'; echo; "
                                "test -d /data && echo DATA_OK; df -Pk /data 2>/dev/null | tail -1; "
                                "for c in sha256sum insmod rmmod lsmod tail setsid nohup kill mkdir; do command -v $c >/dev/null || echo MISSING:$c; done; "
                                "test -e /dev/rk1-rtbench && echo DEV_PRESENT; "
                                "pgrep -x rk1-rtbench >/dev/null && echo RUNNER_BUSY; true", timeout=60)
        lines = out.splitlines()
        if not lines or lines[0].strip() != "0":
            raise JobError("需要以 root 登录板子（加载内核模块和设置实时优先级都需要 root）")
        missing = [l.split(":", 1)[1] for l in lines if l.startswith("MISSING:")]
        if missing:
            raise JobError(f"板上缺少命令：{', '.join(missing)}")
        if "DATA_OK" not in lines:
            raise JobError("板上没有 /data 目录")
        if "RUNNER_BUSY" in lines:
            raise JobError("板上已有一个 rk1-rtbench 正在运行。等它结束，或在板上执行 pkill -TERM rk1-rtbench 后再试。")
        df = [l for l in lines if l.startswith("/") or l.startswith("overlay") or "%" in l]
        free_kb = int(df[-1].split()[3]) if df else 0
        self.board = dict(kernel_release=lines[1].strip(), kernel_version=lines[2].strip(), model=lines[3].strip(),
                          data_free_mb=free_kb // 1024, module_present="DEV_PRESENT" in lines)
        if free_kb and free_kb < 64 * 1024:
            raise JobError(f"/data 剩余空间只有 {free_kb // 1024} MB，至少需要 64 MB")
        _, out, _ = self._exec("for f in online isolated nohz_full; do echo \"$f=$(cat /sys/devices/system/cpu/$f 2>/dev/null)\"; done", timeout=30)
        cpu = dict(l.split("=", 1) for l in out.splitlines() if "=" in l)
        self.board.update(online=cpu.get("online", "").strip(), isolated=cpu.get("isolated", "").strip(),
                          nohz_full=cpu.get("nohz_full", "").strip().replace("(null)", ""))
        try:
            self.board["kconfig"] = self._kernel_config()
        except JobError as e:
            self.board["kconfig"] = None
            self.log(f"读取内核配置失败：{e}", "warn")
        self.emit("board", **self.board)
        self.log(f"板子：{self.board['model'] or '未知型号'}，内核 {self.board['kernel_release']} {self.board['kernel_version']}，/data 剩余 {self.board['data_free_mb']} MB"
                 + (f"，隔离核 {self.board['isolated']}" if self.board["isolated"] else ""))
        if self.board["kconfig"] is None:
            self.log("板上没有 /proc/config.gz 或 /boot/config-*，报告中不列内核配置", "warn")

    def _deploy(self):
        self.set_stage("uploading", "上传板端程序")
        manifest = json.loads((self.bundle_dir / "manifest.json").read_text(encoding="utf-8"))
        for name, digest in manifest["files"].items():
            if _sha(self.bundle_dir / name) != digest:
                raise JobError(f"本机的板端文件 {name} 与清单不符，请重新安装本工具")
        tag = f"{manifest['tool_version']}-{manifest['files']['rk1-rtbench'][:8]}"
        rdir = f"{REMOTE_ROOT}/bin-{tag}"
        self.remote_bin = f"{rdir}/rk1-rtbench"
        sums = "".join(f"{h}  {n}\n" for n, h in manifest["files"].items())
        rc, _, _ = self._exec(f"cd {shlex.quote(rdir)} 2>/dev/null && printf %s {shlex.quote(sums)} | sha256sum -c --quiet -", timeout=60)
        if rc == 0:
            self.log(f"板上已有相同版本的程序（{rdir}），跳过上传")
        else:
            self._exec(f"mkdir -p {shlex.quote(rdir)}", check=True)
            sftp = self.client.open_sftp()
            try:
                for name in list(manifest["files"]) + ["manifest.json"]:
                    sftp.put(str(self.bundle_dir / name), f"{rdir}/{name}")
                sftp.chmod(self.remote_bin, 0o755)
            finally:
                sftp.close()
            self._exec(f"cd {shlex.quote(rdir)} && printf %s {shlex.quote(sums)} | sha256sum -c --quiet -", check=True, timeout=60)
            self.log(f"已上传并校验板端程序到 {rdir}")
        # kernel module: only for the exact kernel build it was compiled against
        self.module_ok = False
        mod = module_for(manifest, self.board["kernel_release"], self.board["kernel_version"])
        if self.board.get("module_present"):
            self.module_ok = True
            self.log("内核模块 rk1_rtbench 已在板上加载，直接使用")
        elif mod:
            rc, _, err = self._exec(f"insmod {shlex.quote(rdir + '/' + mod['file'])}", timeout=60)
            if rc:
                self.log(f"内核模块加载失败：{err.strip()}", "warn")
            else:
                self.module_ok = self.loaded_module = True
                self.log("已加载内核模块 rk1_rtbench（硬中断/软定时器探针与睡眠状态标记）")
        else:
            built = "；".join(m["kernel_uts_version"] for m in manifest.get("modules", []))
            self.log(f"板上内核（{self.board['kernel_version']}）不在内核模块的编译内核之列（{built}），"
                     "不加载内核模块：硬中断与软定时器路径跳过，样本不做睡眠状态标记", "warn")
        if not self.module_ok:
            dropped = [b for b in self.plan["backends"] if b in ("hard", "soft")]
            self.plan["backends"] = [b for b in self.plan["backends"] if b not in ("hard", "soft")]
            if dropped:
                self.log(f"跳过需要内核模块的测量路径：{', '.join(dropped)}", "warn")
            if not self.plan["backends"]:
                raise JobError("没有可运行的测量路径（内核模块不可用时只能测实时线程路径）")

    def _start_runner(self):
        self.set_stage("running", "运行测试")
        p = self.plan
        args = ["run", "--out", self.remote_out, "--run-id", self.id, "--label", p["label"] or self.id,
                "--scenarios", ",".join(p["scenarios"]), "--backends", ",".join(p["backends"]),
                "--periods-us", ",".join(map(str, p["periods_us"])), "--seconds", str(p["seconds"]),
                "--repeats", str(p["repeats"]), "--warmup-s", str(p["warmup_s"]), "--warmup-ms", str(p["probe_warmup_ms"]),
                "--priority", str(p["priority"]),
                "--soft-priority", str(p["soft_priority"]), "--budget-us", str(p["budget_us"]),
                "--memory-mib", str(p["memory_mib"]), "--cpus", p["cpus"], "--load-cpus", p["load_cpus"],
                "--io-dir", f"{REMOTE_ROOT}/io"]
        # Only the runner goes to the background (its own session, all streams on files), so this
        # SSH command returns at once and $! is the runner's PID, used later for kill -0 / kill -TERM.
        cmd = (f"mkdir -p {shlex.quote(self.remote_out)} && cd {shlex.quote(self.remote_out)} && "
               f"{{ setsid nohup {shlex.quote(self.remote_bin)} {' '.join(shlex.quote(a) for a in args)} "
               f"> stdout.jsonl 2> stderr.log < /dev/null & echo $!; }}")
        rc, out, err = self._exec(cmd, timeout=60)
        if rc or not out.strip().isdigit():
            raise JobError(f"启动板上测试失败：{err.strip() or out.strip()}")
        self.remote_pid = int(out.strip())
        self.log(f"板上测试已启动（PID {self.remote_pid}），结果目录 {self.remote_out}")

    def _alive(self):
        rc, _, _ = self._exec(f"kill -0 {int(self.remote_pid)} 2>/dev/null", timeout=20)
        return rc == 0

    def _follow(self):
        """Tail events.jsonl; survives SSH drops; returns the final status."""
        seen = 0
        final = None
        started = time.time()
        last_pass = False
        attempt = 0
        while final is None:
            try:
                attempt += 1
                if last_pass:
                    final = "crashed"
                    break
                if attempt > 1 and not self._alive():
                    last_pass = True  # read whatever the runner wrote before it exited, then stop
                elif attempt > 1:
                    time.sleep(1)
                chan = self.client.get_transport().open_session()
                chan.settimeout(5)
                chan.exec_command(f"tail -n +{seen + 1} -F --pid={int(self.remote_pid)} {shlex.quote(self.remote_out)}/events.jsonl 2>/dev/null")
                buf = b""
                last_alive = time.time()
                while final is None:
                    try:
                        data = chan.recv(65536)
                    except socket.timeout:
                        data = None
                    if data == b"":
                        break
                    if data:
                        buf += data
                        *lines, buf = buf.split(b"\n")
                        for raw in lines:
                            if not raw.strip():
                                continue
                            seen += 1
                            try:
                                ev = json.loads(raw.decode("utf-8", errors="replace"))
                            except json.JSONDecodeError:
                                continue
                            self._board_event(ev)
                            if ev.get("type") == "done":
                                final = ev.get("status", "finished")
                    if final is None and time.time() - last_alive > 15:
                        last_alive = time.time()
                        if not self._alive():
                            # The runner writes its last events just before it exits and tail delivers
                            # them up to a second later: read the file once more (outer loop) before
                            # calling the run crashed.
                            break
                chan.close()
            except (OSError, paramiko.SSHException, EOFError, AttributeError) as e:
                self.log(f"SSH 连接中断：{e}", "warn")
                self.emit("connection", state="lost")
                if not self._reconnect(time.time() + 600):
                    raise JobError("与板子失去连接超过 10 分钟。板上的测试仍在运行，结果保存在 " + self.remote_out)
                self.emit("connection", state="ok")
                try:
                    if not self._alive():
                        final = final or "unknown"
                except Exception:  # noqa: BLE001
                    pass
        if final == "crashed":
            rc, out, err = self._exec(f"tail -c 2000 {shlex.quote(self.remote_out)}/stderr.log", timeout=30)
            self.log(f"板上测试进程意外退出：{out.strip()[-500:]}", "error")
        self.log(f"板上测试结束（{final}），用时 {int(time.time() - started)} 秒")
        return final

    def _board_event(self, ev):
        t = ev.get("type")
        if t in ("start", "case_start", "case_end", "tick", "log", "done", "link"):
            self.emit("board_" + t, **{k: v for k, v in ev.items() if k != "type"})
        if t == "link" and ev.get("physical"):
            why = {"carrier": "对端无链路（网线、对端设备或 PHY）", "admin": "被关闭", "dormant": "未就绪"}.get(ev.get("why"), "")
            name = ev.get("ifname", "?")
            if ev.get("state") == "up":
                self.log(f"板上网口 {name} 链路恢复")
            else:
                self.log(f"板上网口 {name} 链路断开{'：' + why if why else ''}"
                         + ("；电脑经此网口连接板子，板上测试继续运行" if ev.get("control") else "")
                         + "。断开期间的工况结果可能偏乐观，报告中会标出", "warn")

    def _download(self):
        self.set_stage("downloading", "取回结果")
        raw = self.run_dir_local / "raw"
        raw.mkdir(parents=True, exist_ok=True)
        sftp = self.client.open_sftp()
        n = 0
        try:
            def walk(rpath, lpath):
                nonlocal n
                lpath.mkdir(parents=True, exist_ok=True)
                for a in sftp.listdir_attr(rpath):
                    rp = posixpath.join(rpath, a.filename)
                    if stat.S_ISDIR(a.st_mode):
                        walk(rp, lpath / a.filename)
                    else:
                        sftp.get(rp, str(lpath / a.filename))
                        n += 1
            walk(self.remote_out, raw)
        finally:
            sftp.close()
        self.log(f"已取回 {n} 个结果文件到 {raw}")
        return raw

    def _cleanup_board(self):
        if self.loaded_module:
            rc, _, err = self._exec("pgrep -x rk1-rtbench >/dev/null || rmmod rk1_rtbench", timeout=60)
            self.log("已卸载内核模块 rk1_rtbench" if rc == 0 else f"卸载内核模块失败：{err.strip()}", "info" if rc == 0 else "warn")

    def _analyze(self, raw):
        self.set_stage("analyzing", "分析数据并生成报告")
        data = analyze(raw, meta_extra=dict(job_id=self.id, host=self.ssh_cfg.get("host"), desktop_version=__version__,
                                            finished_local=datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
                                            board=self.board))
        (self.run_dir_local / "analysis.json").write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
        (self.run_dir_local / "summary.csv").write_text(summary_csv(data), encoding="utf-8-sig")
        build_report(data, self.run_dir_local / "report.html")
        self.report_url = f"/reports/{self.id}/report.html"
        self.emit("report", url=self.report_url, run=self.id, findings=data["findings"][:8], kpis=data["kpis"])

    def _main(self):
        self.run_dir_local.mkdir(parents=True, exist_ok=True)
        self.log_file = (self.run_dir_local / "job-events.jsonl").open("w", encoding="utf-8")
        safe_cfg = {k: v for k, v in self.ssh_cfg.items() if k not in ("password", "passphrase")}
        (self.run_dir_local / "job.json").write_text(json.dumps(dict(id=self.id, ssh=safe_cfg, plan=self.plan,
                                                                     created=datetime.now().isoformat()), ensure_ascii=False, indent=1), encoding="utf-8")
        n, secs = plan_duration_s(self.plan)
        self.emit("job", state="running", cases=n, estimate_s=secs, plan=self.plan, host=self.ssh_cfg.get("host"))
        try:
            self.set_stage("connecting", f"连接 {self.ssh_cfg.get('host')}")
            self._connect()
            self._preflight()
            self._deploy()
            if self.stop_requested:
                raise JobError("已取消")
            self._start_runner()
            final = self._follow()
            raw = self._download()
            self._cleanup_board()
            self._analyze(raw)
            self.state = "done" if final == "finished" else "partial"
            self.set_stage("done", "完成" if final == "finished" else f"部分完成（{final}）")
        except JobError as e:
            self.state = "failed"
            self.log(str(e), "error")
            self.set_stage("failed", str(e))
            try:
                if self.remote_pid is None:
                    self._cleanup_board()
            except Exception:  # noqa: BLE001
                pass
        except Exception as e:  # noqa: BLE001 - unexpected; keep the server alive and show the trace
            self.state = "failed"
            self.log(f"内部错误：{e}\n{traceback.format_exc()}", "error")
            self.set_stage("failed", f"内部错误：{e}")
        finally:
            self.emit("job", state=self.state, report=self.report_url)
            try:
                if self.client:
                    self.client.close()
            except Exception:  # noqa: BLE001
                pass
            if self.log_file:
                self.log_file.close()


class _TrustPolicy(paramiko.MissingHostKeyPolicy):
    """Trust on first use. A changed key fails in paramiko before reaching this policy unless the
    caller removed the stale entry first (only when the user ticked "accept new host key")."""

    def __init__(self, known_path, log):
        self.known_path, self.log = known_path, log
        self.changed = False

    def missing_host_key(self, client, hostname, key):
        fp = hashlib.sha256(key.asbytes()).hexdigest()[:32]
        client.get_host_keys().add(hostname, key.get_name(), key)
        self.changed = True
        self.log(f"首次连接 {hostname}，记录主机密钥 {key.get_name()} SHA256:{fp}…")


def probe_board(ssh, data_dir, bundle_dir):
    """Quick connection test for the form: returns board facts and bundle compatibility."""
    bus = EventBus()
    job = Job("probe", ssh, dict(backends=["rt"], scenarios=["idle"]), data_dir, bundle_dir, bus)
    job.log_file = None
    try:
        job._connect()
        job._preflight()
        manifest = json.loads((Path(bundle_dir) / "manifest.json").read_text(encoding="utf-8"))
        b = job.board
        b["module_compatible"] = module_for(manifest, b["kernel_release"], b["kernel_version"]) is not None
        b["bundle_kernel"] = "；".join(m["kernel_uts_version"] for m in manifest.get("modules", []))
        rc, out, _ = job._exec("echo \"driver=$(cat /sys/devices/system/cpu/cpuidle/current_driver 2>/dev/null)\"; "
                               "echo \"ncpu=$(grep -c '^processor' /proc/cpuinfo)\"; "
                               "echo \"parts=$(awk '/CPU part/{print $4}' /proc/cpuinfo | sort | uniq -c | tr '\\n' ';')\"", timeout=30)
        kv = dict(l.split("=", 1) for l in out.splitlines() if "=" in l)
        # online CPUs; nproc would count only the CPUs this login may use, without isolated ones
        b["nproc"] = int(kv["ncpu"]) if kv.get("ncpu", "").isdigit() else None
        b["cpuidle_driver"] = kv.get("driver", "")
        b["cpu_parts"] = kv.get("parts", "")
        kc = b.get("kconfig")
        b["kconfig_debug"] = kconfig_debug(kc["values"]) if kc else None
        return dict(ok=True, board=b, log=[e["msg"] for e in bus.events if e["type"] == "log"])
    except JobError as e:
        return dict(ok=False, error=str(e), log=[e2["msg"] for e2 in bus.events if e2["type"] == "log"])
    finally:
        if job.client:
            job.client.close()
