/*
 * covers.c - the designs on the books' covers in the library.
 *
 * A design is one long, kept with the book (the fifth in its 'FOwc'): the
 * style, 1 to kDesigns, in the low byte (0: a plain cover), and above it
 * 16 bits of chance, which place the shapes, and above those its accent
 * (1 to kAccents; 0: the one that suits the cover's colour). The same number always
 * draws the same picture. The styles follow NEO's covers, made of a few
 * flat shapes: a cover is only 76 dots wide, and is drawn afresh each time.
 *
 * Shapes are painted in one of five tones of the cover's colour. On a
 * black-and-white screen the tones are its pattern, greys, white and black,
 * and shapes get an edge (Edge) to stand off the pattern.
 */
#include "nova.h"

enum { tGround, tMid, tPale, tBright, tDark };

static struct {
    Rect r;                     /* the picture */
    short w, h;
    Boolean colour;
    const RGBColor *base;
    RGBColor accent;
    const Pattern *pat;
    unsigned long seed;
} a;

/* 0 to n - 1, by chance */
static short R(short n)
{
    a.seed = a.seed * 1103515245UL + 12345;
    return (short)((a.seed >> 16 & 0x7FFF) % n);
}

/* a part of 256 of the way from v to to */
static unsigned short Mix(unsigned short v, unsigned short to, short part)
{
    return (unsigned short)(v + ((long)to - (long)v) / 256 * part);
}

/* Is p the cover's own pattern? */
static Boolean Same(const Pattern *p)
{
    return memcmp(p, a.pat, sizeof(Pattern)) == 0;
}

static void Tone(short t)
{
    static const Pattern pale = { { 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 } };
    static const Pattern grey = { { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 } };
    static const Pattern faint = { { 0x80, 0x00, 0x08, 0x00, 0x80, 0x00, 0x08, 0x00 } };
    static const Pattern deep = { { 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD } };
    if (a.colour) {
        RGBColor c = *a.base;
        if (t == tMid || t == tPale) {
            short part = t == tMid ? 80 : 168;
            c.red = Mix(c.red, 0xFFFF, part);
            c.green = Mix(c.green, 0xFFFF, part);
            c.blue = Mix(c.blue, 0xFFFF, part);
        } else if (t == tDark) {
            c.red = Mix(c.red, 0, 115);
            c.green = Mix(c.green, 0, 115);
            c.blue = Mix(c.blue, 0, 115);
        } else if (t == tBright)
            c = a.accent;
        RGBForeColor(&c);
        PenPat(&qd.black);
    } else
        /* a grey that isn't the cover's own */
        PenPat(t == tGround ? a.pat : t == tMid ? (Same(&grey) ? &deep : &grey) :
               t == tPale ? (Same(&pale) ? &faint : &pale) :
               t == tBright ? &qd.white : &qd.black);
}

/* In black and white: the tone round a shape of tone t */
static void Edge(short t)
{
    PenPat(t == tBright || t == tPale ? &qd.black : &qd.white);
}

static void Box(short x0, short y0, short x1, short y1, short t)
{
    Rect r;
    SetRect(&r, a.r.left + x0, a.r.top + y0, a.r.left + x1, a.r.top + y1);
    Tone(t);
    PaintRect(&r);
}

static void Oval(short cx, short cy, short rx, short ry, short t)
{
    Rect r;
    SetRect(&r, a.r.left + cx - rx, a.r.top + cy - ry, a.r.left + cx + rx, a.r.top + cy + ry);
    if (!a.colour) {
        Rect e = r;
        InsetRect(&e, t == tBright || t == tPale ? -1 : -2, t == tBright || t == tPale ? -1 : -2);
        Edge(t);
        PaintOval(&e);
    }
    Tone(t);
    PaintOval(&r);
}

/* A polygon of n corners, x and y in turn, with an edge in black and white
   if edge */
static void Poly(const short *p, short n, short t, Boolean edge)
{
    PolyHandle poly = OpenPoly();
    short i;
    if (!poly)
        return;
    MoveTo(a.r.left + p[2 * n - 2], a.r.top + p[2 * n - 1]);
    for (i = 0; i < n; i++)
        LineTo(a.r.left + p[2 * i], a.r.top + p[2 * i + 1]);
    ClosePoly();
    Tone(t);
    PaintPoly(poly);
    if (edge && !a.colour) {
        PenPat(&qd.white);
        PenSize(2, 2);
        FramePoly(poly);
        PenSize(1, 1);
    }
    KillPoly(poly);
}

