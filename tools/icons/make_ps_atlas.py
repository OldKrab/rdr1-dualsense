"""Builds a PlayStation version of RDR1 PC's controller prompt atlas (fonts/packed/pccontrolleruiprompts.dds) from
Rockstar's own PS4 prompt glyphs shipped with the game (fonts/ps4prompts_*.dds, cut into 128 px glyphs by
tools/rpf6/fonttex.py). Same size, format and sprite positions as the original, so the game's sprite list still fits.

usage: make_ps_atlas.py <glyph dir> <original pccontrolleruiprompts.dds> <sprite xml> <out .dds> [preview .png]
"""
import re
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw

FILL = (66, 65, 66, 255)       # the PS4 glyphs' dark face
WHITE = (255, 255, 255, 255)


def glyph(d: Path, code: str, nth: int = 0) -> Image.Image:
    files = sorted(d.glob(f"*_U{code}_*.png"))
    return Image.open(files[nth]).convert("RGBA")


def stick(base: Image.Image, dirs: str) -> Image.Image:
    """A stick glyph with arrows: the letter shrinks to make room, white arrows like the PS4 d-pad's."""
    S = 4
    im = base.copy()
    px = im.load()
    letter = Image.new("RGBA", im.size, (0, 0, 0, 0))
    lp = letter.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            if a > 0 and r + g + b > 3 * 66 + 24 and (x - 64) ** 2 + (y - 64) ** 2 < 52 ** 2:   # the letter and its soft edge
                lp[x, y] = (r, g, b, a)
                px[x, y] = FILL
    k = 0.62
    small = letter.resize((round(128 * k), round(128 * k)), Image.LANCZOS)
    off = round(64 - 64 * k)
    im.alpha_composite(small, (off, off))
    big = Image.new("RGBA", (128 * S, 128 * S), (0, 0, 0, 0))
    dr = ImageDraw.Draw(big)
    c, r, h = 64 * S, 41 * S, 9 * S        # centre, arrow distance, arrow half size
    tri = {
        "U": [(c, c - r - h), (c - h, c - r + h * 0.7), (c + h, c - r + h * 0.7)],
        "D": [(c, c + r + h), (c - h, c + r - h * 0.7), (c + h, c + r - h * 0.7)],
        "L": [(c - r - h, c), (c - r + h * 0.7, c - h), (c - r + h * 0.7, c + h)],
        "R": [(c + r + h, c), (c + r - h * 0.7, c - h), (c + r - h * 0.7, c + h)],
    }
    for ch in dirs:
        dr.polygon(tri[ch], fill=WHITE)
    im.alpha_composite(big.resize((128, 128), Image.LANCZOS))
    return im


def crop(im: Image.Image) -> Image.Image:
    return im.crop(im.getchannel("A").getbbox())


