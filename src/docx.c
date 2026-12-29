/* docx.c: Word's .docx files, read into RTF (todocx.c makes them; docx.h
 * says how both are called).
 *
 * A .docx is a zip file of XML. This finds the parts it needs in the zip
 * (styles, footnotes, endnotes, the document), unpacks each a window at a
 * time straight into a small XML reader (a novel's document.xml is several
 * megabytes; it is never in memory whole), and writes RTF. Nova's RTF
 * reader and chapter rules (import.c) do the rest, so a .docx and the same
 * book saved as RTF come in alike.
 *
 * Kept: paragraphs, headings and Title styles, outline levels, page and
 * section breaks, line breaks, bold, italic, underline and strikethrough
 * (styles' as well as the text's own), footnotes and endnotes. Tracked
 * changes come in as if accepted. Left out: pictures, text boxes,
 * comments, headers and footers, hidden text, and a table of contents.
 *
 * No Toolbox calls and no variables outside the block it asks for. */

#include <string.h>
#include "docx.h"

typedef unsigned char uchar;

#define kWin 32768L
#define kIn 8192
#define kTag 1024
#define kFast 9

typedef struct {
    short count[16], symbol[288];
    short fast[1 << kFast];             /* symbol << 4 | length, or 0 */
} Huff;

typedef struct {
    uchar *p;
    long n, cap;
} Buf;

typedef struct {
    long at, packed, size, method;      /* at < 0: not in the file */
} Part;

/* text's styles, and a paragraph's kind */
enum { sB = 1, sI = 2, sU = 4, sS = 8, sHidden = 16 };
enum { kHead = 1, kTitle = 2, kToc = 4, kBreak = 8, kLink = 16 };

typedef struct {
    char id[40], base[40];
    uchar has, val;                     /* styles it sets, and to what */
    uchar kind;
    uchar breakSet;
    signed char outline;                /* -1: doesn't say */
    signed char centre;                 /* the same */
    uchar done;                         /* its base has been added in */
} DStyle;

typedef struct {
    long id, end, at, len;              /* text in d->notes */
} DNote;

enum { inStyles, inNotes, inEnds, inDocument };

typedef struct {
    WordFile *w;
    const char *err;

    /* the unpacker */
    uchar in[kIn];
    long inAt, inLeft, inN, inPos;      /* where in the file, what's left */
    short over;                         /* bytes asked for past the end */
    Huff lit, dist;
    uchar lens[320];
    uchar *win;

    /* the XML reader */
    const char *tag;                    /* the tag being read: in the window, or... */
    long tagN;
    char tagBuf[kTag];                  /* ...here, if it runs over the end of one */
    uchar state, quote;
    char ent[12];
    short entN;
    unsigned long u;
    short uLeft;
    long skip;                          /* depth inside a part left out */

    short part;
    DStyle *styles;
    long nStyles, capStyles;
    long defPara;
    DNote *noteList;
    long nNotes, capNotes;
    Buf out, notes, *o;

    /* the paragraph and the run */
    uchar inP, inPPr, inR, inRPr, inT, inLink, inSect;
    uchar begun, pBreak, drop;
    long pStyle, rStyle;
    long outline;
    short centre;                       /* 1: centred; -1: its style says */
    uchar has, val, cur;                /* the run's own; what's in force */
    uchar noteParas;
    uchar sectCont, sectAfter;
    long sectAt;                        /* the last section's \page, or -1 */
    long paras;
} D;

/* ---- memory ---- */

static void *Grow(D *d, void *p, long n)
{
    void *q = d->w->resize(p, n);
    if (!q && !d->err)
        d->err = "There isn't enough memory to read that Word file.";
    return q;
}

