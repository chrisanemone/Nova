/*
 * bone.c - a script's boneyard: Fountain's slash-star ... star-slash, text kept in the
 * script but switched off. It is never printed or exported, its words
 * aren't counted, and a line all in it (an old scene, say) is no line of
 * the script at all (PK_BONE). It may run over any number of lines, blank
 * ones too. One not closed is no boneyard yet: Fountain would run it to
 * the end, but then typing a slash-star would switch off the whole rest
 * of the script (and lay it all out again) before the closing mark is
 * typed; Nova waits for the closing mark.
 *
 * Where each one is (from its opening "/" to just past its closing one) is kept in
 * g.bone, pairs of buffer positions in order. An edit moves them; only one
 * that types or takes away a "/" or "*", or puts something between them,
 * has the whole script looked through again (BoneEdited), and if what's
 * boneyard changed, the stretch that changed is laid out again and the
 * script counted again.
 */
#include "nova.h"

static Boolean Push(long a, long b)
{
    if (g.nBone >= g.boneCap) {
        long cap = g.boneCap ? g.boneCap * 2 : 16;
        long *nb = (long *)realloc(g.bone, cap * 2 * sizeof(long));
        if (!nb)
            return false;
        g.bone = nb;
        g.boneCap = cap;
    }
    g.bone[2 * g.nBone] = a;
    g.bone[2 * g.nBone + 1] = b;
    g.nBone++;
    return true;
}

/* Looks through the whole script, both sides of the buffer's gap */
static void Scan(void)
{
    long pos = 0, open = -1, k, n;
    const unsigned char *p;
    unsigned char c, prev = 0;
    short side;

    g.nBone = 0;
    if (!g.script || !g.buf)
        return;
    for (side = 0; side < 2; side++) {
        p = side ? g.buf + g.gapEnd : g.buf;
        n = side ? g.bufSize - g.gapEnd : g.gapStart;
        for (k = 0; k < n; k++, pos++) {
            c = p[k];
            if (open < 0) {
                if (c == '*' && prev == '/') {
                    open = pos - 1;
                    c = 0;              /* (so slash-star-slash doesn't close at once) */
                }
            } else if (c == '/' && prev == '*') {
                if (!Push(open, pos + 1))
                    return;
                open = -1;
                c = 0;
            }
            prev = c;
        }
    }
}

void BoneFree(void)
{
    if (g.bone)
        free(g.bone);
    g.bone = NULL;
    g.nBone = g.boneCap = 0;
    g.boneEdit = -1;
}

/* Up to date with the text (looked through again after a change made
   other than by an edit, as on opening) */
static void Sync(void)
{
    if (g.boneEdit != g.editCount) {
        Scan();
        g.boneEdit = g.editCount;
    }
}

/* Is the character at pos, or one next to the change [pos, pos + n), a
   "/" or "*"? Then the boneyard may have changed. */
static Boolean Marky(unsigned char c)
{
    return c == '/' || c == '*';
}

Boolean BoneTouches(long pos, long delLen, const unsigned char *ins, long insLen)
{
    long i, len = BufLen();
    if (!g.script)
        return false;
    if ((pos > 0 && Marky(BufAt(pos - 1))) || (pos + delLen < len && Marky(BufAt(pos + delLen))))
        return true;
    for (i = 0; i < delLen; i++)
        if (Marky(BufAt(pos + i)))
            return true;
    for (i = 0; i < insLen; i++)
        if (Marky(ins[i]))
            return true;
    return false;
}

/* After the buffer changed: [pos, pos + delLen) became insLen characters.
   touched: what BoneTouches said before it. True if what's boneyard
   changed (other than moving with the text), [*lo, *hi) taking in every
   place that went in or out of it. */