def fit(im: Image.Image, w: int, h: int) -> Image.Image:
    """Scales to fit w x h (keeping the aspect), centred on a transparent w x h tile."""
    s = min(w / im.width, h / im.height)
    nw, nh = max(1, round(im.width * s)), max(1, round(im.height * s))
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.alpha_composite(resize(im, nw, nh), ((w - nw) // 2, (h - nh) // 2))
    return out


def resize(im: Image.Image, w: int, h: int) -> Image.Image:
    """Resize with premultiplied alpha, so edges don't pick up the transparent pixels' colour."""
    pm = im.convert("RGBa").resize((w, h), Image.LANCZOS)
    return pm.convert("RGBA")


def pair(a: Image.Image, b: Image.Image, w: int, h: int, diagonal: bool) -> Image.Image:
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    a, b = crop(a), crop(b)
    if diagonal:      # L1 top left, R1 bottom right (like the PC sprite)
        ta, tb = fit(a, round(w * 0.72), round(h * 0.5)), fit(b, round(w * 0.72), round(h * 0.5))
        out.alpha_composite(ta, (0, 0))
        out.alpha_composite(tb, (w - tb.width, h - tb.height))
    else:             # L2 | R2 side by side
        ta, tb = fit(a, w // 2, h), fit(b, w // 2, h)
        out.alpha_composite(ta, (0, 0))
        out.alpha_composite(tb, (w - tb.width, 0))
    return out


def main() -> None:
    gdir, orig, xml, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4])
    preview = Path(sys.argv[5]) if len(sys.argv) > 5 else None
    g = {
        "cross": glyph(gdir, "20A3"), "circle": glyph(gdir, "20A7"), "square": glyph(gdir, "20AA"),
        "triangle": glyph(gdir, "20AB"), "options": glyph(gdir, "2105"), "touchpad": glyph(gdir, "2113"),
        "r2": glyph(gdir, "2126"), "r1": glyph(gdir, "212E"), "l2": glyph(gdir, "2153"), "l1": glyph(gdir, "2154"),
        "L": glyph(gdir, "215B", 1), "R": glyph(gdir, "215D"), "dpad": glyph(gdir, "215E"),
        "d_left": glyph(gdir, "2190"), "d_up": glyph(gdir, "2191"), "d_right": glyph(gdir, "2192"),
        "d_down": glyph(gdir, "2193"), "d_lr": glyph(gdir, "2194"), "d_ud": glyph(gdir, "2195"),
        "l3": glyph(gdir, "2196"), "r3": glyph(gdir, "2197"),
    }
    stick_dirs = {"": "", "_Down": "D", "_Left": "L", "_Right": "R", "_Up": "U", "_Left_Right": "LR",
                  "_Up_Down": "UD", "_Up_Down_Left_Right": "UDLR"}
    art = {
        "Button_A": g["cross"], "Button_B": g["circle"], "Button_X": g["square"], "Button_Y": g["triangle"],
        "Dpad": g["dpad"], "Dpad_Down": g["d_down"], "Dpad_Left": g["d_left"], "Dpad_Left_Right": g["d_lr"],
        "Dpad_Right": g["d_right"], "Dpad_Up": g["d_up"], "Dpad_Up_Down": g["d_ud"], "Dpad_Up_Down_Left_Right": g["dpad"],
        "L3": g["l3"], "R3": g["r3"], "L_Shoulder": g["l1"], "R_Shoulder": g["r1"], "L_Trigger": g["l2"],
        "R_Trigger": g["r2"], "Select": g["touchpad"], "Start": g["options"],
    }
    for suf, dirs in stick_dirs.items():
        art["L_Analog" + suf] = stick(g["L"], dirs) if dirs else g["L"]
        art["R_Analog" + suf] = stick(g["R"], dirs) if dirs else g["R"]

    text = xml.read_text(encoding="utf-8")
    m = re.search(r'width="(\d+)" height="(\d+)"', text)
    W, H = int(m.group(1)), int(m.group(2))
    atlas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    done = []
    for sm in re.finditer(r"<sprite ([^/]*)/>", text):
        a = dict(re.findall(r'(\w+)="([^"]*)"', sm.group(1)))
        n, x, y, w, h = a["n"], int(a["x"]), int(a["y"]), int(a["w"]), int(a["h"])
        if n == "LShoulder_RShoulder":
            tile = pair(g["l1"], g["r1"], w, h, True)
        elif n == "LTrigger_RTrigger":
            tile = pair(g["l2"], g["r2"], w, h, False)
        elif n not in art:
            raise SystemExit(f"no PlayStation art for sprite {n}")
        elif "oW" in a:      # trimmed sprite: the glyph's visible part fills the trimmed box
            tile = fit(crop(art[n]), w, h)
        else:                # full 80 x 80 cell: the whole 128 px glyph cell, scaled
            tile = resize(art[n], w, h)
        atlas.alpha_composite(tile, (x, y))
        done.append(n)

    # DDS: the original's header (A8R8G8B8, full mip chain), our pixels
    raw = orig.read_bytes()
    assert raw[:4] == b"DDS ", "not a DDS"
    hdr = bytearray(raw[:128])
    h_, w_ = struct.unpack_from("<II", hdr, 12)
    mips = struct.unpack_from("<I", hdr, 28)[0]
    bits, rmask, gmask, bmask, amask = struct.unpack_from("<IIIII", hdr, 88)
    assert (w_, h_) == (W, H) and bits == 32 and (rmask, gmask, bmask, amask) == (0xFF0000, 0xFF00, 0xFF, 0xFF000000), \
        "unexpected DDS format"
    data = bytearray()
    lvl, lw, lh = atlas, W, H
    for i in range(max(1, mips)):
        if i:
            lw, lh = max(1, lw // 2), max(1, lh // 2)
            lvl = resize(atlas, lw, lh)
        r, gg, b, al = lvl.split()
        data += Image.merge("RGBA", (b, gg, r, al)).tobytes()     # BGRA in memory
    assert len(hdr) + len(data) == len(raw), f"size {len(hdr) + len(data)} != original {len(raw)}"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(bytes(hdr) + bytes(data))
    if preview:
        bg = Image.new("RGBA", (W, H), (70, 70, 70, 255))
        bg.alpha_composite(atlas)
        bg.resize((W * 2, H * 2), Image.NEAREST).save(preview)
    print(f"{out}: {len(done)} sprites, {W}x{H}, {mips} mips")


if __name__ == "__main__":
    main()
