#!/usr/bin/env python3
"""
Turn ordinary images into 1-bit pictures at the Mac's own resolution, for Easel.

  mkpic.py [options] IMAGE...

  -o DIR              where to write (default: the current folder)
  --format paint|pict MacPaint (default) or PICT
  --fit crop|pad|tall|wide
                      crop: fill 512x342, trimming what overhangs (default)
                      pad:  show all of it, with black around it
                      tall: 512 wide and up to 720 tall; Easel pans down it
                      wide: 342 tall and up to 2000 wide, always a PICT; Easel pans along it
  --dither atkinson|floyd|bayer|none      (default atkinson)
  --gamma N           brightness: lower is lighter (default 1.4; 2.2 is physically right for a
                      CRT, but usually too dark for photographs)
  --invert            swap black and white
  --preview           write a PNG of each result as well

Reads whatever gdk-pixbuf can (JPEG, PNG, GIF, TIFF, BMP...); no Python packages needed.
"""
import argparse
import ctypes
import os
import re
import struct
import sys
import unicodedata
import zlib

SCREEN_W, SCREEN_H = 512, 342
WIDEST = 2000                   # what pict() can do
PAINT_W, PAINT_H = 576, 720


# ---- reading ----

def load_scaled(path, fit):
    """Return (width, height, rows of 0..255 luminance), scaled and cropped for the screen."""
    pb = ctypes.CDLL("libgdk_pixbuf-2.0.so.0")
    ptr, i = ctypes.c_void_p, ctypes.c_int
    pb.gdk_pixbuf_new_from_file.restype = ptr
    pb.gdk_pixbuf_new_from_file.argtypes = [ctypes.c_char_p, ptr]
    for name, restype, args in (("apply_embedded_orientation", ptr, [ptr]),
                                ("scale_simple", ptr, [ptr, i, i, i]),
                                ("get_pixels", ptr, [ptr]), ("get_width", i, [ptr]),
                                ("get_height", i, [ptr]), ("get_rowstride", i, [ptr]),
                                ("get_n_channels", i, [ptr])):
        f = getattr(pb, "gdk_pixbuf_" + name)
        f.restype, f.argtypes = restype, args

    img = pb.gdk_pixbuf_new_from_file(os.fsencode(path), None)
    if not img:
        raise ValueError("can't read %s as an image" % path)
    img = pb.gdk_pixbuf_apply_embedded_orientation(img)
    w, h = pb.gdk_pixbuf_get_width(img), pb.gdk_pixbuf_get_height(img)
    if fit == "tall":
        scale = SCREEN_W / w
    elif fit == "wide":
        scale = SCREEN_H / h
    elif fit == "pad":
        scale = min(SCREEN_W / w, SCREEN_H / h)
    else:
        scale = max(SCREEN_W / w, SCREEN_H / h)
    sw, sh = max(1, round(w * scale)), max(1, round(h * scale))
    img = pb.gdk_pixbuf_scale_simple(img, sw, sh, 2)            # bilinear; averages when shrinking
    if not img:
        raise ValueError("can't scale %s" % path)
    stride, ch = pb.gdk_pixbuf_get_rowstride(img), pb.gdk_pixbuf_get_n_channels(img)
    # The last row may be shorter than the stride.
    px = ctypes.string_at(pb.gdk_pixbuf_get_pixels(img), stride * (sh - 1) + sw * ch)

    cw, chh = min(sw, WIDEST if fit == "wide" else SCREEN_W), min(sh, PAINT_H if fit == "tall" else SCREEN_H)
    x0, y0 = (sw - cw) // 2, (sh - chh) // 2
    rows = []
    for y in range(y0, y0 + chh):
        row = []
        for o in range(y * stride + x0 * ch, y * stride + (x0 + cw) * ch, ch):
            v = (px[o] * 299 + px[o + 1] * 587 + px[o + 2] * 114) / 1000
            if ch == 4:                                         # transparent: on white
                v = 255 + (v - 255) * px[o + 3] / 255
            row.append(v)
        rows.append(row)
    return cw, chh, rows


# ---- 1 bit ----

