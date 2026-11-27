#!/usr/bin/env python3
"""Convert DDS (DXT1/DXT3/DXT5/BC4/BC5/BC7, 32-bit uncompressed) top mip to PNG.

Usage: dds2png.py <in.dds> [more.dds ...] --out <dir>
"""
import os
import struct
import sys

import texture2ddecoder
from PIL import Image


def dds_to_image(data):
    if data[:4] != b"DDS ":
        raise ValueError("not a DDS")
    h, w = struct.unpack_from("<II", data, 12)
    pf_flags, fourcc, bits = struct.unpack_from("<I4sI", data, 80)
    rmask, gmask, bmask, amask = struct.unpack_from("<IIII", data, 92)
    off = 128
    if fourcc == b"DX10":
        dxgi = struct.unpack_from("<I", data, 128)[0]
        off = 148
        fourcc = {71: b"DXT1", 72: b"DXT1", 74: b"DXT3", 75: b"DXT3", 77: b"DXT5", 78: b"DXT5",
                  80: b"ATI1", 83: b"ATI2", 98: b"BC7 ", 99: b"BC7 "}.get(dxgi, b"?%d" % dxgi)
    body = data[off:]
    dec = {b"DXT1": texture2ddecoder.decode_bc1, b"DXT3": getattr(texture2ddecoder, "decode_bc2", None),
           b"DXT5": texture2ddecoder.decode_bc3, b"ATI1": texture2ddecoder.decode_bc4,
           b"BC4U": texture2ddecoder.decode_bc4, b"ATI2": texture2ddecoder.decode_bc5,
           b"BC5U": texture2ddecoder.decode_bc5, b"BC7 ": texture2ddecoder.decode_bc7}.get(fourcc)
    if dec is not None:
        return Image.frombytes("RGBA", (w, h), dec(body, w, h), "raw", "BGRA")
    if pf_flags & 0x40 and bits == 32:
        img = Image.frombytes("RGBA", (w, h), body[:w * h * 4])
        r, g, b, a = img.split()
        chans = {0xFF: r, 0xFF00: g, 0xFF0000: b, 0xFF000000: a}
        alpha = chans[amask] if pf_flags & 1 and amask else Image.new("L", (w, h), 255)
        return Image.merge("RGBA", (chans[rmask], chans[gmask], chans[bmask], alpha))
    raise ValueError("unsupported DDS format %r bits=%d flags=0x%x" % (fourcc, bits, pf_flags))


def main(argv):
    if "--out" not in argv:
        print(__doc__)
        return 1
    i = argv.index("--out")
    out = argv[i + 1]
    ins = argv[1:i] + argv[i + 2:]
    os.makedirs(out, exist_ok=True)
    for p in ins:
        img = dds_to_image(open(p, "rb").read())
        dst = os.path.join(out, os.path.splitext(os.path.basename(p))[0] + ".png")
        img.save(dst)
        print("%s -> %s %dx%d" % (p, dst, img.width, img.height))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