static void Stroke(short x0, short y0, short x1, short y1, short t, short wide)
{
    Tone(t);
    PenSize(wide, wide);
    MoveTo(a.r.left + x0, a.r.top + y0);
    LineTo(a.r.left + x1, a.r.top + y1);
    PenSize(1, 1);
}

/* A disc with no edge */
static void Disc(short x, short y, short r, short t)
{
    Rect o;
    SetRect(&o, a.r.left + x - r, a.r.top + y - r, a.r.left + x + r, a.r.top + y + r);
    Tone(t);
    PaintOval(&o);
}

static void Tri(short x0, short y0, short x1, short y1, short x2, short y2, short t, Boolean edge)
{
    short p[6];
    p[0] = x0; p[1] = y0; p[2] = x1; p[3] = y1; p[4] = x2; p[5] = y2;
    Poly(p, 3, t, edge);
}

static void Circles(void)
{
    short side = R(2), up = R(2), x = a.w * (62 + R(20)) / 100, x2 = a.w * (12 + R(18)) / 100,
          x3 = a.w * (34 + R(20)) / 100;
    if (side) {
        x = a.w - x;
        x2 = a.w - x2;
        x3 = a.w - x3;
    }
    Oval(x, up ? a.h / 4 : a.h * 3 / 4, 21 + R(7), 21 + R(7), a.colour ? tMid : tDark);
    Oval(x2, up ? a.h * 7 / 8 : a.h / 8, 14 + R(8), 14 + R(8), tPale);
    {
        short r = 7 + R(4);
        Oval(x3, a.h * (35 + R(30)) / 100, r, r, tBright);
    }
}

static void Horizon(void)
{
    short y = a.h * (58 + R(16)) / 100, x = a.w * (24 + R(52)) / 100, r = 8 + R(5), i, half;
    half = R(3) == 0;                   /* the sun on the water, or over it */
    Oval(x, half ? y : y - r - 2 - R(6), r, r, tBright);
    Box(0, y, a.w, a.h, tDark);
    if (!a.colour)
        Box(0, y - 1, a.w, y, tBright);
    for (i = 0; i < 4; i++) {           /* its light */
        short w = r + 8 - 4 * i, at = y + 3 + i * (i + 5) / 2;
        Box(x - w + R(5), at, x + w - R(5), at + 1, tBright);
    }
}

static void Ring(void)
{
    short r = 19 + R(8), thick = 4 + R(5), x = a.w * (34 + R(32)) / 100,
          y = a.h * (40 + R(20)) / 100, d = R(21) - 10;
    Oval(x, y, r, r, tBright);
    if (R(4)) {
        Rect in;
        SetRect(&in, a.r.left + x - r + thick, a.r.top + y - r + thick,
                a.r.left + x + r - thick, a.r.top + y + r - thick);
        if (!a.colour) {
            PenPat(&qd.black);
            PaintOval(&in);
            InsetRect(&in, 1, 1);
        }
        Tone(tGround);
        PaintOval(&in);
        if (R(2))                       /* a small one inside */
            Oval(x + R(7) - 3, y + R(7) - 3, 4 + R(3), 4 + R(3), a.colour ? tPale : tDark);
    }
    Tone(a.colour ? tPale : tDark);
    if (!a.colour)
        PenSize(1, 2);
    MoveTo(a.r.left, a.r.top + y - d);
    LineTo(a.r.right, a.r.top + y + d);
    PenSize(1, 1);
}

static void Stripes(void)
{
    Boolean up = R(3) == 0;
    Boolean lit = false;
    short at = 0, end = up ? a.w : a.h, was = -1;
    while (at < end) {
        short t, w;
        do
            t = R(5);
        while (t == was);
        was = t;
        lit = lit || t == tBright;
        w = t == tBright ? 3 + R(4) : 4 + R(10);
        if (up)
            Box(at, 0, at + w, a.h, t);
        else
            Box(0, at, a.w, at + w, t);
        at += w;
    }
    if (!lit) {                         /* always one in the accent */
        at = end * (20 + R(60)) / 100;
        if (up)
            Box(at, 0, at + 5, a.h, tBright);
        else
            Box(0, at, a.w, at + 5, tBright);
    }
}

