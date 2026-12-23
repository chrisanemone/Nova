/*
 * buffer.c - the text of the whole book, kept in a gap buffer.
 * Paragraphs are separated by CR. The gap sits at the last edit,
 * so typing moves no memory at all.
 */
#include "nova.h"

Globals g;

void BufFree(void)
{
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
