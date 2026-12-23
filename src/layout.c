/*
 * layout.c - breaks paragraphs into display lines.
 *
 * Every display line of the whole book lives in g.lines. An edit only
 * re-wraps the paragraphs it touched (plus the next one, whose first-line
 * indent depends on its neighbour) and shifts the offsets after it.
 * Right after opening, paragraphs away from the screen may still be
 * placeholders (LF_PEND): see "lazy layout" below.
 */
#include "nova.h"

typedef struct {
    TLine *a;
    long n, cap;
} LineVec;

static LineVec tmp;
static Boolean touchedChapter;
static short scCol;     /* a script's dual dialogue: 1 left column, 2 right, 0 neither */

static Boolean Push(LineVec *v, const TLine *l)
{
    if (v->n >= v->cap) {
        long cap = v->cap ? v->cap * 2 : 256;
        TLine *na = (TLine *)realloc(v->a, cap * sizeof(TLine));
        if (!na)
            return false;
        v->a = na;
        v->cap = cap;
    }
    v->a[v->n++] = *l;
    return true;
}

void MeasureFonts(void)
{
    MeasureFontsIn((GrafPtr)g.win);
}

/* The width tables and line heights, measured in port (the window's, or
   the printer's with fractional widths on: print.c). */
void MeasureFontsIn(GrafPtr port)
{
    int sc, f, c;
    FontInfo fi;
    GrafPtr save;

    GetPort(&save);
    SetPort(port);

    GetFNum("\pMonaco", &g.codeFont);
    if (g.codeFont == 0)
        g.codeFont = 4;
    GetFNum("\pCourier", &g.courier);   /* screenplays */
    if (g.courier == 0)
        g.courier = g.codeFont;

    for (sc = 0; sc < NCLASS; sc++) {
        for (f = 0; f < 4; f++) {
            SetRunStyle(sc, (unsigned char)f);
            for (c = 0; c < 256; c++) {
                short w = CharWidth((short)c);
                g.widths[sc][f][c] = (unsigned char)(w > 255 ? 255 : (w < 0 ? 0 : w));
            }
        }
        SetRunStyle(sc, 0);
        GetFontInfo(&fi);
        g.ascent[sc] = fi.ascent;
        /* QuickDraw draws italics about a quarter of the ascent to the
           right of the pen: draw them that much left, and leave a little
           room after them for the slant of the last letter */
        g.italicShift[sc] = (fi.ascent + 2) / 4;
        g.italicPad[sc] = g.italicShift[sc] > 2 ? g.italicShift[sc] - 1 : 1;
        if (!ItalicsSlanted(sc))               /* italics of the font's own: as they are */
            g.italicShift[sc] = g.italicPad[sc] = 0;
        /* a footnote's number: two-thirds the size (9 points at least),
           with room for two digits */
        g.fnSize[sc] = g.fontSize * 2 / 3;
        if (g.fnSize[sc] < 9)
            g.fnSize[sc] = 9;
        TextSize(g.fnSize[sc]);
        g.fnW[sc] = CharWidth('0') * 2 + 2;
        SetRunStyle(sc, 0);
        g.descent[sc] = fi.descent;
        g.lineH[sc] = fi.ascent + fi.descent + fi.leading;
    }

    SetRunStyle(SC_BODY, ST_CODE);
    for (c = 0; c < 256; c++) {
        short w = CharWidth((short)c);
        g.codeWidths[c] = (unsigned char)(w > 255 ? 255 : (w < 0 ? 0 : w));
    }
    GetFontInfo(&fi);
    if (fi.ascent > g.ascent[SC_BODY])
        g.ascent[SC_BODY] = fi.ascent;
    if (fi.descent > g.descent[SC_BODY])
        g.descent[SC_BODY] = fi.descent;
    if (g.ascent[SC_BODY] + g.descent[SC_BODY] > g.lineH[SC_BODY])
        g.lineH[SC_BODY] = g.ascent[SC_BODY] + g.descent[SC_BODY];
    /* a little air between lines of prose */
    g.lineH[SC_BODY] += 2;

    g.em = g.widths[SC_BODY][0]['m'];
    if (g.em < 4)
        g.em = 4;

    /* Drop caps: from the top of the first line's capitals down to the last
       line's baseline. How tall this font's capitals are, in hundredths of
       the point size: 58 in Courier, 69 in Palatino, 76 in New York. */
    c = LetterRows('H', 100, false);
    if (c < 40 || c > 100)
        c = 70;                         /* (a font of symbols, say) */
    g.capSize = (short)(((long)g.lineH[SC_BODY] * (kCapLines - 1) * 100 + c / 2) / c + g.fontSize);
    if (g.capSize > 127)
        g.capSize = 127;
    memset(g.capDepth, 0, sizeof(g.capDepth));
    g.capGap = g.em / 4;            /* (tried: / 6 is too close in some fonts) */
    SetRunStyle(SC_BODY, 0);
    TextSize(g.capSize);
    for (c = 0; c < 256; c++) {
        short w = CharWidth((short)c);
        g.capWidths[c] = (unsigned char)(w > 255 ? 255 : (w < 0 ? 0 : w));
    }
    GetFontInfo(&fi);
    g.capAccent = fi.ascent - (g.ascent[SC_BODY] + (kCapLines - 1) * g.lineH[SC_BODY]);
    if (g.capAccent < 0)
        g.capAccent = 0;

    SetRunStyle(SC_BODY, 0);
    SetPort(save);
}