static void Shards(void)
{
    static const short in[3][6] = {
        { -8, 8, 78, -10, 34, 96 }, { 108, 20, 46, 112, 108, 112 }, { 40, 6, 94, 30, 52, 66 }
    };
    static const short tones[3] = { tMid, tPale, tBright };
    short side = R(2), i, j, p[6];
    Box(0, 0, a.w, a.h, a.colour ? tGround : tDark);
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            short x = in[i][2 * j] + R(17) - 8, y = in[i][2 * j + 1] + R(17) - 8;
            p[2 * j] = a.w * (side ? 100 - x : x) / 100;
            p[2 * j + 1] = a.h * y / 100;
        }
        Poly(p, 3, !a.colour && i == 0 ? tGround : tones[i], true);
    }
}

/* 16 times the sine of 0 to 31 thirty-seconds of a turn */
static short Sine(short i)
{
    static const signed char s[9] = { 0, 3, 6, 9, 11, 13, 15, 16, 16 };
    i &= 31;
    if (i >= 16)
        return -Sine(i - 16);
    return i <= 8 ? s[i] : s[16 - i];
}

static void Waves(void)
{
    short gap = 7 + R(4), tall = 2 + R(4), slow = 2 + R(3), phase = R(32), slide = R(5), i, x, y;
    Box(0, 0, a.w, a.h, tDark);
    for (i = 0, y = gap / 2; y < a.h + tall; y += gap, i++) {
        Boolean bright = i % 3 == 0;
        Tone(bright || !a.colour ? tBright : tMid);
        PenSize(1, bright ? 2 : 1);
        for (x = 0; x <= a.w; x += 2) {
            short v = a.r.top + y + Sine(x / 2 * slow / 2 + phase + i * slide) * tall / 16;
            if (x == 0)
                MoveTo(a.r.left, v);
            else
                LineTo(a.r.left + x, v);
        }
    }
    PenSize(1, 1);
}

static void Small(void)                 /* one small shape, and a lot of room */
{
    short x = a.w * (30 + R(40)) / 100, y = a.h * (38 + R(24)) / 100, s = 8 + R(4), k = R(4), e;
    for (e = a.colour ? 0 : 3; e >= 0; e -= 3) {
        short t = a.colour ? tBright : e ? tBright : tDark, n = s + e;
        if (k == 0)
            Box(x - n, y - n, x + n, y + n, t);
        else if (k == 1)
            Disc(x, y, n, t);
        else if (k == 2) {
            n = s + 2 * e;
            Tri(x, y - n, x + n, y + s + e / 2, x - n, y + s + e / 2, t, false);
        } else {
            short p[8];
            n = s + 2 + e * 3 / 2;
            p[0] = x; p[1] = y - n; p[2] = x + n; p[3] = y;
            p[4] = x; p[5] = y + n; p[6] = x - n; p[7] = y;
            Poly(p, 4, t, false);
        }
    }
}

static void Hills(void)
{
    short side = R(2), x = 14 + R(14), r = 6 + R(4), i;
    static const short tones[3] = { tPale, tMid, tDark };
    Oval(side ? a.w - x : x, a.h * (18 + R(12)) / 100, r, r, tBright);
    for (i = 0; i < 3; i++) {
        short cx = (i + side) % 2 ? a.w * (10 + R(25)) / 100 : a.w * (65 + R(25)) / 100;
        short top = a.h * (42 + 17 * i + R(9)) / 100, rx = 42 + R(14), ry = 26 + R(8);
        Oval(cx, top + ry, rx, ry, tones[i]);
        if (i == 2)                     /* the nearest goes right across */
            Box(0, top + ry / 2 + 2, a.w, a.h, tDark);
    }
}

