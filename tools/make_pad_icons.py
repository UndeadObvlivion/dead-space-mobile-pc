#!/usr/bin/env python3
"""make_pad_icons.py KENNEY_DIR: builds src/pad_icons.png from Kenney's "Input Prompts" (CC0, kenney.nl/assets/input-prompts).

One row per kind of controller, one 128x128 cell per button, in the order of SDL_GameControllerButton and then the
triggers, sticks, D-pad and grips (src/pad_icons.cpp reads it that way; None = no such button). Only the shape is kept, as grey = opacity: the game draws
its text in one colour. In the coloured D-pads the arrow meant is red; the rest of the cross is made fainter.
"""
import os, struct, sys, zlib

XB, PS, SW = "Xbox Series/Double/xbox_", "PlayStation Series/Double/playstation", "Nintendo Switch/Double/switch_"
ST = "Steam Controller/Double/"
DPAD = ["dpad_up", "dpad_down", "dpad_left", "dpad_right"]
def xbox(back, start):
    return [XB + n for n in ["button_a", "button_b", "button_x", "button_y", back, "guide", start, "stick_l_press", "stick_r_press", "lb", "rb"]
            + DPAD + ["lt", "rt", "stick_l", "stick_r", "dpad"]]
def ps(back, start):
    return [PS + n for n in ["_button_cross", "_button_circle", "_button_square", "_button_triangle", back, "_button_analog", start,
                             "_button_l3", "_button_r3", "_trigger_l1", "_trigger_r1"]
            + ["_" + d for d in DPAD] + ["_trigger_l2", "_trigger_r2", "_stick_l", "_stick_r", "_dpad"]]
ROWS = [
    xbox("button_view", "button_menu"),
    xbox("button_back", "button_start"),
    ps("3_button_select", "3_button_start"),
    ps("4_button_share", "4_button_options"),
    ps("5_button_create", "5_button_options"),
    [SW + n for n in ["button_a", "button_b", "button_x", "button_y", "button_minus", "button_home", "button_plus", "stick_l_press",
                      "stick_r_press", "button_l", "button_r"] + DPAD + ["button_zl", "button_zr", "stick_l", "stick_r", "dpad"]],
    # (its left pad is the D-pad, its right pad the right stick)
    [ST + n for n in ["steam_button_a", "steam_button_b", "steam_button_x", "steam_button_y", "steam_button_back_icon", "controller_steam",
                      "steam_button_start_icon", "steam_stick_l_press", "steam_button_rp", "steam_lb", "steam_rb"] + ["steam_" + d for d in DPAD]
                   + ["steam_lt", "steam_rt", "steam_stick", "steam_button_rp", "steam_dpad_none", "steam_rg", "steam_lg"]],
]
ROWS = [r + [None] * (22 - len(r)) for r in ROWS]
CELL = 128

def load(path):
    d = open(path, "rb").read()
    pos, idat, pal, trns = 8, b"", b"", b""
    while pos < len(d):
        n, t = struct.unpack(">I4s", d[pos:pos + 8])
        c = d[pos + 8:pos + 8 + n]
        if t == b"IHDR": w, h, depth, kind, _, _, lace = struct.unpack(">IIBBBBB", c)
        elif t == b"IDAT": idat += c
        elif t == b"PLTE": pal = c
        elif t == b"tRNS": trns = c
        pos += 12 + n
    assert not lace and (depth == 8 or kind == 3), path
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind]
    stride, step = (w * ch * depth + 7) // 8, max(1, ch * depth // 8)
    raw, out, up = zlib.decompress(idat), [], bytearray(stride)
    for y in range(h):
        ft, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a, b, c = row[x - step] if x >= step else 0, up[x], up[x - step] if x >= step else 0
            if ft == 1: v = a
            elif ft == 2: v = b
            elif ft == 3: v = (a + b) // 2
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                v = a if pa <= pb and pa <= pc else b if pb <= pc else c
            else: v = 0
            row[x] = (row[x] + v) & 255
        up = row
        line = []
        for x in range(w):
            if kind == 3:
                i = row[x * depth // 8] >> (8 - depth - x * depth % 8) & ((1 << depth) - 1)
                line.append((*pal[i * 3:i * 3 + 3], trns[i] if i < len(trns) else 255))
            elif kind == 6: line.append(tuple(row[x * 4:x * 4 + 4]))
            elif kind == 4: line.append((row[x * 2],) * 3 + (row[x * 2 + 1],))
            elif kind == 2: line.append(tuple(row[x * 3:x * 3 + 3]) + (255,))
            else: line.append((row[x],) * 3 + (255,))
        out.append(line)
    assert w == CELL and h == CELL, path
    return out

def shape(path):
    faint = path[:-4].rsplit("_", 1)[-1] in ("up", "down", "left", "right")
    # white (no colour) has as much green as red
    return [bytes(int(a * (0.35 if faint and g > r * 0.7 else 1)) for r, g, b, a in line) for line in load(path)]

rows = []
for names in ROWS:
    cells = [shape(os.path.join(sys.argv[1], n + ".png")) if n else [bytes(CELL)] * CELL for n in names]
    for y in range(CELL): rows.append(b"\0" + b"".join(c[y] for c in cells))
def chunk(t, c): return struct.pack(">I", len(c)) + t + c + struct.pack(">I", zlib.crc32(t + c) & 0xffffffff)
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "pad_icons.png")
open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", CELL * len(ROWS[0]), len(rows), 8, 0, 0, 0, 0))
                      + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))
