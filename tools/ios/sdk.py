#!/usr/bin/env python3
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
"""Takes only the iPhone SDK out of an Xcode archive (Xcode_15.x.xip), without unpacking Xcode itself (12 GB):
     tools/ios/sdk.py ~/Downloads/Xcode_15.4.xip            -> ~/origin-build/ios/sdk/iPhoneOS.sdk
   The archive is a xar holding one file, Content: a cpio (odc) in pbzx chunks (xz), read here as a stream; nothing is
   installed and nothing is run from it. Xcode's SDKs share many files as hard links, each stored once, wherever the
   archive met it first (often another platform's SDK): so it is read twice, the first time to learn which of the SDK's
   files are links and to what, the second to write them all."""
import os, struct, sys, zlib, lzma, re, shutil

PREFIX = "Xcode.app/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs/"

def chunks(src):
    f = open(src, "rb")
    magic, hsize, ver, toc_c, toc_u, cksum = struct.unpack(">4sHHQQI", f.read(28))
    if magic != b"xar!": sys.exit("not a xar archive")
    f.seek(hsize); toc = zlib.decompress(f.read(toc_c)).decode("utf-8", "replace"); heap = hsize + toc_c; m = None
    for fm in re.finditer(r"<file\b.*?</file>", toc, re.S):
        if "<name>Content</name>" in fm.group(0): m = fm.group(0)
    if not m: sys.exit("no Content in the archive")
    off = int(re.search(r"<offset>(\d+)</offset>", m).group(1)); length = int(re.search(r"<length>(\d+)</length>", m).group(1))
    f.seek(heap + off)
    if f.read(4) != b"pbzx": sys.exit("Content is not pbzx")
    f.read(8); done = 12; last = -1
    while done < length:
        flags, size = struct.unpack(">QQ", f.read(16)); data = f.read(size); done += 16 + size
        yield lzma.decompress(data) if data[:6] == b"\xfd7zXZ\x00" else data
        pct = done * 100 // length
        if pct != last and pct % 10 == 0: last = pct; print("  %d %%" % pct, flush=True)
        if not (flags & (1 << 24)): break

class Stream:
    def __init__(self, it): self.it = it; self.buf = b""; self.pos = 0
    def read(self, n):
        out = []
        while n > 0:
            if self.pos >= len(self.buf):
                try: self.buf = next(self.it); self.pos = 0
                except StopIteration: break
            k = min(n, len(self.buf) - self.pos); out.append(self.buf[self.pos:self.pos + k]); self.pos += k; n -= k
        return b"".join(out)
    def skip(self, n):
        while n > 0:
            if self.pos >= len(self.buf):
                try: self.buf = next(self.it); self.pos = 0
                except StopIteration: return
            k = min(n, len(self.buf) - self.pos); self.pos += k; n -= k

def entries(src):
    """(name, mode, key, nlink, size, stream); the caller reads or skips the size bytes"""
    s = Stream(chunks(src))
    while True:
        h = s.read(76)
        if len(h) < 76 or h[:6] != b"070707": raise SystemExit("cpio: unexpected data")
        dev, ino, mode, uid, gid, nlink, rdev = (int(h[6 + 6 * i:12 + 6 * i], 8) for i in range(7))
        mtime = int(h[48:59], 8); namesize = int(h[59:65], 8); size = int(h[65:76], 8)
        name = s.read(namesize)[:-1].decode("utf-8", "surrogateescape")
        if name == "TRAILER!!!": return
        if name.startswith("./"): name = name[2:]
        yield name, mode, (dev, ino, mode, mtime), nlink, size, s

def rm_tree(p):   # (read-only files and folders inside: made writable first)
    if not os.path.lexists(p): return
    for root, dirs, files in os.walk(p): os.chmod(root, 0o755)
    shutil.rmtree(p, ignore_errors=True)

def main():
    src = sys.argv[1]; out = os.path.expanduser(sys.argv[2] if len(sys.argv) > 2 else "~/origin-build/ios/sdk"); os.makedirs(out, exist_ok=True)
    stage = os.path.join(out, ".unpacking"); rm_tree(stage); os.makedirs(stage)
    # pass 1: the SDK's hard links. Xcode's archive stores a shared file's bytes once, with the first of its names; each
    # later name has the same length filled with a placeholder ("NULLcanary" then zeros). Such a name is the last file
    # before it with the same number (the numbers are short and come round again in an archive this big)
    CANARY = b"NULLcanary"
    print("pass 1 of 2: what the SDK holds"); last = {}; need = {}
    for name, mode, key, nlink, size, s in entries(src):
        if (mode & 0o170000) == 0o100000 and nlink > 1 and size > 0:
            head = s.read(min(size, len(CANARY))); s.skip(size - len(head))
            if head != CANARY: last[key] = name
            elif name.startswith(PREFIX) and key in last: need.setdefault(last[key], []).append(name)
            continue
        s.skip(size)
    print("  %d files shared with other parts of Xcode" % len(need))
    # pass 2: everything under the SDK, and the bytes of each shared file wherever they are stored
    print("pass 2 of 2: writing"); got = set(); n = 0
    def put(rel, data, mode):
        p = os.path.join(stage, rel); os.makedirs(os.path.dirname(p), exist_ok=True)
        if os.path.lexists(p): os.unlink(p)   # (written once already: the archive's files are read-only)
        with open(p, "wb") as o: o.write(data)
        os.chmod(p, mode & 0o777)
    for name, mode, key, nlink, size, s in entries(src):
        kind = mode & 0o170000; inside = name.startswith(PREFIX)
        if kind == 0o100000 and name in need:
            data = s.read(size); got.add(name)
            for rel in need[name]: put(rel, data, mode); n += 1
            if inside: put(name, data, mode); n += 1
            continue
        if not inside: s.skip(size); continue
        p = os.path.join(stage, name)
        if kind == 0o040000: os.makedirs(p, exist_ok=True); s.skip(size)
        elif kind == 0o120000: target = s.read(size).decode("utf-8", "surrogateescape"); os.makedirs(os.path.dirname(p), exist_ok=True); os.path.lexists(p) or os.symlink(target, p)
        elif kind == 0o100000:
            data = s.read(size)
            if nlink > 1 and data[:len(CANARY)] == CANARY: continue   # (a placeholder: written with the file it stands for)
            put(name, data, mode); n += 1
        else: s.skip(size)
    links = {k: v for k, v in need.items()}
    missing = [l for k, ls in links.items() if k not in got for l in ls]   # (none expected: said below)
    for rel in missing:   # (a shared file that is empty everywhere: an empty file)
        p = os.path.join(stage, rel)
        if not os.path.exists(p): put(rel, b"", 0o644)
    base = os.path.join(stage, PREFIX); real = [d for d in os.listdir(base) if not os.path.islink(os.path.join(base, d))] if os.path.isdir(base) else []
    if not real: sys.exit("the SDK was not found in the archive")
    dst = os.path.join(out, "iPhoneOS.sdk"); rm_tree(dst); os.rename(os.path.join(base, real[0]), dst); rm_tree(stage)
    print("SDK: %s (%s), %d files written, %d shared ones empty everywhere" % (dst, real[0], n, len(missing)))

if __name__ == "__main__":
    main()
