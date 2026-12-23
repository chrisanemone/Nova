/*
 * buffer.c - the text of the whole book, kept in a gap buffer.
 * Paragraphs are separated by CR. The gap sits at the last edit,
 * so typing moves no memory at all.
 */
#include "nova.h"

Globals g;

/* ---------------------------------------------------------------- footnotes

   g.fnPos holds where every "^[" in the book is, in order, so a footnote's
   number (its place among them) needs no look through the book: it is
   made once, at the first footnote shown, and BufReplace keeps it in step
   with each edit. An unclosed one is counted too; it is rare. */

static Boolean FootAt(long p)
{
    long n = BufLen();
    return p >= 0 && p + 1 < n && BufAt(p) == '^' && BufAt(p + 1) == '[';
}

static Boolean FootAdd(long at, long p)
{
    if (g.fnN >= g.fnCap) {
        long cap = g.fnCap ? g.fnCap * 2 : 64;
        long *np = (long *)realloc(g.fnPos, cap * sizeof(long));
        if (!np)
            return false;
        g.fnPos = np;
        g.fnCap = cap;
    }
    MemMove(g.fnPos + at + 1, g.fnPos + at, (g.fnN - at) * sizeof(long));
    g.fnPos[at] = p;
    g.fnN++;
    return true;
}

void FootFree(void)
{
    if (g.fnPos)
        free(g.fnPos);
    g.fnPos = NULL;
    g.fnN = g.fnCap = 0;
    g.fnReady = false;
}

static void FootBuild(void)
{
    long n = BufLen(), p = 0;
    FootFree();
    g.fnReady = true;
    while (p + 1 < n) {
        /* the text is in two runs, either side of the gap */
        long end = p < g.gapStart && g.gapStart < n ? g.gapStart : n;
        const unsigned char *b = g.buf + (p < g.gapStart ? 0 : g.gapEnd - g.gapStart), *q;
        q = (const unsigned char *)memchr(b + p, '^', end - p);
        if (!q) {
            p = end;
            continue;
        }
        p = q - b;
        if (p + 1 < n && BufAt(p + 1) == '[' && !FootAdd(g.fnN, p)) {
            FootFree();                 /* no memory: try again later */
            return;
        }
        p++;
    }
}

