#!/usr/bin/env python3
"""RDR1 (2024 PC port) RPF6 archive reader: list / extract. Read-only, never writes to the archive.

Format (verified against the PC files; layout knowledge from the public Magic-RDR C# tool):
  header (16 bytes, big-endian): "RPF6", u32 entry_count, u32 debug_offset (x8 = byte offset of the
      name block, 0 = none), u32 enc_tag (0xFFFFFFFD = TOC + name block AES encrypted, 0 = plain)
  TOC at 0x10: entry_count * 20 bytes (padded to 16), AES-256-ECB, the cipher applied 16 times.
      dir : u32 name_hash, u32 flags(0), u32 0x80000000|first_child, u32 child_count, u32 0
      file: u32 name_hash, u32 size_in_archive (& 0x0FFFFFFF), u32 offset, u32 flag1, u32 flag2
          flag1 bit31 = resource. Resource: offset & 0x7FFFFF00 (x8) = data, offset & 0xFF = resource type,
          sizes in flag1 (RSC05 page bit fields) or flag2 (RSC85, flag2 bit31).
          Plain file: offset x8 = data, flag1 bit30 = compressed, flag1 & 0xBFFFFFFF = uncompressed size.
  name block at debug_offset*8: entry_count * (u32 name_offset, u32 mtime) + NUL-separated names,
      encrypted the same way (16x AES-ECB over the 16-byte-aligned part).
  name hash = Jenkins one-at-a-time over the lower-cased name.
  Data: resources start with a little-endian "RSC\\x05" header (u32 magic, u32 type, u32 flags) followed by a
      zstd frame (old ones: raw deflate). Compressed plain files are a bare zstd frame (or raw deflate).

The AES key is NOT stored here. It is read from (first hit wins): env RDR1_RPF6_KEY (64 hex chars),
third_party/rpf6/key.bin (gitignored cache), or found in RDR.exe by its SHA-1 and then cached.

Usage:
  rpf6.py info    <archive>
  rpf6.py list    <archive> [substring ...]          (case-insensitive OR filter on the full path)
  rpf6.py extract <archive> <outdir> [substring ...] [--raw]
      default: resources are written decompressed (virtual+physical blob, sizes printed) and plain files
      decompressed; --raw writes the exact archive bytes.
"""
import hashlib
import os
import struct
import sys
import zlib

from Crypto.Cipher import AES

try:
    import zstandard
except ImportError:  # only needed to decompress
    zstandard = None

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
KEY_CACHE = os.path.join(REPO, "third_party", "rpf6", "key.bin")
GAME_DIR = os.environ.get("RDR1_DIR", r"C:\Games\Red Dead Redemption")
KEY_SHA1 = "87862497ee46855372b51c7a324a2bb5cd66f4af"

MAGIC = b"RPF6"
RSC05 = 0x05435352  # "RSC\x05" little-endian
RSC85 = 0x85435352


def joaat(s):
    h = 0
    for c in s.lower().encode("latin-1"):
        h = (h + c) & 0xFFFFFFFF
        h = (h + (h << 10)) & 0xFFFFFFFF
        h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF
    h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF


def find_key():
    env = os.environ.get("RDR1_RPF6_KEY")
    if env:
        return bytes.fromhex(env)
    if os.path.isfile(KEY_CACHE):
        k = open(KEY_CACHE, "rb").read()
        if hashlib.sha1(k).hexdigest() == KEY_SHA1:
            return k
    exe = os.path.join(GAME_DIR, "RDR.exe")
    data = open(exe, "rb").read()
    for align in (16, 4, 1):
        for off in range(0, len(data) - 32, align):
            if hashlib.sha1(data[off:off + 32]).digest().hex() == KEY_SHA1:
                k = data[off:off + 32]
                os.makedirs(os.path.dirname(KEY_CACHE), exist_ok=True)
                open(KEY_CACHE, "wb").write(k)
                return k
    raise SystemExit("RPF6 AES key not found (set RDR1_RPF6_KEY or RDR1_DIR)")


def aes16(buf, key):
    n = len(buf) & ~15
    if n == 0:
        return buf
    c = AES.new(key, AES.MODE_ECB)
    x = buf[:n]
    for _ in range(16):
        x = c.decrypt(x)
    return x + buf[n:]


def rsc05_sizes(f1):
    v = (f1 & 0x7FF) << (((f1 >> 11) & 15) + 8)
    p = ((f1 >> 15) & 0x7FF) << (((f1 >> 26) & 15) + 8)
    return v, p


def rsc85_sizes(f2):
    return (f2 & 0x3FFF) << 12, ((f2 >> 14) & 0x3FFF) << 12


class Entry:
    __slots__ = ("index", "name_hash", "name", "is_dir", "first", "count", "size", "offset", "f1", "f2",
                 "parent", "path", "mtime")

    @property
    def is_resource(self):
        return not self.is_dir and bool(self.f1 >> 31)

    @property
    def rsc_type(self):
        return self.offset & 0xFF if self.is_resource else None

    @property
    def data_offset(self):
        return (self.offset & 0x7FFFFF00) * 8 if self.is_resource else (self.offset & 0x7FFFFFFF) * 8

    @property
    def extended(self):
        return bool(self.f2 >> 31)

    @property
    def compressed(self):
        if self.is_resource:
            return True
        return bool(self.f1 & 0x40000000)

    def sizes(self):
        """resource: (virtual, physical); plain file: (uncompressed, 0)"""
        if self.is_resource:
            return rsc85_sizes(self.f2) if self.extended else rsc05_sizes(self.f1)
        return self.f1 & 0xBFFFFFFF, 0


