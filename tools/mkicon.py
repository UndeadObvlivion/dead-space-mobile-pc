#!/usr/bin/env python3
"""mkicon.py OUT.ico [PREVIEW.png]: draws the port's own icon (src/deadspace.ico): glowing bars on dark steel.

Our own drawing, so that the program has an icon without shipping any of the game's art. The window, the taskbar
and the shortcuts use the game's icon instead, taken from the player's APK (src/app_icon.cpp).
"""
import math
import struct
import sys
import zlib

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def box(x, y, cx, cy, hw, hh, r):
    """distance to a rounded box (negative inside)"""
    dx, dy = abs(x - cx) - hw + r, abs(y - cy) - hh + r
    return math.hypot(max(dx, 0), max(dy, 0)) + min(max(dx, dy), 0) - r


def mix(a, b, t):
    return tuple(p + (q - p) * t for p, q in zip(a, b))


# half width of each bar, top to bottom
BARS = [0.29, 0.25, 0.21, 0.17]


def shade(x, y, size):
    """colour and cover at x, y (0..1)"""
    soft = 1.0 / size
    d = box(x, y, 0.5, 0.5, 0.48, 0.48, 0.11)
    cover = min(max(0.5 - d / soft, 0), 1)
    c = mix((44, 54, 62), (10, 13, 17), min(1, y * 1.15))
    rim = max(0.035, 1.1 / size)
    if d > -rim:
        c = mix((104, 124, 136), (46, 56, 64), y)
    glow = bar = 0.0
    for i, w in enumerate(BARS):
        b = box(x, y, 0.5, 0.215 + 0.19 * i, w, 0.062, 0.028)
        bar = max(bar, min(max(0.5 - b / soft, 0), 1))
        glow += math.exp(-max(b, 0) / 0.055) * 0.5
    c = mix(c, (24, 170, 190), min(glow, 0.75) if d <= -rim else 0)
    c = mix(c, mix((205, 255, 255), (70, 225, 240), min(1, abs(x - 0.5) / 0.26)), bar)
    return c, cover


def render(size):
    n = 4 if size <= 64 else 2
    out = bytearray()
    for py in range(size):
        for px in range(size):
            r = g = b = a = 0.0
            for sy in range(n):
                for sx in range(n):
                    c, k = shade((px + (sx + .5) / n) / size, (py + (sy + .5) / n) / size, size)
                    r, g, b, a = r + c[0] * k, g + c[1] * k, b + c[2] * k, a + k
            out += bytes((int(r / a + .5), int(g / a + .5), int(b / a + .5), int(255 * a / n / n + .5))) if a else bytes(4)
    return bytes(out)


def png(size, rgba):
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    rows = b"".join(b"\0" + rgba[y * size * 4:(y + 1) * size * 4] for y in range(size))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")


def bmp(size, rgba):
    rows = b"".join(bytes(v for x in range(size) for v in (rgba[(y * size + x) * 4 + 2], rgba[(y * size + x) * 4 + 1],
                                                           rgba[(y * size + x) * 4], rgba[(y * size + x) * 4 + 3]))
                    for y in reversed(range(size)))
    mask = bytes(((size + 31) // 32) * 4 * size)
    return struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(rows) + len(mask), 0, 0, 0, 0) + rows + mask


pics = [(s, render(s)) for s in SIZES]
data = [png(s, p) if s >= 256 else bmp(s, p) for s, p in pics]
head, at = struct.pack("<HHH", 0, 1, len(data)), 6 + 16 * len(data)
for s, d in zip(SIZES, data):
    head += struct.pack("<BBBBHHII", s & 255, s & 255, 0, 0, 1, 32, len(d), at)
    at += len(d)
open(sys.argv[1], "wb").write(head + b"".join(data))
if len(sys.argv) > 2:
    open(sys.argv[2], "wb").write(png(256, pics[-1][1]))