/* the first index in fnPos at or after p */
static long FootIndex(long p)
{
    long lo = 0, hi = g.fnN;
    while (lo < hi) {
        long mid = (lo + hi) / 2;
        if (g.fnPos[mid] < p)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* The footnote whose "^" is at pos: its number, from 1 */
long FootNumber(long pos)
{
    if (!g.fnReady)
        FootBuild();
    return FootIndex(pos) + 1;
}

/* After [pos, pos + delLen) became insLen characters: those after move,
   any the change touched go, and any it made are added */
static void FootEdited(long pos, long delLen, long insLen)
{
    long i, j, a, before = g.fnN;
    if (!g.fnReady)
        return;
    a = FootIndex(pos - 1);
    for (j = a; j < g.fnN && g.fnPos[j] < pos + delLen; j++)
        ;
    MemMove(g.fnPos + a, g.fnPos + j, (g.fnN - j) * sizeof(long));
    g.fnN -= j - a;
    for (i = a; i < g.fnN; i++)
        g.fnPos[i] += insLen - delLen;
    for (i = pos - 1; i < pos + insLen; i++)
        if (FootAt(i) && !FootAdd(FootIndex(i), i)) {
            FootFree();
            break;
        }
    if (g.fnN != before || !g.fnReady)
        g.fnRenumber = true;
}

void BufFree(void)
{
    FootFree();
    BigFree(g.buf, g.bufTemp);
    g.buf = NULL;
    g.bufTemp = NULL;
}

Boolean BufInit(long capacity)
{
    if (capacity < 16384)
        capacity = 16384;
    BufFree();
    g.buf = (unsigned char *)BigNew(capacity, &g.bufTemp);
    if (!g.buf) {
        g.bufSize = g.gapStart = g.gapEnd = 0;
        return false;
    }
    g.bufSize = capacity;
    g.gapStart = 0;
    g.gapEnd = capacity;
    g.editCount++;
    return true;
}

static void MoveGap(long pos)
{
    long n;
    if (pos < g.gapStart) {
        n = g.gapStart - pos;
        MemMove(g.buf + g.gapEnd - n, g.buf + pos, n);
        g.gapStart -= n;
        g.gapEnd -= n;
    } else if (pos > g.gapStart) {
        n = pos - g.gapStart;
        MemMove(g.buf + g.gapStart, g.buf + g.gapEnd, n);
        g.gapStart += n;
        g.gapEnd += n;
    }
}

/* Room for need more characters, so that a BufReplace adding them can't
   fail. The text doesn't change. */
Boolean BufReserve(long need)
{
    long gap = g.gapEnd - g.gapStart;
    long newSize, tail;
    unsigned char *nb;

    if (gap >= need)
        return true;
    newSize = g.bufSize + need + g.bufSize / 4 + 8192;
    tail = g.bufSize - g.gapEnd;
    nb = g.bufTemp ? NULL : (unsigned char *)realloc(g.buf, newSize);
    if (!nb && !g.bufTemp) {
        /* try again without the generous slack */
        long less = g.bufSize + need + 1024;
        nb = (unsigned char *)realloc(g.buf, less);
        if (nb)
            newSize = less;
    }
    if (nb) {
        MemMove(nb + newSize - tail, nb + g.gapEnd, tail);
    } else {
        /* not in Nova's own memory: a new block, borrowed if need be, and
           the text copied into it */
        Handle temp;
        nb = (unsigned char *)BigNew(newSize, &temp);
        if (!nb) {
            newSize = g.bufSize + need + 1024;
            nb = (unsigned char *)BigNew(newSize, &temp);
            if (!nb)
                return false;
        }
        MemMove(nb, g.buf, g.gapStart);
        MemMove(nb + newSize - tail, g.buf + g.gapEnd, tail);
        BigFree(g.buf, g.bufTemp);
        g.bufTemp = temp;
    }
    g.buf = nb;
    g.gapEnd = newSize - tail;
    g.bufSize = newSize;
    return true;
}

Boolean BufReplace(long pos, long delLen, const unsigned char *ins, long insLen)
{
    if (insLen > delLen && !BufReserve(insLen - delLen))
        return false;
    /* keep [chgLo, chgHi) covering everything changed since the last
       save, in today's positions (chapter files save only that part) */
    if (!g.chgAny) {
        g.chgAny = true;
        g.chgLo = pos;
        g.chgHi = pos + insLen;
    } else {
        if (g.chgHi >= pos + delLen)
            g.chgHi += insLen - delLen;
        else if (g.chgHi > pos)
            g.chgHi = pos + insLen;
        if (g.chgHi < pos + insLen)
            g.chgHi = pos + insLen;
        if (g.chgLo > pos)
            g.chgLo = pos;
    }
    MoveGap(pos);
    g.gapEnd += delLen;
    if (insLen > 0) {
        MemMove(g.buf + g.gapStart, ins, insLen);
        g.gapStart += insLen;
    }
    g.editCount++;
    FootEdited(pos, delLen, insLen);
    return true;
}

void BufCopy(long pos, long n, unsigned char *dst)
{
    long first;
    if (n <= 0)
        return;
    if (pos + n <= g.gapStart) {
        MemMove(dst, g.buf + pos, n);
    } else if (pos >= g.gapStart) {
        MemMove(dst, g.buf + pos + (g.gapEnd - g.gapStart), n);
    } else {
        first = g.gapStart - pos;
        MemMove(dst, g.buf + pos, first);
        MemMove(dst + first, g.buf + g.gapEnd, n - first);
    }
}

long ParaStart(long pos)
{
    while (pos > 0 && BufAt(pos - 1) != CR)
        pos--;
    return pos;
}

/* Scans the text directly on each side of the gap: laying out a whole
   book calls this for every paragraph. */
long ParaEnd(long pos)
{
    long gap = g.gapEnd - g.gapStart;
    const unsigned char *p, *e;

    if (pos < g.gapStart) {
        p = g.buf + pos;
        e = g.buf + g.gapStart;
        while (p < e && *p != CR)
            p++;
        if (p < e)
            return p - g.buf;
        pos = g.gapStart;
    }
    if (pos >= g.bufSize - gap)
        return pos;
    p = g.buf + pos + gap;
    e = g.buf + g.bufSize;
    while (p < e && *p != CR)
        p++;
    return p - g.buf - gap;
}