static void NightSky(void)
{
    short n = 13 + R(8), i, x = a.w * (22 + R(56)) / 100, r = 8 + R(4), y = r + 4 + R(6),
          bite = R(2) ? 4 : -4;
    Rect m;
    Box(0, 0, a.w, a.h, tDark);
    for (i = 0; i < n; i++) {
        short sx = 2 + R(a.w - 5), sy = 2 + R(a.h * 3 / 4), big = R(4) == 0;
        Box(sx, sy, sx + 1 + big, sy + 1 + big, big || !a.colour ? tBright : tPale);
    }
    SetRect(&m, a.r.left + x - r - 2, a.r.top + y - r - 2, a.r.left + x + r + 2, a.r.top + y + r + 2);
    Tone(tDark);
    PaintOval(&m);                      /* no stars on the moon */
    InsetRect(&m, 2, 2);
    Tone(tBright);
    PaintOval(&m);
    if (R(4)) {
        OffsetRect(&m, bite, -2);
        Tone(tDark);
        PaintOval(&m);
    }
    Oval(a.w * (20 + R(60)) / 100, a.h + 22 - a.h * (12 + R(8)) / 100, 60, 22, tGround);
}

static void Tiles(void)
{
    short cols = 4 + R(2), size = (a.w + cols - 1) / cols, x, y;
    for (y = 0; y * size < a.h; y++)
        for (x = 0; x < cols; x++) {
            short l = x * size, t = y * size, k = R(4), on, off;
            Rect r;
            off = R(3) == 0 ? tPale : tGround;
            on = R(3) == 0 ? tBright : R(2) ? tDark : a.colour ? tMid : tBright;
            Box(l, t, l + size, t + size, off);
            Tone(on);
            if (R(2)) {                 /* a quarter disc, from one corner */
                SetRect(&r, a.r.left + l, a.r.top + t, a.r.left + l + 2 * size, a.r.top + t + 2 * size);
                OffsetRect(&r, k == 1 || k == 2 ? -size : 0, k >= 2 ? -size : 0);
                PaintArc(&r, k == 0 ? 270 : k == 1 ? 0 : k == 2 ? 90 : 180, 90);
            } else {                    /* a half, cut corner to corner */
                PolyHandle p = OpenPoly();
                if (!p)
                    return;
                l += a.r.left;
                t += a.r.top;
                MoveTo(k == 0 ? l + size : l, k == 1 ? t + size : t);
                if (k != 0) LineTo(k == 1 ? l : l + size, t);
                if (k != 1) LineTo(l + size, k == 0 ? t : t + size);
                if (k == 0) LineTo(l + size, t + size);
                if (k != 2) LineTo(k == 1 ? l + size : l, k == 1 ? t : t + size);
                LineTo(k == 0 ? l + size : l, k == 1 ? t + size : t);
                ClosePoly();
                PaintPoly(p);
                KillPoly(p);
            }
        }
}

static void Rain(void)
{
    short lean = 3 + R(5), n = 26 + R(12), i;
    if (R(2))
        lean = -lean;
    if (!a.colour)
        Box(0, 0, a.w, a.h, tDark);
    for (i = 0; i < n; i++) {
        short x = R(a.w + 20) - 10, y = R(a.h + 8) - 8, len = 7 + R(9);
        Stroke(x, y, x - len * lean / 10, y + len, i % 5 == 0 || !a.colour ? tBright : tMid, 1);
    }
    Oval(a.w * (20 + R(60)) / 100, a.h + 4, 24 + R(10), 7 + R(4), tPale);     /* a puddle */
}

static void Sunburst(void)
{
    short x = a.w * (25 + R(50)) / 100, y = a.h * (55 + R(45)) / 100, r = 9 + R(4), step = R(2) ? 15 : 20,
          at = R(20), i;
    Rect o;
    SetRect(&o, a.r.left + x - 110, a.r.top + y - 110, a.r.left + x + 110, a.r.top + y + 110);
    for (i = 0; i < 360; i += 2 * step) {
        Tone(a.colour ? tMid : tBright);
        PaintArc(&o, at + i, step);
    }
    Oval(x, y, r, r, a.colour ? tBright : tDark);
}

static void Target(void)
{
    short x = a.w * (25 + R(50)) / 100, y = a.h * (30 + R(40)) / 100, gap = 5 + R(4), r, i = 0, n = 4 + R(3);
    for (r = gap * n; r > 0; r -= gap, i++)
        Disc(x, y, r, i % 2 ? (a.colour ? tMid : tDark) : r <= gap || !a.colour ? tBright : tPale);
}

