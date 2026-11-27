"""Compare the payload of two read-only ext4 images inside the isolated SP3 builder."""
import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile


def catalog(image, dest):
    dest.mkdir()
    dump = subprocess.run(["debugfs", "-R", "rdump / " + str(dest), image], capture_output=True, check=True)
    errors = [line for line in dump.stderr.decode().splitlines() if not line.startswith("debugfs ")]
    if errors:
        raise ValueError(errors[:10])
    entries = {}
    for base, dirs, files in os.walk(dest, followlinks=False):
        for name in dirs + files:
            path = Path(base, name)
            s = path.lstat()
            value = ""
            if stat.S_ISREG(s.st_mode):
                h = hashlib.sha256()
                with path.open("rb") as f:
                    for chunk in iter(lambda: f.read(1024 * 1024), b""):
                        h.update(chunk)
                value = h.hexdigest()
            elif stat.S_ISLNK(s.st_mode):
                value = os.readlink(path)
            elif stat.S_ISCHR(s.st_mode) or stat.S_ISBLK(s.st_mode):
                value = str(s.st_rdev)
            entries[str(path.relative_to(dest))] = [s.st_mode, s.st_uid, s.st_gid, value]
    return entries


with tempfile.TemporaryDirectory(prefix="rk1-ext4-") as tmp:
    left = catalog(sys.argv[1], Path(tmp, "candidate"))
    right = catalog(sys.argv[2], Path(tmp, "rebuild"))
    delta = {p: {"candidate": left.get(p), "rebuild": right.get(p)}
             for p in sorted(left.keys() | right.keys()) if left.get(p) != right.get(p)}
    print(json.dumps({"candidate_paths": len(left), "rebuilt_paths": len(right),
                      "identical_paths": len(left.keys() | right.keys()) - len(delta),
                      "compared": "path, file type/mode, uid, gid, file bytes or symlink target; excludes inode times and xattrs",
                      "differences": delta}, ensure_ascii=False, indent=2))
