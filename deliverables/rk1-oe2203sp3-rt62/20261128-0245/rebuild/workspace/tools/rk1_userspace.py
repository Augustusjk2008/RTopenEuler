"""Inspect the target's init programs and interpreters without executing them."""
import bz2
from collections import deque
from functools import lru_cache
import gzip
import lzma
import posixpath
import re
import stat
import struct
import subprocess


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unpack(data):
    """Return one decompressed payload, or the original uncompressed bytes."""
    if data.startswith(b"\x1f\x8b"):
        return gzip.decompress(data)
    if data.startswith(b"\xfd7zXZ\x00"):
        return lzma.decompress(data)
    if data.startswith(b"BZh"):
        return bz2.decompress(data)
    if data.startswith(b"\x28\xb5\x2f\xfd"):
        return subprocess.run(["zstd", "-qdc"], input=data, stdout=subprocess.PIPE, check=True).stdout
    if data.startswith((b"\x02\x21\x4c\x18", b"\x04\x22\x4d\x18")):
        return subprocess.run(["lz4", "-qdc"], input=data, stdout=subprocess.PIPE, check=True).stdout
    return data


def newc_entries(data):
    """Read Linux newc/crc initramfs, including an uncompressed early archive."""
    entries = {"/": (stat.S_IFDIR | 0o755, b"")}
    offset = 0
    hardlinks = {}
    complete = False
    while offset < len(data):
        if data[offset] == 0:
            offset += 1
            continue
        if data[offset:offset + 6] not in (b"070701", b"070702"):
            compressed = data[offset:]
            data = unpack(compressed)
            require(data is not compressed, "unrecognised initrd archive or compressor")
            offset = 0
            complete = False
            continue
        header = data[offset:offset + 110]
        require(len(header) == 110, "short newc header")
        ino, mode, _, _, nlink, _, size, major, minor, _, _, namesize, checksum = (
            int(header[n:n + 8], 16) for n in range(6, 110, 8))
        start = offset + 110
        end = start + namesize
        require(namesize and end <= len(data) and data[end - 1] == 0, "bad newc filename")
        name = data[start:end - 1].decode()
        start = (end + 3) & ~3
        end = start + size
        require(end <= len(data), f"truncated initrd entry {name}")
        payload = data[start:end]
        if header[:6] == b"070702":
            require(sum(payload) & 0xffffffff == checksum, f"newc checksum differs for {name}")
        offset = (end + 3) & ~3
        complete = name == "TRAILER!!!"
        if complete:
            for paths in hardlinks.values():
                content = next((entries[p][1] for p in paths if entries[p][1]), b"")
                for path in paths:
                    entries[path] = (entries[path][0], content)
            hardlinks.clear()
            continue
        require(".." not in name.split("/"), f"unsafe initrd entry {name}")
        path = posixpath.normpath("/" + name.lstrip("/"))
        entries[path] = (mode, payload)
        if nlink > 1 and stat.S_ISREG(mode):
            hardlinks.setdefault((major, minor, ino), []).append(path)
    require(complete, "initrd has no complete cpio trailer")
    return entries


def debugfs(image, command):
    result = subprocess.run(["debugfs", "-R", command, str(image)], capture_output=True, check=True)
    errors = [s for s in result.stderr.decode(errors="replace").splitlines() if not s.startswith("debugfs ")]
    require(not errors, f"debugfs {command}: {' '.join(errors)}")
    return result.stdout


def quoted(path):
    path = str(path)
    require(not any(c in path for c in '"\\\r\n\x00'), f"unsupported debugfs path {path!r}")
    return '"' + path + '"'