static void Checks(void)
{
    short size = 9 + R(6), x, y, lit = R(8);
    for (y = 0; y * size < a.h; y++)
        for (x = 0; x * size < a.w; x++)
            if ((x + y) % 2)
                Box(x * size, y * size, (x + 1) * size, (y + 1) * size,
                    a.colour ? ((x * 3 + y * 5) % 8 == lit ? tDark : tPale) :
                    Same(&qd.black) ? tBright : tDark);
            else if ((x + 3 * y) % 8 == lit)
                Box(x * size, y * size, (x + 1) * size, (y + 1) * size, tBright);
}

static void Zigzag(void)
{
    short step = 7 + R(6), tall = 5 + R(5), gap = 10 + R(4), wide = 3 + R(3), y, x, i = R(3);
    static const short tones[3] = { tBright, tMid, tPale };
    if (!a.colour)
        Box(0, 0, a.w, a.h, tDark);
    for (y = -tall; y < a.h; y += gap, i++) {
        Tone(a.colour ? tones[i % 3] : i % 3 == 1 ? tPale : tBright);
        PenSize(1, wide);
        MoveTo(a.r.left - 2, a.r.top + y);
        for (x = 1; (x - 1) * step < a.w; x++)
            LineTo(a.r.left - 2 + x * step, a.r.top + y + (x % 2 ? tall : 0));
        PenSize(1, 1);
    }
}

static void City(void)
{
    short x, back;
    Oval(a.w * (15 + R(70)) / 100, a.h * (18 + R(12)) / 100, 7 + R(3), 7 + R(3), tBright);
    for (back = 1; back >= 0; back--)
        for (x = -R(8); x < a.w; ) {
            short w = 9 + R(8), top = a.h * (back ? 30 + R(25) : 48 + R(30)) / 100, wx, wy;
            if (!a.colour)
                Box(x - 1, top - 1, x + w + 1, a.h, tBright);
            Box(x, top, x + w, a.h, back ? tMid : tDark);
            if (!back)
                for (wy = top + 3; wy < a.h - 2; wy += 4)
                    for (wx = x + 2; wx < x + w - 2; wx += 4)
                        if (R(3) == 0)
                            Box(wx, wy, wx + 2, wy + 2, tBright);
            x += w + (back ? 0 : R(5));
        }
}

static void Mountains(void)
{
    short i, n = 3, side = R(2);
    if (R(3))
        Oval(a.w * (side ? 20 : 80) / 100, a.h * 22 / 100, 6 + R(3), 6 + R(3), tBright);
    for (i = 0; i < n; i++) {
        short x = a.w * (i == 0 ? 50 : (i == 1) == side ? 18 : 82) / 100 + R(13) - 6;
        short top = a.h * (i == 0 ? 14 + R(10) : 34 + R(16)) / 100, half = a.h - top, cap = 7 + R(4);
        half = half * (9 + R(3)) / 10;
        Tri(x, top, x + half, a.h + 2, x - half, a.h + 2, i == 0 ? tMid : tDark, true);
        {                               /* snow, its edge torn */
            short p[10], c = cap * half / (a.h + 2 - top);
            p[0] = x; p[1] = top; p[2] = x + c; p[3] = top + cap; p[4] = x + c / 3; p[5] = top + cap - 3;
            p[6] = x - c / 3; p[7] = top + cap + 1; p[8] = x - c; p[9] = top + cap - 1;
            Poly(p, 5, tBright, false);
        }
    }
}

static void Forest(void)
{
    short i, n = 9 + R(4);
    Oval(a.w * (15 + R(70)) / 100, a.h * (20 + R(12)) / 100, 7 + R(3), 7 + R(3), tBright);
    for (i = 0; i < n; i++) {
        Boolean front = i >= n / 2;
        short x = (front ? i - n / 2 : i) * a.w / (n / 2) + R(9) - 1,
              top = a.h * (front ? 45 + R(22) : 24 + R(20)) / 100, half = 7 + R(4), y = top, k;
        short t = front ? tDark : tMid;
        for (k = 0; k < 3; k++) {
            short low = top + (a.h - top) * (k + 1) * 3 / 10, wide = half * (k + 2) / 4;
            Tri(x, y, x + wide, low, x - wide, low, t, true);
            y = low - (a.h - top) / 7;
        }
        Box(x - 1, y, x + 1, a.h, t);
    }
}