short CapWidth(ParaInfo *pi)
{
    short w = g.capGap, i;
    for (i = 0; i < pi->capN; i++)
        w += g.capWidths[pi->ch[pi->capAt[i]]];
    return w;
}

/* Does the drop cap have an accent, above the height of other capitals? */
static Boolean CapAccent(ParaInfo *pi)
{
    short i;
    for (i = 0; i < pi->capN; i++) {
        unsigned char c = pi->ch[pi->capAt[i]];
        if ((c >= 0x80 && c <= 0x86 && c != 0x82) || (c >= 0xCB && c <= 0xCD) ||
            c == 0xD9 || (c >= 0xE5 && c <= 0xF4 && c != 0xF0))
            return true;
    }
    return false;
}

/* Vertical space above a paragraph's first line. For a chapter, topBlank
   is the gap above its "Chapter N" label. */
short ParaSpaceBefore(int kind, long start, int *topBlank)
{
    short lh = g.lineH[SC_BODY];
    *topBlank = 0;
    switch (kind) {
    case PK_H1:
        *topBlank = (start == 0) ? lh / 2 : lh * 2;
        return *topBlank + lh + lh / 2;
    case PK_BOOK:                   /* a rule, "Book 2", then the title */
        *topBlank = (start == 0) ? lh / 2 : lh * 4;
        return *topBlank + 2 * lh + lh / 2;
    case PK_H2:
    case PK_H3:
        return (start == 0) ? 0 : lh;
    case PK_BREAK:
        return lh / 2;
    }
    return 0;
}

static short SpaceAfter(int kind)
{
    short lh = g.lineH[SC_BODY];
    switch (kind) {
    case PK_H1:    return lh / 2;
    case PK_BOOK:  return lh * 2;
    case PK_H2:
    case PK_H3:    return lh / 3;
    case PK_BREAK: return lh / 2;
    }
    return 0;
}

/* Where a script's line of this kind goes, on a page of 60 characters
   (shrunk in proportion in a narrower window): its left edge x0, the room
   kept at the right xr, where its later lines start, and its alignment
   (0 left, 1 centred, 2 right). In dual dialogue, within its column. */
static void ScriptGeom(int kind, short *x0, short *xr, short *contX, short *align)
{
    long W = g.colWidth, base = 0, cols = 60;
    short half, gap;
#define PX(c) ((short)(base + W * (c) / cols))
    *x0 = *xr = 0;
    *align = 0;
    if (scCol) {
        ScriptDualCols(&half, &gap);
        base = scCol == 1 ? 0 : half + gap;
        W = half;
        cols = 29;
        *x0 = PX(0);
        *xr = g.colWidth - PX(29);
        switch (kind) {
        case PK_CHAR:
            *align = 1;
            break;
        case PK_PAREN:
            *x0 = PX(3);
            *xr = g.colWidth - PX(26);
            break;
        }
        *contX = *x0 + (kind == PK_PAREN ? PX(1) - PX(0) : 0);
        return;
    }
    switch (kind) {
    case PK_CHAR:
        *x0 = PX(22);
        break;
    case PK_PAREN:
        *x0 = PX(16);
        *xr = g.colWidth - PX(41);
        break;
    case PK_DIALOG:
        *x0 = PX(10);
        *xr = g.colWidth - PX(45);
        break;
    case PK_TRANS:
        *align = 2;
        break;
    case PK_CENTER:
    case PK_PGBRK:
    case PK_BOOK:                       /* a script's title, in an omnibus */
        *align = 1;
        break;
    }
    /* a parenthetical's later lines start under its first letter */
    *contX = *x0 + (kind == PK_PAREN ? PX(1) - PX(0) : 0);
#undef PX
}

/* text of the book's running kinds, between which verse stands apart */
static Boolean Prose(int kind)
{
    return kind == PK_BODY || kind == PK_FLUSH || kind == PK_QUOTE || kind == PK_LIST ||
           kind == PK_POEM;
}

