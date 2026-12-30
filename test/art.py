#!/usr/bin/env python3
"""Make test pictures without needing any source images:  art.py OUTDIR"""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import mkpic


def sphere(w, h):
    rows, r = [], h * 0.36
    for y in range(h):
        row = []
        for x in range(w):
            dx, dy = (x - w / 2) / r, (y - h * 0.46) / r
            d = dx * dx + dy * dy
            if d < 1:
                row.append(max(0.03, (-0.5 * dx - 0.6 * dy + 0.62 * math.sqrt(1 - d))))
            else:
                row.append(0.25 + 0.6 * y / h)
        rows.append(row)
    return rows


def night(w, h):
    """Tall: a moon at the top, ridges at the bottom, so the pan is obvious."""
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            v = 0.05 + 0.5 * (y / h) ** 2
            if math.hypot(x - w * 0.7, y - 110) < 60:
                v = 0.95 - 0.15 * (math.sin(x / 9) * math.sin(y / 7) > 0.5)
            elif (x * 7919 + y * 104729) % 1613 == 0:
                v = 1
            for k in range(4):
                if y > h * (0.6 + 0.09 * k) + 28 * math.sin(x / (50 + 17 * k) + k * 2) + 9 * math.sin(x / 13 + k):
                    v = 0.42 - 0.13 * k
            row.append(v)
        rows.append(row)
    return rows


def rings(w, h):
    return [[0.5 + 0.5 * math.sin(math.hypot(x - w / 2, y - h / 2) ** 1.5 / 60) for x in range(w)] for y in range(h)]


def chart(w, h):
    """Hard edges: a one-pixel border and a grid, to show any scaling or misplacement."""
    return [[int(x in (0, w - 1) or y in (0, h - 1) or x % 32 == 0 or y % 32 == 0 or
                 (x < 64 and y < 64 and (x + y) % 2)) for x in range(w)] for y in range(h)]


def macbinary(name, kind, creator, data):
    head = bytearray(128)
    head[1] = len(name)
    head[2:2 + len(name)] = name
    head[65:73] = kind + creator
    head[83:87] = struct.pack(">I", len(data))
    return bytes(head) + data + bytes(-len(data) % 128)


def pict2(bits):
    """Version 2 opcodes round the same bitmap (everything is word-aligned)."""
    v1 = mkpic.pict(bits)[512:]
    h, w = len(bits), len(bits[0])
    rect = struct.pack(">4h", 0, 0, h, w)
    at = 2 + 8 + 2 + 11                     # size, frame, version, clip
    body = v1[at + 1:-1]
    out = v1[:10] + b"\x00\x11\x02\xff" + b"\x0c\x00" + bytes.fromhex("ffffffff") + struct.pack(
        ">4i", 0, 0, w << 16, h << 16) + bytes(4) + b"\x00\x01\x00\x0a" + rect + b"\x00\x98" + body
    out += bytes(len(out) % 2) + b"\x00\xff"
    return bytes(512) + out


def make():
    s = mkpic.to_bits(sphere(512, 342), "atkinson")
    n = mkpic.to_bits(night(512, 720), "floyd")
    r = mkpic.to_bits(rings(512, 342), "bayer")
    c = chart(512, 342)
    small = chart(300, 200)
    paint = mkpic.macpaint(s)
    return {
        "1 Sphere": (paint, "paint"),
        "2 Night": (mkpic.macpaint(n), "paint"),
        "3 Rings": (mkpic.pict(r), "pict"),
        "4 Chart": (pict2(c), "pict"),
        "5 Small": (mkpic.pict(small), "pict"),
        "6 Wrapped": (macbinary(b"6 Wrapped", b"PNTG", b"MPNT", mkpic.macpaint(r)), "paint"),
        "7 Tall pict": (mkpic.pict(n), "pict"),
        # None of these may be shown, or do any harm.
        "bad cut short": (paint[:len(paint) // 2], "none"),
        "bad pict cut short": (mkpic.pict(r)[:4000], "none"),
        "bad text": (b"This is not a picture.\r" * 60, "none"),
        ".partial": (paint, "paint"),       # a good file, but the name says it isn't finished
    }


if __name__ == "__main__":
    os.makedirs(sys.argv[1], exist_ok=True)
    for name, (data, _) in make().items():
        open(os.path.join(sys.argv[1], name), "wb").write(data)