static void Panes(void)                 /* a window at night */
{
    short half = 14 + R(6), x = a.w * (38 + R(24)) / 100, top = 4 + R(4), low = a.h - 4 - R(4),
          mid = (top + low) / 2;
    Box(x - half - 3, top - 3, x + half + 3, low + 3, a.colour ? tPale : tBright);
    Box(x - half - 5, low + 2, x + half + 5, low + 5, a.colour ? tPale : tBright);
    Box(x - half, top, x + half, low, tDark);
    Disc(x + (R(2) ? half / 2 : -half / 2), top + (low - top) / 4 + 1, 4 + R(2), tBright);
    {
        short i;
        for (i = 0; i < 6; i++) {
            short sx = x - half + 1 + R(2 * half - 2), sy = top + 1 + R(low - top - 2);
            Box(sx, sy, sx + 1, sy + 1, tBright);
        }
    }
    Box(x - 1, top, x + 1, low, a.colour ? tPale : tBright);
    Box(x - half, mid - 1, x + half, mid + 1, a.colour ? tPale : tBright);
}

static void Road(void)
{
    short y = a.h * (34 + R(16)) / 100, x = a.w * (30 + R(40)) / 100, foot = a.w / 2 + R(21) - 10,
          wide = 24 + R(10), i, r = 7 + R(4);
    short p[8];
    if (R(3))
        Oval(x + R(25) - 12, y, r, r, tBright);
    Box(0, y, a.w, a.h, a.colour ? tMid : tPale);
    if (!a.colour)
        Box(0, y, a.w, y + 1, tDark);
    p[0] = x - 1; p[1] = y; p[2] = x + 1; p[3] = y; p[4] = foot + wide; p[5] = a.h + 2;
    p[6] = foot - wide; p[7] = a.h + 2;
    Poly(p, 4, tDark, false);
    for (i = 0; i < 4; i++) {           /* its line, in dashes, wider as they come */
        short d = a.h - y, y0 = y + d * (2 + i * i * 2) / 24, y1 = y0 + d * (2 + i) / 24 + 1;
        short c0 = x + (foot - x) * (y0 - y) / d, c1 = x + (foot - x) * (y1 - y) / d;
        p[0] = c0; p[1] = y0; p[2] = c0 + 1 + i / 2; p[3] = y0;
        p[4] = c1 + 1 + (i + 1) / 2; p[5] = y1; p[6] = c1 - i / 2; p[7] = y1;
        Poly(p, 4, tBright, false);
    }
}

static void Arches(void)
{
    static const short tones[5] = { tMid, tDark, tPale, tGround, tBright };
    short x = a.w * (35 + R(30)) / 100, gap = 5 + R(3), i, r = 5 * gap + 3 + R(5), top = 3 + R(5);
    for (i = 0; i < 5; i++, r -= gap, top += gap) {
        short t = a.colour ? tones[i] : i % 2 ? tDark : tBright;
        Disc(x, top + r, r, t);
        Box(x - r, top + r, x + r, a.h, t);
    }
}

static void Stairs(void)
{
    short n = 5 + R(3), side = R(2), i, w = (a.w + n - 1) / n, rise = a.h * 8 / 10 / n;
    Oval(side ? a.w / 5 : a.w * 4 / 5, a.h / 5 + 2, 6 + R(3), 6 + R(3), tBright);
    for (i = 0; i < n; i++) {
        short x = side ? i * w : a.w - (i + 1) * w, y = a.h - (i + 1) * rise;
        Box(x, y, x + w, a.h, tDark);
        Box(x, y, x + w, y + 2, a.colour ? tPale : tBright);
        Box(side ? x : x + w - 2, y, side ? x + 2 : x + w, y + rise + 2, a.colour ? tMid : tBright);
    }
}

