#!/usr/bin/env python3
"""Build the full RK1 project template for Windows (DDS publish/subscribe, callbacks, MB_DDF tools,
CPU affinity, priorities, real-time loops):

  python3 tools/build_rk1_full_template.py OUTPUT_DIR

Output (a new folder): rk1-app-template-full.zip, README.md, SHA256SUMS. Reproducible.

The template is the minimal template (tools/rk1-app-template/: build.ps1, debug.ps1, CMakeLists.txt,
config, .vscode) with the files of tools/rk1-app-template-full/ on top. Scripts and build files exist
only once, in the minimal template; REPLACED lists the few files the overlay may replace.
It needs the sysroot package of deliverables/rk1-oe2203sp3-rt62/20261228-2214-win2/ on the developer's PC.
"""
import argparse
import os
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_rk1_sysroot_pkg as pkg  # noqa: E402  (file forms for Windows, zip writer, checks)

OVERLAY = Path(__file__).resolve().parent / "rk1-app-template-full"
OVERVIEW = Path(__file__).resolve().parent / "rk1-app-template-full-overview.md"
NAME = "rk1-app-template-full"
REPLACED = {".gitignore", "README.md", "config/user-libraries.cmake", "src/main.cpp"}


def sources(folder):
    return {p.relative_to(folder).as_posix(): p for p in sorted(folder.rglob("*")) if p.is_file()}


def assemble(top):
    """Write the template tree below top (…/rk1-app-template-full)."""
    base, overlay = sources(pkg.APP_TEMPLATES), sources(OVERLAY)
    both = base.keys() & overlay.keys()
    pkg.w.require(both == REPLACED, f"overlay and minimal template share {sorted(both)}, expected {sorted(REPLACED)}")
    for name, src in {**base, **overlay}.items():
        pkg.install_file(src, top / name)
    return pkg.windows_checks(top, 120)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", type=Path, help="new output folder")
    out = parser.parse_args().output.resolve()
    pkg.w.require(not out.exists(), f"choose a new output folder: {out}")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rk1-full-template-", dir=out.parent) as tmp:
        files = assemble(Path(tmp) / "tree" / NAME)
        ready = Path(tmp) / "ready"
        ready.mkdir()
        archive = ready / f"{NAME}.zip"
        pkg.write_zip(Path(tmp) / "tree" / NAME, files, archive)
        shutil.copyfile(OVERVIEW, ready / "README.md")
        (ready / "SHA256SUMS").write_text(f"{pkg.w.sha(archive)}  {archive.name}\n")
        os.rename(ready, out)
    print(f"{out / (NAME + '.zip')}: {len(files)} files")
    print((out / "SHA256SUMS").read_text().strip())


if __name__ == "__main__":
    main()
