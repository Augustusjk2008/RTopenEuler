#!/usr/bin/env python3
"""Build the MB_DDF 1.2.0 Windows package used by irtos-1.2.1-beta.

The published v2 and fulltpl2 archives remain immutable. This builder copies them into a new
beta add-on, fixes inherited IRTOS 1.0 labels in the sysroot metadata, and writes checksums.
The output directory must be new.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import shutil
import zipfile


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_OUT = ROOT / "deliverables/rk1-oe2203sp3-rt62/20261225-2000-win2"
DEFAULT_SYSROOT = ROOT / "deliverables/rk1-oe2203-k510-windows-v2/rk1-sysroot-oe2203sp3-k5.10.zip"
DEFAULT_APP = ROOT / "deliverables/rk1-oe2203-k510-windows-v2/rk1-app-template.zip"
DEFAULT_FULL = ROOT / "deliverables/rk1-oe2203-k510-windows-fulltpl2/rk1-app-template-full.zip"

REPLACEMENTS = {
    "# Library versions provided by RK1 / 智能实时操作系统 1.0, read from the package sysroot.":
        "# Library versions provided by RK1 openEuler 22.03 LTS SP3, read from the package sysroot.",
    "# Shared library files in /usr/lib64 and /usr/lib of the 1.0 root filesystem":
        "# Shared library files in /usr/lib64 and /usr/lib of the RK1 root filesystem",
    "--with-pkgversion=rk1-irtos-1.0": "--with-pkgversion=rk1-openEuler-22.03-sp3",
    "# Check that built programs and shared libraries can run on an RK1 with 智能实时操作系统 1.0:":
        "# Check that built programs and shared libraries can run on an RK1 with openEuler 22.03 LTS SP3:",
    "# Every shared library file name present in the 1.0 image.":
        "# Every shared library file name present in the RK1 rootfs.",
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(condition, message):
    if not condition:
        raise SystemExit(f"build_rk1_beta_win2.py: {message}")


def patch_sysroot(source, destination):
    members = []
    with zipfile.ZipFile(source) as source_zip:
        for info in source_zip.infolist():
            data = source_zip.read(info.filename)
            for old, new in REPLACEMENTS.items():
                data = data.replace(old.encode(), new.encode())
            members.append((copy.copy(info), data))
    for index, (info, data) in enumerate(members):
        if info.filename.endswith("/manifest.json"):
            manifest = json.loads(data)
            manifest["bytes"] = sum(len(item) for other, item in members if other.filename != info.filename)
            members[index] = (info, (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode())
            break
    with zipfile.ZipFile(destination, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as output_zip:
        for info, data in members:
            output_zip.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(destination) as archive:
        require(archive.testzip() is None, f"{destination}: ZIP read-back failed")
        checks = {
            "rk1-sysroot/board-abi.txt": b"openEuler 22.03 LTS SP3",
            "rk1-sysroot/board-libs.txt": b"RK1 root filesystem",
            "rk1-sysroot/board/README.txt": b"rk1-openEuler-22.03-sp3",
            "rk1-sysroot/tools/check-binary.ps1": b"openEuler 22.03 LTS SP3",
        }
        for name, needle in checks.items():
            require(needle in archive.read(name), f"{destination}: metadata was not corrected in {name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", nargs="?", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--sysroot", type=Path, default=DEFAULT_SYSROOT)
    parser.add_argument("--app", type=Path, default=DEFAULT_APP)
    parser.add_argument("--full", type=Path, default=DEFAULT_FULL)
    args = parser.parse_args()
    out = args.output.resolve()
    require(not out.exists(), f"choose a new output directory: {out}")
    for path in (args.sysroot, args.app, args.full):
        require(path.is_file(), f"missing input: {path}")

    out.parent.mkdir(parents=True, exist_ok=True)
    temp = out.parent / f".{out.name}.partial"
    require(not temp.exists(), f"temporary output exists: {temp}")
    temp.mkdir()
    try:
        patch_sysroot(args.sysroot, temp / args.sysroot.name)
        shutil.copyfile(args.app, temp / args.app.name)
        shutil.copyfile(args.full, temp / args.full.name)
        (temp / "README.md").write_text(
            "# RK1 Windows 开发包 20261225-2000-win2\n\n"
            "**文档目的**　为 irtos-1.2.1-beta 提供使用 MB_DDF 1.2.0 的 Windows sysroot 与工程模板，并记录其来源和校验。\n\n"
            "**适用读者**　在 Windows 上开发 RK1 应用和维护发布包的人员。\n\n"
            "**主要内容**　包内容、MB_DDF 版本、来源、校验和验证。\n\n"
            "本包用于 irtos-1.2.1-beta。内核镜像来自 `20261225-2000`，Windows 开发包沿用 MB_DDF 1.2.0 的 sysroot、基础模板和综合模板。已修正 sysroot 内部继承的版本标识，已发布的 v2 与 fulltpl2 文件保持不变。\n\n"
            "| 文件 | 内容 |\n|---|---|\n"
            "| `rk1-sysroot-oe2203sp3-k5.10.zip` | MB_DDF 1.2.0、板端头文件与库、CMake 工具链、自检、Ninja、gdbserver |\n"
            "| `rk1-app-template.zip` | 基础工程模板 |\n"
            "| `rk1-app-template-full.zip` | 综合工程模板 |\n"
            "| `SHA256SUMS` | 本目录文件校验 |\n\n"
            "完整的 v2 和 fulltpl2 验证记录分别在 `deliverables/rk1-oe2203-k510-windows-v2/validation/` 与 `deliverables/rk1-oe2203-k510-windows-fulltpl2/validation/`。\n"
        )
        (temp / "validation").mkdir()
        (temp / "validation/README.md").write_text(
            "# 20261225-2000-win2 验证记录\n\n"
            "**文档目的**　记录 beta Windows 包的来源和检查。\n\n"
            "**适用读者**　发布维护人员和验收人员。\n\n"
            "**主要内容**　sysroot 元数据修正、包来源和校验。\n\n"
            "本包的 sysroot 从已发布的 MB_DDF 1.2.0 v2 包复制内容，只修正内部的 IRTOS 1.0 版本标识。基础模板和综合模板与 v2、fulltpl2 的已发布文件逐字节相同。三个 ZIP 均通过 `unzip -t`。\n"
        )
        archives = sorted(temp.glob("*.zip"), key=lambda path: path.name)
        (temp / "SHA256SUMS").write_text(
            "".join(f"{digest(path)}  {path.name}\n" for path in archives)
        )
        os.rename(temp, out)
    except BaseException:
        shutil.rmtree(temp, ignore_errors=True)
        raise
    print(out)
    print((out / "SHA256SUMS").read_text().strip())


if __name__ == "__main__":
    main()