static void Dots(void)
{
    short gap = 10 + R(4), side = R(4), x, y, cols = a.w / gap + 1, rows = a.h / gap + 1;
    if (!a.colour)
        Box(0, 0, a.w, a.h, tDark);
    for (y = 0; y < rows; y++)
        for (x = 0; x < cols; x++) {
            short u = side & 1 ? cols - 1 - x : x, v = side & 2 ? rows - 1 - y : y;
            short r = 1 + (u + v) * (gap / 2) / (cols + rows - 2);
            Disc(gap / 2 + x * gap, gap / 2 + y * gap, r,
                 !a.colour || R(6) == 0 ? tBright : u + v > (cols + rows) / 2 ? tPale : tMid);
        }
}

static void Weave(void)
{
    short gap = 13 + R(5), wide = gap - 4 - R(3), x, y;
    if (!a.colour)
        Box(0, 0, a.w, a.h, tDark);
    for (y = 0; y * gap < a.h; y++)
        Box(0, y * gap + 2, a.w, y * gap + 2 + wide, a.colour ? tMid : tBright);
    for (x = 0; x * gap < a.w; x++)
        for (y = 0; y * gap < a.h; y++)
            if ((x + y) % 2) {          /* over; and under the next */
                Box(x * gap + 1, y * gap - 2, x * gap + 3 + wide, (y + 1) * gap + 2, a.colour ? tGround : tDark);
                Box(x * gap + 2, y * gap - 2, x * gap + 2 + wide, (y + 1) * gap + 2, a.colour ? tBright : tMid);
            } else {
                Box(x * gap + 2, y * gap, x * gap + 2 + wide, y * gap + 1, a.colour ? tBright : tMid);
            }
}

static void Maze(void)
{
    short size = 9 + R(4), x, y, wide = 2 + R(2);
    if (!a.colour)
        Box(0, 0, a.w, a.h, tDark);
    for (y = 0; y * size < a.h; y++)
        for (x = 0; x * size < a.w; x++) {
            short l = x * size, t = y * size;
            if (R(2))
                Stroke(l, t, l + size, t + size, tBright, wide);
            else
                Stroke(l + size, t, l, t + size, tBright, wide);
        }
}

static void Doorway(void)
{
    short x = a.w * (30 + R(40)) / 100, half = 7 + R(3), top = 5 + R(5), low = a.h * 70 / 100,
          lean = R(25) - 12, p[8];
    if (!a.colour)
        Box(0, 0, a.w, low, tGround);
    Box(0, low, a.w, a.h, tDark);
    if (!a.colour)
        Box(0, low - 1, a.w, low, tBright);
    p[0] = x - half; p[1] = low; p[2] = x + half; p[3] = low;    /* the light on the floor */
    p[4] = x + half * 2 + lean; p[5] = a.h + 1; p[6] = x - half * 2 + lean; p[7] = a.h + 1;
    Poly(p, 4, a.colour ? tMid : tPale, false);
    Box(x - half - 2, top - 2, x + half + 2, low, tDark);
    Box(x - half, top, x + half, low, tBright);
    if (R(2)) {                         /* and someone in it */
        short h = (low - top) / 3;
        Disc(x, low - h - 5, 3, tDark);
        Box(x - 2, low - h - 3, x + 3, low, tDark);
    }
}

static void Planet(void)
{
    short x = a.w * (35 + R(30)) / 100, y = a.h * (42 + R(16)) / 100, r = 12 + R(4), i, tip = 4 + R(4);
    Box(0, 0, a.w, a.h, tDark);
    for (i = 0; i < 12; i++) {
        short sx = R(a.w), sy = R(a.h);
        Box(sx, sy, sx + 1, sy + 1, a.colour ? tPale : tBright);
    }
    if (R(2))
        tip = -tip;
    Stroke(x - r - 11, y + tip, x + r + 11, y - tip, a.colour ? tPale : tBright, 2);
    Disc(x, y, r + 1, tDark);
    Disc(x, y, r, tBright);
    {                                   /* a band, and the ring in front */
        Rect o;
        SetRect(&o, a.r.left + x - r, a.r.top + y - r, a.r.left + x + r, a.r.top + y + r);
        Tone(a.colour ? tMid : tGround);
        PaintArc(&o, 100, 160);
    }
    Stroke(x - r - 11, y + tip - 1, x + r + 11, y - tip - 1, tDark, 4);
    Stroke(x - r - 11, y + tip, x + r + 11, y - tip, a.colour ? tPale : tBright, 2);
}

