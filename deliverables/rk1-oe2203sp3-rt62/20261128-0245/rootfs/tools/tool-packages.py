#!/usr/bin/env python3
"""Find matching versioned signing archives for bench compilation and core symbols."""
import csv
import gzip
import hashlib
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

mirror, delivery = map(Path, sys.argv[1:])
for repo, profile, names in [
    ("OS", "bench-build", ["numactl-devel", "glibc-devel", "kernel-headers", "libxcrypt-devel", "glibc", "libgcc", "filesystem"]),
    ("debuginfo", "debug", ["glibc-debuginfo", "systemd-debuginfo"])
]:
    repodata = mirror / repo / "repodata"
    repomd = repodata / "repomd.xml"
    assert repomd.read_bytes() == (mirror / (repo + ".remote.xml")).read_bytes()
    entry = next(e for e in ET.parse(repomd).getroot().findall("{*}data") if e.get("type") == "primary")
    primary = repodata.parent / entry.find("{*}location").get("href")
    assert hashlib.sha256(primary.read_bytes()).hexdigest() == entry.findtext("{*}checksum")
    with (delivery / (profile + ".lock.tsv")).open("w") as out:
        writer = csv.writer(out, delimiter="\t", lineterminator="\n")
        writer.writerow(["NEVRA", "SHA256", "BYTES", "URL"])
        for pkg in ET.parse(gzip.open(primary)).getroot():
            name = pkg.findtext("{*}name")
            if name not in names:
                continue
            v = pkg.find("{*}version")
            evr = (v.get("epoch") + ":" if v.get("epoch") != "0" else "") + v.get("ver") + "-" + v.get("rel")
            arch = pkg.findtext("{*}arch")
            assert arch == "aarch64"
            url = "https://repo.openeuler.org/openEuler-22.03-LTS-SP3/%s/aarch64/%s" % (repo, pkg.find("{*}location").get("href"))
            writer.writerow([name + "-" + evr + "." + arch, pkg.findtext("{*}checksum"), pkg.find("{*}size").get("package"), url])
            names.remove(name)
        assert not names, names
