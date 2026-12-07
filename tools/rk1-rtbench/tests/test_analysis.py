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
        self.assertIn("irqaffinity", f[0]["text"])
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


if __name__ == "__main__":
    unittest.main(verbosity=2)
