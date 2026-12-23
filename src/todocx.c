/* todocx.c: the other half of docx.c: a Word .docx file made from RTF, the RTF that Nova's own export.c writes. It knows
 * the RTF that is there and skips the rest.
 *
 * The RTF is gone through once for the text and, if there are footnotes,
 * again for those, a few thousand bytes at a time; what is made goes
 * straight into the zip, squeezed as it goes (a novel's document.xml is
 * several megabytes, and a floppy holds 1.4). So a book of any length
 * takes the same memory: about 90K.
 *
 * As docx.c: no Toolbox calls, and no variables outside the block it asks
 * for. */

#include <string.h>
#include "docx.h"

typedef unsigned char uchar;

#define kIn 4096
#define kOut 4096
#define kBuf 32768L             /* what is being squeezed: half of it to look back in */
#define kHash 4096
#define kCap 8192
#define kDeep 24
#define kParts 9

/* where text goes */
enum { dBody, dSkip, dFonts, dTitle, dAuthor, dHeader, dNote };

typedef struct {
    uchar bold, ital, under, strike, super, font, dest;
    short size;                         /* half points */
} Look;

typedef struct {
    short style;                        /* \s1 to \s4 */
    uchar centre, right, keep, page, mult, nTabs;
    signed char outline;
    long before, after, line, left, rightIn, first;
    long tab[4];
    uchar tabRight[4];
} Para;

typedef struct {
    const char *name;
    unsigned long crc, packed, size, at;
} Entry;

typedef struct {
    WordFile *np;
    const char *err;
    /* the RTF */
    uchar in[kIn];
    long inAt, inN, inI;
    Look g[kDeep];
    short deep;                         /* groups open; g[deep] is the one we're in */
    Para p;
    Look run;                           /* the run that is open */
    uchar inP, inR, inT, mute, notes;   /* notes: going through for the footnotes */
    uchar star, courier[4], deff;
    uchar titlePage, header, restart, wasHeader;
    uchar brk;                          /* a \page between paragraphs: for the next to begin with */
    short skip;                         /* the letters after a \u that stand in for it */
    unsigned long high;                 /* the first half of a letter past 65535 */
    long nNotes;
    Para kept;                          /* the paragraph a footnote is in */
    uchar keptP, keptMute;
    short groupAt;                      /* the group a footnote or a header began */
    long paperW, paperH, mL, mR, mT, mB;
    /* small texts kept: the title, the author, the running head */
    char *cap;
    long capN, titleN, authorN, headN;
    char title[2048], author[1024], head[kCap];
    /* the zip */
    uchar out[kOut];
    long outN, outAt;
    Entry e[kParts];
    short nE;
    unsigned long crcs[256];
    /* squeezing: deflate, with its fixed codes */
    uchar *buf;
    long bufN, pos, summed;             /* summed: how much of it the crc has */
    short *heads;
    unsigned long bits;
    short nBits;
    unsigned short code[288];
    uchar lens[288];
    uchar lenSym[259];
} T;

/* ---------------------------------------------------------------- out */

static void Flush(T *t)
{
    if (t->outN > 0 && !t->err && t->np->write(t->np, t->outAt, t->out, t->outN) != t->outN)
        t->err = "The Word file couldn't be written. The disk may be full.";
    t->outAt += t->outN;
    t->outN = 0;
}

static void Raw(T *t, uchar b)
{
    if (t->outN == kOut)
        Flush(t);
    t->out[t->outN++] = b;
}

static void R2(T *t, unsigned long v)
{
    Raw(t, (uchar)v);
    Raw(t, (uchar)(v >> 8));
}

static void R4(T *t, unsigned long v)
{
    R2(t, v & 0xFFFF);
    R2(t, v >> 16);
}

/* ---- deflate */

static void Bits(T *t, unsigned long v, short n)
{
    t->bits |= v << t->nBits;
    t->nBits += n;
    while (t->nBits >= 8) {
        Raw(t, (uchar)t->bits);
        t->bits >>= 8;
        t->nBits -= 8;
    }
}

static unsigned short Turned(unsigned short v, short n)
{
    unsigned short r = 0;
    while (n-- > 0) {
        r = (unsigned short)(r << 1 | (v & 1));
        v >>= 1;
    }
    return r;
}

static const unsigned short lenBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uchar lenMore[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };

static void Tables(T *t)
{
    long i, k;
    for (i = 0; i < 288; i++) {
        short n = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        long c = i < 144 ? 0x30 + i : i < 256 ? 0x190 + i - 144 : i < 280 ? i - 256 : 0xC0 + i - 280;
        t->lens[i] = (uchar)n;
        t->code[i] = Turned((unsigned short)c, n);
    }
    for (i = 3, k = 0; i <= 258; i++) {
        while (k < 28 && i >= lenBase[k + 1])
            k++;
        t->lenSym[i] = (uchar)k;
    }
    for (i = 0; i < 256; i++) {
        unsigned long v = (unsigned long)i;
        for (k = 0; k < 8; k++)
            v = v & 1 ? 0xEDB88320UL ^ (v >> 1) : v >> 1;
        t->crcs[i] = v;
    }
}

