#!/usr/bin/env python3
"""Turns the ASCII-art icons below into Rez icon resources: 'ICN#' (black
and white, icon + mask) and the colour versions 'icl8' (256 colours) and
'icl4' (16), which the Finder picks up by the same ID on colour Macs.

'#' = black pixel, '.' = white pixel inside the icon, ' ' = outside (masked).
The colours come from rules over the same art (see colour()).
Usage: mkicons.py > ../src/icons.r      mkicons.py --preview FILE.ppm
"""
import sys

APP = """

   ###################
   #.................##
   #.................#.#
   #.................#..#
   #..#########......####
   #....................#   ##
   #..############.....#   ###
   #..................#.  ###
   #..##########.....#.  ###
   #................#.. ###
   #..###########...#. ###
   #...............#. ###
   #..#########....#.###
   #..............#.###.#
   #..###########.####..#
   #..............###...#
   #..########...##.....#
   #.............#......#
   #..#######...........#
   #....................#
   #..#############.....#
   #....................#
   #..###########.......#
   #....................#
   #..##########........#
   #....................#
   #....................#
   ######################



"""

DOC = """

     ################
     #..............##
     #..............#.#
     #..............#..#
     #..............#...#
     #..#.#.........#####
     #.#####............#
     #..#.#..#####......#
     #.#####............#
     #..#.#.............#
     #..................#
     #..##############..#
     #..................#
     #.################.#
     #..................#
     #.################.#
     #..................#
     #.#############....#
     #..................#
     #..................#
     #..##############..#
     #..................#
     #.################.#
     #..................#
     #.##########.......#
     #..................#
     #..................#
     ####################



"""


def rows(art):
    lines = art.strip("\n").split("\n")
    lines = [l.ljust(32)[:32] for l in lines]
    lines += [" " * 32] * (32 - len(lines))
    return lines[:32]


def fill_mask(lines):
    """The mask is every pixel inside the icon's outline: fill each row
    from its first to its last non-space pixel."""
    out = []
    for l in lines:
        idx = [i for i, c in enumerate(l) if c != " "]
        if idx:
            a, b = idx[0], idx[-1]
            out.append("".join("#" if a <= i <= b else " " for i in range(32)))
        else:
            out.append(" " * 32)
    return out


def hexrows(lines, on):
    words = []
    for l in lines:
        v = 0
        for i, c in enumerate(l):
            if c in on:
                v |= 1 << (31 - i)
        words.append("%08X" % v)
    return words


def icn(resid, name, art):
    lines = rows(art)
    icon = hexrows(lines, "#")
    mask = hexrows(fill_mask(lines), "#")
    out = ["resource 'ICN#' (%d, \"%s\") {" % (resid, name), "\t{"]
    for block, last in ((icon, False), (mask, True)):
        for i in range(0, 32, 4):
            out.append('\t\t$"' + " ".join(block[i:i + 4]) + '"')
        if not last:
            out[-1] += ","
    out.append("\t}")
    out.append("};")
    return "\n".join(out)


# ---------------------------------------------------------------- colour
#
# Each colour: (index in the Mac's standard 256-colour table, index in its
# 16-colour table, RGB for the preview). In the 256-colour table, 0-214
# are a 6x6x6 cube from white down, 245-254 a grey ramp, 255 black.

def cube(r, g, b):
    return (5 - r) * 36 + (5 - g) * 6 + (5 - b)


COLOURS = {
    'K': (255, 15, (0x00, 0x00, 0x00)),              # black
    'W': (0, 0, (0xFF, 0xFF, 0xFF)),                 # white
    'L': (246, 12, (0xDD, 0xDD, 0xDD)),              # light grey
    'D': (251, 14, (0x55, 0x55, 0x55)),              # dark grey (text)
    'G': (250, 13, (0x77, 0x77, 0x77)),              # graphite
    'Y': (cube(5, 5, 0), 1, (0xFF, 0xFF, 0x00)),     # yellow
    'O': (cube(5, 3, 0), 2, (0xFF, 0x99, 0x00)),     # orange
    'B': (cube(3, 1, 0), 10, (0x99, 0x33, 0x00)),    # brown
    'T': (cube(5, 4, 2), 11, (0xFF, 0xCC, 0x66)),    # tan (bare wood)
    'U': (cube(0, 2, 5), 6, (0x00, 0x66, 0xFF)),     # blue
}


