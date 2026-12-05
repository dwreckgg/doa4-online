#!/usr/bin/env python3
"""Packs the button prompt icons (assets/button_prompts/*.png, Kenney "Input Prompts", CC0) into
src/doa4_button_prompt_icons.inc, which src/doa4_button_prompts.cpp compiles in.

Each icon is stored as its palette (RGBA, fully transparent entries made 0,0,0,0) and its pixels as runs of one palette
entry (length 1-255, entry), row by row: about 1 KB an icon, read with a few lines of C++ (no PNG decoder in the game).
Colours listed in RECOLOUR are changed while packing. Standard library only. The PNG reader takes what the Kenney files are: 8-bit-or-less palette PNGs (colour type 3, with
or without tRNS) and 8-bit RGBA (colour type 6, more than 256 colours refused), not interlaced.

  python tools/make_button_prompt_icons.py           writes the .inc
  python tools/make_button_prompt_icons.py --check   exits 1 when the .inc is not what the PNGs make
"""

import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets" / "button_prompts"
OUT = ROOT / "src" / "doa4_button_prompt_icons.inc"

# The order is the C++ enum IconId in doa4_button_prompts.cpp.
ICONS = [
    "playstation_button_cross",
    "playstation_button_circle",
    "playstation_button_square",
    "playstation_button_triangle",
    "playstation_button_color_cross",
    "playstation_button_color_circle",
    "playstation_button_color_square",
    "playstation_button_color_triangle",
    "playstation_trigger_l1_alternative",
    "playstation_trigger_r1_alternative",
    "playstation_trigger_l2_alternative",
    "playstation_trigger_r2_alternative",
    "switch_button_a",
    "switch_button_b",
    "switch_button_x",
    "switch_button_y",
    "switch_button_l",
    "switch_button_r",
    "switch_button_zl",
    "switch_button_zr",
    "steamdeck_button_a",
    "steamdeck_button_b",
    "steamdeck_button_x",
    "steamdeck_button_y",
    "steamdeck_button_l1",
    "steamdeck_button_r1",
    "steamdeck_button_l2",
    "steamdeck_button_r2",
]


def read_png(path):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path.name}: not a PNG")
    pos, idat, plte, trns, ihdr = 8, b"", None, None, None
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        kind, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            plte = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    width, height, depth, colour, _, _, interlace = ihdr
    if interlace or not ((colour == 3 and depth in (1, 2, 4, 8)) or (colour == 6 and depth == 8)):
        raise ValueError(f"{path.name}: colour type {colour}, depth {depth}, interlace {interlace} not handled")
    bpp = 4 if colour == 6 else 1  # bytes per pixel for the filters (sub-byte depths count as 1)
    stride = width * 4 if colour == 6 else (width * depth + 7) // 8
    raw = zlib.decompress(idat)
    rows, prev = [], bytearray(stride)
    for y in range(height):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
            elif f != 0:
                raise ValueError(f"{path.name}: filter {f}")
        rows.append(line)
        prev = line
    pixels = []
    for line in rows:
        for x in range(width):
            if colour == 6:
                pixels.append(tuple(line[4 * x:4 * x + 4]))
            else:
                bit = x * depth
                k = (line[bit // 8] >> (8 - depth - bit % 8)) & ((1 << depth) - 1)
                alpha = trns[k] if trns is not None and k < len(trns) else 255
                pixels.append((plte[3 * k], plte[3 * k + 1], plte[3 * k + 2], alpha))
    return width, height, [(0, 0, 0, 0) if p[3] == 0 else p for p in pixels]


# Colours changed while packing (the PNGs stay Kenney's own): Kenney's purple cross made DualShock 4 blue.
# Every pixel within 12 of `from` on each channel takes `to`, keeping its alpha.
RECOLOUR = {
    "playstation_button_color_cross": ((124, 102, 232), (92, 152, 236)),
}


def pack(name):
    width, height, pixels = read_png(ASSETS / f"{name}.png")
    if name in RECOLOUR:
        src, dst = RECOLOUR[name]
        pixels = [
            (*dst, p[3]) if p[3] and all(abs(p[i] - src[i]) <= 12 for i in range(3)) else p for p in pixels
        ]
    palette = sorted(set(pixels))
    if len(palette) > 256:
        raise ValueError(f"{name}.png: more than 256 colours")
    entry = {c: i for i, c in enumerate(palette)}
    runs, i = [], 0
    while i < len(pixels):
        n = 1
        while i + n < len(pixels) and n < 255 and pixels[i + n] == pixels[i]:
            n += 1
        runs += [n, entry[pixels[i]]]
        i += n
    return width, height, palette, runs


def hex_lines(values, per_line=24):
    return [
        "    " + ", ".join(f"0x{v:02X}" for v in values[i:i + per_line]) + ","
        for i in range(0, len(values), per_line)
    ]


def make():
    out = [
        "// Generated by tools/make_button_prompt_icons.py from assets/button_prompts/*.png: the PlayStation, Nintendo",
        "// Switch and Steam Deck button icons of Kenney's \"Input Prompts\" (www.kenney.nl, CC0; assets/button_prompts/License.txt).",
        "// Do not edit: change the PNGs and run the tool again. Each icon: its RGBA palette, then (run length, entry) pairs",
        "// row by row.",
        "",
    ]
    table = []
    for k, name in enumerate(ICONS):
        width, height, palette, runs = pack(name)
        out.append(f"// {name}.png")
        out.append(f"inline constexpr uint8_t kIconPalette{k}[] = {{")
        out += hex_lines([v for c in palette for v in c])
        out.append("};")
        out.append(f"inline constexpr uint8_t kIconRuns{k}[] = {{")
        out += hex_lines(runs)
        out.append("};")
        table.append(
            f"    {{\"{name}\", {width}, {height}, kIconPalette{k}, {len(palette)}, kIconRuns{k}, {len(runs)}}},")
    out.append(f"inline constexpr IconData kIconData[{len(ICONS)}] = {{")
    out += table
    out.append("};")
    return "\n".join(out) + "\n"


def main():
    text = make()
    if "--check" in sys.argv[1:]:
        current = OUT.read_text(encoding="utf-8") if OUT.exists() else ""
        if current != text:
            print(f"{OUT.relative_to(ROOT)} is out of date: run tools/make_button_prompt_icons.py")
            return 1
        print(f"{OUT.relative_to(ROOT)} is up to date")
        return 0
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {OUT.relative_to(ROOT)} ({len(ICONS)} icons)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