/* The bright tone of a design: chosen, or the one for the cover's colour */
static const RGBColor kAccent[kAccents] = {
    { 0xEDED, 0xB3B3, 0x5F5F },
    { 0xEEEE, 0x8888, 0x3E3E },
    { 0xE4E4, 0x6868, 0x4E4E },
    { 0xF0F0, 0xA2A2, 0xB6B6 },
    { 0xBBBB, 0xA6A6, 0xE6E6 },
    { 0x8E8E, 0xC6C6, 0xF0F0 },
    { 0x9292, 0xDEDE, 0xC2C2 },
    { 0xC8C8, 0xDCDC, 0x7474 },
    { 0xF6F6, 0xE8E8, 0xC0C0 },
    { 0xFFFF, 0xFFFF, 0xFFFF }
};      /* gold, orange, coral, pink, lilac, sky, mint, lime, cream, white */

short DesignAccent(long design)
{
    short k = (short)(design >> 24 & 0x1F);
    return k <= kAccents ? k : 0;
}

long WithAccent(long design, short accent)
{
    return (design & 0x00FFFFFF) | (long)accent << 24;
}

/* The design in r, in the cover's colour (1-12), which is base, or pattern pat on a
   black-and-white screen. */
void CoverArt(const Rect *r, long design, short colour, const RGBColor *base, const Pattern *pat)
{
    /* what suits red, rust, ochre, olive, green, teal, blue, navy, purple, plum, brown, grey */
    static const char suits[12] = { 9, 1, 6, 9, 1, 3, 2, 1, 4, 7, 2, 3 };
    static void (*const styles[kDesigns])(void) = {
        Circles, Horizon, Ring, Stripes, Shards, Waves, Small, Hills, NightSky, Tiles,
        Rain, Sunburst, Target, Checks, Zigzag, City, Mountains, Forest, Panes, Road, Arches, Stairs,
        Dots, Weave, Maze, Doorway, Planet
    };
    short k = DesignStyle(design);
    RgnHandle was, now;
    if (k == 0)
        return;
    was = NewRgn();
    now = NewRgn();
    if (!was || !now) {
        if (was) DisposeRgn(was);
        if (now) DisposeRgn(now);
        return;
    }
    GetClip(was);
    RectRgn(now, r);
    SectRgn(was, now, now);
    if (!EmptyRgn(now)) {
        SetClip(now);
        a.r = *r;
        a.w = r->right - r->left;
        a.h = r->bottom - r->top;
        a.colour = ColourScreen();
        a.base = base;
        {
            short k = DesignAccent(design);
            a.accent = kAccent[(k ? k : suits[colour - 1]) - 1];
        }
        a.pat = pat;
        a.seed = (unsigned long)design >> 8 & 0xFFFF;
        PenNormal();
        Box(0, 0, a.w, a.h, tGround);
        styles[k - 1]();
        PenNormal();
        if (a.colour)
            ForeColor(blackColor);
        SetClip(was);
    }
    DisposeRgn(was);
    DisposeRgn(now);
}

/* A style's name */
void DesignName(short k, Str255 s)
{
    static const char *const names[kDesigns + 1] = {
        "Plain", "Circles", "Horizon", "Ring", "Stripes", "Shards", "Waves", "Small Shape", "Hills",
        "Night Sky", "Tiles", "Rain", "Sunburst", "Target", "Checks", "Zigzag", "City", "Mountains",
        "Forest", "Window", "Road", "Arches", "Stairs", "Dots", "Weave", "Maze", "Doorway", "Planet"
    };
    PStrFromC(s, names[k >= 0 && k <= kDesigns ? k : 0]);
}

/* The style of a design, 1 to kDesigns, or 0 for a plain cover */
short DesignStyle(long design)
{
    short k = (short)(design & 0xFF);
    return k <= kDesigns ? k : 0;
}

/* A new design in style k (0: any) */
long NewDesign(short k)
{
    static unsigned long s;
    if (s == 0)
        GetDateTime(&s);
    s = (s ^ (unsigned long)TickCount()) * 1103515245UL + 12345;
    if (k == 0)
        k = 1 + (short)((s >> 8 & 0x7FFF) % kDesigns);
    return (long)(s >> 12 & 0xFFFF) << 8 | k;
}