def tone(rows, gamma):
    """Stretch the contrast (ignoring the extreme 0.5%), then apply gamma. Gives 0..1."""
    flat = sorted(v for r in rows for v in r)
    lo, hi = flat[len(flat) // 200], flat[-1 - len(flat) // 200]
    if hi - lo < 1:
        lo, hi = 0, 255
    return [[min(1.0, max(0.0, (v - lo) / (hi - lo))) ** gamma for v in r] for r in rows]


KERNELS = {     # (dx, dy, weight)
    "atkinson": [(1, 0, 1 / 8), (2, 0, 1 / 8), (-1, 1, 1 / 8), (0, 1, 1 / 8), (1, 1, 1 / 8), (0, 2, 1 / 8)],
    "floyd": [(1, 0, 7 / 16), (-1, 1, 3 / 16), (0, 1, 5 / 16), (1, 1, 1 / 16)],
    "none": [],
}


def bayer(x, y):
    q = x ^ y
    return ((q & 1) << 5 | (y & 1) << 4 | (q & 2) << 2 | (y & 2) << 1 | (q & 4) >> 1 | (y & 4) >> 2)


def to_bits(rows, method):
    """0..1 brightness to rows of 0/1, where 1 is black, as on the Mac."""
    if method == "bayer":
        return [[int(v <= (bayer(x & 7, y & 7) + 0.5) / 64) for x, v in enumerate(r)] for y, r in enumerate(rows)]
    w, h = len(rows[0]), len(rows)
    buf, out = [list(r) for r in rows], []
    for y in range(h):
        line = []
        for x in range(w):
            v = buf[y][x]
            white = v >= 0.5
            line.append(0 if white else 1)
            err = v - white
            for dx, dy, k in KERNELS[method]:
                if 0 <= x + dx < w and y + dy < h:
                    buf[y + dy][x + dx] += err * k
        out.append(line)
    return out


# ---- writing ----

def pack_row(bits, row_bytes):
    bits = bits + [0] * (row_bytes * 8 - len(bits))
    return int("".join(map(str, bits)), 2).to_bytes(row_bytes, "big")


def packbits(row):
    out, i, n = bytearray(), 0, len(row)
    while i < n:
        run = 1
        while i + run < n and run < 128 and row[i + run] == row[i]:
            run += 1
        if run >= 3:
            out += bytes([257 - run, row[i]])
            i += run
            continue
        j = i
        while j < n and j - i < 128 and not (j + 2 < n and row[j] == row[j + 1] == row[j + 2]):
            j += 1
        out += bytes([j - i - 1]) + row[i:j]
        i = j
    return bytes(out)


def macpaint(bits):
    """The picture goes at the top left of the 576x720 page; the rest stays white."""
    assert len(bits[0]) <= PAINT_W and len(bits) <= PAINT_H
    rows = [pack_row(r, PAINT_W // 8) for r in bits]
    rows += [bytes(PAINT_W // 8)] * (PAINT_H - len(rows))
    return bytes(512) + b"".join(packbits(r) for r in rows)


def pict(bits):
    """A version 1 PICT: a clip rectangle and one PackBitsRect."""
    w, h = len(bits[0]), len(bits)
    rb = (w + 15) // 16 * 2
    assert 8 <= rb <= 250
    rect = struct.pack(">4h", 0, 0, h, w)
    body = rect + b"\x11\x01" + b"\x01" + struct.pack(">h", 10) + rect
    body += b"\x98" + struct.pack(">H", rb) + struct.pack(">4h", 0, 0, h, rb * 8) + rect + rect + b"\0\0"
    for r in bits:
        p = packbits(pack_row(r, rb))
        body += bytes([len(p)]) + p
    body += b"\xff"
    return bytes(512) + struct.pack(">H", (len(body) + 2) & 0xFFFF) + body


def png(bits):
    w, h = len(bits[0]), len(bits)
    raw = b"".join(b"\0" + pack_row([1 - b for b in r], (w + 7) // 8) for r in bits)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 1, 0, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def mac_name(path):
    """A name HFS will take: plain characters, no colon, at most 31 long, not hidden."""
    s = os.path.splitext(os.path.basename(path))[0]
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode()
    s = re.sub(r"[^A-Za-z0-9 ,'()-]+", " ", s)
    return re.sub(r" +", " ", s).strip()[:31].strip() or "Picture"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("images", nargs="+")
    ap.add_argument("-o", dest="dir", default=".")
    ap.add_argument("--format", choices=("paint", "pict"), default="paint")
    ap.add_argument("--fit", choices=("crop", "pad", "tall", "wide"), default="crop")
    ap.add_argument("--dither", choices=("atkinson", "floyd", "bayer", "none"), default="atkinson")
    ap.add_argument("--gamma", type=float, default=1.4)
    ap.add_argument("--invert", action="store_true")
    ap.add_argument("--preview", action="store_true")
    a = ap.parse_args()
    if a.fit == "wide":
        a.format = "pict"

    os.makedirs(a.dir, exist_ok=True)
    failed, used = 0, set()
    for path in a.images:
        try:
            w, h, rows = load_scaled(path, a.fit)
        except ValueError as e:
            print("mkpic: %s" % e, file=sys.stderr)
            failed = 1
            continue
        bits = to_bits(tone(rows, a.gamma), a.dither)
        if a.invert:
            bits = [[1 - b for b in r] for r in bits]
        if a.fit == "pad":
            left, top = (SCREEN_W - w) // 2, (SCREEN_H - h) // 2
            bits = [[1] * left + r + [1] * (SCREEN_W - w - left) for r in bits]
            bits = [[1] * SCREEN_W] * top + bits + [[1] * SCREEN_W] * (SCREEN_H - h - top)
        base = name = mac_name(path)
        n = 2
        while name.lower() in used:                 # two sources, one Mac name
            name = "%s %d" % (base[:28], n)
            n += 1
        used.add(name.lower())
        out = os.path.join(a.dir, name)
        with open(out, "wb") as f:
            f.write(macpaint(bits) if a.format == "paint" else pict(bits))
        if a.preview:
            with open(out + ".png", "wb") as f:
                f.write(png(bits))
        print("%s -> %s (%dx%d %s)" % (path, out, len(bits[0]), len(bits), a.format))
    return failed


if __name__ == "__main__":
    sys.exit(main())