/* Wraps one paragraph [s, e) and appends its lines. Returns its kind. */
static int WrapPara(LineVec *v, long s, long e, int prevKind)
{
    ParaInfo *pi = GetPara(s, e);
    unsigned char *ch = pi->ch, *st = pi->st;
    int kind = pi->kind, sc = KindClass(kind);
    short lh = g.lineH[sc], asc = g.ascent[sc];
    short x0 = 0, xr = 0, firstExtra = 0, contX, sb, sa;
    int topBlank;
    short align = (kind == PK_H1 || kind == PK_BREAK || kind == PK_BOOK ||
                   PageCentred(s)) ? 1 : 0;
    Boolean first = true;
    long n = pi->end - pi->start;
    long ls = 0, i, brk, end, k;
    short xstart, avail, lineW, capW = 0;
    int capLeft = 0;
    unsigned char c;
    TLine L;

    if (pi->capN > 0) {
        capW = CapWidth(pi);
        capLeft = kCapLines;
    }
    if (kind == PK_BODY && (prevKind == PK_BODY || prevKind == PK_FLUSH))
        firstExtra = g.em * 3 / 2;
    if (kind == PK_QUOTE || kind == PK_POEM) {
        x0 = g.em * 2;
        xr = g.em;
    }
    if (kind == PK_LIST)
        x0 = g.em;
    contX = x0;
    if (kind == PK_POEM)
        contX = x0 + g.em;              /* a long line's rest, a little further in */
    if (kind == PK_LIST) {
        for (k = 0; k < pi->prefix && k < n; k++)
            contX += CharW(sc, st[k], ch[k]);
    }
    if (g.script)
        ScriptGeom(kind, &x0, &xr, &contX, &align);

    sb = ParaSpaceBefore(kind, s, &topBlank);
    if (!g.script && Prose(kind) && Prose(prevKind) && (kind == PK_POEM) != (prevKind == PK_POEM))
        sb += lh / 2;                   /* where verse meets prose */
    if (capLeft > 0 && CapAccent(pi))
        sb += g.capAccent;
    sa = SpaceAfter(kind);

    for (;;) {
        xstart = (first ? x0 + firstExtra : contX) + (capLeft > 0 ? capW : 0);
        avail = g.colWidth - xstart - xr;
        if (avail < g.em * 4)
            avail = g.em * 4;

        /* The hottest loop in Nova: on a 68030 it pays to walk pointers
           and look plain characters up directly in their width table. */
        {
            const unsigned char *plain = g.widths[sc][0];
            const unsigned char *cp = ch + ls, *sp = st + ls, *ce = ch + n;
            const unsigned char *c0 = cp, *bp = NULL;
            long xl = 0, lim = avail;
            if (pi->plain) {                    /* no styles in the paragraph */
                while (cp < ce) {
                    c = *cp++;
                    xl += plain[c];
                    if (c == ' ') {
                        bp = cp;
                        continue;
                    }
                    if (xl > lim && cp - 1 > c0) {
                        cp--;                   /* doesn't fit: next line */
                        break;
                    }
                    if ((c == '-' || c >= 0xD0) && (c == '-' || c == 0xD0 || c == 0xD1) &&
                        cp < ce && *cp != ' ')
                        bp = cp;
                }
            } else {
                while (cp < ce) {
                    c = *cp++;
                    xl += *sp ? CharW(sc, *sp, c) : plain[c];
                    sp++;
                    if (c == ' ') {
                        bp = cp;
                        continue;
                    }
                    if (xl > lim && cp - 1 > c0) {
                        cp--;
                        break;
                    }
                    if ((c == '-' || c >= 0xD0) && (c == '-' || c == 0xD0 || c == 0xD1) &&
                        cp < ce && *cp != ' ')
                        bp = cp;
                }
            }
            i = cp - ch;
            brk = bp ? bp - ch : -1;
        }

        if (i >= n)
            end = n;
        else
            end = (brk > ls) ? brk : i;

        L.start = s + ls;
        L.len = (unsigned short)(end - ls);
        L.kind = (unsigned char)kind;
        L.flags = 0;
        if (first)
            L.flags |= LF_FIRST;
        if (end >= n)
            L.flags |= LF_LAST;
        L.height = lh + (first ? sb : 0) + ((L.flags & LF_LAST) ? sa : 0);
        if ((L.flags & LF_LAST) && s == g.rideStart)
            L.height += g.rideH;        /* room for the card's note (ride.c) */
        L.base = (first ? sb : 0) + asc;
        L.x = xstart;
        if (align) {                    /* centred, or set right */
            long t = end;
            short room = g.colWidth - xr - x0;
            while (t > ls && ch[t - 1] == ' ')
                t--;
            lineW = 0;
            for (k = ls; k < t; k++)
                lineW += CharW(sc, st[k], ch[k]);
            L.x = x0 + (align == 1 ? (room - lineW) / 2 : room - lineW);
            if (L.x < x0)
                L.x = x0;
        }
        if (capLeft > 0) {
            L.flags |= LF_CAP;
            capLeft--;
            if (L.flags & LF_LAST)
                L.height += capLeft * lh;   /* a short paragraph: room for the cap */
        }
        if (kind == PK_H1 || kind == PK_BOOK || kind == PK_SCENE)
            touchedChapter = true;
        if (!Push(v, &L))
            return kind;
        if (end >= n)
            break;
        ls = end;
        first = false;
    }
    return kind;
}

/* A dual dialogue side by side: the first speech's lines [a, blank), the
   blank line between, and the second's [b, end), which are drawn beside
   the first: they take no height of their own (but what the second speech
   has beyond the first), and their baselines reach back up. Or, stacked
   for want of room (side false), just marked for the bar beside them. */
static void FinishPair(LineVec *v, long a, long blank, long b, long end, Boolean side)
{
    long i, ha = 0, hb = 0, acc = 0;
    if (!side) {
        for (i = a; i < end; i++)
            v->a[i].flags |= LF_PAIR;
        return;
    }
    for (i = a; i < blank; i++)
        ha += v->a[i].height;
    for (i = b; i < end; i++)
        hb += v->a[i].height;
    v->a[blank].height = 0;
    for (i = b; i < end; i++) {
        short h = v->a[i].height;
        v->a[i].base += acc - ha;
        acc += h;
        v->a[i].height = 0;
        v->a[i].flags |= LF_RIGHT;
    }
    if (end > b && hb > ha)
        v->a[end - 1].height = hb - ha;
    for (i = a; i < end; i++)
        v->a[i].flags |= LF_DUAL;
}