def colour(name, lines):
    """One colour letter per pixel (' ' outside the icon)."""
    out = []
    for y, l in enumerate(lines):
        row = []
        for x, c in enumerate(l):
            if c == ' ':
                row.append(' '); continue
            k = 'K' if c == '#' else 'W'
            if name == 'APP':
                pen = 5 <= y <= 17 and x >= 13 and 29 <= x + y <= 35
                corner = y <= 4 and x >= 21
                if pen and y >= 15:                  # graphite tip
                    k = 'G' if c == '#' else 'W'
                elif pen and y >= 13:                # sharpened wood
                    k = 'T' if (c == '.' or x + y in (32, 33)) else 'K'
                elif pen:                            # the painted barrel
                    k = {32: 'Y', 33: 'Y', 34: 'O', 35: 'B'}.get(x + y, k)
                elif corner and c == '.':
                    k = 'L'
                elif c == '#' and 5 <= x <= 19 and 0 < y < 27:
                    k = 'D'                          # lines of text
            else:
                corner = y <= 4 and x >= 21
                if corner and c == '.':
                    k = 'L'
                elif c == '#' and 7 <= x <= 11 and 5 <= y <= 9:
                    k = 'U'                          # the Markdown '#'
                elif c == '#' and 13 <= x <= 17 and y == 7:
                    k = 'K'                          # the heading
                elif c == '#' and 6 <= x <= 22 and 5 < y < 27:
                    k = 'D'
            row.append(k)
        out.append(''.join(row))
    return out


def colour_res(kind, resid, name, cols):
    data = bytearray()
    if kind == 'icl8':
        for l in cols:
            data += bytes(COLOURS[c][0] if c != ' ' else 0 for c in l)
    else:
        for l in cols:
            n = [COLOURS[c][1] if c != ' ' else 0 for c in l]
            data += bytes((n[i] << 4) | n[i + 1] for i in range(0, 32, 2))
    hx = data.hex().upper()
    out = ["data '%s' (%d, \"%s\") {" % (kind, resid, name)]
    step = 64
    for i in range(0, len(hx), step):
        chunk = hx[i:i + step]
        out.append('\t$"' + ' '.join(chunk[j:j + 8] for j in range(0, len(chunk), 8)) + '"')
    out.append("};")
    return "\n".join(out)


def preview(path):
    """Both icons side by side, 8x, on grey, as a PPM."""
    z, w, h = 8, 2 * 32 * 8 + 3 * 16, 32 * 8 + 32
    px = [[(0xA0, 0xA0, 0xA0)] * w for _ in range(h)]
    for n, (name, art) in enumerate((('APP', APP), ('DOC', DOC))):
        cols = colour(name, rows(art))
        for y, l in enumerate(cols):
            for x, c in enumerate(l):
                if c == ' ':
                    continue
                for dy in range(z):
                    for dx in range(z):
                        px[16 + y * z + dy][16 + n * (32 * z + 16) + x * z + dx] = COLOURS[c][2]
    with open(path, 'wb') as f:
        f.write(b'P6\n%d %d\n255\n' % (w, h))
        for r in px:
            f.write(bytes(v for p in r for v in p))


if len(sys.argv) > 2 and sys.argv[1] == '--preview':
    preview(sys.argv[2])
    sys.exit(0)

print("/* generated by tools/mkicons.py - do not edit */\n")
print('#include "Icons.r"\n')
for resid, name, key, art in ((128, "Nova", 'APP', APP), (129, "Nova book", 'DOC', DOC)):
    print(icn(resid, name, art))
    print()
    cols = colour(key, rows(art))
    print(colour_res('icl8', resid, name, cols))
    print()
    print(colour_res('icl4', resid, name, cols))
    print()