static void Put(D *d, Buf *b, const void *s, long n)
{
    if (d->err)
        return;
    if (b->n + n > b->cap) {
        long c = b->n + n + b->cap / 4 + 4096;
        uchar *q = (uchar *)Grow(d, b->p, c);
        if (!q)
            return;
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
}

static void PutS(D *d, const char *s)
{
    Put(d, d->o, s, (long)strlen(s));
}

static void PutNum(D *d, long v)
{
    char t[12];
    short i = 12;
    int neg = v < 0;
    if (neg)
        v = -v;
    do
        t[--i] = (char)('0' + v % 10);
    while ((v /= 10) > 0);
    if (neg)
        t[--i] = '-';
    Put(d, d->o, t + i, 12 - i);
}

/* ---- the zip ---- */

static const char kDamaged[] = "That Word file is damaged, or isn't complete.";

static int ReadAt(D *d, long at, void *to, long n)
{
    if (at < 0 || n < 0 || at > d->w->length - n || d->w->read(d->w, at, to, n) != n) {
        if (!d->err)
            d->err = kDamaged;
        return 0;
    }
    return 1;
}

static long L2(const uchar *p)
{
    return p[0] | (long)p[1] << 8;
}

static long L4(const uchar *p)
{
    unsigned long v = L2(p) | (unsigned long)L2(p + 2) << 16;
    return v > 0x7FFFFFFF ? -1 : (long)v;
}

/* "word/<stem>.xml", or with a number ("word/document2.xml") */
static int IsPart(const uchar *name, long n, const char *stem)
{
    long k = (long)strlen(stem);
    if (n < 5 + k + 4 || memcmp(name, "word/", 5) || memcmp(name + 5, stem, k) ||
        memcmp(name + n - 4, ".xml", 4))
        return 0;
    for (k += 5; k < n - 4; k++)
        if (name[k] < '0' || name[k] > '9')
            return 0;
    return 1;
}

/* where the four parts are, from the zip's directory at its end */
static void FindParts(D *d, Part *parts)
{
    static const char stems[4][12] = { "styles", "footnotes", "endnotes", "document" };
    long len = d->w->length, at, n, i, k, count, dir = -1;
    uchar h[46], name[64];

    if (len < 22 || !ReadAt(d, 0, h, 4)) {
        d->err = kDamaged;
        return;
    }
    if (h[0] == 0xD0 && h[1] == 0xCF && h[2] == 0x11 && h[3] == 0xE0) {
        d->err = "That's an older Word file, or one with a password. "
                 "Open it in Word or another application and save it as RTF, or without the password.";
        return;
    }
    if (h[0] != 'P' || h[1] != 'K') {
        d->err = "That isn't a Word .docx file.";
        return;
    }
    /* the directory's own record, before a comment of up to 64K */
    for (at = len; at > 0 && dir < 0 && len - at < 66000; ) {
        long from = at > kIn - 22 ? at - (kIn - 22) : 0;
        n = (len - from < kIn) ? len - from : kIn;
        if (!ReadAt(d, from, d->in, n))
            return;
        for (i = n - 22; i >= 0; i--)
            if (d->in[i] == 'P' && d->in[i + 1] == 'K' && d->in[i + 2] == 5 && d->in[i + 3] == 6) {
                count = L2(d->in + i + 10);
                dir = L4(d->in + i + 16);
                break;
            }
        at = from;
    }
    if (dir < 0) {
        d->err = kDamaged;
        return;
    }
    for (at = dir; count-- > 0; at += 46 + L2(h + 28) + L2(h + 30) + L2(h + 32)) {
        if (!ReadAt(d, at, h, 46))
            return;
        if (L4(h) != 0x02014B50) {
            d->err = kDamaged;
            return;
        }
        n = L2(h + 28);
        if (n > 63)
            continue;
        if (!ReadAt(d, at + 46, name, n))
            return;
        for (k = 0; k < 4; k++)
            if (parts[k].at < 0 && IsPart(name, n, stems[k])) {
                if (h[8] & 1) {
                    d->err = "That Word file has a password. Save it without one first.";
                    return;
                }
                parts[k].method = L2(h + 10);
                parts[k].packed = L4(h + 20);
                parts[k].size = L4(h + 24);
                parts[k].at = L4(h + 42);
                if (parts[k].packed < 0 || parts[k].size < 0 || parts[k].at < 0) {
                    d->err = kDamaged;
                    return;
                }
            }
    }
}

/* ---- unpacking (RFC 1951) ---- */

static void Xml(D *d, const uchar *p, long n);

static short NextByte(D *d)
{
    if (d->inPos == d->inN) {
        long n = d->inLeft < kIn ? d->inLeft : kIn;
        if (n == 0) {                   /* the last code may look past it */
            if (++d->over > 4 && !d->err)
                d->err = kDamaged;
            return 0;
        }
        if (!ReadAt(d, d->inAt, d->in, n))
            return 0;
        d->inAt += n;
        d->inLeft -= n;
        d->inN = n;
        d->inPos = 0;
    }
    return d->in[d->inPos++];
}

/* the codes for n symbols of these lengths; 0 if they can't be */
static int Build(Huff *h, const uchar *len, short n)
{
    short offs[16], i, left = 1;
    unsigned short code = 0, next[16];
    memset(h, 0, sizeof(*h));
    for (i = 0; i < n; i++)
        h->count[len[i]]++;
    for (i = 1; i < 16; i++) {
        left = (short)(left * 2 - h->count[i]);
        if (left < 0)
            return 0;
    }
    if (left > 0 && n - h->count[0] > 1)
        return 0;
    offs[1] = 0;
    for (i = 1; i < 15; i++)
        offs[i + 1] = (short)(offs[i] + h->count[i]);
    h->count[0] = 0;
    for (i = 1; i < 16; i++) {
        code = (unsigned short)((code + h->count[i - 1]) << 1);
        next[i] = code;
    }
    for (i = 0; i < n; i++) {
        short l = len[i];
        if (!l)
            continue;
        h->symbol[offs[l]++] = i;
        if (l <= kFast) {
            unsigned short c = next[l], r = 0, k;
            for (k = 0; k < l; k++)
                r |= ((c >> k) & 1) << (l - 1 - k);
            for (; r < (1 << kFast); r += 1 << l)
                h->fast[r] = (short)(i << 4 | l);
        }
        next[l]++;
    }
    return 1;
}

static const short kLBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uchar kLBits[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const unsigned short kDBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97,
    129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uchar kDBits[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static const uchar kOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

#define NEED(k) while (nb < (k)) { \
        b |= (unsigned long)(d->inPos < d->inN ? d->in[d->inPos++] : NextByte(d)) << nb; nb += 8; }
#define DROP(k) (b >>= (k), nb -= (k))

/* a symbol by h, into sym (-1: no such code) */
#define SYMBOL(h, sym) do { \
        short e_; \
        NEED(15); \
        e_ = (h)->fast[b & ((1 << kFast) - 1)]; \
        if (e_) { \
            sym = e_ >> 4; \
            DROP(e_ & 15); \
        } else { \
            short k_, code_ = 0, first_ = 0, index_ = 0; \
            sym = -1; \
            for (k_ = 1; k_ < 16; k_++) { \
                code_ |= (short)((b >> (k_ - 1)) & 1); \
                if (code_ - (h)->count[k_] < first_) { \
                    sym = (h)->symbol[index_ + (code_ - first_)]; \
                    DROP(k_); \
                    break; \
                } \
                index_ += (h)->count[k_]; \
                first_ = (short)((first_ + (h)->count[k_]) << 1); \
                code_ <<= 1; \
            } \
        } \
    } while (0)

static void Unpack(D *d, Part *pt)
{
    uchar h[30], *win = d->win;
    unsigned long b = 0;
    short nb = 0, last = 0, sym;
    long w = 0, total = 0;              /* the window's filled to w */

    if (!ReadAt(d, pt->at, h, 30))
        return;
    if (L4(h) != 0x04034B50) {
        d->err = kDamaged;
        return;
    }
    d->inAt = pt->at + 30 + L2(h + 26) + L2(h + 28);
    d->inLeft = pt->packed;
    d->inN = d->inPos = 0;
    d->over = 0;
    d->state = 0;
    d->skip = 0;
    d->uLeft = 0;

    if (pt->method == 0) {
        while (d->inLeft > 0 && !d->err) {
            long n = d->inLeft < kIn ? d->inLeft : kIn;
            if (!ReadAt(d, d->inAt, d->in, n))
                return;
            d->inAt += n;
            d->inLeft -= n;
            Xml(d, d->in, n);
        }
        return;
    }
    if (pt->method != 8) {
        d->err = "That Word file is packed in a way Nova doesn't know.";
        return;
    }
    while (!last && !d->err) {
        short type;
        NEED(3);
        last = (short)(b & 1);
        type = (short)((b >> 1) & 3);
        DROP(3);
        if (type == 0) {
            long n, c;
            DROP(nb & 7);
            NEED(16);
            n = (long)(b & 0xFFFF);
            DROP(16);
            NEED(16);
            c = (long)(b & 0xFFFF);
            DROP(16);
            if ((n ^ 0xFFFF) != c)
                goto bad;
            while (n-- > 0 && !d->err) {
                NEED(8);
                win[w++] = (uchar)b;
                DROP(8);
                if (w == kWin) {
                    Xml(d, win, kWin);
                    total += kWin;
                    if (total > pt->size)
                        goto bad;       /* more than it says: not to the end of memory */
                    w = 0;
                }
            }
            continue;
        }
        if (type == 3)
            goto bad;
        if (type == 1) {
            short i;
            for (i = 0; i < 288; i++)
                d->lens[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            Build(&d->lit, d->lens, 288);
            for (i = 0; i < 32; i++)
                d->lens[i] = 5;
            Build(&d->dist, d->lens, 32);
        } else {
            short nl, nd, nc, i;
            NEED(14);
            nl = (short)((b & 31) + 257);
            nd = (short)(((b >> 5) & 31) + 1);
            nc = (short)(((b >> 10) & 15) + 4);
            DROP(14);
            if (nl > 286)
                goto bad;
            memset(d->lens, 0, 19);
            for (i = 0; i < nc; i++) {
                NEED(3);
                d->lens[kOrder[i]] = (uchar)(b & 7);
                DROP(3);
            }
            if (!Build(&d->lit, d->lens, 19))
                goto bad;
            for (i = 0; i < nl + nd && !d->err; ) {
                short rep, v = 0;
                SYMBOL(&d->lit, sym);
                if (sym < 0)
                    goto bad;
                if (sym < 16) {
                    d->lens[i++] = (uchar)sym;
                    continue;
                }
                NEED(7);
                if (sym == 16) {
                    if (i == 0)
                        goto bad;
                    v = d->lens[i - 1];
                    rep = (short)(3 + (b & 3));
                    DROP(2);
                } else if (sym == 17) {
                    rep = (short)(3 + (b & 7));
                    DROP(3);
                } else {
                    rep = (short)(11 + (b & 127));
                    DROP(7);
                }
                if (i + rep > nl + nd)
                    goto bad;
                while (rep-- > 0)
                    d->lens[i++] = (uchar)v;
            }
            if (d->err || d->lens[256] == 0 || !Build(&d->dist, d->lens + nl, nd) ||
                !Build(&d->lit, d->lens, nl))
                goto bad;
        }
        while (!d->err) {
            long n, dist, from;
            SYMBOL(&d->lit, sym);
            if (sym < 256) {
                if (sym < 0)
                    goto bad;
                win[w++] = (uchar)sym;
                if (w == kWin) {
                    Xml(d, win, kWin);
                    total += kWin;
                    if (total > pt->size)
                        goto bad;       /* more than it says: not to the end of memory */
                    w = 0;
                }
                continue;
            }
            if (sym == 256)
                break;
            sym -= 257;
            if (sym > 28)
                goto bad;
            NEED(5);
            n = kLBase[sym] + (long)(b & ((1 << kLBits[sym]) - 1));
            DROP(kLBits[sym]);
            SYMBOL(&d->dist, sym);
            if (sym < 0 || sym > 29)
                goto bad;
            NEED(13);
            dist = kDBase[sym] + (long)(b & ((1L << kDBits[sym]) - 1));
            DROP(kDBits[sym]);
            if (dist > total + w)
                goto bad;
            from = (w - dist) & (kWin - 1);
            if (w + n < kWin && from + n <= kWin) {     /* nearly always */
                uchar *o = win + w, *f = win + from;
                w += n;
                do
                    *o++ = *f++;
                while (--n > 0);
                continue;
            }
            while (n-- > 0) {
                win[w++] = win[from];
                from = (from + 1) & (kWin - 1);
                if (w == kWin) {
                    Xml(d, win, kWin);
                    total += kWin;
                    if (total > pt->size)
                        goto bad;       /* more than it says: not to the end of memory */
                    w = 0;
                }
            }
        }
    }
    Xml(d, win, w);
    total += w;
    if (!d->err && total != pt->size)
        d->err = kDamaged;
    return;
bad:
    if (!d->err)
        d->err = kDamaged;
}

/* ---- the document, as RTF ---- */

/* the styles in force for the run's text */
static uchar RunStyle(D *d)
{
    uchar v = 0;
    long p = d->pStyle >= 0 ? d->pStyle : d->defPara;
    if (p >= 0)
        v = d->styles[p].val;
    /* a character style's bold inside a bold paragraph turns it off */
    if (d->rStyle >= 0) {
        uchar r = d->styles[d->rStyle].val;
        if (d->styles[d->rStyle].kind & kLink)
            r &= ~sU;
        v = (uchar)(((v ^ r) & (sB | sI | sHidden)) | ((v | r) & (sU | sS)));
    }
    v = (uchar)((v & ~d->has) | (d->val & d->has));
    if (d->inLink)
        v &= ~sU;
    return v;
}

/* the paragraph's start, once there's something in it */
static void Begin(D *d)
{
    long s = d->pStyle >= 0 ? d->pStyle : d->defPara;
    if (d->begun)
        return;
    d->begun = 1;
    d->cur = 0;
    if (d->part != inDocument) {        /* a note's paragraphs run on */
        if (d->noteParas)
            PutS(d, "\\par ");
        d->noteParas = 1;
        PutS(d, "\\plain ");
        return;
    }
    d->paras++;
    PutS(d, "\\pard\\plain");
    if (s >= 0 && (d->styles[s].kind & kHead))
        PutS(d, "\\s1");
    else if (s >= 0 && (d->styles[s].kind & kTitle))
        PutS(d, "\\s2");
    if (d->outline >= 0 && d->outline < 9) {
        PutS(d, "\\outlinelevel");
        PutNum(d, d->outline);
    }
    if (d->centre > 0 || (d->centre < 0 && s >= 0 && d->styles[s].centre > 0))
        PutS(d, "\\qc");
    if (d->pBreak)
        PutS(d, "\\pagebb");
    PutS(d, " ");
}

/* ready for a run's text; 0 if it isn't wanted */
static int Ready(D *d)
{
    static const char marks[4][2][10] = {
        { "\\b0 ", "\\b " }, { "\\i0 ", "\\i " }, { "\\ulnone ", "\\ul " }, { "\\strike0 ", "\\strike " } };
    uchar v;
    short k;
    if (!d->inP || d->drop)
        return 0;
    v = RunStyle(d);
    if (v & sHidden)
        return 0;
    Begin(d);
    for (k = 0; k < 4; k++)
        if ((v ^ d->cur) & (1 << k))
            PutS(d, marks[k][(v >> k) & 1]);
    d->cur = v;
    return 1;
}

static void PutUni(D *d, unsigned long u)
{
    if (u == '\\' || u == '{' || u == '}') {
        PutS(d, "\\");
        Put(d, d->o, &(uchar){ (uchar)u }, 1);
    } else if (u == '\t')
        PutS(d, "\\tab ");
    else if (u < 0x20)
        PutS(d, " ");
    else if (u < 0x7F)
        Put(d, d->o, &(uchar){ (uchar)u }, 1);
    else if (u == 0xAD || u == 0x200B || u == 0x2060 || u == 0xFEFF)
        ;                               /* where a word may break: nothing */
    else if (u == 0x2011)
        PutS(d, "\\_");
    else if (u >= 0x10000) {
        u -= 0x10000;
        PutS(d, "\\u");
        PutNum(d, (long)(0xD800 + (u >> 10)) - 65536);
        PutS(d, " \\u");
        PutNum(d, (long)(0xDC00 + (u & 0x3FF)) - 65536);
        PutS(d, " ");
    } else {
        PutS(d, "\\u");
        PutNum(d, u >= 0x8000 ? (long)u - 65536 : (long)u);
        PutS(d, " ");
    }
}

/* ---- tags ---- */

/* the tag's attribute of this name (whatever its prefix), or "" */
static int Attr(D *d, const char *name, char *o, short max)
{
    const char *p = d->tag, *e = d->tag + d->tagN;
    long k = (long)strlen(name);
    o[0] = 0;
    while (p < e && *p > ' ')
        p++;
    while (p < e) {
        const char *n, *ne;
        char q;
        while (p < e && (uchar)*p <= ' ')
            p++;
        n = p;
        while (p < e && *p != '=') {
            if (*p == ':')
                n = p + 1;
            p++;
        }
        ne = p;
        while (ne > n && (uchar)ne[-1] <= ' ')
            ne--;
        while (p < e && *p != '"' && *p != '\'')
            p++;
        if (p >= e)
            return 0;
        q = *p++;
        if (ne - n == k && memcmp(n, name, k) == 0) {
            short m = 0;
            while (p < e && *p != q && m < max - 1)
                o[m++] = *p++;
            o[m] = 0;
            return 1;
        }
        while (p < e && *p != q)
            p++;
        p++;
    }
    return 0;
}

static long Number(const char *s)
{
    long v = 0;
    int neg = *s == '-';
    if (neg)
        s++;
    while (*s >= '0' && *s <= '9' && v < 100000000)
        v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

/* <w:b/> is on; <w:b w:val="0"/> (false, off, none) is off */
static int On(D *d)
{
    char v[12];
    return !Attr(d, "val", v, sizeof(v)) ||
           !(!strcmp(v, "0") || !strcmp(v, "false") || !strcmp(v, "off") || !strcmp(v, "none"));
}

static long FindStyle(D *d, const char *id)
{
    long i;
    if (id[0])
        for (i = 0; i < d->nStyles; i++)
            if (d->styles[i].id[0] == id[0] && !strcmp(d->styles[i].id, id))
                return i;
    return -1;
}

static int Starts(const char *s, const char *with)
{
    return memcmp(s, with, strlen(with)) == 0;
}

static int Contains(const char *s, const char *x)
{
    for (; *s; s++)
        if (strncmp(s, x, strlen(x)) == 0)
            return 1;
    return 0;
}

/* what a style is, by its name (always English in the file) or its id */
static uchar Kind(const char *name)
{
    char s[40];
    short i;
    memset(s, 0, sizeof(s));
    for (i = 0; i < 39 && name[i]; i++)
        s[i] = name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i];
    if (Starts(s, "toc") || Starts(s, "contents"))
        return kToc;
    if (Starts(s, "hyperlink") || Starts(s, "followedhyperlink") || Starts(s, "internet link"))
        return kLink;
    if (Starts(s, "title"))
        return kTitle;
    if (Contains(s, "heading") || Contains(s, "chapter"))
        return kHead;
    return 0;
}

/* style i with all it takes from the styles it's based on */
static void Settle(D *d, long i, short depth)
{
    DStyle *s = &d->styles[i];
    long b;
    if (s->done)
        return;
    s->done = 1;                        /* (so a ring of them ends) */
    b = FindStyle(d, s->base);
    if (b < 0 || depth > 20)
        return;
    Settle(d, b, (short)(depth + 1));
    {
        DStyle *p = &d->styles[b];
        s->val = (uchar)((s->val & s->has) | (p->val & ~s->has));
        if (s->outline < 0)
            s->outline = p->outline;
        if (s->centre < 0)
            s->centre = p->centre;
        if (!s->breakSet)
            s->kind |= p->kind & kBreak;
        /* "My Chapter Opening", based on Heading 1 */
        if (!(s->kind & (kHead | kTitle | kToc)))
            s->kind |= p->kind & (kHead | kToc);
    }
}

static void NewStyle(D *d)
{
    DStyle *s;
    char t[12];
    if (d->nStyles == d->capStyles) {
        long c = d->capStyles + 64;
        DStyle *q = (DStyle *)Grow(d, d->styles, c * sizeof(DStyle));
        if (!q)
            return;
        d->styles = q;
        d->capStyles = c;
    }
    s = &d->styles[d->nStyles];
    memset(s, 0, sizeof(*s));
    s->outline = s->centre = -1;
    Attr(d, "styleId", s->id, sizeof(s->id));
    s->kind = Kind(s->id);
    Attr(d, "type", t, sizeof(t));
    if (!strcmp(t, "paragraph") && Attr(d, "default", t, sizeof(t)) &&
        (!strcmp(t, "1") || !strcmp(t, "true")))
        d->defPara = d->nStyles;
    d->nStyles++;
}

/* a bold, italic, underline... among a run's or a style's properties */
static uchar StyleBit(const char *n)
{
    switch (n[0]) {
    case 'b':
        return n[1] ? 0 : sB;
    case 'i':
        return n[1] ? 0 : sI;
    case 'u':
        return n[1] ? 0 : sU;
    case 's':
        return strcmp(n, "strike") ? 0 : sS;
    case 'd':
        return strcmp(n, "dstrike") ? 0 : sS;
    case 'v':
        return strcmp(n, "vanish") ? 0 : sHidden;
    }
    return 0;
}

static void StyleTag(D *d, const char *n, int open)
{
    DStyle *s = d->nStyles > 0 ? &d->styles[d->nStyles - 1] : NULL;
    char v[40];
    uchar bit;
    if (!open) {
        if (!strcmp(n, "style"))
            d->inP = 0;
        return;
    }
    if (!strcmp(n, "style")) {
        d->inP = 1;                     /* inside a style */
        NewStyle(d);
    } else if (!d->inP || !s)
        ;
    else if (!strcmp(n, "name")) {
        Attr(d, "val", v, sizeof(v));
        s->kind = (uchar)(Kind(v) | (s->kind & kBreak));
    } else if (!strcmp(n, "basedOn"))
        Attr(d, "val", s->base, sizeof(s->base));
    else if (!strcmp(n, "outlineLvl")) {
        Attr(d, "val", v, sizeof(v));
        s->outline = (signed char)Number(v);
    } else if (!strcmp(n, "jc")) {
        Attr(d, "val", v, sizeof(v));
        s->centre = !strcmp(v, "center");
    } else if (!strcmp(n, "pageBreakBefore")) {
        s->breakSet = 1;
        if (On(d))
            s->kind |= kBreak;
    } else if ((bit = StyleBit(n)) != 0) {
        s->has |= bit;
        s->val = (uchar)(On(d) ? s->val | bit : s->val & ~bit);
    }
}

/* a section's properties: how the section that ends here began. The one
   before it ended with a \page: if this one began on the same page, that
   goes */
static void SectionEnd(D *d)
{
    if (d->sectCont && d->sectAt >= 0 && !d->err)
        memcpy(d->o->p + d->sectAt, "{}{}{}", 6);
    d->sectAt = -1;
}

static void ParaEnd(D *d)
{
    if (d->part == inDocument) {
        if (!d->begun && d->pBreak && !d->drop)
            Begin(d);
        if (d->begun)
            PutS(d, "\\par\n");
        if (d->sectAfter) {
            d->sectAt = d->o->n;
            PutS(d, "\\page ");
        }
    }
    d->inP = 0;
}

static void NoteRef(D *d, int end)
{
    char v[12];
    long id, i;
    if (d->part != inDocument || !Attr(d, "id", v, sizeof(v)))
        return;
    id = Number(v);
    for (i = 0; i < d->nNotes; i++) {
        DNote *t = &d->noteList[i];
        if (t->id == id && t->end == end && t->len > 0) {
            if (Ready(d)) {
                PutS(d, "{\\footnote ");
                Put(d, d->o, d->notes.p + t->at, t->len);
                PutS(d, "}");
            }
            return;
        }
    }
}

/* a tag of the document's or the notes' */
static void TextTag(D *d, const char *n, int open, int empty)
{
    char v[40];
    uchar bit;
    if (!open) {
        switch (n[0]) {
        case 'e':
        case 'f':
            if ((!strcmp(n, "footnote") || !strcmp(n, "endnote")) && d->nNotes > 0)
                d->noteList[d->nNotes - 1].len = d->notes.n - d->noteList[d->nNotes - 1].at;
            break;
        case 'h':
            if (!strcmp(n, "hyperlink"))
                d->inLink = 0;
            break;
        case 'p':
            if (!n[1])
                ParaEnd(d);
            else if (!strcmp(n, "pPr"))
                d->inPPr = 0;
            break;
        case 'r':
            if (!n[1])
                d->inR = 0;
            else if (!strcmp(n, "rPr"))
                d->inRPr = 0;
            break;
        case 's':
            if (!strcmp(n, "sectPr")) {
                d->inSect = 0;
                SectionEnd(d);
                if (d->inP)
                    d->sectAfter = 1;
            }
            break;
        case 't':
            if (!n[1])
                d->inT = 0;
            break;
        }
        return;
    }
    if (d->inSect) {
        if (!strcmp(n, "type")) {
            Attr(d, "val", v, sizeof(v));
            d->sectCont = !strcmp(v, "continuous") || !strcmp(v, "nextColumn");
        }
        return;
    }
    if (d->inPPr) {
        if (d->inRPr)
            return;                     /* the paragraph mark's own look */
        if (!strcmp(n, "rPr"))
            d->inRPr = !empty;
        else if (!strcmp(n, "pStyle")) {
            Attr(d, "val", v, sizeof(v));
            d->pStyle = FindStyle(d, v);
            if (d->pStyle >= 0) {
                DStyle *s = &d->styles[d->pStyle];
                d->outline = s->outline;
                d->pBreak = (s->kind & kBreak) != 0;
                d->drop = (s->kind & kToc) != 0;
            } else if (Kind(v) & kToc)
                d->drop = 1;
        } else if (!strcmp(n, "pageBreakBefore"))
            d->pBreak = (uchar)On(d);
        else if (!strcmp(n, "outlineLvl")) {
            Attr(d, "val", v, sizeof(v));
            d->outline = Number(v);
        } else if (!strcmp(n, "jc")) {
            Attr(d, "val", v, sizeof(v));
            d->centre = !strcmp(v, "center");
        } else if (!strcmp(n, "sectPr")) {
            d->sectCont = 0;
            d->inSect = !empty;
            if (empty) {
                SectionEnd(d);
                d->sectAfter = 1;
            }
        }
        return;
    }
    if (d->inRPr) {
        if ((bit = StyleBit(n)) != 0) {
            d->has |= bit;
            d->val = (uchar)(On(d) ? d->val | bit : d->val & ~bit);
        } else if (n[0] == 'r' && !strcmp(n, "rStyle")) {
            Attr(d, "val", v, sizeof(v));
            d->rStyle = FindStyle(d, v);
        }
        return;
    }
    switch (n[0]) {
    case 'b':
        if (!strcmp(n, "br") && d->inR) {
            Attr(d, "type", v, sizeof(v));
            if (!strcmp(v, "page") && d->part == inDocument) {
                if (Ready(d))
                    PutS(d, "\\page ");
            } else if (!strcmp(v, "column") || !strcmp(v, "page")) {
                if (Ready(d))
                    PutS(d, " ");
            } else if (Ready(d))
                PutS(d, "\\line ");
        }
        break;
    case 'c':
        if (!strcmp(n, "cr") && d->inR && Ready(d))
            PutS(d, "\\line ");
        break;
    case 'e':
    case 'f':
        if (!strcmp(n, "footnoteReference"))
            NoteRef(d, 0);
        else if (!strcmp(n, "endnoteReference"))
            NoteRef(d, 1);
        else if (!strcmp(n, "footnote") || !strcmp(n, "endnote")) {
            DNote *t;
            if (d->nNotes == d->capNotes) {
                long c = d->capNotes + 64;
                t = (DNote *)Grow(d, d->noteList, c * sizeof(DNote));
                if (!t)
                    return;
                d->noteList = t;
                d->capNotes = c;
            }
            t = &d->noteList[d->nNotes++];
            Attr(d, "id", v, sizeof(v));
            t->id = Number(v);
            t->end = n[0] == 'e';
            t->at = d->notes.n;
            t->len = 0;
            d->noteParas = 0;
        }
        break;
    case 'h':
        if (!strcmp(n, "hyperlink"))
            d->inLink = !empty;
        break;
    case 'n':
        if (!strcmp(n, "noBreakHyphen") && d->inR && Ready(d))
            PutS(d, "\\_");
        break;
    case 'p':
        if (!n[1]) {
            if (empty)
                break;
            d->inP = 1;
            d->inPPr = d->inR = d->inRPr = d->inT = 0;
            d->begun = d->drop = d->pBreak = d->sectAfter = 0;
            d->pStyle = d->rStyle = d->outline = -1;
            d->centre = -1;
            d->has = d->val = 0;
            if (d->defPara >= 0) {
                d->outline = d->styles[d->defPara].outline;
                d->pBreak = (d->styles[d->defPara].kind & kBreak) != 0;
            }
        } else if (!strcmp(n, "pPr"))
            d->inPPr = !empty;
        break;
    case 'r':
        if (!n[1]) {
            d->inR = !empty;
            d->rStyle = -1;
            d->has = d->val = 0;
        } else if (!strcmp(n, "rPr"))
            d->inRPr = !empty;
        break;
    case 's':
        if (!strcmp(n, "sectPr")) {     /* the last section's */
            d->sectCont = 0;
            d->inSect = !empty;
            if (empty)
                SectionEnd(d);
        }
        break;
    case 't':
        if (!n[1])
            d->inT = !empty && d->inR && Ready(d);
        else if (!strcmp(n, "tab") && d->inR && Ready(d))
            PutS(d, "\\tab ");
        break;
    }
}

/* parts of the document that aren't its text: deleted or moved away, a
   picture or text box, a second telling of one (Fallback), properties as
   they were before a tracked change, a reading over Japanese */
static int LeftOut(const char *n)
{
    switch (n[0]) {
    case 'F':
        return !strcmp(n, "Fallback");
    case 'd':
        return !strcmp(n, "del") || !strcmp(n, "drawing");
    case 'm':
        return !strcmp(n, "moveFrom");
    case 'o':
        return !strcmp(n, "object");
    case 'p':
        return !strcmp(n, "pict") || !strcmp(n, "pPrChange");
    case 'r':
        return !strcmp(n, "rPrChange") || !strcmp(n, "rt");
    case 's':
        return !strcmp(n, "sectPrChange");
    }
    return 0;
}

static void Tag(D *d)
{
    char name[24];
    const char *p = d->tag, *e = p + d->tagN;
    int open = 1, empty = 0;
    short k = 0;
    if (p == e)
        return;
    if (*p == '/')
        open = 0, p++;
    else if (d->tagN > 0 && d->tag[d->tagN - 1] == '/')
        empty = 1;
    if (d->skip) {                      /* only counting its way out */
        d->skip += open ? !empty : -1;
        return;
    }
    for (; p < e && (uchar)*p > ' ' && *p != '/'; p++) {
        if (*p == ':')
            k = 0;
        else if (k < 23)
            name[k++] = *p;
    }
    name[k] = 0;
    if (d->part == inStyles) {
        StyleTag(d, name, open);
        return;
    }
    if (open && LeftOut(name)) {
        d->skip = !empty;
        return;
    }
    if (open && d->part != inDocument && (!strcmp(name, "footnote") || !strcmp(name, "endnote"))) {
        char t[24];                     /* the line above the notes */
        if (Attr(d, "type", t, sizeof(t)) && strcmp(t, "normal")) {
            d->skip = !empty;
            return;
        }
    }
    TextTag(d, name, open, empty);
}

static void Entity(D *d)
{
    unsigned long u = 0;
    char *e = d->ent;
    e[d->entN] = 0;
    if (!strcmp(e, "amp"))
        u = '&';
    else if (!strcmp(e, "lt"))
        u = '<';
    else if (!strcmp(e, "gt"))
        u = '>';
    else if (!strcmp(e, "quot"))
        u = '"';
    else if (!strcmp(e, "apos"))
        u = '\'';
    else if (e[0] == '#' && e[1] == 'x') {
        for (e += 2; *e; e++)
            u = u * 16 + (*e >= 'a' ? *e - 'a' + 10 : *e >= 'A' ? *e - 'A' + 10 : *e - '0');
    } else if (e[0] == '#')
        u = (unsigned long)Number(e + 1);
    if (u > 0 && u < 0x110000)
        PutUni(d, u);
}

enum { xText, xEntity, xTag, xComment, xCData };

/* the next n bytes of a part */
static void Xml(D *d, const uchar *p, long n)
{
    const uchar *e = p + n;
    while (p < e && !d->err) {
        uchar c;
        if (d->state == xText && !d->inT) {
            while (p < e && *p != '<')
                p++;
            if (p == e)
                return;
        }
        c = *p++;
        switch (d->state) {
        case xText:
            if (c == '<') {
                /* a whole tag, here in the window: found by its end. (A
                   > can be inside quotes, but then what's before it
                   isn't a quote, as it is where attributes end.) */
                const uchar *t = p, *q = p;
                for (;;) {
                    while (q < e && *q != '>')
                        q++;
                    if (q == e || *t == '!')
                        break;
                    if (q > t) {
                        const uchar *z = q - 1;
                        while (z > t && (*z == '/' || *z <= ' '))
                            z--;
                        if (*z != '"' && *z != '\'' && *t != '?') {
                            const uchar *y = t;     /* only a name? */
                            while (y <= z && *y > ' ')
                                y++;
                            if (y <= z) {
                                q++;
                                continue;
                            }
                        }
                    }
                    break;
                }
                d->uLeft = 0;
                if (q < e && *t != '!') {
                    p = q + 1;
                    if (*t != '?') {
                        d->tag = (const char *)t;
                        d->tagN = q - t;
                        Tag(d);
                    }
                    break;
                }
                d->tag = d->tagBuf;
                d->state = xTag;
                d->tagN = 0;
                d->quote = 0;
            } else if (c == '&') {
                d->state = xEntity;
                d->entN = 0;
            } else {
        letter:
                if (c < 0x80) {
                    const uchar *s = p - 1;
                    /* a run of plain letters at once */
                    if (d->state == xText)
                        while (p < e && *p >= ' ' && *p < 0x7F && *p != '<' && *p != '&' &&
                               *p != '\\' && *p != '{' && *p != '}')
                            p++;
                    if (c >= ' ' && c < 0x7F && c != '\\' && c != '{' && c != '}')
                        Put(d, d->o, s, p - s);
                    else {
                        PutUni(d, c);
                        Put(d, d->o, s + 1, p - s - 1);
                    }
                } else if (c >= 0xC0) {
                    d->uLeft = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
                    d->u = c & (0x3F >> d->uLeft);
                } else if (d->uLeft > 0) {
                    d->u = d->u << 6 | (c & 0x3F);
                    if (--d->uLeft == 0)
                        PutUni(d, d->u);
                }
            }
            break;
        case xEntity:
            if (c == ';') {
                d->state = xText;
                Entity(d);
            } else if (d->entN < 10)
                d->ent[d->entN++] = (char)c;
            break;
        case xTag:
            if (d->quote) {
                if (c == d->quote)
                    d->quote = 0;
            } else if (c == '"' || c == '\'')
                d->quote = c;
            else if (c == '>') {
                d->state = xText;
                if (d->tag[0] != '?' && d->tag[0] != '!')
                    Tag(d);
                break;
            }
            if (d->tagN < kTag - 1)
                d->tagBuf[d->tagN++] = (char)c;
            if (d->tagN == 3 && !memcmp(d->tag, "!--", 3)) {
                d->state = xComment;
                d->entN = 0;
            } else if (d->tagN == 8 && !memcmp(d->tag, "![CDATA[", 8)) {
                d->state = xCData;
                d->entN = 0;
            }
            break;
        case xComment:                  /* entN: how many - just before */
            if (c == '>' && d->entN >= 2)
                d->state = xText;
            d->entN = c == '-' ? (short)(d->entN + (d->entN < 2)) : 0;
            break;
        case xCData:
            if (c == ']') {
                if (d->entN == 2) {
                    if (d->inT)
                        PutUni(d, ']');
                } else
                    d->entN++;
                break;
            }
            if (c == '>' && d->entN == 2) {
                d->state = xText;
                break;
            }
            if (!d->inT) {
                d->entN = 0;
                break;
            }
            while (d->entN > 0)
                PutUni(d, ']'), d->entN--;
            goto letter;
        }
    }
}

/* ---- */

static void Read(D *d)
{
    Part parts[4];
    long i;
    for (i = 0; i < 4; i++)
        parts[i].at = -1;
    FindParts(d, parts);
    if (d->err)
        return;
    if (parts[inDocument].at < 0) {
        d->err = "There's no Word document in that file.";
        return;
    }
    d->win = (uchar *)Grow(d, NULL, kWin);
    if (!d->win)
        return;
    d->defPara = -1;
    for (i = 0; i < 4 && !d->err; i++) {
        if (parts[i].at < 0)
            continue;
        d->part = (short)i;
        d->inP = d->inPPr = d->inR = d->inRPr = d->inT = d->inLink = d->inSect = 0;
        d->sectAt = -1;
        d->o = i == inDocument ? &d->out : &d->notes;
        if (i == inDocument)
            PutS(d, "{\\rtf1\\ansi\\uc0{\\stylesheet{\\s0 Normal;}{\\s1 heading 1;}{\\s2 Title;}}\n");
        Unpack(d, &parts[i]);
        if (i == inStyles) {
            long k;
            for (k = 0; k < d->nStyles; k++)
                Settle(d, k, 0);
        }
    }
    PutS(d, "}");
    if (!d->err && d->paras == 0)
        d->err = "There's no text in that Word file.";
}

long ReadDocx(WordFile *w)
{
    D *d;
    w->out = NULL;
    w->outLength = 0;
    w->why[0] = 0;
    d = (D *)w->resize(NULL, sizeof(D));
    if (!d) {
        strcpy(w->why, "There isn't enough memory to read that Word file.");
        return 0;
    }
    memset(d, 0, sizeof(D));
    d->w = w;
    Read(d);
    if (d->win)
        w->resize(d->win, 0);
    if (d->styles)
        w->resize(d->styles, 0);
    if (d->noteList)
        w->resize(d->noteList, 0);
    if (d->notes.p)
        w->resize(d->notes.p, 0);
    if (d->err) {
        strcpy(w->why, d->err);
        if (d->out.p)
            w->resize(d->out.p, 0);
    } else {
        w->out = d->out.p;
        w->outLength = d->out.n;
    }
    {
        long ok = !d->err;
        w->resize(d, 0);
        return ok;
    }
}
