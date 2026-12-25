#!/usr/bin/env python3
"""Unit tests for the desktop analysis and report builder (stdlib unittest; no board needed)."""
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "desktop"))
sys.path.insert(0, str(HERE))

import fake_run  # noqa: E402
from rtbench import analysis  # noqa: E402
from rtbench.analysis import analyze, ccdf, impact_level, merge, quantile, summary_csv  # noqa: E402
from rtbench.report import build_report  # noqa: E402


class Histograms(unittest.TestCase):
    def test_quantile_on_integer_bins(self):
        h = merge([[1, 50], [2, 30], [10, 19], [100, 1]])
        self.assertEqual(quantile(h, 0.5), 1)
        self.assertEqual(quantile(h, 0.8), 2)
        self.assertEqual(quantile(h, 0.99), 10)
        self.assertEqual(quantile(h, 0.999), 100)
        self.assertIsNone(quantile({}, 0.5))

    def test_ccdf_is_monotone_and_positive(self):
        h = merge([[1, 900], [5, 90], [50, 9], [400, 1]])
        pts = ccdf(h)
        self.assertTrue(all(p > 0 for _, p in pts))
        self.assertTrue(all(a[1] >= b[1] for a, b in zip(pts, pts[1:])))
        self.assertTrue(all(a[0] < b[0] for a, b in zip(pts, pts[1:])))

    def test_impact_levels(self):
        self.assertEqual(impact_level(10, 11)[0], "none")
        self.assertEqual(impact_level(2, 4)[0], "none")  # +2 µs is noise even though ×2
        self.assertEqual(impact_level(10, 16)[0], "mild")
        self.assertEqual(impact_level(10, 30)[0], "moderate")
        self.assertEqual(impact_level(10, 80)[0], "severe")
        self.assertEqual(impact_level(None, 10)[0], "n/a")


