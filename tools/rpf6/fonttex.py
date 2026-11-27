#!/usr/bin/env python3
"""RDR1 .fonttex (button-prompt glyph font) reader: codepoint -> page/cell, and glyph cropping.

Layout (little-endian, verified on fonts.rpf/fonts/{xbox,ps3,ps4,switch}prompts.fonttex):
  0x00 f32 (1.02)  0x04 u32 20  0x08 u32 0  0x0C u32 14  0x10 u32 cell(32)  0x14 u32 25  0x18 u32 6  0x1C..0x2B 0
  0x2C u32 glyph_count, then glyph_count * 10 bytes: u16 codepoint, u16 0, u8 x, u8 y, u8 w, u8 h, u16 (0x1E7)
  trailer: u32 page_count, u32 glyphs_per_page, u32 glyph_count
  Glyph i lives on page <name>_%02d.dds (i // glyphs_per_page); x/y/w/h are in 128-px page units
  (PS4 pages are 512 px -> scale 4, Switch 256 -> 2, Xbox/PS3 128 -> 1).
Usage: fonttex.py <dir with fonttex+dds> <name e.g. ps4prompts> <outdir>
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dds2png import dds_to_image  # noqa: E402

# meaning of the codepoints (fonts/promptsbuttonmap.txt; 0x2196+ partly inferred from the art)
NAMES = {0x20A3: "A_cross", 0x20A7: "B_circle", 0x20AA: "X_square", 0x20AB: "Y_triangle", 0x2105: "START_options",
         0x2113: "BACK_touchpad", 0x2126: "RT_R2", 0x212E: "RB_R1", 0x2153: "LT_L2", 0x2154: "LB_L1",
         0x215B: "LS_L", 0x215D: "RS_R", 0x215E: "DPAD", 0x2190: "DPAD_LEFT", 0x2191: "DPAD_UP",
         0x2192: "DPAD_RIGHT", 0x2193: "DPAD_DOWN", 0x2194: "DPAD_LEFTRIGHT", 0x2195: "DPAD_UPDOWN",
         0x2196: "L3", 0x2197: "R3", 0x250C: "DICE1", 0x2510: "DICE2", 0x2514: "DICE3", 0x2518: "DICE4",
         0x251C: "DICE5", 0x2524: "DICE6"}


def parse(path):
    d = open(path, "rb").read()
    n = struct.unpack_from("<I", d, 0x2C)[0]
    glyphs = [struct.unpack_from("<HHBBBBH", d, 0x30 + i * 10) for i in range(n)]
    pages, per_page, n2 = struct.unpack_from("<III", d, 0x30 + n * 10)
    return glyphs, pages, per_page


def main(argv):
    src, name, out = argv[1], argv[2], argv[3]
    glyphs, pages, per = parse(os.path.join(src, name + ".fonttex"))
    imgs = {}
    os.makedirs(out, exist_ok=True)
    for i, (cp, _z, x, y, w, h, _k) in enumerate(glyphs):
        pg = i // per
        if pg not in imgs:
            imgs[pg] = dds_to_image(open(os.path.join(src, "%s_%02d.dds" % (name, pg)), "rb").read())
        im = imgs[pg]
        s = im.width // 128
        crop = im.crop((x * s, y * s, (x + w) * s, (y + h) * s))
        label = NAMES.get(cp, "U%04X" % cp)
        fn = "%02d_U%04X_%s.png" % (i, cp, label)
        crop.save(os.path.join(out, fn))
        print("%2d U+%04X page %d cell (%3d,%3d %dx%d) -> %s" % (i, cp, pg, x, y, w, h, fn))


if __name__ == "__main__":
    sys.exit(main(sys.argv))