class Ext4:
    def __init__(self, image):
        self.image = image

    @lru_cache(maxsize=256)
    def entry(self, path):
        info = debugfs(self.image, "stat " + quoted(path)).decode()
        match = re.search(r"Type:\s+(\w+)\s+Mode:\s+([0-7]+)", info)
        require(match, f"ext4 entry {path} missing")
        kind, perms = match.groups()
        if kind == "directory":
            return stat.S_IFDIR | int(perms, 8), b""
        require(kind in ("regular", "symlink"), f"unexpected ext4 type {kind} at {path}")
        link = re.search(r'^Fast link dest: "(.*)"$', info, re.M)
        data = link[1].encode() if link else debugfs(self.image, "cat " + quoted(path))
        size = re.search(r"\bSize:\s+(\d+)", info)
        require(size and len(data) == int(size[1]), f"ext4 read short at {path}")
        return (stat.S_IFREG if kind == "regular" else stat.S_IFLNK) | int(perms, 8), data


def resolve(entry, path):
    """Resolve each component under the supplied target root, including absolute links."""
    require(path.startswith("/"), f"expected target absolute path, got {path!r}")
    pending = deque(path.split("/"))
    resolved = []
    links = 0
    mode, data = stat.S_IFDIR, b""
    while pending:
        name = pending.popleft()
        if name in ("", "."):
            continue
        if name == "..":
            require(resolved, f"target path escapes root: {path}")
            resolved.pop()
            continue
        key = "/" + "/".join([*resolved, name])
        try:
            mode, data = entry(key)
        except KeyError:
            raise ValueError(f"missing target path {key} resolving {path}") from None
        if stat.S_ISLNK(mode):
            links += 1
            require(links <= 40, f"target symlink loop at {key}")
            target = data.decode()
            if target.startswith("/"):
                resolved.clear()
            pending.extendleft(reversed(target.split("/")))
        else:
            require(not pending or stat.S_ISDIR(mode), f"non-directory component {key}")
            resolved.append(name)
    return "/" + "/".join(resolved), mode, data


def elf_interpreter(data, path):
    require(len(data) >= 64 and data.startswith(b"\x7fELF\x02\x01\x01"), f"{path}: expected ELF64 little-endian")
    machine = struct.unpack_from("<H", data, 18)[0]
    require(machine == 183, f"{path}: expected AArch64 ELF, e_machine={machine}")
    start = struct.unpack_from("<Q", data, 32)[0]
    size, count = struct.unpack_from("<HH", data, 54)
    require(not count or (size >= 56 and start + size * count <= len(data)), f"{path}: bad ELF program headers")
    for i in range(count):
        header = start + i * size
        typ, _, offset, _, _, length = struct.unpack_from("<IIQQQQ", data, header)
        if typ == 3:  # PT_INTERP
            target = data[offset:offset + length]
            require(len(target) == length and target.startswith(b"/") and target.endswith(b"\0"),
                    f"{path}: bad ELF interpreter")
            return target[:-1].decode()
    return None


def check_program(entry, start):
    path = start
    chain = []
    while path:
        actual, mode, data = resolve(entry, path)
        require(actual not in chain and len(chain) < 10, f"{start}: interpreter cycle at {actual}")
        require(stat.S_ISREG(mode) and mode & 0o111, f"{actual}: not executable")
        chain.append(actual)
        if data.startswith(b"#!"):
            path = data[2:].splitlines()[0].decode().strip().split()[0]
        else:
            path = elf_interpreter(data, actual)
    return chain


def check_initrd(path, release=None):
    entries = newc_entries(path.read_bytes())
    chain = check_program(entries.__getitem__, "/init")
    if release:
        marker = resolve(entries.__getitem__, "/etc/rk1/kernelrelease")[2]
        require(marker == (release + "\n").encode(), f"initrd release marker differs from {release}")
    elf_count = 0
    for name, (mode, data) in entries.items():
        if stat.S_ISREG(mode) and data.startswith(b"\x7fELF"):
            loader = elf_interpreter(data, name)
            if loader:
                check_program(entries.__getitem__, loader)
            elf_count += 1
        if release:
            match = re.match(r"/(?:usr/)?lib/modules/([^/]+)(?:/|$)", name)
            require(not match or match[1] == release, f"initrd module directory differs from {release}: {name}")
    require(elf_count, "initrd contains no target executables")
    return {"init_chain": chain, "aarch64_elf_files": elf_count}
