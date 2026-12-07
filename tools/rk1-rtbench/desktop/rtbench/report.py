"""Assemble the self-contained report HTML (styles, renderer, Chart.js and data inlined; works offline)."""
import html
import json
from pathlib import Path

WEB = Path(__file__).resolve().parents[1] / "web"


def _inline_json(data):
    # Safe inside <script type="application/json">: no closing tag or HTML comment can be formed.
    return (json.dumps(data, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
            .replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026"))


def _script(text):
    # A literal "</script" would end the inline element; the bundled sources never need one.
    return text.replace("</script", "<\\/script")


def build_report(data, out_path):
    template = (WEB / "report.html").read_text(encoding="utf-8")
    css = (WEB / "report.css").read_text(encoding="utf-8")
    js = (WEB / "report.js").read_text(encoding="utf-8")
    chart = (WEB / "vendor/chart.umd.js").read_text(encoding="utf-8").split("//# sourceMappingURL=")[0]
    meta = data.get("meta", {})
    title = f"实时性测试报告 · {meta.get('label') or meta.get('run_id') or ''}"
    page = (template.replace("{{TITLE}}", html.escape(title))
            .replace("{{CSS}}", css)
            .replace("{{CHARTJS}}", _script(chart))
            .replace("{{RENDERER}}", _script(js))
            .replace("{{DATA}}", _inline_json(data)))
    out_path = Path(out_path)
    tmp = out_path.with_suffix(".tmp")
    tmp.write_text(page, encoding="utf-8")
    tmp.replace(out_path)
    return out_path