static void Match(T *t, long len, long dist)
{
    short k = t->lenSym[len], d, more;
    long base;
    Bits(t, t->code[257 + k], t->lens[257 + k]);
    if (lenMore[k])
        Bits(t, (unsigned long)(len - lenBase[k]), lenMore[k]);
    /* distances: 1, 2, 3, 4, then two codes to each doubling */
    if (dist <= 4) {
        d = (short)(dist - 1);
        more = 0;
        base = dist;
    } else {
        for (more = 1; dist > (4L << more); more++)
            ;
        d = (short)(2 * more + 2);
        base = (2L << more) + 1;
        if (dist >= base + (1L << more)) {
            d++;
            base += 1L << more;
        }
    }
    Bits(t, Turned((unsigned short)d, 5), 5);
    if (more)
        Bits(t, (unsigned long)(dist - base), more);
}

/* What is in buf, squeezed: all of it, or all but the end of it, which a
   match might run past. */
static void Squeeze(T *t, int last)
{
    uchar *b = t->buf;
    long end = last ? t->bufN : t->bufN - 258, i = t->pos;
    unsigned long bits;
    short nb;
    {                                   /* what has come since: into the crc */
        unsigned long v = t->e[t->nE].crc;
        const unsigned long *tab = t->crcs;
        const uchar *p = b + t->summed, *q = b + t->bufN;
        while (p < q)
            v = tab[(uchar)v ^ *p++] ^ (v >> 8);
        t->e[t->nE].crc = v;
        t->summed = t->bufN;
    }
    while (i < end) {
        long len = 0, at = -1;
        if (i + 3 <= t->bufN) {
            short h = (short)(((b[i] << 7) ^ (b[i + 1] << 3) ^ b[i + 2] ^ (b[i + 2] << 6)) & (kHash - 1));
            at = t->heads[h];
            t->heads[h] = (short)i;
            if (at >= 0 && b[at] == b[i] && b[at + 1] == b[i + 1] && b[at + 2] == b[i + 2]) {
                const uchar *p = b + at + 3, *q = b + i + 3, *e = b + t->bufN;
                if (e > b + i + 258)
                    e = b + i + 258;
                while (q < e && *p == *q)
                    p++, q++;
                len = q - (b + i);
            }
        }
        if (len >= 3) {
            Match(t, len, i - at);
            i += len;
        } else {
            /* a letter as it is: Bits, without the call */
            short c = b[i++];
            bits = t->bits | (unsigned long)t->code[c] << t->nBits;
            nb = (short)(t->nBits + t->lens[c]);
            do {                        /* (8 or 9 bits: at least one byte) */
                if (t->outN == kOut)
                    Flush(t);
                t->out[t->outN++] = (uchar)bits;
                bits >>= 8;
                nb -= 8;
            } while (nb >= 8);
            t->bits = bits;
            t->nBits = nb;
        }
    }
    t->pos = i;
    if (!last) {
        long cut = i - kBuf / 2, k;
        if (cut <= 0)
            return;
        memmove(b, b + cut, t->bufN - cut);
        t->bufN -= cut;
        t->pos -= cut;
        t->summed -= cut;
        for (k = 0; k < kHash; k++)
            t->heads[k] = (short)(t->heads[k] >= cut ? t->heads[k] - cut : -1);
    }
}

/* ---- the zip's files */

static void Begin(T *t, const char *name)
{
    Entry *e = &t->e[t->nE];
    const char *s;
    long k;
    e->name = name;
    e->at = t->outAt + t->outN;
    e->crc = 0xFFFFFFFFUL;
    e->size = 0;
    R4(t, 0x04034B50UL);
    R2(t, 20);
    R2(t, 0);
    R2(t, 8);                           /* deflated */
    R2(t, 0);
    R2(t, 0x21);                        /* 1 January 1980, as Word itself has it */
    R4(t, 0);                           /* (these three: End) */
    R4(t, 0);
    R4(t, 0);
    R2(t, strlen(name));
    R2(t, 0);
    for (s = name; *s; s++)
        Raw(t, (uchar)*s);
    t->bufN = t->pos = t->summed = 0;
    for (k = 0; k < kHash; k++)
        t->heads[k] = -1;
    t->bits = 0;
    t->nBits = 0;
    Bits(t, 3, 3);                      /* one block, the last, with the fixed codes */
}

static void End(T *t)
{
    Entry *e = &t->e[t->nE];
    uchar h[12];
    unsigned long v[3];
    short i;
    Squeeze(t, 1);
    t->nE++;
    Bits(t, t->code[256], t->lens[256]);
    if (t->nBits > 0)
        Bits(t, 0, (short)(8 - t->nBits));
    e->crc ^= 0xFFFFFFFFUL;
    e->packed = t->outAt + t->outN - e->at - 30 - strlen(e->name);
    v[0] = e->crc;
    v[1] = e->packed;
    v[2] = e->size;
    for (i = 0; i < 12; i++)
        h[i] = (uchar)(v[i / 4] >> 8 * (i % 4));
    Flush(t);
    if (!t->err && t->np->write(t->np, (long)e->at + 14, h, 12) != 12)
        t->err = "The Word file couldn't be written.";
}

