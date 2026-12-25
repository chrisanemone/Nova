/*
 * settings.c - the settings file that both of Nova's apps share.
 *
 * "Settings.txt" in a book's, script's or series' folder, "<name>
 * Settings.txt" beside a single-file book: UTF-8, a "Name: value" a line.
 * tests/settings/cases.json has what each file must be read as and what it
 * must be after a change, to the byte. No Toolbox here, so tests/run.py can
 * run it; setfile.c finds, reads and stores the file.
 *
 *   - A line that's missing, or makes no sense, means the setting is as the
 *     app's old place has it (here the resource fork), or else the default.
 *   - A setting put back to its default is written out ("Goal: 0"), so that
 *     neither app's old value comes back.
 *   - Only what changed is written, and what the old place has and the file
 *     hasn't. Every other line stays, whoever wrote it: a long byline that
 *     doesn't fit here, or a setting this Nova doesn't know.
 *   - The lines for notes dismissed are the whole list, "none" an empty one.
 */
#include <stdlib.h>
#include <string.h>
#include "nova.h"
#include "settings.h"

enum { sGoal, sColour, sDesign, sPages, sByline, sHeadName, sHeadTitle, sFront, sNote, kNSet };

static const char *const kSetName[kNSet] = {
    "Goal", "Cover colour", "Cover design", "Shared pages", "Byline", "Header name",
    "Header title", "One front matter", "Dismissed note"
};

typedef struct {
    long a, b;                  /* the line, in the text */
    long va, vb;                /* its value, without the spaces round it */
    short set;                  /* which setting, or -1 */
    Boolean good;               /* its value makes sense */
    Boolean none;               /* a note's "none" */
} SetLine;

typedef struct {
    unsigned char *t;           /* UTF-8 */
    long n;
    Boolean own;                /* t is a copy */
    SetLine *l;
    long nl;
    Boolean has[kNSet], ok[kNSet];
} SetFile;

static Boolean IsUTF8(const unsigned char *s, long n)
{
    long i = 0;
    while (i < n) {
        unsigned char c = s[i++];
        short k = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 :
                  c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (k < 0 || i + k > n)
            return false;
        if (k > 1 && ((c == 0xE0 && s[i] < 0xA0) || (c == 0xED && s[i] > 0x9F) ||
                      (c == 0xF0 && s[i] < 0x90) || (c == 0xF4 && s[i] > 0x8F)))
            return false;
        while (k-- > 0)
            if ((s[i++] & 0xC0) != 0x80)
                return false;
    }
    return true;
}

static Boolean Space(unsigned char c)
{
    return c == ' ' || c == '\t';
}

/* Is s[a, b) this word, whatever its capitals? */
static Boolean Word(const unsigned char *s, long a, long b, const char *w)
{
    for (; a < b && *w; a++, w++) {
        unsigned char c = s[a], d = *w;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (d >= 'A' && d <= 'Z')
            d += 32;
        if (c != d)
            return false;
    }
    return a == b && !*w;
}

/* digits only, up to 2147483647; -1 if not */
static long SetNumber(const unsigned char *s, long a, long b)
{
    long v = 0;
    if (a >= b)
        return -1;
    for (; a < b; a++) {
        short d = s[a] - '0';
        if (d < 0 || d > 9 || v > (2147483647L - d) / 10)
            return -1;
        v = v * 10 + d;
    }
    return v;
}

/* a note's code, 8 hex digits, or 0 (which none has) */
static unsigned long Code(const unsigned char *s, long a, long b)
{
    unsigned long v = 0;
    if (b - a != 8)
        return 0;
    for (; a < b; a++) {
        unsigned char c = s[a];
        short d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 :
                  c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0)
            return 0;
        v = v << 4 | d;
    }
    return v;
}

/* The value of a line of setting k: a number, 1 for yes, a code; -1 (0 for
   a code): it makes no sense */
