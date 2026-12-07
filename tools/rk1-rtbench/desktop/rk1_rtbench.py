#!/usr/bin/env python3
"""RK1 real-time bench (desktop): start the local web UI, or re-analyse saved runs.

    python rk1_rtbench.py [--port 8765] [--data DIR] [--no-browser]
    python rk1_rtbench.py [--data DIR] --reanalyze RUN [RUN ...]   (RUN: run id, run directory, or "all")
"""
import argparse
import json
import shutil
import sys
from datetime import datetime
from pathlib import Path

if sys.version_info < (3, 9):
    sys.exit("需要 Python 3.9 或更新版本")

sys.path.insert(0, str(Path(__file__).resolve().parent))


def reanalyze(data_dir, targets):
    """Rebuild analysis.json, summary.csv and report.html of saved runs from their raw data (no board needed)."""
    from rtbench import __version__
    from rtbench.analysis import analyze, summary_csv
    from rtbench.report import build_report

    runs_dir = Path(data_dir) / "runs"
    if targets == ["all"]:
        dirs = sorted(p for p in runs_dir.iterdir() if (p / "raw" / "env.json").exists()) if runs_dir.is_dir() else []
        if not dirs:
            print(f"{runs_dir} 中没有已保存的测试")
            return 1
    else:
        dirs = [Path(t) if (Path(t) / "raw").is_dir() else runs_dir / t for t in targets]
    rc = 0
    for d in dirs:
        raw = d / "raw"
        if not (raw / "env.json").exists():
            print(f"找不到测试数据：{d}（需要测试编号，或包含 raw 目录的测试目录）")
            rc = 1
            continue
        old = {}
        try:
            old = json.loads((d / "analysis.json").read_text(encoding="utf-8")).get("meta", {})
        except (OSError, ValueError):
            pass
        extra = {k: old[k] for k in ("job_id", "host", "finished_local", "board") if k in old}
        extra.update(desktop_version=__version__, reanalyzed_local=datetime.now().strftime("%Y-%m-%d %H:%M:%S"))
        try:
            data = analyze(raw, meta_extra=extra)
        except (OSError, ValueError, KeyError) as e:
            print(f"分析失败：{d}：{e}")
            rc = 1
            continue
        report = d / "report.html"
        kept = None
        if report.exists():
            kept = d / f"report-{old.get('desktop_version') or 'previous'}.html"
            if kept.exists():
                kept = None
            else:
                shutil.copy2(report, kept)
        (d / "analysis.json").write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
        (d / "summary.csv").write_text(summary_csv(data), encoding="utf-8-sig")
        build_report(data, report)
        print(f"已重新生成 {report}" + (f"（原报告保留为 {kept.name}）" if kept else ""))
    return rc


def main():
    ap = argparse.ArgumentParser(description="RK1 实时性测试台（电脑端）")
    ap.add_argument("--port", type=int, default=8765, help="本机网页端口（默认 8765，被占用时自动后移）")
    ap.add_argument("--listen", default="127.0.0.1", help="监听地址，默认只允许本机访问")
    ap.add_argument("--data", type=Path, default=Path.home() / "RK1-RTBench", help="测试数据与报告的保存目录")
    ap.add_argument("--no-browser", action="store_true", help="不自动打开浏览器")
    ap.add_argument("--reanalyze", nargs="+", metavar="RUN",
                    help="用当前版本重新分析已保存的测试并重新生成报告，不连接板子。RUN 为测试编号（如 20261207-124148）、测试目录，或 all")
    a = ap.parse_args()
    if a.reanalyze:
        sys.exit(reanalyze(a.data, a.reanalyze))
    try:
        import paramiko  # noqa: F401
    except ImportError:
        sys.exit("缺少 paramiko：请先执行  python -m pip install -r requirements.txt")
    from rtbench.server import serve
    serve(a.data, host=a.listen, port=a.port, open_browser=not a.no_browser)


if __name__ == "__main__":
    main()
