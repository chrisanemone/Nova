#!/usr/bin/env python3
"""Makes the cover colours' swatches for the menus: for each colour a 'cicn'
(colour, with the pattern as its black-and-white picture, which a 1-bit
screen shows) and a 'SICN' (the pattern alone, for Macs without colour
QuickDraw). IDs 456-477: menu icon numbers 200-221 (the Menu Manager adds 256).
The colours and patterns are kRGB and kPat in src/library.c: keep them alike.
Usage: mkswatches.py > ../src/swatches.r
"""
RGB = [(0x6A,0x2A,0x2A),(0x8A,0x3E,0x1E),(0x7A,0x5A,0x1E),(0x5A,0x5A,0x22),
       (0x2E,0x5A,0x3A),(0x1E,0x5A,0x5A),(0x2A,0x4A,0x6A),(0x1E,0x2A,0x5A),
       (0x4A,0x32,0x60),(0x6A,0x2A,0x50),(0x5A,0x3E,0x2A),(0x3A,0x3A,0x3A)]
PAT = [[0x77,0xDD]*4, [0x03,0x06,0x0C,0x18,0x30,0x60,0xC0,0x81], [0xFF]*8,
       [0xFF,0x00]*4, [0x88,0x22]*4, [0xCC]*8, [0xAA,0x55]*4,
       [0xF0]*4+[0x0F]*4, [0xC0,0x60,0x30,0x18,0x0C,0x06,0x03,0x81],
       [0xFF,0x80,0x80,0x80,0xFF,0x08,0x08,0x08], [0xFF,0x88,0x88,0x88]*2,
       [0xDD,0xFF,0x77,0xFF]*2]
NAMES = "Red Rust Ochre Olive Green Teal Blue Navy Purple Plum Brown Grey".split()
# the designs' accents (kAccent in src/covers.c); on a black-and-white screen, white
ACCENTS = [("Gold", (0xED,0xB3,0x5F)),
           ("Orange", (0xEE,0x88,0x3E)),
           ("Coral", (0xE4,0x68,0x4E)),
           ("Pink", (0xF0,0xA2,0xB6)),
           ("Lilac", (0xBB,0xA6,0xE6)),
           ("Sky", (0x8E,0xC6,0xF0)),
           ("Mint", (0x92,0xDE,0xC2)),
           ("Lime", (0xC8,0xDC,0x74)),
           ("Cream", (0xF6,0xE8,0xC0)),
           ("White", (0xFF,0xFF,0xFF))]
RGB += [c for n, c in ACCENTS]
PAT += [[0] * 8] * len(ACCENTS)
NAMES += [n for n, c in ACCENTS]
T, B, L, R = 2, 14, 1, 15            # the swatch: 14 by 12, a black edge

def cell(i, y, x):
    """0 white/outside, 1 black, 2 the colour; and the pattern's bit."""
    if not (T <= y < B and L <= x < R):
        return None
    if y in (T, B - 1) or x in (L, R - 1):
        return 1, 1
    return 2, (PAT[i][y % 8] >> (7 - x % 8)) & 1

def bits(f):
    out = b''
    for y in range(16):
        v = 0
        for x in range(16):
            v = v << 1 | f(y, x)
        out += v.to_bytes(2, 'big')
    return out

def cicn(i):
    w = lambda n, k: n.to_bytes(k, 'big')
    # PixMap, 2 bits a pixel
    pm = w(0,4) + w(0x8000 | 4,2) + w(0,2)*2 + w(16,2)*2 + w(0,2) + w(0,2) + w(0,4) \
       + w(0x00480000,4)*2 + w(0,2) + w(2,2) + w(1,2) + w(2,2) + w(0,4)*3
    bm = lambda: w(0,4) + w(2,2) + w(0,2)*2 + w(16,2)*2
    mask = bits(lambda y, x: cell(i, y, x) is not None)
    mono = bits(lambda y, x: (cell(i, y, x) or (0, 0))[1])
    r, g, b = RGB[i]
    ct = w(0,4) + w(0,2) + w(2,2)
    for v, (rr, gg, bb) in enumerate([(0xFF,0xFF,0xFF), (0,0,0), (r,g,b)]):
        ct += w(v,2) + w(rr*257,2) + w(gg*257,2) + w(bb*257,2)
    px = b''
    for y in range(16):
        v = 0
        for x in range(16):
            v = v << 2 | (cell(i, y, x) or (0, 0))[0]
        px += v.to_bytes(4, 'big')
    return pm + bm() + bm() + w(0,4) + mask + mono + ct + px

def hexdata(d):
    return '\n'.join('\t$"%s"' % d[k:k+16].hex().upper() for k in range(0, len(d), 16))

print('/* made by tools/mkswatches.py: the cover colours\' swatches for the menus */\n')
for i in range(len(RGB)):
    print("data 'cicn' (%d, \"%s\") {\n%s\n};\n" % (456 + i, NAMES[i], hexdata(cicn(i))))
    print("data 'SICN' (%d, \"%s\") {\n%s\n};\n" % (456 + i, NAMES[i],
          hexdata(bits(lambda y, x: (cell(i, y, x) or (0, 0))[1]))))