static long Value(const unsigned char *s, const SetLine *l)
{
    long v;
    switch (l->set) {
    case sGoal:
        return SetNumber(s, l->va, l->vb);
    case sColour:
        v = SetNumber(s, l->va, l->vb);
        return v > 12 ? -1 : v;
    case sDesign:                       /* style, 16 bits of chance, accent */
        v = SetNumber(s, l->va, l->vb);
        return v < 0 || (v & 0xFF) > 27 || v >> 24 > 10 ? -1 : v;
    case sPages:
    case sFront:
        return Word(s, l->va, l->vb, "yes") ? 1 : Word(s, l->va, l->vb, "no") ? 0 : -1;
    case sNote:
        return (long)Code(s, l->va, l->vb);
    }
    return 0;
}

static void SetForget(SetFile *f)
{
    if (f->own)
        free(f->t);
    if (f->l)
        free(f->l);
}

/* The file's lines. */
static Boolean SetLines(SetFile *f, const unsigned char *t, long n, int series)
{
    long i, k, m = 1;

    memset(f, 0, sizeof(*f));
    if (n >= 3 && t[0] == 0xEF && t[1] == 0xBB && t[2] == 0xBF) {
        t += 3;                         /* a UTF-8 mark */
        n -= 3;
    }
    f->t = (unsigned char *)t;
    f->n = n;
    if (!IsUTF8(t, n)) {                /* Mac Roman, then */
        k = ToUTF8(t, n, NULL);
        f->t = (unsigned char *)malloc(k + 1);
        if (!f->t)
            return false;
        ToUTF8(t, n, f->t);
        f->n = k;
        f->own = true;
    }
    t = f->t;
    n = f->n;
    for (i = 0; i < n; i++)
        if (t[i] == 13 || t[i] == 10)
            m++;
    f->l = (SetLine *)malloc(m * sizeof(SetLine));
    if (!f->l) {
        SetForget(f);
        return false;
    }
    for (i = 0; i < n; ) {
        SetLine *l = &f->l[f->nl++];
        long c, e;
        l->a = i;
        while (i < n && t[i] != 13 && t[i] != 10)
            i++;
        l->b = i;
        if (i < n)
            i += t[i] == 13 && i + 1 < n && t[i + 1] == 10 ? 2 : 1;
        l->set = -1;
        l->good = l->none = false;
        l->va = l->vb = l->b;
        for (c = l->a; c < l->b && t[c] != ':'; c++)
            ;
        if (c == l->b)
            continue;
        for (e = c; e > l->a && Space(t[e - 1]); e--)
            ;
        for (k = l->a; k < e && Space(t[k]); k++)
            ;
        for (m = 0; m < kNSet; m++)
            if (Word(t, k, e, kSetName[m]) && (m != sFront || series))
                l->set = m;
        for (l->va = c + 1; l->va < l->b && Space(t[l->va]); l->va++)
            ;
        while (l->vb > l->va && Space(t[l->vb - 1]))
            l->vb--;
        if (l->set < 0)
            continue;
        f->has[l->set] = true;
        if (l->set == sNote) {
            l->none = Word(t, l->va, l->vb, "none");
            l->good = l->none || Value(t, l) != 0;
        } else
            l->good = Value(t, l) >= 0;
        if (l->good)
            f->ok[l->set] = true;
    }
    return true;
}

/* A text value, as much of it as fits, in Mac Roman: a letter that lacks is
   its code, and a code is never cut in two. */
static Boolean Text(const unsigned char *t, const SetLine *l, unsigned char *out)
{
    long n = l->vb - l->va, i = 0;
    unsigned char *c;
    unsigned long u;

    out[0] = 0;
    if (n == 0)
        return true;
    c = (unsigned char *)malloc(n + 1);
    if (!c)
        return false;
    memcpy(c, t + l->va, n);
    c = FileLetters(c, &n);
    if (!c)
        return false;
    while (i < n) {
        short k = EntityAt(c + i, n - i, &u);
        if (k < 1)
            k = 1;
        if (i + k > 63)
            break;
        i += k;
    }
    memcpy(out + 1, c, i);
    out[0] = (unsigned char)i;
    free(c);
    return true;
}