class RPF6:
    def __init__(self, path, key=None):
        self.path = path
        self.key = key or find_key()
        self.f = open(path, "rb")  # read-only, shared
        magic, self.count, self.debug_off, self.enc = struct.unpack(">4sIII", self.f.read(16))
        if magic != MAGIC:
            raise ValueError("not RPF6: %r" % magic)
        toc = self.f.read((self.count * 20 + 15) & ~15)
        if self.enc:
            toc = aes16(toc, self.key)
        self.entries = []
        for i in range(self.count):
            e = Entry()
            e.index = i
            a, b, c, d, x = struct.unpack_from(">IIIII", toc, i * 20)
            e.name_hash = a
            e.is_dir = (c >> 24) == 0x80 and x == 0 and b == 0
            e.parent = None
            e.mtime = 0
            if e.is_dir:
                e.first, e.count = c & 0x7FFFFFFF, d & 0x0FFFFFFF
                e.size = e.offset = e.f1 = e.f2 = 0
            else:
                e.first = e.count = 0
                e.size, e.offset, e.f1, e.f2 = b & 0x0FFFFFFF, c, d, x
            e.name = None
            self.entries.append(e)
        self._read_names()
        for e in self.entries:
            if e.name is None:
                e.name = "" if e.index == 0 else "0x%08X" % e.name_hash
        for e in self.entries:
            if e.is_dir:
                for j in range(e.first, e.first + e.count):
                    self.entries[j].parent = e
        for e in self.entries:
            parts = []
            p = e
            while p is not None and p.index != 0:
                parts.append(p.name)
                p = p.parent
            e.path = "/".join(reversed(parts))

    def _read_names(self):
        if not self.debug_off:
            return
        self.f.seek(self.debug_off * 8)
        blk = self.f.read()
        if self.enc:
            blk = aes16(blk, self.key)
        hdr = self.count * 8
        names = blk[hdr:]
        bad = 0
        for e in self.entries:
            noff, mt = struct.unpack_from(">II", blk, e.index * 8)
            end = names.find(b"\0", noff)
            n = names[noff:end].decode("latin-1")
            e.mtime = mt
            if e.index == 0:
                continue
            if joaat(n) != e.name_hash:
                bad += 1
                continue
            e.name = n
        self.name_mismatches = bad

    def files(self):
        return [e for e in self.entries if not e.is_dir]

    def read_raw(self, e):
        self.f.seek(e.data_offset)
        return self.f.read(e.size)

    def read(self, e):
        """Decompressed content. Resources: virtual+physical blob (no RSC header)."""
        raw = self.read_raw(e)
        if e.is_resource:
            magic, rtype = struct.unpack_from("<II", raw, 0)
            hlen = 16 if magic == RSC85 else 12
            body = raw[hlen:]
            if magic == RSC85 and rtype == 2:  # scripts (.wsc): body AES encrypted like the TOC
                body = aes16(body, self.key)
            v, p = e.sizes()
            return decompress(body, v + p)
        if not e.compressed:
            return raw
        return decompress(raw, e.sizes()[0])


def decompress(buf, size_hint):
    if buf[:4] == b"\x28\xb5\x2f\xfd":
        if zstandard is None:
            raise SystemExit("pip install zstandard")
        return zstandard.ZstdDecompressor().decompress(buf, max_output_size=max(size_hint, 1) * 2 + (1 << 20))
    try:
        return zlib.decompress(buf, -15)
    except zlib.error:
        return zlib.decompress(buf)


def describe(e):
    if e.is_dir:
        return "DIR  %-60s (%d entries)" % (e.path + "/", e.count)
    v, p = e.sizes()
    if e.is_resource:
        return "RSC  %-60s type=0x%02X  stored=%-9d virt=%-9d phys=%-9d" % (e.path, e.rsc_type, e.size, v, p)
    return "FILE %-60s stored=%-9d size=%-9d%s" % (e.path, e.size, v, "  zstd/deflate" if e.compressed else "")


def match(e, subs):
    if not subs:
        return True
    p = e.path.lower()
    return any(s.lower() in p for s in subs)


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 1
    cmd, arc = argv[1], argv[2]
    rest = argv[3:]
    raw = "--raw" in rest
    rest = [r for r in rest if r != "--raw"]
    a = RPF6(arc)
    if cmd == "info":
        files = a.files()
        print("%s: entries=%d files=%d resources=%d debug_off=0x%X enc=0x%08X name_mismatches=%d" % (
            arc, a.count, len(files), sum(1 for e in files if e.is_resource), a.debug_off * 8, a.enc,
            getattr(a, "name_mismatches", -1)))
        types = {}
        for e in files:
            ext = os.path.splitext(e.name)[1]
            types[ext] = types.get(ext, 0) + 1
        for k in sorted(types):
            print("  %-10s %d" % (k or "(none)", types[k]))
        return 0
    if cmd == "list":
        for e in a.entries[1:]:
            if match(e, rest):
                print(describe(e))
        return 0
    if cmd == "extract":
        out, subs = rest[0], rest[1:]
        n = 0
        for e in a.files():
            if not match(e, subs):
                continue
            dst = os.path.join(out, *e.path.split("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if raw:
                data = a.read_raw(e)
            else:
                try:
                    data = a.read(e)
                except Exception as ex:  # keep going, write the stored bytes
                    print("WARN %s: %s, writing raw" % (e.path, ex))
                    data = a.read_raw(e)
            with open(dst, "wb") as f:
                f.write(data)
            print("%s -> %s (%d bytes)" % (describe(e), dst, len(data)))
            n += 1
        print("%d file(s)" % n)
        return 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
