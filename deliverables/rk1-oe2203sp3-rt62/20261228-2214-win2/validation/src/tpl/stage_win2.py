#!/usr/bin/env python3
"""stage_win2.py: collect the board-image records of the Windows packages into validation/ of 20261228-2214-win2, with the repository path replaced by $REPO"""
import re
from pathlib import Path
H = Path(__file__).resolve().parent; REPO = H.parents[2]; V = REPO / "deliverables/rk1-oe2203sp3-rt62/20261228-2214-win2/validation"
def put(src, name):
    t = re.sub(r"\x1b\[[0-9;]*m", "", Path(src).read_text(errors="replace")).replace(str(REPO), "$REPO"); assert Path.home().name not in t, src
    (V / name).parent.mkdir(parents=True, exist_ok=True); (V / name).write_text(t)
put(H / "vmtest.json", "template-functions.json"); put(H / "gateway-vm.txt", "template-gateway.txt"); put(H / "deploy-off.txt", "template-mbddf-not-deployed.txt")
put(H / "pkgboard.json", "windows-built-programs.json"); put(H / "gdbtest.json", "gdb-windows.json"); put(H / "gdb.log", "gdb-windows.txt")
for n in ("vm-all.sh", "vmd.py", "vm.sh", "ps.sh", "vmtest.py", "hold.py", "stall.py", "stuck.py", "where.sh", "writes.sh", "loop-proj.sh", "gw.sh", "off.sh", "pkgboard.py", "gdbtest.py", "wine-prep.sh", "wine-pkg.sh", "wine-run.sh", "wine-build.sh", "stage_win2.py"): put(H / n, f"src/tpl/{n}")
for n in ("b.sh", "compare.py", "env.sh", "make-proj.sh", "pkg-build.sh", "pkg-install.sh", "pkgtest.sh", "upgrade.sh"): put(H.parent / "sp" / n, f"src/sp/{n}")
print(*sorted(p.relative_to(V).as_posix() for p in V.rglob("*") if p.is_file()), sep="\n")