static void Finish(T *t)
{
    unsigned long at = t->outAt + t->outN, size;
    const char *s;
    short i;
    for (i = 0; i < t->nE; i++) {
        Entry *e = &t->e[i];
        R4(t, 0x02014B50UL);
        R2(t, 20);
        R2(t, 20);
        R2(t, 0);
        R2(t, 8);
        R2(t, 0);
        R2(t, 0x21);
        R4(t, e->crc);
        R4(t, e->packed);
        R4(t, e->size);
        R2(t, strlen(e->name));
        R2(t, 0);
        R2(t, 0);
        R2(t, 0);
        R2(t, 0);
        R4(t, 0);
        R4(t, e->at);
        for (s = e->name; *s; s++)
            Raw(t, (uchar)*s);
    }
    size = t->outAt + t->outN - at;
    R4(t, 0x06054B50UL);
    R2(t, 0);
    R2(t, 0);
    R2(t, t->nE);
    R2(t, t->nE);
    R4(t, size);
    R4(t, at);
    R2(t, 0);
    Flush(t);
}

/* one byte of XML: to the file, or into the title or the running head */
static void Put(T *t, uchar b)
{
    if (t->mute)
        return;
    if (t->cap) {
        long max = t->cap == t->title ? sizeof t->title : t->cap == t->author ? sizeof t->author : kCap;
        if (t->capN < max)
            t->cap[t->capN] = (char)b;
        t->capN++;
        if (t->capN > max)
            t->err = "The title is too long for a Word file.";
        return;
    }
    t->e[t->nE].size++;
    t->buf[t->bufN++] = b;
    if (t->bufN == kBuf)
        Squeeze(t, 0);
}

/* n of them */
static void PutN(T *t, const uchar *s, long n)
{
    if (t->mute)
        return;
    if (t->cap) {
        while (n-- > 0)
            Put(t, *s++);
        return;
    }
    t->e[t->nE].size += (unsigned long)n;
    while (n > 0) {
        long m = kBuf - t->bufN;
        if (m > n)
            m = n;
        memcpy(t->buf + t->bufN, s, m);
        t->bufN += m;
        s += m;
        n -= m;
        if (t->bufN == kBuf)
            Squeeze(t, 0);
    }
}

static void S(T *t, const char *s)
{
    if (!t->mute)
        PutN(t, (const uchar *)s, (long)strlen(s));
}