int SetRead(const unsigned char *t, long n, int series, BookSet *s)
{
    SetFile f;
    Boolean seen[kNSet];
    long i, v;
    int ok = true;

    if (!SetLines(&f, t, n, series))
        return false;
    memset(seen, 0, sizeof(seen));
    if (f.ok[sNote])
        s->nNotes = 0;
    for (i = 0; i < f.nl; i++) {
        const SetLine *l = &f.l[i];
        if (l->set < 0 || !l->good)
            continue;
        v = Value(f.t, l);
        if (l->set == sNote) {
            if (l->none)
                continue;
            if (s->nNotes == kSetNotes)         /* the last ones */
                memmove(s->notes, s->notes + 1, --s->nNotes * sizeof(s->notes[0]));
            s->notes[s->nNotes++] = (unsigned long)v;
            continue;
        }
        if (seen[l->set])
            continue;                   /* the first that makes sense */
        seen[l->set] = true;
        switch (l->set) {
        case sGoal:      s->goal = v; break;
        case sColour:    s->colour = v; break;
        case sDesign:    s->design = v; break;
        case sPages:     s->noPages = v == 0; break;
        case sFront:     s->oneFront = v != 0; break;
        case sByline:    ok &= Text(f.t, l, s->byline); break;
        case sHeadName:  ok &= Text(f.t, l, s->headName); break;
        case sHeadTitle: ok &= Text(f.t, l, s->headTitle); break;
        }
    }
    SetForget(&f);
    return ok;
}

static Boolean SamePStr(const unsigned char *a, const unsigned char *b)
{
    return a[0] == b[0] && !memcmp(a + 1, b + 1, a[0]);
}

static Boolean SameSetting(short k, const BookSet *a, const BookSet *b)
{
    switch (k) {
    case sGoal:      return a->goal == b->goal;
    case sColour:    return a->colour == b->colour;
    case sDesign:    return a->design == b->design;
    case sPages:     return !a->noPages == !b->noPages;
    case sFront:     return !a->oneFront == !b->oneFront;
    case sByline:    return SamePStr(a->byline, b->byline);
    case sHeadName:  return SamePStr(a->headName, b->headName);
    case sHeadTitle: return SamePStr(a->headTitle, b->headTitle);
    }
    return true;
}

/* Setting k's line, with an LF, at o. Its length. */
static long PutLine(short k, const BookSet *s, unsigned char *o)
{
    const unsigned char *p = NULL;
    const char *w = NULL;
    char d[12];
    long n = strlen(kSetName[k]), v = 0, i;

    memcpy(o, kSetName[k], n);
    o[n++] = ':';
    switch (k) {
    case sGoal:      v = s->goal; break;
    case sColour:    v = s->colour; break;
    case sDesign:    v = s->design; break;
    case sPages:     w = s->noPages ? "no" : "yes"; break;
    case sFront:     w = s->oneFront ? "yes" : "no"; break;
    case sByline:    p = s->byline; break;
    case sHeadName:  p = s->headName; break;
    case sHeadTitle: p = s->headTitle; break;
    }
    if (!p || p[0])
        o[n++] = ' ';
    if (p)
        n += ToUTF8(p + 1, p[0], o + n);
    else if (w) {
        memcpy(o + n, w, strlen(w));
        n += strlen(w);
    } else {
        i = 0;
        do
            d[i++] = '0' + v % 10;
        while ((v /= 10) > 0);
        while (i > 0)
            o[n++] = d[--i];
    }
    o[n++] = 10;
    return n;
}

