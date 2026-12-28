#!/usr/bin/env python3
"""package.py OUT_DIR: the released package of the topic library.

Writes OUT_DIR (a new folder) with mbddf-topic-<version>.zip and SHA256SUMS. Below mbddf-topic-<version>/ the zip
holds this folder (without this script) and the framework document as docs/mbddf-topic-framework.md, so the package
is complete without the repository. Reproducible: the same sources give the same bytes.

The version is LIBRARY_VERSION of include/mbddf_topic.h. The header comment, CMakeLists.txt and README.md must name
the same version, and DATES below must have its date: a changed library needs a new version, never a second
package of an old one.
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
DOC = HERE.parents[1] / "docs" / "mbddf-topic-framework.md"
# version: the date of every file in its zip
DATES = {"1.0.0": (2026, 12, 23, 0, 0, 0), "1.0.1": (2026, 12, 24, 0, 0, 0),
         "1.1.0": (2026, 12, 28, 0, 0, 0)}
SKIP = {"package.py"}


def require(ok, message):
    if not ok:
        sys.exit(f"package.py: {message}")


def versions():
    header = (HERE / "include/mbddf_topic.h").read_text(encoding="utf-8")
    found = re.findall(r'^constexpr char LIBRARY_VERSION\[\] = "(\d+\.\d+\.\d+)";', header, re.M)
    require(len(found) == 1, "include/mbddf_topic.h must define LIBRARY_VERSION once")
    version = found[0]
    document = re.match(r"# .* (V\d+\.\d+)\n", DOC.read_text(encoding="utf-8"))
    require(document, f"{DOC} does not begin with a title that ends with its version")
    readme = (HERE / "README.md").read_text(encoding="utf-8")
    require(f" * @version {version}\n" in header, "the @version line of the header differs from LIBRARY_VERSION")
    require(f"project(mbddf_topic VERSION {version} " in (HERE / "CMakeLists.txt").read_text(encoding="utf-8"),
            "the version of CMakeLists.txt differs from LIBRARY_VERSION")
    require(f"本库的版本是 {version}" in readme, "README.md does not name LIBRARY_VERSION")
    require(f"{document[1]}）" in header.split("*/")[0] and document[1] in readme,
            f"the header comment or README.md does not name the document version {document[1]}")
    require(version in DATES, f"add the date of version {version} to DATES")
    return version


def members():
    """(name in the package, source file) in the order of the zip."""
    out = []
    for path in sorted(HERE.rglob("*")):
        rel = path.relative_to(HERE)
        if path.is_dir() or "__pycache__" in rel.parts or path.suffix == ".pyc" or rel.as_posix() in SKIP:
            continue
        require(path.is_file() and not path.is_symlink(), f"not a plain file: {rel}")
        out.append((rel.as_posix(), path))
    out.append(("docs/mbddf-topic-framework.md", DOC))
    names = [name for name, _ in out]
    require(len(set(names)) == len(names), "this folder has a docs/mbddf-topic-framework.md of its own")
    for needed in ("include/mbddf_topic.h", "README.md", "CMakeLists.txt", "tests/topic_selftest.cpp"):
        require(needed in names, f"{needed} is missing")
    for name, path in out:
        data = path.read_bytes()
        require(not data.startswith(b"\xef\xbb\xbf") and b"\r" not in data, f"{name}: BOM or CR line ends")
        data.decode("utf-8")
    return sorted(out)


def write_zip(archive, top, files, date):
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, path in files:
            info = zipfile.ZipInfo(f"{top}/{name}", date_time=date)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 3   # Unix: the mode below is kept by unzip
            info.external_attr = (0o100000 | (0o755 if os.access(path, os.X_OK) else 0o644)) << 16
            z.writestr(info, path.read_bytes(), compresslevel=9)
    with zipfile.ZipFile(archive) as z:
        require(z.testzip() is None, "the zip does not read back")
        require([i.filename for i in z.infolist()] == [f"{top}/{name}" for name, _ in files], "zip members differ")
        for name, path in files:
            require(z.read(f"{top}/{name}") == path.read_bytes(), f"{name} differs in the zip")


def main():
    require(len(sys.argv) == 2, "usage: package.py OUT_DIR   (a new folder)")
    out = Path(sys.argv[1]).resolve()
    require(not out.exists(), f"choose a new output folder: {out}")
    version = versions()
    check = subprocess.run([sys.executable, "-I", str(HERE / "tests/check_doc.py"), str(DOC),
                            str(HERE / "include/mbddf_topic.h"), str(HERE / "examples/device_state.h")])
    require(check.returncode == 0, "the definitions of the document differ from the library")
    files = members()
    top = f"mbddf-topic-{version}"
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".mbddf-topic-", dir=out.parent) as tmp:
        ready = Path(tmp) / "ready"
        ready.mkdir()
        archive = ready / f"{top}.zip"
        write_zip(archive, top, files, DATES[version])
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        (ready / "SHA256SUMS").write_text(f"{digest}  {archive.name}\n")
        os.rename(ready, out)
    print(f"{out / archive.name}: {len(files)} files, {(out / archive.name).stat().st_size} bytes")
    print(f"{digest}  {archive.name}")


if __name__ == "__main__":
    main()