/* A screenplay's paragraphs [from, to): as WrapRange, and a dual dialogue
   (a speaker "NAME ^" one blank line after another's speech) is set side
   by side: the first speech is wrapped again in the left column. from
   starts a block whose speech isn't the second of a dual (ScriptUnit). */
static void WrapScriptRange(LineVec *v, long from, long to)
{
    long p = from, pe, blockFirst = -1, prevFirst = -1, a = -1, blank = -1, b = -1;
    int kind, prev = PK_EMPTY, blanks = 0, state = 0;  /* 1 first speech, 2 second, 3 stacked */
    short pre;
    Boolean dialog = false, prevDialog = false;

    scCol = 0;
    for (;;) {
        pe = ParaEnd(p);
        kind = ParaKind(p, pe, &pre);
        if (kind == PK_EMPTY) {
            if (blockFirst >= 0) {          /* a block has ended */
                if ((state == 2 && b >= 0) || state == 3) {
                    FinishPair(v, a, blank, b, v->n, state == 2);
                    state = 0;
                    dialog = false;         /* (no third speaker joins in) */
                } else if (state == 1) {
                    blank = v->n;
                    state = 2;
                    b = -1;
                }
                prevFirst = blockFirst;
                prevDialog = dialog;
                blockFirst = -1;
                blanks = 0;
                scCol = 0;
            }
            blanks++;
        } else if (blockFirst < 0) {        /* a block starts */
            if (state == 2) {
                b = v->n;
                scCol = 2;
            } else if (state == 0 && kind == PK_CHAR && prevDialog && blanks == 1 &&
                       prevFirst >= 0 && ScriptCueDual(p, pe)) {
                a = prevFirst;
                if (ScriptDualFits()) {
                    /* wrap the first speech again, in the left column */
                    p = v->a[a].start;
                    v->n = a;
                    state = 1;
                    scCol = 1;
                    blanks = 0;
                    continue;
                }
                state = 3;
                blank = v->n - 1;
                b = v->n;
            }
            blockFirst = v->n;
            dialog = kind == PK_CHAR;
        }
        WrapPara(v, p, pe, prev);
        prev = kind;
        if (pe >= to)
            break;
        p = pe + 1;
    }
    if ((state == 2 && b >= 0) || state == 3)
        FinishPair(v, a, blank, b, v->n, state == 2);
    scCol = 0;
}

/* Where re-wrapping a script must start, for an edit in the paragraph at
   ps, and where it must end, for one ending in the paragraph ending at pe:
   a line's kind hangs on its block, and a dual dialogue on the blocks
   either side, so a block either side (or two, for a pair) goes too. */
static long BlockBefore(long q)
{
    long qs;
    while (q > 0) {
        qs = ParaStart(q - 1);
        q = qs;
        if (qs != ParaEnd(qs))          /* not blank: a block */
            return ScriptBlockStart(qs);
    }
    return 0;
}

static long BlockAfter(long q)
{
    long len = BufLen(), ns;
    while (q < len) {
        ns = q + 1;
        q = ParaEnd(ns);
        if (q != ns)
            return ScriptBlockEnd(q);
    }
    return len;
}

static long ScriptUnitStart(long ps)
{
    long q = BlockBefore(BlockBefore(ScriptBlockStart(ps)));
    short i;
    for (i = 0; i < 4 && q > 0 && ScriptCueDual(q, ParaEnd(q)); i++)
        q = BlockBefore(q);
    return q;
}

static long ScriptUnitEnd(long pe)
{
    long q = BlockAfter(BlockAfter(ScriptBlockEnd(pe))), n;
    if (q < BufLen()) {                 /* a second speech after: it too */
        n = q + 1;
        while (n < BufLen() && ParaEnd(n) == n)
            n++;
        if (n < BufLen() && ScriptCueDual(n, ParaEnd(n)))
            q = BlockAfter(q);
    }
    return q;
}

static void WrapRange(LineVec *v, long from, long to, int prevKind)
{
    long p = from, pe;
    if (g.script) {
        WrapScriptRange(v, from, to);
        return;
    }
    for (;;) {
        pe = ParaEnd(p);
        prevKind = WrapPara(v, p, pe, prevKind);
        if (pe >= to)
            break;
        p = pe + 1;
    }
}

static int KindBefore(long paraStart)
{
    short pre;
    long ps;
    if (paraStart <= 0)
        return PK_EMPTY;
    ps = ParaStart(paraStart - 1);
    return ParaKind(ps, paraStart - 1, &pre);
}

Boolean LayoutAll(void)
{
    LineVec v;
    v.a = g.lines;
    v.n = 0;
    v.cap = g.linesCap;
    WrapRange(&v, 0, BufLen(), PK_EMPTY);
    g.lines = v.a;
    g.nLines = v.n;
    g.linesCap = v.cap;
    g.shiftFrom = g.nLines;
    g.shiftDelta = 0;
    g.nPend = 0;
    g.chapDirty = true;
    return g.nLines > 0;
}

