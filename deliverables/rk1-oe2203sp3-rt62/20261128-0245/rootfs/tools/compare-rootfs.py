#!/usr/bin/env python3
"""Compare payloads from two read-only ext4 dumps, excluding timestamp differences."""
import hashlib
import json
import os
from pathlib import Path
import stat
import sys

def items(directory):
    records = {}
    for folder, dirs, files in os.walk(directory):
        for name in dirs + files:
            path = Path(folder) / name
            st = path.lstat()
            value = ''
            if stat.S_ISREG(st.st_mode):
                value = hashlib.sha256(path.read_bytes()).hexdigest()
            elif stat.S_ISLNK(st.st_mode):
                value = os.readlink(path)
            records[str(path.relative_to(directory))] = (st.st_mode, st.st_uid, st.st_gid, value)
    return records

left, right = [items(Path(path)) for path in sys.argv[1:3]]
keys = sorted(left.keys() | right.keys())
diff = [k for k in keys if left.get(k) != right.get(k)]
critical = [k for k in diff if k.startswith(("usr/bin/", "usr/sbin/", "usr/lib/modules/",
                                             "etc/systemd/system/", "etc/rk1/")) or k in ("etc/fstab", "etc/shadow")]
result = {"paths_compared": len(keys), "payload_uid_gid_mode_match": len(keys) - len(diff),
          "differences": diff, "critical_differences": critical}
print(json.dumps(result, indent=2))
sys.exit(bool(critical))