Boolean BoneEdited(long pos, long delLen, long insLen, Boolean touched, long *lo, long *hi)
{
    long i, j, d = insLen - delLen, *old = NULL, oldN, x;
    Boolean changed = false;

    if (!g.script)
        return false;
    if (g.boneEdit != g.editCount - 1) {        /* wasn't up to date */
        Sync();
        return false;
    }
    for (i = 0; i < 2 * g.nBone; i++) {
        long *q = &g.bone[i];
        if (*q >= pos + delLen)
            *q += d;
        else if (*q > pos)
            *q = (i & 1) ? pos + insLen : pos;  /* (touched: looked at again) */
    }
    g.boneEdit = g.editCount;
    if (!touched)
        return false;
    oldN = g.nBone;
    if (oldN > 0) {
        old = (long *)malloc(oldN * 2 * sizeof(long));
        if (old)
            memcpy(old, g.bone, oldN * 2 * sizeof(long));
    }
    Scan();
    if (g.nBone != oldN || (oldN > 0 && (!old || memcmp(old, g.bone, oldN * 2 * sizeof(long)))))
        changed = true;
    if (changed) {
        /* the first and last places old and new differ: every edge of
           either, from the first that isn't in both to the last */
        *lo = BufLen();
        *hi = 0;
        for (i = j = 0; i < 2 * oldN || j < 2 * g.nBone;) {
            long a = i < 2 * oldN && old ? old[i] : -1, b = j < 2 * g.nBone ? g.bone[j] : -1;
            if (a >= 0 && a == b) {
                i++;
                j++;
                continue;
            }
            x = a < 0 ? b : b < 0 ? a : a < b ? a : b;
            if (x < *lo)
                *lo = x;
            if (x > *hi)
                *hi = x;
            if (a >= 0 && (b < 0 || a <= b))
                i++;
            if (b >= 0 && (a < 0 || b <= a))
                j++;
        }
        if (!old && oldN > 0) {
            *lo = 0;                    /* (no memory to compare: all of it) */
            *hi = BufLen();
        }
        if (*hi < *lo)
            *hi = *lo;
    }
    if (old)
        free(old);
    return changed;
}

/* The end of the boneyard holding pos, or -1 */
long BoneEnd(long pos)
{
    long lo = 0, hi, mid;
    Sync();
    hi = g.nBone - 1;
    while (lo <= hi) {
        mid = (lo + hi) / 2;
        if (g.bone[2 * mid + 1] <= pos)
            lo = mid + 1;
        else if (g.bone[2 * mid] > pos)
            hi = mid - 1;
        else
            return g.bone[2 * mid + 1];
    }
    return -1;
}

/* Is all of line [s, e) boneyard (a blank line: inside one)? */
Boolean BoneLine(long s, long e)
{
    long b;
    if (!g.script)
        return false;
    Sync();
    if (g.nBone == 0)
        return false;
    b = BoneEnd(s);
    return b >= 0 && (b >= e && (s < e || b > s));
}

/* Is any of [s, e) boneyard? */
Boolean BoneAny(long s, long e)
{
    long lo = 0, hi, mid;
    if (!g.script)
        return false;
    Sync();
    hi = g.nBone - 1;
    while (lo <= hi) {                  /* the first ending after s */
        mid = (lo + hi) / 2;
        if (g.bone[2 * mid + 1] <= s)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return lo < g.nBone && g.bone[2 * lo] < e;
}

/* Paragraph pi's boneyard letters: plain, never hidden, and flagged
   ST_BONE (drawn grey, left out of print); no [[note]] in them */
void BoneStyle(ParaInfo *pi)
{
    long s = pi->start, n = pi->end - pi->start, i, b;
    short k, j;
    if (!BoneAny(s, s + n))
        return;
    for (i = 0; i < n; i++) {
        b = BoneEnd(s + i);
        if (b < 0)
            continue;
        for (; i < n && s + i < b; i++)
            pi->st[i] = ST_BONE | ST_MARK;
        i--;
    }
    for (k = j = 0; k < pi->nNotes; k++)
        if (!(pi->st[pi->noteA[k]] & ST_BONE) || pi->noteA[k] >= n) {
            pi->noteA[j] = pi->noteA[k];
            pi->noteB[j] = pi->noteB[k];
            pi->noteCut[j++] = pi->noteCut[k];
        }
    pi->nNotes = j;
    pi->plain = false;
}