class EndToEndAnalysis(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        run = Path(cls.tmp.name) / "run"
        fake_run.main(run, seconds=4, scenarios=["idle", "idle-nodeep", "cpu", "memory", "mixed"], backends=["hard", "rt"],
                      spike=("idle", "rt", 2))
        plan = json.loads((run / "plan.json").read_text())
        plan["label"] = '</script><script>alert("x")</script>'
        (run / "plan.json").write_text(json.dumps(plan))
        cls.run_dir = run
        cls.data = analyze(run, meta_extra={"desktop_version": "test"})

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_dimensions(self):
        d = self.data["dims"]
        self.assertEqual(d["scenarios"], ["idle", "idle-nodeep", "cpu", "memory", "mixed"])
        self.assertEqual(d["backends"], ["hard", "rt"])
        self.assertEqual(d["groups"], ["A55", "A76", "all"])
        self.assertEqual(d["group_cpus"]["A76"], [4, 5, 6, 7])

    def test_metrics_are_consistent(self):
        for key, c in self.data["cells"].items():
            seq = [c["p50"], c["p90"], c["p99"], c["p999"], c["p9999"]]
            self.assertEqual(seq, sorted(seq), key)
            self.assertLessEqual(c["p9999"], c["max"] + 1, key)  # bins round up by < 1 µs
            if c["nd_max"] is not None:
                self.assertLessEqual(c["nd_max"], c["max"], key)
                self.assertLessEqual(c["nd_samples"], c["samples"], key)
            shares = sum(x["share"] for x in c["classes"].values())
            self.assertAlmostEqual(shares, 1.0, places=6)

    def test_deep_idle_is_separated(self):
        idle = self.data["cells"]["rt|1000|all|idle"]
        nodeep = self.data["cells"]["rt|1000|all|idle-nodeep"]
        self.assertGreater(idle["deep_share"], 0.3)
        self.assertEqual(nodeep["deep_share"], 0)
        self.assertGreater(idle["p999"], idle["nd_p999"] * 2)  # deep wakeups dominate the raw tail
        self.assertLess(abs(idle["nd_p999"] - nodeep["p999"]), 20)

    def test_stress_impact_against_idle(self):
        rows = {r["scenario"]: r for r in self.data["impact"]["rt|1000|A55"]}
        self.assertEqual(rows["idle-nodeep"]["level"], "none")
        self.assertIn(rows["mixed"]["level"], ("moderate", "severe"))
        self.assertGreater(rows["mixed"]["ratio"], rows["cpu"]["ratio"])

    def test_cases_name_the_timer_thread(self):
        for c in self.data["cases"]:                                   # runner 1.3.0 data: no timer_thread
            self.assertEqual(c["timer_thread"], "ksoftirqd" if c["boosted"] else "")

    def test_findings_and_kpis(self):
        titles = [f["title"] for f in self.data["findings"]]
        self.assertTrue(any("最坏延迟" in t for t in titles))
        self.assertTrue(any("深度睡眠" in t for t in titles))
        self.assertEqual({k["group"] for k in self.data["kpis"]}, {"A55", "A76"})

    def test_isolated_spike_is_flagged_not_dropped(self):
        a55 = self.data["cells"]["rt|1000|A55|idle"]
        self.assertGreaterEqual(a55["nd_max"], 4000)          # the spike stays in the maximum
        self.assertLess(a55["nd_p999"], 100)
        self.assertEqual(a55["spike"]["cpu"], 2)
        self.assertLess(a55["spike"]["t"], 0.1)
        self.assertLess(a55["spike"]["next"], 200)
        self.assertGreater(a55["spike"]["next"], a55["nd_p999"])   # the real next-worst sample, not a percentile
        self.assertNotIn("spike", self.data["cells"]["rt|1000|A76|idle"])
        self.assertNotIn("spike", self.data["cells"]["hard|1000|A55|idle"])
        f = [x for x in self.data["findings"] if x["title"] == "孤立尖峰"]
        self.assertTrue(f and "测量刚开始时" in f[0]["text"] and "CPU 2" in f[0]["text"])

    def test_csv(self):
        csv = summary_csv(self.data)
        self.assertEqual(len(csv.splitlines()), 1 + len(self.data["cells"]))

    def test_report_is_self_contained_and_escapes_data(self):
        out = Path(self.tmp.name) / "report.html"
        build_report(self.data, out)
        html = out.read_text(encoding="utf-8")
        self.assertNotIn('<script>alert("x")', html)
        data_block = re.search(r'<script id="rtb-data" type="application/json">(.*?)</script>', html, re.S).group(1)
        self.assertEqual(json.loads(data_block)["meta"]["plan"]["label"], '</script><script>alert("x")</script>')
        self.assertNotIn("src=\"http", html)
        self.assertNotIn("{{", html.replace("{{TOKEN}}", ""))


def _cell(p999, mx, skipped=0, **kw):
    return dict(dict(samples=4000, nd_p999=p999, nd_max=mx, skipped=skipped), **kw)


class NewFindings(unittest.TestCase):
    """Finding helpers on hand-built data shaped like analyze() output (patterns seen on the RK1 board)."""

    def base(self):
        return dict(meta=dict(env=dict(cpuidle=dict(states=[
                        dict(index=0, name="WFI", latency_us=1, residency_us=1, disabled=False, **{"class": "shallow"}),
                        dict(index=1, name="cpu-sleep", latency_us=220, residency_us=1000, disabled=False, **{"class": "deep"})]))),
                    dims=dict(backends=["hard", "soft", "rt"], periods=[1000], scenarios=["idle", "cpu", "mixed", "burst"],
                              groups=["A55", "A76", "all"], group_cpus={"A55": [0, 1, 2, 3], "A76": [4, 5, 6, 7], "all": list(range(8))}),
                    cells={}, per_cpu={}, outliers={}, timelines={})

    def test_softirq_path_collapse_is_reported_against_rt(self):
        d = self.base()
        d["cells"].update({"soft|1000|A76|idle": _cell(10, 18), "soft|1000|A76|mixed": _cell(11775, 20163, 4136),
                           "rt|1000|A76|mixed": _cell(19, 26), "soft|1000|A55|mixed": _cell(75, 6441, 19)})
        cell = lambda b, per, g, sc: d["cells"].get(f"{b}|{per}|{g}|{sc}")
        f = analysis._softirq_path_findings(d, "rt", 1000, ["A55", "A76"], ["cpu", "mixed", "burst"], cell,
                                             {"mixed": "综合压力"}, {"soft": "内核软定时器", "rt": "实时线程"})
        self.assertEqual(len(f), 1)
        self.assertEqual(f[0]["level"], "bad")
        self.assertIn("A76 核 · 综合压力", f[0]["text"])
        self.assertIn("错过 4136 个周期", f[0]["text"])
        self.assertIn("实时线程 P99.9 19 µs", f[0]["text"])
        d["cells"]["soft|1000|A76|mixed"] = _cell(14, 40)          # healthy soft path: no finding
        self.assertEqual(analysis._softirq_path_findings(d, "rt", 1000, ["A55", "A76"], ["mixed"], cell, {}, {}), [])

    def test_noisy_cpu0(self):
        d = self.base()
        for sc in d["dims"]["scenarios"]:
            pcs = {str(c): dict(nd_p999=20, nd_max=40) for c in range(8)}
            if sc != "idle":
                pcs["0"] = dict(nd_p999=80, nd_max=6441 if sc == "mixed" else 120)
            d["per_cpu"][f"soft|1000|{sc}"] = pcs
            d["per_cpu"][f"rt|1000|{sc}"] = {str(c): dict(nd_p999=20, nd_max=40) for c in range(8)}
        f = analysis._noisy_cpu_findings(d, 1000, ["A55", "A76"], {"mixed": "综合压力"}, {"soft": "内核软定时器"})
        self.assertEqual(len(f), 1)
        self.assertIn("CPU 0：内核软定时器在 3/4 个工况中", f[0]["text"])
        self.assertIn("综合压力 最大 6.44 ms", f[0]["text"])        # the most striking example comes first
        self.assertIn("向 /proc/irq/N/smp_affinity_list 写入核号", f[0]["text"])
        self.assertNotIn("CPU 1", f[0]["text"])

    def test_chip_wide_event(self):
        d = self.base()
        rows = [dict(cpu=c, repeat=1, t=10.959, late=72 + c * 0.5, cls="busy", state=-1, wake=None) for c in range(8)]
        rows += [dict(cpu=c, repeat=1, t=0.004, late=3000, cls="busy", state=-1, wake=None) for c in (0, 2, 4, 5)]  # start-up: ignored
        rows += [dict(cpu=1, repeat=1, t=5.5 + k, late=20, cls="busy", state=-1, wake=None) for k in range(5)]
        d["outliers"]["hard|1000|burst"] = rows
        f = analysis._simultaneous_findings(d, {"burst": "间歇突发"}, {"hard": "硬中断定时器"})
        self.assertEqual(len(f), 1)
        self.assertIn("有 1 次", f[0]["text"])
        self.assertIn("第 10.96 秒 8 个核", f[0]["text"])
        self.assertIn("dmc", f[0]["text"])

    def test_once_per_second(self):
        d = self.base()
        d["outliers"]["rt|1000|cpu"] = ([dict(cpu=0, repeat=1, t=k + 0.80, late=31, cls="busy", state=-1, wake=None) for k in range(1, 23)]
                                        + [dict(cpu=2, repeat=1, t=k + 0.31, late=25, cls="busy", state=-1, wake=None) for k in (3, 9, 17)])
        d["outliers"]["rt|1000|mixed"] = [dict(cpu=0, repeat=1, t=k + 0.015, late=50, cls="busy", state=-1, wake=None) for k in range(1, 15)]
        d["outliers"]["rt|1000|burst"] = [dict(cpu=c, repeat=1, t=k + 0.98, late=90, cls="busy", state=-1, wake=None) for k in range(1, 15) for c in (0,)]
        for i, sc in enumerate(("cpu", "mixed", "burst")):
            d["timelines"][str(i)] = dict(backend="rt", period=1000, scenario=sc, repeat=1, telemetry=dict(t=[k + 0.01 for k in range(1, 31)]))
        f = analysis._periodic_findings(d, {"cpu": "CPU 计算", "mixed": "综合压力"}, {"rt": "实时线程"})
        self.assertEqual(len(f), 1)
        t = f[0]["text"]
        self.assertIn("实时线程 · CPU 计算 22/25 个（CPU 0，每秒第 0.80 秒前后", t)
        self.assertIn("实时线程 · 综合压力 与本工具每秒一次的系统状态采样同时", t)
        self.assertNotIn("间歇突发", t)                            # the burst load has its own 1 s cycle
        # The bandwidth timer runs once a second unless the limit is -1; the board's setting decides what is said.
        self.assertIn("首先考虑内核的实时带宽定时器", t)
        self.assertNotIn("测试时 sched_rt_runtime_us", t)          # not recorded in this case
        for limit, there, absent in (("950000", "测试时 sched_rt_runtime_us 为 950000", "是关闭的"),
                                     ("-1", "实时带宽定时器在测试时是关闭的", "首先考虑")):
            d["meta"]["env"]["sched_rt_runtime_us"] = limit
            t = analysis._periodic_findings(d, {"cpu": "CPU 计算", "mixed": "综合压力"}, {"rt": "实时线程"})[0]["text"]
            self.assertIn(there, t)
            self.assertNotIn(absent, t)

    def test_no_deep_samples_explained_with_warmup(self):
        d = self.base()
        d["cells"]["rt|1000|A55|idle"] = _cell(30, 4019.7, warmup_max=155.4, warmup_max_nd=155.4,
                                               spike=dict(late=4019.7, t=0.005, cpu=2, repeat=1, next=42.4))
        cell = lambda b, per, g, sc: d["cells"].get(f"{b}|{per}|{g}|{sc}")
        f = analysis._no_deep_finding(d, "rt", 1000, ["A55"], cell, {"rt": "实时线程"})
        self.assertEqual(f["level"], "warn")
        self.assertIn("不超过深度睡眠状态 cpu-sleep 的最短驻留时间 1000 µs", f["text"])
        self.assertIn("A55 核最大 155 µs，测量期间最大 42 µs", f["text"])    # spike excluded from the reference
        self.assertIn("很可能", f["text"])                                       # 1.0/1.1 data cannot tell the class
        d["cells"]["rt|1000|A55|idle"]["warmup_max_nd"] = 20.0                   # 1.2 data: the class is known
        self.assertIn("已标记为深度睡眠唤醒", analysis._no_deep_finding(d, "rt", 1000, ["A55"], cell, {})["text"])
        d["meta"]["env"]["cpuidle"]["states"][1]["disabled"] = True
        self.assertIn("已被禁用", analysis._no_deep_finding(d, "rt", 1000, ["A55"], cell, {})["text"])

    def test_softirq_text_follows_the_timer_thread(self):
        d = self.base()
        d["cells"].update({"soft|1000|A76|idle": _cell(10, 18), "soft|1000|A76|mixed": _cell(11775, 20163, 4136),
                           "rt|1000|A76|mixed": _cell(19, 26)})
        cell = lambda b, per, g, sc: d["cells"].get(f"{b}|{per}|{g}|{sc}")
        args = ("rt", 1000, ["A76"], ["mixed"], cell, {"mixed": "综合压力"}, {"soft": "内核软定时器", "rt": "实时线程"})
        old = analysis._softirq_path_findings(d, *args)[0]["text"]          # 1.3.0 data: no timer_thread
        self.assertIn("ksoftirqd 的实时优先级帮不上忙", old)
        self.assertIn("20261218-1635 起的内核用独立的 ktimers 线程", old)
        d["meta"]["env"]["timer_thread"] = "ktimers"
        new = analysis._softirq_path_findings(d, *args)[0]["text"]
        self.assertIn("本内核由每个核的 ktimers 线程（SCHED_FIFO）处理", new)
        self.assertNotIn("帮不上忙", new)

    def test_deep_sleep_switched_off_on_some_cpus(self):
        d = self.base()
        d["meta"]["env"]["online"] = list(range(8))
        d["meta"]["env"]["cpuidle"]["states"][1]["disabled_cpus"] = [4, 5, 6, 7]    # rk1-cpuidle default
        d["cells"]["rt|1000|A55|idle"] = _cell(30, 42)
        cell = lambda b, per, g, sc: d["cells"].get(f"{b}|{per}|{g}|{sc}")
        t = analysis._no_deep_finding(d, "rt", 1000, ["A55"], cell, {"rt": "实时线程"})["text"]
        self.assertIn("不超过深度睡眠状态 cpu-sleep 的最短驻留时间 1000 µs", t)  # still enabled on CPUs 0-3
        self.assertIn("深度睡眠状态 cpu-sleep 在 CPU 4-7 上已关闭", t)
        self.assertNotIn("已被禁用", t)
        d["meta"]["env"]["cpuidle"]["states"][1]["disabled_cpus"] = list(range(8))
        t = analysis._no_deep_finding(d, "rt", 1000, ["A55"], cell, {})["text"]
        self.assertIn("已被禁用", t)
        self.assertIn("在 CPU 0-7 上已关闭", t)


class OldRunsAndReanalysis(unittest.TestCase):
    def make_run(self, root, version):
        run = Path(root) / "runs" / "20261207-124148"
        fake_run.main(run / "raw", seconds=3, scenarios=["idle", "cpu"], backends=["hard", "rt"])
        env = json.loads((run / "raw/env.json").read_text())
        env["tool_version"] = version
        (run / "raw/env.json").write_text(json.dumps(env))
        if version == "1.0.0":   # 1.0.0 case files: tick-based warm-up, no non-deep warm-up maximum
            for f in (run / "raw/cases").glob("*.json"):
                c = json.loads(f.read_text())
                c.pop("warmup_ms", None)
                c["warmup_ticks"] = 50
                for p in c["per_cpu"].values():
                    p.pop("warmup_max_nodeep_ns", None)
                f.write_text(json.dumps(c))
        return run

    def test_first_telemetry_sample_dropped_for_old_runners(self):
        with tempfile.TemporaryDirectory() as tmp:
            old = analyze(self.make_run(Path(tmp) / "a", "1.1.0") / "raw")
            new = analyze(self.make_run(Path(tmp) / "b", "1.2.0") / "raw")
        for t in old["timelines"].values():
            tel = t["telemetry"]
            self.assertIsNone(tel["ctxt"][0])
            self.assertIsNone(tel["deep_idle"]["A55"][0])
            self.assertIsNotNone(tel["ctxt"][1])
            self.assertIsNotNone(tel["temp"][0])          # temperature is a reading, not a rate: kept
        for t in new["timelines"].values():
            self.assertIsNotNone(t["telemetry"]["ctxt"][0])

    def test_reanalyze_saved_run(self):
        import rk1_rtbench
        with tempfile.TemporaryDirectory() as tmp:
            run = self.make_run(tmp, "1.0.0")
            (run / "analysis.json").write_text(json.dumps({"meta": {"desktop_version": "1.0.0", "host": "192.168.137.100",
                                                                    "finished_local": "2026-12-07 12:57:13"}}))
            (run / "report.html").write_text("old report", encoding="utf-8")
            self.assertEqual(rk1_rtbench.reanalyze(Path(tmp), ["20261207-124148"]), 0)
            self.assertEqual((run / "report-1.0.0.html").read_text(encoding="utf-8"), "old report")
            self.assertIn('id="rtb-data"', (run / "report.html").read_text(encoding="utf-8"))
            meta = json.loads((run / "analysis.json").read_text(encoding="utf-8"))["meta"]
            self.assertEqual(meta["host"], "192.168.137.100")
            self.assertEqual(meta["desktop_version"], analysis.__version__)
            self.assertIn("reanalyzed_local", meta)
            self.assertEqual(rk1_rtbench.reanalyze(Path(tmp), ["all"]), 0)    # again: the 1.0.0 copy is not overwritten
            self.assertEqual((run / "report-1.0.0.html").read_text(encoding="utf-8"), "old report")
            self.assertEqual(rk1_rtbench.reanalyze(Path(tmp), ["no-such-run"]), 1)


class IsolatedCpus(unittest.TestCase):
    """isolcpus=1-3: the isolated A55 cores are measured, stress runs only on 0 and 4-7 (runner 1.3.0)."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        run = fake_run.main(Path(cls.tmp.name) / "run", seconds=4, scenarios=["idle", "cpu", "memory", "mixed"],
                            backends=["hard", "rt"], isolated=[1, 2, 3])
        cls.data = analyze(run)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_groups(self):
        d = self.data["dims"]
        self.assertEqual(d["groups"], ["A55", "A76", "all", "isolated", "housekeeping"])
        self.assertEqual(d["group_cpus"]["isolated"], [1, 2, 3])
        self.assertEqual(d["group_cpus"]["housekeeping"], [0, 4, 5, 6, 7])
        self.assertEqual(d["group_kind"], {"A55": "type", "A76": "type", "all": "all", "isolated": "isolation", "housekeeping": "isolation"})
        self.assertEqual(d["all_group"], "all")
        self.assertEqual(self.data["labels"]["groups"]["isolated"], "隔离核")
        self.assertIn("rt|1000|isolated|mixed", self.data["cells"])
        self.assertIn(",isolated,mixed,", summary_csv(self.data))

    def test_kpis_put_isolated_first(self):
        self.assertEqual([k["group"] for k in self.data["kpis"]], ["isolated", "housekeeping", "A55", "A76"])
        self.assertEqual(self.data["kpis"][0]["label"], "隔离核")

    def test_isolation_finding(self):
        f = [x for x in self.data["findings"] if x["title"] == "隔离核"]
        self.assertEqual(len(f), 1)
        t = f[0]["text"]
        self.assertEqual(f[0]["level"], "good", t)
        self.assertIn("隔离核 CPU 1-3 与非隔离核 CPU 0,4-7", t)
        self.assertIn("压力进程只运行在非隔离核 CPU 0,4-7 上", t)
        self.assertIn("同为 A55 核相比", t)                     # judged against CPU 0, not the faster A76 cores
        self.assertIn("非隔离的 CPU 0", t)
        self.assertIn("isolcpus=1-3，irqaffinity=0,4-7；未设置 nohz_full=、rcu_nocbs=", t)
        self.assertNotIn("设备中断默认送往", t)                       # default_smp_affinity ff: they go to CPU 0, not isolated
        self.assertEqual(analysis.mask_cpus("00000000,0000000f"), [0, 1, 2, 3])
        self.assertEqual(analysis.mask_cpus("f1"), [0, 4, 5, 6, 7])
        self.assertEqual(analysis.mask_cpus(""), [])

    def test_other_findings_stay_per_core_type(self):
        for f in self.data["findings"]:
            if f["title"] != "隔离核":
                self.assertNotIn("isolated", f["text"], f["title"])
                self.assertNotIn("housekeeping", f["text"], f["title"])

    def test_no_isolation_no_extra_groups(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = analyze(fake_run.main(Path(tmp) / "run", seconds=3, scenarios=["idle", "cpu"], backends=["rt"]))
        self.assertEqual(data["dims"]["groups"], ["A55", "A76", "all"])
        self.assertFalse(any(f["title"] == "隔离核" for f in data["findings"]))

    def test_isolated_but_not_measured(self):
        d = dict(meta=dict(env=dict(isolated_cpus=[1, 2, 3], cmdline="root=/dev/mmcblk0p2 isolcpus=1-3", cpus=[]), plan=dict(load_cpus=[0, 4, 5])),
                 dims=dict(groups=["A55", "A76", "all"], group_cpus={"A55": [0], "A76": [4, 5], "all": [0, 4, 5]}, all_group="all"))
        f = analysis._isolation_findings(d, "rt", 1000, ["cpu"], lambda *a: None, {}, {})
        self.assertEqual(len(f), 1)
        self.assertIn("隔离了 CPU 1-3，本次隔离核没有测量", f[0]["text"])
        self.assertIn("未设置 nohz_full=、rcu_nocbs=。", f[0]["text"])
        d["meta"]["env"].update(isolated_cpus=[0, 1], irq_default_affinity="ff")
        t = analysis._isolation_findings(d, "rt", 1000, ["cpu"], lambda *a: None, {}, {})[0]["text"]
        self.assertIn("设备中断默认送往 CPU 0，它是隔离核", t)

    def test_single_core_type_board(self):
        # QEMU-like board: one core type, isolcpus=2-3; the type group holds every measured CPU
        with tempfile.TemporaryDirectory() as tmp:
            run = fake_run.main(Path(tmp) / "run", seconds=3, scenarios=["idle", "cpu"], backends=["rt"], isolated=[2, 3])
            env = json.loads((run / "env.json").read_text())
            for c in env["cpus"]:
                c["group"] = "A57"
            (run / "env.json").write_text(json.dumps(env))
            data = analyze(run)
        self.assertEqual(data["dims"]["groups"], ["A57", "isolated", "housekeeping"])
        self.assertEqual(data["dims"]["all_group"], "A57")
        text = next(f["text"] for f in data["findings"] if f["title"] == "隔离核")
        self.assertIn("隔离核 CPU 2,3 与非隔离核 CPU 0,1", text)
        self.assertNotIn("同为", text)              # one core type: the groups already compare like with like


class DdrAndKernelConfig(unittest.TestCase):
    DMC = dict(name="dmc", governor="dmc_ondemand", cur_freq="1560000000", min_freq="528000000", max_freq="2112000000",
               available="528000000 1068000000 1560000000 2112000000")

    def test_ddr_states(self):
        self.assertIsNone(analysis._ddr_devfreq({}))                                    # runner before 1.3.0
        x = analysis._ddr_devfreq(dict(devfreq=[self.DMC]))
        self.assertTrue(x["scaling"])
        self.assertIn("528/1068/1560/2112 MHz", x["text"])
        self.assertFalse(analysis._ddr_devfreq(dict(devfreq=[dict(self.DMC, governor="userspace")]))["scaling"])
        self.assertFalse(analysis._ddr_devfreq(dict(devfreq=[dict(self.DMC, min_freq="2112000000")]))["scaling"])
        fixed = analysis._ddr_devfreq(dict(devfreq=[dict(name="fb000000.gpu", governor="simple_ondemand")]))
        self.assertFalse(fixed["scaling"])
        self.assertIn("没有 DDR 设备 dmc", fixed["text"])

    def chip_wide(self, env):
        d = NewFindings().base()
        d["meta"]["env"].update(env)
        d["outliers"]["hard|1000|burst"] = [dict(cpu=c, repeat=1, t=10.959, late=72, cls="busy", state=-1, wake=None) for c in range(8)]
        return analysis._simultaneous_findings(d, {"burst": "间歇突发"}, {"hard": "硬中断定时器"})[0]["text"]

    def test_chip_wide_event_names_the_ddr_state(self):
        self.assertIn("这是最可能的原因", self.chip_wide(dict(devfreq=[self.DMC])))
        self.assertIn("原因不是 DDR 变频", self.chip_wide(dict(devfreq=[])))

    def test_ddr_finding_only_without_chip_wide_event(self):
        d = dict(meta=dict(env=dict(devfreq=[self.DMC])))
        self.assertEqual(analysis._ddr_findings(d, chip_wide=False)[0]["title"], "DDR 动态调频")
        self.assertEqual(analysis._ddr_findings(d, chip_wide=True), [])
        self.assertEqual(analysis._ddr_findings(dict(meta=dict(env=dict(devfreq=[]))), chip_wide=False), [])

    def test_kernel_debug_options(self):
        def f(values):
            return analysis._kconfig_findings(dict(meta=dict(board=dict(kconfig=dict(source="/proc/config.gz", values=values)))))
        light = f(dict(DEBUG_PREEMPT="y", SCHEDSTATS="y", FTRACE="y", PREEMPT_RT="y", HZ="1000"))
        self.assertEqual(light[0]["level"], "info")
        self.assertIn("DEBUG_PREEMPT、SCHEDSTATS", light[0]["text"])
        self.assertNotIn("FTRACE", light[0]["text"])
        heavy = f(dict(PROVE_LOCKING="y", DEBUG_SPINLOCK="y"))
        self.assertEqual(heavy[0]["level"], "warn")
        self.assertIn("PROVE_LOCKING；另有开销较小的：DEBUG_SPINLOCK", heavy[0]["text"])
        self.assertEqual(f(dict(FTRACE="y", DEBUG_PREEMPT="n"))[0]["level"], "good")
        self.assertEqual(analysis._kconfig_findings(dict(meta=dict(board={}))), [])
        self.assertEqual(analysis.kconfig_debug(dict(SLUB_DEBUG="y", LOCK_STAT="y")), {"heavy": ["LOCK_STAT"], "light": []})

    def test_cpu_list_text(self):
        self.assertEqual(analysis.cpu_list_text([0, 1, 2, 3, 5]), "0-3,5")
        self.assertEqual(analysis.cpu_list_text([0, 4, 5, 6, 7]), "0,4-7")
        self.assertEqual(analysis.cpu_list_text([4, 5]), "4,5")
        self.assertEqual(analysis.cpu_list_text([]), "")


class NetworkLinks(unittest.TestCase):
    """Link records of runner 1.5.0: down time inside each measurement window and the finding."""

    S = 1_000_000_000

    def run_with_links(self, root, links_for):
        run = fake_run.main(Path(root) / "run", seconds=4, scenarios=["idle", "cpu", "mixed"], backends=["rt"])
        for f in sorted((run / "cases").glob("*.json")):
            c = json.loads(f.read_text())
            base = 100 * self.S * c["index"]
            c.update(start_mono_ns=base + 2 * self.S, measure_start_ns=base + 3 * self.S, measure_end_ns=base + 7 * self.S)
            ifs = links_for(c["scenario"], base)
            if ifs is not None:
                c["links"] = dict(monitored=True, overrun=False, from_ns=base, to_ns=base + 8 * self.S, interfaces=ifs)
            f.write_text(json.dumps(c))
        return run

    @staticmethod
    def port(name, at_start, events=(), physical=True, control=False):
        return dict(name=name, physical=physical, control=control, at_start=[at_start, "" if at_start == "up" else "carrier"],
                    events=[list(e) for e in events])

    def test_down_time_inside_the_window(self):
        d = analysis._down_in
        S = self.S
        self.assertEqual(d(["up", ""], [], 10 * S, 20 * S), (0.0, 0))
        self.assertEqual(d(["up", ""], [(12 * S, "down", "carrier"), (14.5 * S, "up", "")], 10 * S, 20 * S), (2.5, 2))
        # down before the window and up inside it; a change after the window does not count
        self.assertEqual(d(["up", ""], [(8 * S, "down", "carrier"), (11 * S, "up", ""), (25 * S, "down", "admin")], 10 * S, 20 * S), (1.0, 1))
        # down for the whole window
        self.assertEqual(d(["down", "carrier"], [], 10 * S, 20 * S), (10.0, 0))

    def test_flap_during_a_measurement_is_flagged(self):
        def links(sc, base):
            eth1 = self.port("eth1", "up", [(base + 4 * self.S, "down", "carrier"), (base + 6.5 * self.S, "up", "")] if sc == "cpu" else (),
                             control=True)
            eth0 = self.port("eth0", "down")       # no cable for the whole run: not a finding
            veth = self.port("docker0", "up", [(base + 4 * self.S, "down", "admin")], physical=False)
            # eth2 changes only during the warm-up of the mixed case
            eth2 = self.port("eth2", "up", [(base + 2.5 * self.S, "down", "carrier"), (base + 2.8 * self.S, "up", "")] if sc == "mixed" else ())
            return [eth0, eth1, eth2, veth]
        with tempfile.TemporaryDirectory() as tmp:
            data = analyze(self.run_with_links(tmp, links))
        lk = data["links"]
        ports = {i["name"]: i for i in lk["interfaces"]}
        self.assertTrue(ports["eth1"]["control"] and ports["eth1"]["ever_up"])
        self.assertFalse(ports["eth0"]["ever_up"])
        cpu = next(c for c in data["cases"] if c["scenario"] == "cpu")
        self.assertEqual(cpu["link_down"], {"eth1": 2.5})
        mixed = next(c for c in data["cases"] if c["scenario"] == "mixed")
        self.assertEqual(mixed["link_down"], {})
        rows = {r["name"]: r for r in lk["cases"][str(cpu["index"])]}
        self.assertEqual(rows["eth1"]["events"], [[1.0, "down", "carrier"], [3.5, "up", ""]])
        f = [x for x in data["findings"] if x["title"] == "测试期间网口断开"]
        self.assertEqual(len(f), 1)
        self.assertEqual(f[0]["level"], "warn")
        self.assertIn("eth1（电脑经此网口连接板子）在 1 个工况的测量期间断开", f[0]["text"])
        self.assertIn("2.5 秒", f[0]["text"])
        self.assertIn("SSH 流量同样中断", f[0]["text"])
        for name in ("eth0", "docker0", "eth2"):
            self.assertNotIn(name, f[0]["text"])
        with tempfile.TemporaryDirectory() as tmp2:
            page = build_report(data, Path(tmp2) / "report.html").read_text(encoding="utf-8")
        self.assertIn("测试期间网口断开", page)

    def test_stable_links(self):
        def links(sc, base):
            eth2 = self.port("eth2", "up", [(base + 2.5 * self.S, "down", "carrier"), (base + 2.8 * self.S, "up", "")] if sc == "mixed" else ())
            return [self.port("eth1", "up", control=True), self.port("eth0", "down"), eth2]
        with tempfile.TemporaryDirectory() as tmp:
            data = analyze(self.run_with_links(tmp, links))
        f = [x for x in data["findings"] if x["title"] == "网口链路"]
        self.assertEqual(len(f), 1)
        self.assertEqual(f[0]["level"], "good")
        self.assertIn("eth1、eth2 的链路一直保持连接", f[0]["text"])
        self.assertIn("eth2 只在工况之间", f[0]["text"])
        self.assertFalse(any(x["title"] == "测试期间网口断开" for x in data["findings"]))

    def test_runs_without_link_records(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = analyze(self.run_with_links(tmp, lambda sc, base: None))
        self.assertIsNone(data["links"])
        self.assertFalse(any(x["title"] in ("网口链路", "测试期间网口断开") for x in data["findings"]))
        self.assertTrue(all(c["link_down"] == {} for c in data["cases"]))
        with tempfile.TemporaryDirectory() as tmp2:
            build_report(data, Path(tmp2) / "report.html")


class DesktopJob(unittest.TestCase):
    """Plan validation and kernel config reading (needs paramiko, as the desktop does)."""

    @classmethod
    def setUpClass(cls):
        try:
            from rtbench import job
        except ImportError as e:
            raise unittest.SkipTest(f"paramiko not installed: {e}")
        cls.job = job

    def test_cpu_lists(self):
        vp = self.job.validate_plan
        base = dict(scenarios=["idle"], backends=["rt"])
        p = vp(base)
        self.assertEqual((p["cpus"], p["load_cpus"]), ("all", "auto"))
        self.assertEqual(vp(dict(base, cpus="auto", load_cpus="0,4-7"))["load_cpus"], "0,4-7")
        for bad in ("1--3", "a-b", "0;1", "all,1"):
            with self.assertRaises(self.job.JobError):
                vp(dict(base, load_cpus=bad))

    def test_kernel_config_from_proc_and_boot(self):
        import gzip
        text = "\n".join(["CONFIG_PREEMPT_RT=y", "CONFIG_HZ=1000", "# CONFIG_DEBUG_PREEMPT is not set",
                          "CONFIG_SCHEDSTATS=y", "CONFIG_UNRELATED=y", 'CONFIG_CMDLINE=""']) + "\n"
        j = self.job.Job.__new__(self.job.Job)
        j.board = dict(kernel_release="5.10.0-rk1-rt62")
        calls = []

        def fake(cmd, timeout=60):
            calls.append(cmd)
            if "/proc/config.gz" in cmd:
                return 0, gzip.compress(text.encode()) if proc else b""
            return 0, text.encode() if "/boot/config-5.10.0-rk1-rt62" in cmd else b""
        j._exec_bytes = fake
        proc = True
        kc = j._kernel_config()
        self.assertEqual(kc["source"], "/proc/config.gz")
        self.assertEqual(kc["values"], {"PREEMPT_RT": "y", "HZ": "1000", "DEBUG_PREEMPT": "n", "SCHEDSTATS": "y"})
        proc = False
        self.assertEqual(j._kernel_config()["source"], "/boot/config-5.10.0-rk1-rt62")
        j._exec_bytes = lambda cmd, timeout=60: (0, b"")
        self.assertIsNone(j._kernel_config())

    def follow(self, sessions):
        """Run Job._follow against scripted tail sessions; the runner has already exited."""
        import socket
        import types
        job = self.job

        class Chan:
            def __init__(self, script):
                self.script = list(script)

            def settimeout(self, t):
                pass

            def exec_command(self, cmd):
                self.cmd = cmd

            def recv(self, n):
                item = self.script.pop(0) if self.script else socket.timeout()
                if isinstance(item, Exception):
                    raise item
                return item

            def close(self):
                pass

        chans = [Chan(x) for x in sessions]
        clock = [1000.0]

        def now():
            clock[0] += 4.0          # every look at the clock is 4 s later: the 15 s liveness check comes quickly
            return clock[0]
        j = job.Job.__new__(job.Job)
        j.bus, j.log_file, j.id, j.remote_pid, j.remote_out = job.EventBus(), None, "t", 4242, "/data/x"
        j.client = types.SimpleNamespace(get_transport=lambda: types.SimpleNamespace(open_session=lambda: chans.pop(0)))
        j._alive = lambda: False
        j._exec = lambda cmd, timeout=60: (0, "", "")
        real = job.time
        job.time = types.SimpleNamespace(time=now, sleep=lambda s: None)
        try:
            return j._follow(), chans
        finally:
            job.time = real

    def test_link_events_reach_the_page_and_the_log(self):
        job = self.job
        j = job.Job.__new__(job.Job)
        j.bus, j.log_file, j.id = job.EventBus(), None, "t"
        j._board_event(dict(type="link", t=12.5, ifname="eth1", state="down", why="carrier", physical=True, control=True))
        j._board_event(dict(type="link", t=13.0, ifname="docker0", state="down", why="admin", physical=False, control=False))
        j._board_event(dict(type="link", t=15.0, ifname="eth1", state="up", why="", physical=True, control=True))
        types_ = [e["type"] for e in j.bus.events]
        self.assertEqual(types_.count("board_link"), 3)
        logs = [e for e in j.bus.events if e["type"] == "log"]
        self.assertEqual(len(logs), 2)
        self.assertEqual(logs[0]["level"], "warn")
        self.assertIn("板上网口 eth1 链路断开：对端无链路", logs[0]["msg"])
        self.assertIn("电脑经此网口连接板子", logs[0]["msg"])
        self.assertIn("链路恢复", logs[1]["msg"])

    def test_follow_reads_the_last_events_after_the_runner_exits(self):
        import socket
        start = b'{"type":"start"}\n{"type":"case_end","index":1}\n'
        # session 1: the final line has not arrived when the liveness check finds the runner gone;
        # session 2 (read once more) delivers it, then tail exits
        final, left = self.follow([[start] + [socket.timeout()] * 6, [b'{"type":"done","status":"finished"}\n', b""]])
        self.assertEqual(final, "finished")
        self.assertEqual(left, [])
        # a real crash: nothing more arrives in the last pass
        final, _ = self.follow([[start] + [socket.timeout()] * 6, [b""]])
        self.assertEqual(final, "crashed")


if __name__ == "__main__":
    unittest.main(verbosity=2)
