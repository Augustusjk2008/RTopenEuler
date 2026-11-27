#!/usr/bin/python3
"""Resolve each clean transaction on the SP3 AArch64 sack, independently of host RPMDB."""
import hashlib
from pathlib import Path
import xml.etree.ElementTree as ET

import dnf
import hawkey

work = Path("/work")
output = Path("/delivery")
tools = Path(__file__).resolve().parent
repos = ("OS", "everything")
root_url = "https://repo.openeuler.org/openEuler-22.03-LTS-SP3"
for repo in repos:
    data = work / "mirror" / repo / "repodata"
    metadata = ET.parse(data / "repomd.xml")
    assert (data / "repomd.xml").read_bytes() == (work / "mirror" / (repo + ".remote.xml")).read_bytes()
    for entry in metadata.getroot().findall("{*}data"):
        if entry.get("type") in ("primary", "filelists", "group_gz"):
            member = entry.find("{*}location").get("href")
            digest = entry.find("{*}checksum")
            assert digest.get("type") == "sha256"
            assert hashlib.sha256((data.parent / member).read_bytes()).hexdigest() == digest.text

def solve(specs):
    with dnf.Base() as base:
        base.conf.arch = "aarch64"
        base.conf.releasever = "22.03"
        base.conf.cachedir = str(work / "solver")
        base.conf.install_weak_deps = False
        for repo in repos:
            base.repos.add_new_repo(repo, base.conf, baseurl=["file:///work/mirror/" + repo])
        base.fill_sack(load_system_repo=False)
        for name in sorted(set(specs)):
            base.install(name, strict=True)
        base.resolve()
        rows = {}
        for pkg in base.transaction.install_set:
            if pkg.arch not in ("aarch64", "noarch") or pkg.name in ("kernel", "kernel-core"):
                raise ValueError(str(pkg))
            checktype, raw = pkg.chksum
            if hawkey.chksum_name(checktype) != "sha256":
                raise ValueError(str(pkg))
            link = "%s/%s/aarch64/%s" % (root_url, pkg.reponame, pkg.location)
            rows[pkg.name] = (str(pkg), raw.hex(), str(pkg.downloadsize), link)
        return rows

def read(name):
    return (tools / (name + ".rpmlist")).read_text().split()

def write(name, rows):
    manifest = output / (name + ".lock.tsv")
    manifest.write_text("NEVRA\tSHA256\tBYTES\tURL\n" + "".join(
        "\t".join(row) + "\n" for row in sorted(rows.values())))

light = solve(read("light"))
write("light", light)
write("full", solve(read("full")))
for name in ["initrd", "bench", "image"]:
    combined = solve(read("light") + read(name))
    if not light.keys() <= combined.keys() or any(combined[k] != v for k, v in light.items()):
        raise ValueError("optional transaction conflicts with base: " + name)
    write(name, {k: v for k, v in combined.items() if k not in light})