long LineOfPos(long pos)
{
    long lo = 0, hi = g.nLines - 1, mid;
    while (lo < hi) {
        mid = (lo + hi + 1) / 2;
        if (LineStart(mid) <= pos)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

void LineParaRange(long li, long *s, long *e)
{
    long i = li, j = li;
    while (i > 0 && !(g.lines[i].flags & LF_FIRST))
        i--;
    while (j < g.nLines - 1 && !(g.lines[j].flags & LF_LAST))
        j++;
    *s = LineStart(i);
    *e = LineStart(j) + g.lines[j].len;
}

/* ---------------------------------------------------------------- shifting

   Typing near the start of a long book would otherwise add the length
   change to the start of every later line on every key, thousands of lines
   each time. Instead one shift is kept pending (g.shiftFrom, g.shiftDelta)
   and only applied for real between where it was and where the next edit
   is, so typing in one place costs nothing here. */

/* Apply the pending shift to the stored starts of lines [from, to). */
static void ApplyShift(long from, long to)
{
    long i, d = g.shiftDelta;
    TLine *L;
    if (d != 0)
        for (i = from, L = g.lines + from; i < to; i++, L++)
            L->start += d;
}

/* Make lines up to and including li hold their true starts. */
static void SettleThrough(long li)
{
    if (g.shiftFrom <= li) {
        ApplyShift(g.shiftFrom, li + 1);
        g.shiftFrom = li + 1;
    }
}

/* Add d to the start of every line from a on. Lines before g.shiftFrom
   hold true starts. */
static void ShiftFrom(long a, long d)
{
    long i, F = g.shiftFrom, n = g.nLines;
    TLine *L;

    if (g.shiftDelta == 0 || F >= n) {
        g.shiftFrom = a;
        g.shiftDelta = d;
    } else if (a >= F) {
        SettleThrough(a - 1);
        g.shiftDelta += d;
    } else if (F - a <= n - F) {
        /* lines [a, F) are exact: store them so that the pending shift
           lands them where they belong, then extend the shift back to a */
        for (i = a, L = g.lines + a; i < F; i++, L++)
            L->start -= g.shiftDelta;
        g.shiftFrom = a;
        g.shiftDelta += d;
    } else {
        ApplyShift(F, n);
        g.shiftFrom = a;
        g.shiftDelta = d;
    }
}

void LayoutPrepare(long pos, long delLen, long *L0, long *L1)
{
    long a = LineOfPos(pos), b = LineOfPos(pos + delLen), i;

    if (g.script) {
        a = LineOfPos(ScriptUnitStart(ParaStart(pos)));
        b = LineOfPos(ScriptUnitEnd(ParaEnd(pos + delLen)));
    }
    while (a > 0 && !(g.lines[a].flags & LF_FIRST))
        a--;
    while (b < g.nLines - 1 && !(g.lines[b].flags & LF_LAST))
        b++;
    if (b < g.nLines - 1 && !g.script) {
        b++;
        while (b < g.nLines - 1 && !(g.lines[b].flags & LF_LAST))
            b++;
        /* past blank lines and card notes: a drop cap may follow */
        while ((g.lines[b].kind == PK_EMPTY || g.lines[b].kind == PK_CARD) &&
               b < g.nLines - 1) {
            b++;
            while (b < g.nLines - 1 && !(g.lines[b].flags & LF_LAST))
                b++;
        }
    }
    /* the lines about to be replaced must hold their true starts */
    SettleThrough(b);
    touchedChapter = false;
    for (i = a; i <= b; i++)
        if (g.lines[i].kind == PK_H1 || g.lines[i].kind == PK_BOOK || g.lines[i].kind == PK_SCENE)
            touchedChapter = true;
    *L0 = a;
    *L1 = b;
}

Boolean LayoutTouchedChapter(void)
{
    return touchedChapter;
}

/* After the buffer changed: re-wrap from paraStart through the paragraph
   after the one holding newPos, and splice the result over lines L0..L1. */
long LayoutCommit(long L0, long L1, long paraStart, long newPos, long delta)
{
    long e = ParaEnd(newPos), oldCount, newCount, i, need;

    if (g.script)
        e = ScriptUnitEnd(e);
    else if (e < BufLen()) {
        long ns;
        short pre;
        int kind;
        do {                        /* as LayoutPrepare: past blanks and notes */
            ns = e + 1;
            e = ParaEnd(ns);
            kind = ParaKind(ns, e, &pre);
        } while ((kind == PK_EMPTY || kind == PK_CARD) && e < BufLen());
    }
    tmp.n = 0;
    WrapRange(&tmp, paraStart, e, KindBefore(paraStart));

    oldCount = L1 - L0 + 1;
    newCount = tmp.n;
    need = g.nLines - oldCount + newCount;
    if (need > g.linesCap) {
        long cap = need + need / 4 + 256;
        TLine *na = (TLine *)realloc(g.lines, cap * sizeof(TLine));
        if (!na) {
            /* out of memory: rebuild everything later */
            return -1;
        }
        g.lines = na;
        g.linesCap = cap;
    }
    for (i = L0; i <= L1; i++)
        if (g.lines[i].flags & LF_PEND)
            g.nPend--;
    if (newCount != oldCount)
        MemMove(g.lines + L0 + newCount, g.lines + L1 + 1,
                (g.nLines - L1 - 1) * sizeof(TLine));
    MemMove(g.lines + L0, tmp.a, newCount * sizeof(TLine));
    g.nLines = need;
    g.shiftFrom += newCount - oldCount;     /* it was past L1 */
    if (delta != 0)
        ShiftFrom(L0 + newCount, delta);
    if (touchedChapter) {
        g.chapDirty = true;
    } else if (!g.chapDirty && newCount != oldCount) {
        /* no heading involved: just shift the chapter index */
        for (i = 0; i < g.nChaps; i++)
            if (g.chaps[i].line > L1)
                g.chaps[i].line += newCount - oldCount;
        for (i = 0; i < g.nBooks; i++)  /* an omnibus' book titles */
            if (g.bookLines[i] > L1)
                g.bookLines[i] += newCount - oldCount;
    }
    return newCount;
}

/* ---------------------------------------------------------------- lazy layout

   Wrapping a long book takes seconds on a slow Mac. So on open (and after a
   font change) each paragraph first gets a placeholder: one entry flagged
   LF_PEND with its start, length, kind and an estimated height. That is
   enough for positions, chapters and the scrollbar. The screen and the end
   of the book are wrapped at once, the rest in idle time (LayoutIdle).
   Anything about to draw, scroll or move the caret among placeholders wraps
   them first: LayoutFwd, LayoutBack, LayoutAround. Edits re-wrap the
   paragraphs they touch, so they replace any placeholders there.

   A placeholder's length is 16 bits like a line's, so a paragraph longer
   than that gets several entries (LF_FIRST on the first, LF_LAST on the
   last). Wrapping a paragraph only depends on the kind of the one before,
   which placeholders carry, so the result is the same as LayoutAll's. */

#define PEND_CHUNK 60000L


static short EstHeight(int kind, long s, long n, Boolean first)
{
    int sc = KindClass(kind), tb;
    long cw = g.colWidth > 40 ? g.colWidth : 40;
    long lines = 1 + (long)g.widths[sc][0]['n'] * n / cw;
    if (lines > 100)
        lines = 100;
    return (short)(lines * g.lineH[sc] +
                   (first ? ParaSpaceBefore(kind, s, &tb) + SpaceAfter(kind) : 0));
}

/* Placeholders for the whole book. False if out of memory. */
static Boolean LayoutPlaceholders(void)
{
    LineVec v;
    TLine L;
    long p = 0, pe, c, k, len = BufLen();
    short pre;
    int kind;
    Boolean ok = true;

    v.a = g.lines;
    v.n = 0;
    v.cap = g.linesCap;
    L.base = 0;
    L.x = 0;
    for (;;) {
        pe = ParaEnd(p);
        kind = ParaKind(p, pe, &pre);
        c = p;
        do {
            k = pe - c > PEND_CHUNK ? PEND_CHUNK : pe - c;
            L.start = c;
            L.len = (unsigned short)k;
            L.kind = (unsigned char)kind;
            L.flags = LF_PEND | (c == p ? LF_FIRST : 0) | (c + k >= pe ? LF_LAST : 0);
            L.height = EstHeight(kind, p, k, c == p);
            if (!Push(&v, &L)) {
                ok = false;
                break;
            }
            c += k;
        } while (c < pe && ok);
        if (!ok || pe >= len)
            break;
        p = pe + 1;
    }
    g.lines = v.a;
    g.nLines = v.n;
    g.linesCap = v.cap;
    g.nPend = v.n;
    g.shiftFrom = g.nLines;
    g.shiftDelta = 0;
    g.chapDirty = true;
    g.pendScan = 0;
    return ok;
}

/* Wraps the paragraph whose placeholder includes line k. Sets *first to
   its first line and returns how many lines it has now (0 if out of
   memory). The lines after it move; g.top and the chapter index follow. */
static long Expand(long k, long *first)
{
    long a = k, b = k, s, e, oldCount, newCount, need, d, i;
    Boolean touched = touchedChapter;

    while (a > 0 && !(g.lines[a].flags & LF_FIRST))
        a--;
    while (b < g.nLines - 1 && !(g.lines[b].flags & LF_LAST))
        b++;
    *first = a;
    SettleThrough(b);
    s = g.lines[a].start;
    e = g.lines[b].start + g.lines[b].len;
    tmp.n = 0;
    WrapPara(&tmp, s, e, a > 0 ? g.lines[a - 1].kind : PK_EMPTY);
    touchedChapter = touched;

    oldCount = b - a + 1;
    newCount = tmp.n;
    if (newCount == 0)
        return 0;
    need = g.nLines - oldCount + newCount;
    if (need > g.linesCap) {
        long cap = need + need / 4 + 256;
        TLine *na = (TLine *)realloc(g.lines, cap * sizeof(TLine));
        if (!na)
            return 0;
        g.lines = na;
        g.linesCap = cap;
    }
    if (newCount != oldCount)
        MemMove(g.lines + a + newCount, g.lines + b + 1,
                (g.nLines - b - 1) * sizeof(TLine));
    MemMove(g.lines + a, tmp.a, newCount * sizeof(TLine));
    g.nLines = need;
    g.shiftFrom += newCount - oldCount;
    g.nPend -= oldCount;
    d = newCount - oldCount;
    if (g.top > b)
        g.top += d;             /* the same text stays at the top */
    else if (g.top > a)
        g.top = a;
    if (d != 0 && !g.chapDirty) {
        for (i = 0; i < g.nChaps; i++)
            if (g.chaps[i].line > b)
                g.chaps[i].line += d;
        for (i = 0; i < g.nBooks; i++)
            if (g.bookLines[i] > b)
                g.bookLines[i] += d;
    }
    return newCount;
}

/* Wraps any placeholders from line i on, until `pixels` of lines. */
void LayoutFwd(long i, long pixels)
{
    long h = 0, a;
    while (g.nPend > 0 && i < g.nLines && h < pixels) {
        if (g.lines[i].flags & LF_PEND) {
            if (Expand(i, &a) == 0)
                return;
            i = a;
        }
        h += g.lines[i].height;
        i++;
    }
}

/* Wraps any placeholders before line i, until `pixels` of lines above it. */
void LayoutBack(long i, long pixels)
{
    long h = 0, a, n, j;
    while (g.nPend > 0 && i > 0 && h < pixels) {
        if (g.lines[i - 1].flags & LF_PEND) {
            n = Expand(i - 1, &a);
            if (n == 0)
                return;
            for (j = a; j < a + n; j++)
                h += g.lines[j].height;
            i = a;
        } else {
            i--;
            h += g.lines[i].height;
        }
    }
}

/* Wraps the paragraph holding pos and `pixels` of lines each side of it. */
void LayoutAround(long pos, long pixels)
{
    if (g.nPend == 0)
        return;
    LayoutFwd(LineOfPos(pos), pixels);
    LayoutBack(LineOfPos(pos), pixels);
}

/* Lays the book out lazily, with the text at topPos at the top. */
void LayoutLazyAt(long topPos)
{
    long viewH = g.textRect.bottom - g.textRect.top, a;
    /* a script is wrapped all at once: its lines hang on each other */
    if (g.script || !LayoutPlaceholders()) {
        LayoutAll();
        g.top = LineOfPos(topPos);
        return;
    }
    g.top = LineOfPos(topPos);
    if (g.lines[g.top].flags & LF_PEND) {
        Expand(g.top, &a);
        g.top = LineOfPos(topPos);
    }
    LayoutFwd(g.top, viewH * 2);
    LayoutBack(g.top, viewH);
    LayoutBack(g.nLines, viewH);    /* MaxTop works from the end */
    g.pendScan = g.top;
}

/* Wraps placeholders until none are left (true) or TickCount() reaches
   until (0: no limit). Starts where it left off, then wraps around. */
Boolean LayoutIdle(unsigned long until)
{
    long i = g.pendScan, a, n;
    Boolean wrapped = false;

    while (g.nPend > 0) {
        while (i < g.nLines && !(g.lines[i].flags & LF_PEND))
            i++;
        if (i >= g.nLines) {
            if (wrapped) {
                g.nPend = 0;    /* miscounted: there are none */
                break;
            }
            wrapped = true;
            i = 0;
            continue;
        }
        n = Expand(i, &a);
        if (n == 0)
            break;              /* out of memory: try again later */
        i = a + n;
        if (until && TickCount() >= until)
            break;
    }
    g.pendScan = i;
    return g.nPend == 0;
}

void RebuildChapters(void)
{
    long i, s, e;
    short num = 0;
    ParaInfo *pi;

    long oldN = g.nChaps;

    if (!g.chapDirty)
        return;
    g.nChaps = 0;
    g.nBooks = 0;
    for (i = 0; i < g.nLines; i++) {
        if (g.lines[i].kind == PK_BOOK && (g.lines[i].flags & LF_FIRST)) {
            /* an omnibus: a book's title, and its chapters count from 1 */
            if (g.nBooks >= g.bookCap) {
                short cap = g.bookCap ? g.bookCap * 2 : 16;
                long *nl = (long *)realloc(g.bookLines, cap * sizeof(long));
                long *nf = nl ? (long *)realloc(g.bookFirst, cap * sizeof(long)) : NULL;
                if (nl)
                    g.bookLines = nl;
                if (!nf)
                    continue;
                g.bookFirst = nf;
                g.bookCap = cap;
            }
            g.bookLines[g.nBooks] = i;
            g.bookFirst[g.nBooks++] = g.nChaps;
            num = 0;
            continue;
        }
        if (g.lines[i].kind != (g.script ? PK_SCENE : PK_H1) || !(g.lines[i].flags & LF_FIRST))
            continue;                   /* (a script's scenes are its chapters) */
        if (g.nChaps >= g.chapCap) {
            long cap = g.chapCap ? g.chapCap * 2 : 64;
            Chapter *nc = (Chapter *)realloc(g.chaps, cap * sizeof(Chapter));
            if (!nc)
                break;
            g.chaps = nc;
            g.chapCap = cap;
        }
        if (g.nChaps >= oldN) {         /* not counted yet (script.c) */
            g.chaps[g.nChaps].eighths = -1;
            g.chaps[g.nChaps].linesBefore = 0;
        }
        g.chaps[g.nChaps].line = i;
        if (g.script)
            g.chaps[g.nChaps].number = ++num;
        else {
            LineParaRange(i, &s, &e);
            pi = GetPara(s, e);
            g.chaps[g.nChaps].number = TitleIsUnnumbered(pi) ? 0 : ++num;
        }
        g.nChaps++;
    }
    g.chapDirty = false;
    g.chapMenuVersion++;
}

long ChapterOfLine(long li)
{
    long lo = 0, hi, mid, best = -1;
    RebuildChapters();          /* first: it can change the count */
    hi = g.nChaps - 1;
    while (lo <= hi) {
        mid = (lo + hi) / 2;
        if (g.chaps[mid].line <= li) {
            best = mid;
            lo = mid + 1;
        } else
            hi = mid - 1;
    }
    return best;
}

/* ---------------------------------------------------------------- reveal */

static long SumHeights(long a, long b)
{
    long h = 0;
    for (; a <= b && a < g.nLines; a++)
        h += g.lines[a].height;
    return h;
}

/* Re-wrap the paragraph holding pos after its markup was shown or hidden
   (or the card's note came or went under it). */
static void RelayoutParaAt(long pos)
{
    long L0, L1, oldCount, newCount, topPos, i, oldH = 0, newH = 0;
    Boolean aboveTop;

    LayoutPrepare(pos, 0, &L0, &L1);
    oldCount = L1 - L0 + 1;
    for (i = L0; i <= L1 && i < g.nLines; i++)
        oldH += g.lines[i].height;
    aboveTop = L0 < g.top;
    topPos = LineStart(g.top);
    newCount = LayoutCommit(L0, L1, LineStart(L0), pos, 0);
    if (newCount < 0) {
        LayoutAll();
        aboveTop = true;
    }
    if (g.chapDirty)
        RebuildChapters();
    if (aboveTop) {
        /* keep the same text at the top of the window */
        g.top = LineOfPos(topPos);
        if (g.top > MaxTop())
            g.top = MaxTop();
        DrawAll();
    } else if (newCount == oldCount &&
               (newH = SumHeights(L0, L0 + newCount - 1)) == oldH)
        DrawLineRange(L0, L0 + newCount - 1);
    else
        DrawLinesFrom(L0);
}

void RelayoutPara(long pos)
{
    RelayoutParaAt(pos);
}

/* A footnote opens while the caret is inside it (after its "^", up to its
   "]"); clicking its number puts the caret there (view.c) */
static void UpdateFootOpen(long ps)
{
    static long lastSel = -1, lastVer = -1;
    static unsigned char *lastBuf;      /* (which book) */
    long fo = -1, off = g.selStart - ps, old = g.fnOpen;
    short k;
    if (g.selStart == lastSel && g.editCount == lastVer && g.buf == lastBuf)
        return;                         /* (called on every pass of the event loop) */
    lastSel = g.selStart;
    lastVer = g.editCount;
    lastBuf = g.buf;
    if (!g.script) {
        ParaInfo *pi = GetPara(ps, ParaEnd(ps));
        for (k = 0; k < pi->nFoot; k++)
            if (off > pi->footA[k] && off <= pi->footB[k]) {
                fo = ps + pi->footA[k];
                break;
            }
    }
    if (fo == old)
        return;
    g.fnOpen = fo;
    HideCaret();
    ParaCacheFlush();
    if (old >= 0 && old < BufLen() && ParaStart(old) != ps)
        RelayoutParaAt(ParaStart(old));
    RelayoutParaAt(ps);
    UpdateScrollbar();
    EnsureVisible(g.selStart);
}

/* When markup is hidden, show it only in the paragraph holding the caret.
   Called from the event loop; cheap when nothing changed. */
void UpdateReveal(void)
{
    long ps, old;

    if (g.dotPara >= 0 && g.win && ParaStart(g.selStart) != g.dotPara) {
        old = g.dotPara;        /* left the "." Tab made: action again, if alone */
        g.dotPara = -1;
        if (old <= BufLen()) {
            HideCaret();
            ParaCacheFlush();
            RelayoutParaAt(old);
            UpdateScrollbar();
        }
    }
    if (g.showMarks || !g.win || g.nLines == 0 || g.readOnly)
        return;                 /* Nova Help can't be changed: marks stay hidden */
    ps = ParaStart(g.selStart);
    UpdateFootOpen(ps);
    if (ps == g.revealStart)
        return;
    old = g.revealStart;
    g.revealStart = ps;
    HideCaret();
    if (old >= 0 && old <= BufLen())
        RelayoutParaAt(ParaStart(old));
    RelayoutParaAt(ps);
    UpdateScrollbar();
    EnsureVisible(g.selStart);
}

/* Book > Justify Text. Prose (not headings, cards or code) is spread to
   the column's right edge, all but a paragraph's last line, by widening
   its spaces: worked out as each line is drawn or measured, so nothing is
   stored. Print uses the page's lines, so it follows; Print Manuscript
   keeps ragged lines, as manuscripts should. */
Boolean LineJustify(long li, ParaInfo *pi, long off, long end, long *t, short *per, short *rem)
{
    TLine *L = &g.lines[li];
    int sc;
    long k, e;
    short right, w = 0, cw, nsp = 0, slack;

    if (!g.justify || (L->flags & LF_LAST) ||
        (L->kind != PK_BODY && L->kind != PK_FLUSH && L->kind != PK_QUOTE && L->kind != PK_LIST))
        return false;
    sc = KindClass(L->kind);
    right = g.colWidth - (L->kind == PK_QUOTE ? g.em : 0);
    e = end;
    while (e > off && pi->ch[e - 1] == ' ')
        e--;
    for (k = off; k < e; k++) {
        cw = CharW(sc, pi->st[k], pi->ch[k]);
        w += cw;
        if (pi->ch[k] == ' ' && cw > 0 && !(pi->st[k] & ST_CODE))
            nsp++;
    }
    slack = right - L->x - w;
    if (nsp == 0 || slack <= 0)
        return false;
    *t = e;
    *per = slack / nsp;
    *rem = slack % nsp;
    return true;
}