static void Num(T *t, long v)
{
    char c[14];
    short k = 0;
    if (v < 0) {
        Put(t, '-');
        v = -v;
    }
    do {
        c[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (k)
        Put(t, (uchar)c[--k]);
}

/* name="v" */
static void At(T *t, const char *name, long v)
{
    S(t, " w:");
    S(t, name);
    S(t, "=\"");
    Num(t, v);
    S(t, "\"");
}

static void Uni(T *t, unsigned long u)
{
    if (u == '&')
        S(t, "&amp;");
    else if (u == '<')
        S(t, "&lt;");
    else if (u == '>')
        S(t, "&gt;");
    else if (u < 0x80)
        Put(t, (uchar)u);
    else {
        if (u < 0x800)
            Put(t, (uchar)(0xC0 | u >> 6));
        else {
            if (u < 0x10000)
                Put(t, (uchar)(0xE0 | u >> 12));
            else {
                Put(t, (uchar)(0xF0 | u >> 18));
                Put(t, (uchar)(0x80 | (u >> 12 & 0x3F)));
            }
            Put(t, (uchar)(0x80 | (u >> 6 & 0x3F)));
        }
        Put(t, (uchar)(0x80 | (u & 0x3F)));
    }
}

/* ---------------------------------------------------------------- the text */

/* Word wants what a paragraph has in this order */
static void OpenPara(T *t, int section)
{
    Para *p = &t->p;
    short i;
    int note = t->g[t->deep].dest == dNote;
    long before = p->before;
    int page = p->page;
    if (t->inP)
        return;
    t->inP = 1;
    if (t->brk && !note) {
        page = 1;
        t->brk = 0;
    }
    /* Word 2013 and later leave out the space above a paragraph that begins
       a page: a chapter's drop is an empty line of that height instead */
    if (page && before > 720 && !section) {
        S(t, "<w:p><w:pPr><w:pageBreakBefore/><w:spacing");
        At(t, "line", before);
        S(t, " w:lineRule=\"exact\"/></w:pPr></w:p>");
        page = 0;
        before = 0;
    }
    S(t, "<w:p><w:pPr>");
    if (p->style >= 1 && p->style <= 3) {
        S(t, "<w:pStyle w:val=\"Heading");
        Num(t, p->style);
        S(t, "\"/>");
    } else if (p->style == 4)
        S(t, "<w:pStyle w:val=\"Title\"/>");
    else if (note)
        S(t, "<w:pStyle w:val=\"FootnoteText\"/>");
    if (p->keep)
        S(t, "<w:keepNext/>");
    if (page)
        S(t, "<w:pageBreakBefore/>");
    if (p->nTabs) {
        S(t, "<w:tabs>");
        for (i = 0; i < p->nTabs; i++) {
            S(t, p->tabRight[i] ? "<w:tab w:val=\"right\"" : "<w:tab w:val=\"left\"");
            At(t, "pos", p->tab[i]);
            S(t, "/>");
        }
        S(t, "</w:tabs>");
    }
    if (before || p->after || p->line) {
        S(t, "<w:spacing");
        if (before)
            At(t, "before", before);
        if (p->after)
            At(t, "after", p->after);
        if (p->line) {
            At(t, "line", p->line < 0 ? -p->line : p->line);
            S(t, p->mult ? " w:lineRule=\"auto\"" : p->line < 0 ? " w:lineRule=\"exact\"" : " w:lineRule=\"atLeast\"");
        }
        S(t, "/>");
    }
    if (p->left || p->rightIn || p->first) {
        S(t, "<w:ind");
        if (p->left)
            At(t, "left", p->left);
        if (p->rightIn)
            At(t, "right", p->rightIn);
        if (p->first > 0)
            At(t, "firstLine", p->first);
        else if (p->first < 0)
            At(t, "hanging", -p->first);
        S(t, "/>");
    }
    if (p->centre || p->right)
        S(t, p->centre ? "<w:jc w:val=\"center\"/>" : "<w:jc w:val=\"right\"/>");
    if (p->outline >= 0) {
        S(t, "<w:outlineLvl");
        At(t, "val", p->outline);
        S(t, "/>");
    }
    if (!section)
        S(t, "</w:pPr>");
}

static void CloseRun(T *t)
{
    if (t->inT)
        S(t, "</w:t>");
    if (t->inR)
        S(t, "</w:r>");
    t->inT = t->inR = 0;
}

static void ClosePara(T *t)
{
    OpenPara(t, 0);
    CloseRun(t);
    S(t, "</w:p>");
    t->inP = 0;
}

static void OpenRun(T *t)
{
    Look *g = &t->g[t->deep];
    if (t->inR && memcmp(g, &t->run, sizeof(Look)) == 0)
        return;
    OpenPara(t, 0);
    CloseRun(t);
    t->run = *g;
    t->inR = 1;
    S(t, "<w:r>");
    if (g->bold || g->ital || g->strike || g->under || g->super || g->size != 24 || g->font != t->deff) {
        S(t, "<w:rPr>");
        if (g->font != t->deff)
            S(t, t->courier[g->font & 3]
                 ? "<w:rFonts w:ascii=\"Courier New\" w:hAnsi=\"Courier New\" w:cs=\"Courier New\"/>"
                 : "<w:rFonts w:ascii=\"Times New Roman\" w:hAnsi=\"Times New Roman\" w:cs=\"Times New Roman\"/>");
        if (g->bold)
            S(t, "<w:b/>");
        if (g->ital)
            S(t, "<w:i/>");
        if (g->strike)
            S(t, "<w:strike/>");
        if (g->size != 24) {
            S(t, "<w:sz");
            At(t, "val", g->size);
            S(t, "/>");
        }
        if (g->under)
            S(t, "<w:u w:val=\"single\"/>");
        if (g->super)
            S(t, "<w:vertAlign w:val=\"superscript\"/>");
        S(t, "</w:rPr>");
    }
}

/* something that isn't a letter, in the run */
static void InRun(T *t, const char *s)
{
    short d = t->g[t->deep].dest;
    if (d != dBody && d != dHeader && d != dNote)
        return;
    OpenRun(t);
    if (t->inT)
        S(t, "</w:t>");
    t->inT = 0;
    S(t, s);
}

static void Char(T *t, unsigned long u)
{
    short d = t->g[t->deep].dest;
    if (t->skip > 0) {
        t->skip--;
        return;
    }
    if (d == dSkip || d == dFonts)
        return;
    if (u >= 0xD800 && u < 0xDC00) {
        t->high = u;
        return;
    }
    if (u >= 0xDC00 && u < 0xE000) {
        if (!t->high)
            return;
        u = 0x10000 + ((t->high - 0xD800) << 10) + (u - 0xDC00);
        t->high = 0;
    }
    if (d == dTitle || d == dAuthor) {
        if (u >= ' ')
            Uni(t, u);
        return;
    }
    if (u == '\t') {
        InRun(t, "<w:tab/>");
        return;
    }
    if (u < ' ' || u == 0xFFFE || u == 0xFFFF)
        return;                         /* no letter, and XML can't have it */
    OpenRun(t);
    if (!t->inT) {
        S(t, "<w:t xml:space=\"preserve\">");
        t->inT = 1;
    }
    Uni(t, u);
}

static void Section(T *t)
{
    S(t, "<w:sectPr>");
    if (t->header)
        S(t, "<w:headerReference w:type=\"default\" r:id=\"rId4\"/>");
    S(t, "<w:type w:val=\"nextPage\"/><w:pgSz");
    At(t, "w", t->paperW);
    At(t, "h", t->paperH);
    S(t, "/><w:pgMar");
    At(t, "top", t->mT);
    At(t, "right", t->mR);
    At(t, "bottom", t->mB);
    At(t, "left", t->mL);
    S(t, " w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/>");
    if (t->restart)
        S(t, "<w:pgNumType w:start=\"1\"/>");
    if (t->titlePage)
        S(t, "<w:titlePg/>");
    S(t, "</w:sectPr>");
}

/* ---------------------------------------------------------------- the RTF */

static int Next(T *t)
{
    if (t->inI == t->inN) {
        t->inAt += t->inN;
        t->inI = t->inN = 0;
        if (t->inAt < t->np->length) {
            long n = t->np->length - t->inAt;
            t->inN = t->np->read(t->np, t->inAt, t->in, n < kIn ? n : kIn);
        }
        if (t->inN <= 0) {
            if (t->inN < 0)
                t->err = "The book couldn't be read back.";
            t->inN = 0;
            return -1;
        }
    }
    return t->in[t->inI++];
}

/* a header or a footnote begins: the paragraph it is in waits */
static void Aside(T *t, short dest)
{
    t->g[t->deep].dest = (uchar)dest;
    t->groupAt = t->deep;
    t->kept = t->p;
    t->keptMute = t->mute;
    CloseRun(t);
    t->keptP = t->inP;
    t->inP = 0;
    memset(&t->p, 0, sizeof(Para));
    t->p.outline = -1;
}

static void Out(T *t, short dest)
{
    if (t->groupAt != t->deep || (dest != dNote && dest != dHeader))
        return;
    t->groupAt = -1;
    if (dest == dHeader) {
        if (t->inP)
            ClosePara(t);
        if (!t->notes && t->cap) {
            t->headN = t->capN;
            t->cap = NULL;
        }
    } else {
        if (t->inP)
            ClosePara(t);
        if (t->notes)
            S(t, "</w:footnote>");
    }
    t->mute = t->keptMute;
    t->p = t->kept;
    t->inP = t->keptP;
    t->inR = t->inT = 0;
}

static int Is(const char *a, const char *b)
{
    return strcmp(a, b) == 0;
}

static void Word(T *t, const char *w, long v, int has)
{
    Look *g = &t->g[t->deep];
    Para *p = &t->p;
    int on = !has || v != 0;

    if (g->dest == dSkip)
        return;
    if (g->dest == dFonts) {            /* {\f1\fmodern\fcharset77 Courier;} */
        if (Is(w, "f"))
            g->font = (uchar)(v & 3);
        else if (Is(w, "fmodern"))
            t->courier[g->font] = 1;
        return;
    }
    switch (w[0]) {
    case 'b':
        if (!w[1])
            g->bold = (uchar)on;
        break;
    case 'i':
        if (!w[1])
            g->ital = (uchar)on;
        else if (Is(w, "info"))
            ;
        break;
    case 'u':
        if (!w[1]) {
            t->skip = 0;
            Char(t, (unsigned long)(v < 0 ? v + 65536 : v));
            t->skip = 1;
        } else if (Is(w, "ul"))
            g->under = (uchar)on;
        else if (Is(w, "ulnone"))
            g->under = 0;
        break;
    case 'f':
        if (!w[1])
            g->font = (uchar)(v & 3);
        else if (Is(w, "fs"))
            g->size = (short)v;
        else if (Is(w, "fi"))
            p->first = v;
        else if (Is(w, "fonttbl"))
            g->dest = dFonts;
        else if (Is(w, "footnote")) {
            t->nNotes++;
            if (!t->notes) {
                OpenPara(t, 0);
                CloseRun(t);
                S(t, "<w:r><w:rPr><w:rStyle w:val=\"FootnoteReference\"/></w:rPr><w:footnoteReference");
                At(t, "id", t->nNotes);
                S(t, "/></w:r>");
            }
            Aside(t, dNote);
            t->mute = !t->notes;
            S(t, "<w:footnote");
            At(t, "id", t->nNotes);
            S(t, ">");
        }
        break;
    case 'p':
        if (Is(w, "par")) {
            if (g->dest == dBody || g->dest == dHeader || g->dest == dNote)
                ClosePara(t);
        } else if (Is(w, "pard")) {
            memset(p, 0, sizeof(Para));
            p->outline = -1;
        } else if (Is(w, "plain")) {
            uchar dest = g->dest;
            memset(g, 0, sizeof(Look));
            g->dest = dest;
            g->font = t->deff;
            g->size = 24;
        } else if (Is(w, "page")) {
            if (t->inP)
                InRun(t, "<w:br w:type=\"page\"/>");
            else if (g->dest == dBody) {
                if (t->brk)             /* two: an empty page */
                    ClosePara(t);
                t->brk = 1;
            }
        } else if (Is(w, "pagebb"))
            p->page = 1;
        else if (Is(w, "paperw"))
            t->paperW = v;
        else if (Is(w, "paperh"))
            t->paperH = v;
        else if (Is(w, "pgnrestart"))
            t->restart = 1;
        break;
    case 's':
        if (!w[1])
            p->style = (short)v;
        else if (Is(w, "sb"))
            p->before = v;
        else if (Is(w, "sa"))
            p->after = v;
        else if (Is(w, "sl"))
            p->line = v;
        else if (Is(w, "slmult"))
            p->mult = (uchar)on;
        else if (Is(w, "strike"))
            g->strike = (uchar)on;
        else if (Is(w, "super"))
            g->super = (uchar)on;
        else if (Is(w, "stylesheet"))
            g->dest = dSkip;
        else if (Is(w, "sect")) {       /* a Word section ends with a paragraph */
            Para was = *p;
            if (t->inP)
                ClosePara(t);
            memset(p, 0, sizeof(Para));
            p->outline = -1;
            OpenPara(t, 1);
            Section(t);
            S(t, "</w:pPr></w:p>");
            t->inP = 0;
            *p = was;
        } else if (Is(w, "sectd"))
            t->titlePage = t->header = t->restart = 0;
        break;
    case 'l':
        if (Is(w, "li"))
            p->left = v;
        else if (Is(w, "line"))
            InRun(t, "<w:br/>");
        break;
    case 'r':
        if (Is(w, "ri"))
            p->rightIn = v;
        break;
    case 'q':
        p->centre = w[1] == 'c';
        p->right = w[1] == 'r';
        break;
    case 'k':
        if (Is(w, "keepn"))
            p->keep = 1;
        break;
    case 'o':
        if (Is(w, "outlinelevel"))
            p->outline = (signed char)v;
        break;
    case 't':
        if (Is(w, "tab"))
            InRun(t, "<w:tab/>");
        else if (Is(w, "tx") && p->nTabs < 4)
            p->tab[p->nTabs++] = v;
        else if (Is(w, "tqr") && p->nTabs < 4)
            p->tabRight[p->nTabs] = 1;
        else if (Is(w, "titlepg"))
            t->titlePage = 1;
        else if (Is(w, "title")) {
            g->dest = t->notes ? dSkip : dTitle;
            t->cap = t->title;
            t->capN = 0;
            if (t->notes)
                t->cap = NULL;
        }
        break;
    case 'a':
        if (Is(w, "author")) {
            g->dest = t->notes ? dSkip : dAuthor;
            t->cap = t->notes ? NULL : t->author;
            t->capN = 0;
        }
        break;
    case 'h':
        if (Is(w, "header")) {
            t->header = 1;
            if (t->notes || t->wasHeader) {     /* (every section's is the same) */
                g->dest = dSkip;
                break;
            }
            t->wasHeader = 1;
            Aside(t, dHeader);
            t->cap = t->head;
            t->capN = 0;
        } else if (Is(w, "headerf"))
            g->dest = dSkip;            /* none on the first page */
        break;
    case 'm':
        if (Is(w, "margl"))
            t->mL = v;
        else if (Is(w, "margr"))
            t->mR = v;
        else if (Is(w, "margt"))
            t->mT = v;
        else if (Is(w, "margb"))
            t->mB = v;
        break;
    case 'd':
        if (Is(w, "deff"))
            t->deff = g->font = (uchar)(v & 3);
        break;
    case 'c':
        if (Is(w, "chftn") && g->dest == dNote) {
            CloseRun(t);
            OpenPara(t, 0);
            S(t, "<w:r><w:rPr><w:rStyle w:val=\"FootnoteReference\"/></w:rPr><w:footnoteRef/></w:r>");
        } else if (Is(w, "chpgn") && g->dest == dHeader) {
            OpenPara(t, 0);
            CloseRun(t);
            S(t, "<w:fldSimple w:instr=\" PAGE \">");
            OpenRun(t);
            S(t, "<w:t>1</w:t>");
            CloseRun(t);
            S(t, "</w:fldSimple>");
        }
        break;
    }
}

/* Plain letters, all that are read and lie together, into the run that is
   open: most of a book. How many. */
static long Plain(T *t)
{
    static uchar odd[256];              /* a letter for Char, one at a time */
    const uchar *p = t->in + t->inI, *q = t->in + t->inN, *s = p;
    short d = t->g[t->deep].dest;
    if (!t->inT || t->skip > 0 || t->cap || (d != dBody && d != dNote) ||
        memcmp(&t->g[t->deep], &t->run, sizeof(Look)) != 0)
        return 0;
    if (!odd[0]) {
        short i;
        for (i = 0; i < 256; i++)
            odd[i] = i < ' ' || i >= 0x7F || i == '\\' || i == '{' || i == '}' || i == '&' ||
                     i == '<' || i == '>';
    }
    while (p < q && !odd[*p])
        p++;
    if (p > s)
        PutN(t, s, p - s);
    t->inI += p - s;
    return p - s;
}

static void Go(T *t)
{
    int c, back = -1;
    t->inAt = t->inN = t->inI = 0;
    t->deep = 0;
    memset(t->g, 0, sizeof t->g);
    t->g[0].size = 24;
    memset(&t->p, 0, sizeof(Para));
    t->p.outline = -1;
    t->inP = t->inR = t->inT = t->brk = 0;
    t->skip = 0;
    t->high = 0;
    t->nNotes = 0;
    t->groupAt = -1;
    t->cap = NULL;

    while (!t->err) {
        c = back >= 0 ? back : Next(t);
        back = -1;
        if (c < 0)
            break;
        if (c == '{') {
            if (t->deep + 1 == kDeep) {
                t->err = "The book couldn't be made into a Word file.";
                break;
            }
            t->g[t->deep + 1] = t->g[t->deep];
            t->deep++;
        } else if (c == '}') {
            short d = t->g[t->deep].dest;
            if (t->deep == 0)
                break;
            Out(t, d);
            t->deep--;
            if (d == dTitle && t->cap == t->title)
                t->titleN = t->capN, t->cap = NULL;
            else if (d == dAuthor && t->cap == t->author)
                t->authorN = t->capN, t->cap = NULL;
        } else if (c == '\\') {
            char w[24];
            short n = 0;
            long v = 0;
            int has = 0, minus = 0;
            c = Next(t);
            if (c == '\'') {            /* a Mac letter, after its \u: skipped */
                Next(t);
                Next(t);
                if (t->skip > 0)
                    t->skip--;
                else
                    Char(t, '?');
                continue;
            }
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
                if (c == '\\' || c == '{' || c == '}')
                    Char(t, (unsigned long)c);
                else if (c == '~')
                    Char(t, 0xA0);
                else if (c == '*')
                    t->g[t->deep].dest = dSkip;
                continue;
            }
            for (; (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); c = Next(t))
                if (n < 23)
                    w[n++] = (char)c;
            w[n] = 0;
            if (c == '-') {
                minus = 1;
                c = Next(t);
            }
            for (; c >= '0' && c <= '9'; c = Next(t)) {
                has = 1;
                if (v < 100000000)
                    v = v * 10 + c - '0';
            }
            if (c != ' ')
                back = c;               /* (-1: the end; Next says so again) */
            Word(t, w, minus ? -v : v, has);
        } else if (c != '\n' && c != '\r') {
            Char(t, (unsigned long)c);
            Plain(t);
        }
    }
}

/* ---------------------------------------------------------------- the file */

#define kW "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\""
#define kR "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\""
#define kXml "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
#define kOffice "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
#define kPack "http://schemas.openxmlformats.org/package/2006/"
#define kType "application/vnd.openxmlformats-officedocument.wordprocessingml."

static void Kept(T *t, const char *s, long n)
{
    PutN(t, (const uchar *)s, n);
}

static void Heading(T *t, const char *id, const char *name, const char *look, short level)
{
    S(t, "<w:style w:type=\"paragraph\" w:styleId=\"");
    S(t, id);
    S(t, "\"><w:name w:val=\"");
    S(t, name);
    S(t, "\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:jc w:val=\"center\"/>");
    if (level >= 0) {
        S(t, "<w:outlineLvl");
        At(t, "val", level);
        S(t, "/>");
    }
    S(t, "</w:pPr><w:rPr>");
    S(t, look);
    S(t, "</w:rPr></w:style>");
}

static void Make(T *t)
{
    Begin(t, "[Content_Types].xml");
    S(t, kXml "<Types xmlns=\"" kPack "content-types\">"
         "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
         "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
         "<Override PartName=\"/word/document.xml\" ContentType=\"" kType "document.main+xml\"/>"
         "<Override PartName=\"/word/styles.xml\" ContentType=\"" kType "styles+xml\"/>"
         "<Override PartName=\"/word/settings.xml\" ContentType=\"" kType "settings+xml\"/>"
         "<Override PartName=\"/word/footnotes.xml\" ContentType=\"" kType "footnotes+xml\"/>"
         "<Override PartName=\"/word/header1.xml\" ContentType=\"" kType "header+xml\"/>"
         "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
         "</Types>");
    End(t);
    Begin(t, "_rels/.rels");
    S(t, kXml "<Relationships xmlns=\"" kPack "relationships\">"
         "<Relationship Id=\"rId1\" Type=\"" kOffice "officeDocument\" Target=\"word/document.xml\"/>"
         "<Relationship Id=\"rId2\" Type=\"" kPack "relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
         "</Relationships>");
    End(t);

    Begin(t, "word/document.xml");
    S(t, kXml "<w:document " kW " " kR "><w:body>");
    Go(t);
    if (t->inP || t->brk)
        ClosePara(t);
    Section(t);
    S(t, "</w:body></w:document>");
    End(t);

    Begin(t, "word/footnotes.xml");
    S(t, kXml "<w:footnotes " kW " " kR ">"
         "<w:footnote w:type=\"separator\" w:id=\"-1\"><w:p><w:r><w:separator/></w:r></w:p></w:footnote>"
         "<w:footnote w:type=\"continuationSeparator\" w:id=\"0\"><w:p><w:r><w:continuationSeparator/></w:r></w:p></w:footnote>");
    if (t->nNotes > 0 && !t->err) {
        t->notes = t->mute = 1;
        Go(t);
        t->mute = 0;
    }
    S(t, "</w:footnotes>");
    End(t);

    Begin(t, "word/header1.xml");
    S(t, kXml "<w:hdr " kW " " kR ">");
    if (t->headN > 0)
        Kept(t, t->head, t->headN);
    else
        S(t, "<w:p/>");
    S(t, "</w:hdr>");
    End(t);

    Begin(t, "word/styles.xml");
    S(t, kXml "<w:styles " kW "><w:docDefaults><w:rPrDefault><w:rPr>");
    S(t, t->courier[t->deff]
         ? "<w:rFonts w:ascii=\"Courier New\" w:eastAsia=\"Courier New\" w:hAnsi=\"Courier New\" w:cs=\"Courier New\"/>"
         : "<w:rFonts w:ascii=\"Times New Roman\" w:eastAsia=\"Times New Roman\" w:hAnsi=\"Times New Roman\" w:cs=\"Times New Roman\"/>");
    S(t, "<w:sz w:val=\"24\"/><w:szCs w:val=\"24\"/></w:rPr></w:rPrDefault><w:pPrDefault/></w:docDefaults>"
         "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>"
         "<w:style w:type=\"character\" w:default=\"1\" w:styleId=\"DefaultParagraphFont\"><w:name w:val=\"Default Paragraph Font\"/><w:semiHidden/></w:style>");
    Heading(t, "Heading1", "heading 1", "<w:b/><w:sz w:val=\"32\"/>", 0);
    Heading(t, "Heading2", "heading 2", "<w:b/><w:sz w:val=\"28\"/>", 1);
    Heading(t, "Heading3", "heading 3", "<w:i/>", 2);
    Heading(t, "Title", "Title", "<w:b/><w:sz w:val=\"40\"/>", -1);
    S(t, "<w:style w:type=\"paragraph\" w:styleId=\"FootnoteText\"><w:name w:val=\"footnote text\"/><w:basedOn w:val=\"Normal\"/>"
         "<w:rPr><w:sz w:val=\"20\"/></w:rPr></w:style>"
         "<w:style w:type=\"character\" w:styleId=\"FootnoteReference\"><w:name w:val=\"footnote reference\"/>"
         "<w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr></w:style></w:styles>");
    End(t);

    Begin(t, "word/settings.xml");
    S(t, kXml "<w:settings " kW "><w:footnotePr><w:footnote w:id=\"-1\"/><w:footnote w:id=\"0\"/></w:footnotePr>"
         "<w:compat><w:compatSetting w:name=\"compatibilityMode\" w:uri=\"http://schemas.microsoft.com/office/word\" w:val=\"15\"/>"
         "</w:compat></w:settings>");
    End(t);

    Begin(t, "word/_rels/document.xml.rels");
    S(t, kXml "<Relationships xmlns=\"" kPack "relationships\">"
         "<Relationship Id=\"rId1\" Type=\"" kOffice "styles\" Target=\"styles.xml\"/>"
         "<Relationship Id=\"rId2\" Type=\"" kOffice "settings\" Target=\"settings.xml\"/>"
         "<Relationship Id=\"rId3\" Type=\"" kOffice "footnotes\" Target=\"footnotes.xml\"/>"
         "<Relationship Id=\"rId4\" Type=\"" kOffice "header\" Target=\"header1.xml\"/>"
         "</Relationships>");
    End(t);

    Begin(t, "docProps/core.xml");
    S(t, kXml "<cp:coreProperties xmlns:cp=\"" kPack "metadata/core-properties\" "
         "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>");
    Kept(t, t->title, t->titleN);
    S(t, "</dc:title><dc:creator>");
    Kept(t, t->author, t->authorN);
    S(t, "</dc:creator></cp:coreProperties>");
    End(t);
    Finish(t);
}

/* np's file, RTF, written as .docx: 1, or 0 with np->why */
long MakeDocx(WordFile *np)
{
    T *t = (T *)np->resize(NULL, sizeof(T));
    const char *err = "There isn't enough memory to make the Word file.";
    if (t) {
        memset(t, 0, sizeof(T));
        t->np = np;
        t->paperW = 12240;
        t->paperH = 15840;
        t->mL = t->mR = t->mT = t->mB = 1440;
        t->buf = (uchar *)np->resize(NULL, kBuf);
        t->heads = (short *)np->resize(NULL, kHash * sizeof(short));
        if (t->buf && t->heads) {
            Tables(t);
            Make(t);
            err = t->err;
        }
        if (t->heads)
            np->resize(t->heads, 0);
        if (t->buf)
            np->resize(t->buf, 0);
        np->resize(t, 0);
    }
    if (err)
        strcpy(np->why, err);
    return !err;
}
