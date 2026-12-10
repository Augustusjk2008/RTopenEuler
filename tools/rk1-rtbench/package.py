#!/usr/bin/env python3
"""Package the desktop application (with the board bundle) as one ZIP for delivery.

usage: package.py OUTPUT_DIR
Writes RK1-RTBench-<version>.zip and SHA256SUMS; refuses an existing output directory.
"""
import hashlib
import json
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
DESKTOP = HERE / "desktop"
SKIP_DIRS = {"__pycache__", ".venv"}
FIXED_TIME = (2026, 12, 7, 0, 0, 0)


def files():
    out = []
    for p in sorted(DESKTOP.rglob("*")):
        rel = p.relative_to(DESKTOP)
        if p.is_dir() or any(part in SKIP_DIRS for part in rel.parts) or p.suffix in (".pyc", ".tmp"):
            continue
        out.append((p, rel.as_posix()))
    out.append((HERE / "README.md", "README.md"))
    return out


def main():
    dest = Path(sys.argv[1]).resolve()
    if dest.exists():
        sys.exit(f"output exists: {dest}")
    manifest = json.loads((DESKTOP / "board-bundle/manifest.json").read_text())
    for name, digest in manifest["files"].items():
        if hashlib.sha256((DESKTOP / "board-bundle" / name).read_bytes()).hexdigest() != digest:
            sys.exit(f"board bundle {name} does not match its manifest")
    from importlib.util import spec_from_file_location, module_from_spec
    spec = spec_from_file_location("rtbench", DESKTOP / "rtbench/__init__.py")
    mod = module_from_spec(spec)
    spec.loader.exec_module(mod)
    version = mod.__version__
    top = f"RK1-RTBench-{version}"
    dest.mkdir(parents=True)
    zpath = dest / f"{top}.zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for path, rel in files():
            info = zipfile.ZipInfo(f"{top}/{rel}", FIXED_TIME)
            mode = 0o755 if rel in ("start.sh", "rk1_rtbench.py", "board-bundle/rk1-rtbench") else 0o644
            info.external_attr = (0o100000 | mode) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, path.read_bytes())
    digest = hashlib.sha256(zpath.read_bytes()).hexdigest()
    (dest / "SHA256SUMS").write_text(f"{digest}  {zpath.name}\n")
    print(json.dumps(dict(zip=str(zpath), sha256=digest, bytes=zpath.stat().st_size, version=version,
                          board_tool=manifest["tool_version"], kernels=[m["kernel_uts_version"] for m in manifest["modules"]]), ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
