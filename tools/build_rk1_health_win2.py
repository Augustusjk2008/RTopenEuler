#!/usr/bin/env python3
"""Adds the health service's protocol header and board query to the Windows package.

usage: build_rk1_health_win2.py BUNDLE OUT [--base WIN2_FOLDER]

BUNDLE: rk1-uav-health-VERSION-rk1-aarch64.tar.gz, next to its SHA256SUMS. OUT: a new folder, for example
deliverables/rk1-oe2203sp3-rt62/20261227-0355-win2; it gets the three archives and SHA256SUMS. Everything else in the
sysroot archive stays byte for byte as in the base package, and the two project templates are copied. The result is
reproducible. The client library is not part of the Windows package.
"""
import argparse
import hashlib
import io
import json
import shutil
import tarfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RELEASES = ROOT / "deliverables/rk1-oe2203sp3-rt62"
SOURCES = ROOT / "tools/uav-health/windows"
SYSROOT_ZIP = "rk1-sysroot-oe2203sp3-k5.10.zip"
TEMPLATES = ("rk1-app-template.zip", "rk1-app-template-full.zip")
HEADER = "usr/local/include/rk1/uav_health_protocol.h"
DATE = (2026, 12, 27, 0, 0, 0)

# Text of the package's README.md and what follows it from now on
README = {
    "| `tools\\ninja.exe` | 编译工具 Ninja 1.13.2 |\n":
        "| `tools\\rk1-healthctl.cmd` | 查看板子的健康报告：通过 SSH 运行板上的 `rk1-healthctl` |\n"
        "| `sysroot\\usr\\local\\include\\rk1\\uav_health_protocol.h` | 健康服务 {version} 的协议定义，用于自行解析健康报告 |\n",
    "本包保留小写的一个，清单见 `manifest.json`。普通应用不会用到。\n":
        "- **健康服务**：`tools\\rk1-healthctl.cmd` 默认连接 `root@192.168.137.100`，可以加 `-RemoteHost`、`-RemoteUser` "
        "和 `-Json`。退出代码 0 正常，1 只有警告，2 有错误，3 服务没有应答，255 连不上板子。把应用登记到健康服务要用客户端库，"
        "它在 Linux SDK 和板上安装包（`rk1-uav-health-{version}-rk1-aarch64.tar.gz`）中，本包不含。\n",
}


def require(good, message):
    if not good:
        raise SystemExit(f"build_rk1_health_win2.py: {message}")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def windows_text(path, bom):
    """CRLF, and exactly one BOM where Windows PowerShell 5.1 needs it"""
    text = path.read_text(encoding="utf-8")
    require("\r" not in text and not text.startswith("\ufeff"), f"{path} must be stored with LF and without a BOM")
    require(bom or text.isascii(), f"{path} must be ASCII")
    return (b"\xef\xbb\xbf" if bom else b"") + text.replace("\n", "\r\n").encode()


def add_health(source, bundle):
    """The sysroot archive with the new files, as bytes"""
    with tarfile.open(bundle) as archive:
        top = bundle.name[:-len(".tar.gz")]
        header = archive.extractfile(f"{top}/{HEADER}").read()
        version = json.load(archive.extractfile(f"{top}/manifest.json"))["version"]
    added = {
        f"rk1-sysroot/sysroot/{HEADER}": header,
        "rk1-sysroot/tools/rk1-healthctl.cmd": windows_text(SOURCES / "rk1-healthctl.cmd", bom=False),
        "rk1-sysroot/tools/rk1-healthctl.ps1": windows_text(SOURCES / "rk1-healthctl.ps1", bom=True),
    }
    with zipfile.ZipFile(source) as archive:
        members = [(info, archive.read(info)) for info in archive.infolist()]
    require(not added.keys() & {info.filename for info, _ in members}, f"{source} has these files already")
    changed = {}
    for info, data in members:
        if info.filename == "rk1-sysroot/README.md":
            text = data.decode()
            for before, new in README.items():
                require(text.count(before) == 1, f"the README of the package has changed: {before!r}")
                text = text.replace(before, before + new.replace("{version}", version))
            changed[info.filename] = text.encode()
    require("rk1-sysroot/README.md" in changed, "the package has no README.md")
    name = "rk1-sysroot/manifest.json"
    contents = {info.filename: changed.get(info.filename, data) for info, data in members} | added
    manifest = json.loads(contents[name])
    manifest["inputs"]["uav_health"] = {"file": bundle.name, "sha256": sha256(bundle.read_bytes()), "version": version}
    manifest["windows_changes"]["added"] += [f"{HEADER} (protocol of the health service {version})",
                                             "tools/rk1-healthctl.cmd and .ps1 (health report of the board over ssh)"]
    manifest["files"] = len(contents)
    manifest["bytes"] = sum(len(data) for member, data in contents.items() if member != name)
    changed[name] = (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode()

    for member, data in added.items():
        info = zipfile.ZipInfo(member, DATE)
        info.create_system, info.external_attr = 0, 0x20
        members.append((info, data))
    result = io.BytesIO()
    with zipfile.ZipFile(result, "w") as archive:
        for info, data in members:
            if info.filename in changed:
                info.date_time = DATE
            archive.writestr(info, changed.get(info.filename, data), zipfile.ZIP_DEFLATED, 9)

    # Read it back: nothing but the intended differences
    with zipfile.ZipFile(source) as old, zipfile.ZipFile(result) as new:
        require(new.testzip() is None, "the new archive cannot be read")
        before = {info.filename: old.read(info) for info in old.infolist()}
        after = {info.filename: new.read(info) for info in new.infolist()}
        require(after.keys() - before.keys() == added.keys() and not before.keys() - after.keys(), "other files than intended")
        require({n for n in before if before[n] != after[n]} == {"rk1-sysroot/README.md", name}, "other changes than intended")
        script = after["rk1-sysroot/tools/rk1-healthctl.ps1"]
        require(script.count(b"\xef\xbb\xbf") == 1 and script.startswith(b"\xef\xbb\xbf"), "the script needs exactly one BOM")
        require(script.count(b"\n") == script.count(b"\r\n"), "the script needs CRLF")
    return result.getvalue(), version


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--base", type=Path, default=RELEASES / "20261225-2000-win2")
    args = parser.parse_args()
    require(not args.out.exists(), f"choose a new folder: {args.out}")
    for path in (args.bundle, *(args.base / name for name in (SYSROOT_ZIP, *TEMPLATES))):   # start from what was published
        line = f"{sha256(path.read_bytes())}  {path.name}"
        require(line in (path.parent / "SHA256SUMS").read_text().splitlines(), f"{path} differs from its SHA256SUMS")
    data, version = add_health(args.base / SYSROOT_ZIP, args.bundle)

    args.out.mkdir(parents=True)
    (args.out / SYSROOT_ZIP).write_bytes(data)
    for name in TEMPLATES:
        shutil.copyfile(args.base / name, args.out / name)
    names = sorted((SYSROOT_ZIP, *TEMPLATES))
    (args.out / "SHA256SUMS").write_text("".join(f"{sha256((args.out / n).read_bytes())}  {n}\n" for n in names))
    print(f"{args.out}: health service {version}\n{(args.out / 'SHA256SUMS').read_text()}", end="")


if __name__ == "__main__":
    main()