int SetSame(const BookSet *a, const BookSet *b)
{
    short k;
    for (k = 0; k < sNote; k++)
        if (!SameSetting(k, a, b))
            return false;
    return a->nNotes == b->nNotes && !memcmp(a->notes, b->notes, a->nNotes * sizeof(a->notes[0]));
}

static long PutNote(unsigned long v, unsigned char *o)
{
    long n = strlen(kSetName[sNote]);
    short i;
    memcpy(o, kSetName[sNote], n);
    o[n++] = ':';
    o[n++] = ' ';
    for (i = 28; i >= 0; i -= 4)
        o[n++] = "0123456789ABCDEF"[v >> i & 15];
    o[n++] = 10;
    return n;
}

/* How many of now's notes are new since was: the oldest may have gone to
   make room for them. */
static short NewNotes(const BookSet *was, const BookSet *now)
{
    short k, m;
    for (k = 0; k < now->nNotes; k++) {
        m = now->nNotes - k;            /* now's first m, was's last m? */
        if (m <= was->nNotes && (m == was->nNotes || now->nNotes == kSetNotes) &&
            !memcmp(now->notes, was->notes + (was->nNotes - m), m * sizeof(now->notes[0])))
            return k;
    }
    return now->nNotes;
}

unsigned char *SetWrite(const unsigned char *t, long n, int series, const BookSet *was,
                        const BookSet *now, long *out, int *err)
{
    static const BookSet none;          /* every default */
    SetFile f;
    BookSet cur;
    Boolean put[kNSet], done[kNSet], any = false;
    short k, i, first = 0;              /* the notes from this one on are written */
    long j, m = 0, last = -1, size;
    unsigned char *o;

    *out = 0;
    *err = 0;
    if (!SetLines(&f, t ? t : (const unsigned char *)"", t ? n : 0, series)) {
        *err = 1;
        return NULL;
    }
    cur = *was;                         /* what the file says now */
    if (t && !SetRead(t, n, series, &cur)) {
        SetForget(&f);
        *err = 1;
        return NULL;
    }
    for (k = 0; k < sNote; k++) {
        done[k] = false;
        put[k] = (!SameSetting(k, now, was) && !SameSetting(k, now, &cur)) ||
                 (!f.has[k] && (!SameSetting(k, now, &none) || !SameSetting(k, now, was)));
        if (k == sFront && !series)
            put[k] = false;
        any |= put[k];
    }
    i = NewNotes(was, now);
    put[sNote] = i > 0 || (!f.has[sNote] && now->nNotes > 0);
    first = f.ok[sNote] ? now->nNotes - i : 0;
    any |= put[sNote];
    if (!any) {
        SetForget(&f);
        return NULL;
    }
    for (j = 0; j < f.nl; j++)
        if (f.l[j].set == sNote)
            last = j;
    size = f.n + 1 + kNSet * 300L + (now->nNotes + 1) * 32L;
    o = (unsigned char *)malloc(size);
    if (!o) {
        SetForget(&f);
        *err = 1;
        return NULL;
    }
    for (j = 0; j < f.nl; j++) {
        const SetLine *l = &f.l[j];
        k = l->set;
        if (k >= 0 && k != sNote && put[k]) {
            if (!done[k])               /* where its first line was */
                m += PutLine(k, now, o + m);
            done[k] = true;
            continue;
        }
        if (!(put[sNote] && j == last && l->none)) {    /* (a note takes its place) */
            memcpy(o + m, f.t + l->a, l->b - l->a);
            m += l->b - l->a;
            o[m++] = 10;
        }
        if (put[sNote] && j == last)
            for (i = first; i < now->nNotes; i++)
                m += PutNote(now->notes[i], o + m);
    }
    for (k = 0; k < sNote; k++)
        if (put[k] && !done[k])
            m += PutLine(k, now, o + m);
    if (put[sNote] && last < 0)
        for (i = first; i < now->nNotes; i++)
            m += PutNote(now->notes[i], o + m);
    SetForget(&f);
    *out = m;
    return o;
}
