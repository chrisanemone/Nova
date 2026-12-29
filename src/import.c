/* import.c: bringing in a manuscript (File > Bring In Manuscript..., Book >
 * Import Chapters...), as NEO does: a text, Markdown or RTF file turned
 * into a book's Markdown, its chapters found.
 *
 * First the file becomes paragraphs, in Mac Roman with Markdown's marks:
 * - RTF (it starts "{\rtf"): what Word 5 and 6, ClarisWorks, WriteNow and
 *   today's Word save. Bold, italic, underline and strikethrough become
 *   **, *, _ and ~~; a page break (\page, \pagebb, a section) is noted on
 *   the next paragraph, and so is a heading or Title style, or an outline
 *   level; a footnote becomes ^[its text]. Pictures, headers, footers,
 *   fields' instructions and the like are left out.
 * - Text: UTF-8, UTF-16 (with its mark), Mac Roman, or Windows' code page
 *   (a file with Windows' curly quotes and none of the Mac's). Paragraphs
 *   are split at blank lines, their lines joined, unless the file barely
 *   has blank lines: then each line is a paragraph (as Word's "Text Only"
 *   saves). A Markdown file keeps its lines: Nova's own reading of
 *   Markdown joins them where Markdown does.
 * Then the chapters, by NEO's rules: a page break, a heading style, a
 * Markdown heading, or a line that is a chapter's name ("Chapter 7",
 * "CHAPTER SEVEN: The Mill", "Prologue", "Part Two") starts one; so do
 * bare numbers ("7", "VII", "Seven") when there are at least two. If page
 * breaks make many tiny chapters (some programs put one on every
 * paragraph) they are ignored. A heading straight after another, with
 * nothing between, adds to its title. A line of only *, #, ~ or dashes is
 * a section break (***). At the start, a short line that is the file's
 * name, or in capitals, or followed by "by Somebody", is the book's title,
 * and "by Somebody" its byline: both go, kept in MsFound.
 * In a book of at least five headings, though, a page break alone starts a
 * chapter only if the page opens with a centred line (a part's page): it is
 * as often a note's or a picture's page. Without headings, at least three
 * pages that open with a centred line and then text make those lines the
 * chapters' names (BreakRule). A centred line under a bare "ONE" or
 * "Chapter 7" is its name; titles numbered by hand (1, 2, 3...) lose the
 * numbers. "Contents" is never the book's title.
 * The chapter's heading keeps its title, without "Chapter 7" (Nova
 * numbers them); Prologue, Epilogue, Preface and the like stay, unnumbered.
 *
 * The big blocks come from BigRoom (buffer.c); ManuscriptIn lets the file go
 * once it's read, and its caller lets the Markdown go (BigRoom(p, 0)).
 *
 * No Toolbox calls, so the shared tests can run it on Linux. */

#include <stdlib.h>
#include <string.h>

typedef unsigned char Boolean;
#define true 1
#define false 0

typedef struct {
    unsigned char title[256], author[256];   /* Pascal strings: from its title page */
    long chapters;
} MsFound;

long ManuscriptIn(unsigned char *in, long n, const unsigned char *fileName,
                  unsigned char **out, MsFound *found);

/* letters.c */
short RomanOf(unsigned long u);
short PutEntity(unsigned long u, unsigned char *o);
unsigned char *FileLetters(unsigned char *raw, long *n);

/* buffer.c: realloc, or free when n is 0, for big blocks */
void *BigRoom(void *p, long n);

/* ---- a growing buffer ---- */

#include "import.h"

void MdPut(Buf *b, const void *s, long len)
{
    if (b->err || len <= 0)
        return;
    if (b->n + len + 1 > b->cap) {
        /* by a quarter, not double: a novel must fit an SE/30 */
        long c = b->n + len + 1 + b->cap / 4 + 1024;
        unsigned char *q = (unsigned char *)BigRoom(b->p, c);
        if (!q) {
            b->err = 1;
            return;
        }
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, s, len);
    b->n += len;
}

void MdPutC(Buf *b, unsigned char c)
{
    if (b->n + 1 < b->cap)
        b->p[b->n++] = c;
    else
        MdPut(b, &c, 1);
}

void MdPutS(Buf *b, const char *s)
{
    MdPut(b, s, (long)strlen(s));
}

/* a character, by Unicode, in Mac Roman (or as its entity) */
void MdPutU(Buf *b, unsigned long u)
{
    short r;
    if (u < 0x80) {
        MdPutC(b, (unsigned char)u);
        return;
    }
    r = RomanOf(u);
    if (u == 0x2028 || u == 0x2029 || u == 0xA0)
        r = ' ';
    if (r >= 0)
        MdPutC(b, (unsigned char)r);
    else {
        unsigned char e[16];
        MdPut(b, e, PutEntity(u, e));
    }
}

/* Windows' code page 1252, 0x80-0x9F (the rest is Latin-1) */
static const unsigned short kCP[32] = {
    0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
    0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178
};

static unsigned long FromCP(unsigned char c)
{
    return c >= 0x80 && c < 0xA0 ? kCP[c - 0x80] : c;
}

/* ---- paragraphs ---- */

enum { pBreak = 1, pHead = 2, pTitle = 4, pScene = 8, pCentre = 16 };

typedef struct {
    long at, len;               /* in the pool */
    unsigned char flags;
} Para;

typedef struct {
    Buf pool;
    Para *p;
    long n, cap;
    int err;
} Paras;

static void AddPara(Paras *ps, const unsigned char *t, long len, unsigned char flags)
{
    Para *q;
    while (len > 0 && (t[0] == ' ' || t[0] == '\t'))
        t++, len--;
    while (len > 0 && (t[len - 1] == ' ' || t[len - 1] == '\t'))
        len--;
    if (ps->n == ps->cap) {
        long c = ps->cap ? ps->cap * 2 : 256;
        q = (Para *)realloc(ps->p, c * sizeof(Para));
        if (!q) {
            ps->err = 1;
            return;
        }
        ps->p = q;
        ps->cap = c;
    }
    q = &ps->p[ps->n++];
    q->at = ps->pool.n;
    MdPut(&ps->pool, t, len);
    q->len = len;
    q->flags = flags;
}

static const unsigned char *PText(Paras *ps, long i)
{
    return ps->pool.p + ps->p[i].at;
}

/* ---- RTF ---- */

#define kDepth 64

typedef struct {
    unsigned char b, i, u, s;   /* bold, italic, underline, struck */
    unsigned char skip;         /* a destination left out */
    unsigned char link;         /* a field's result: a link isn't underlined */
    unsigned char hid;          /* hidden text (1), or deleted (2) */
    unsigned char foot;         /* inside a footnote */
    unsigned char sheet;        /* inside the stylesheet */
    unsigned char uc;           /* characters after \uN to skip */
} RState;

typedef struct {
    Paras *ps;
    Buf text;                   /* the paragraph so far... */
    Buf style;                  /* ...and each character's style */
    Buf foot;                   /* a footnote so far */
    Buf fstyle;
    Buf made;                   /* the paragraph as Markdown */
    unsigned char flags;        /* for the paragraph */
    short styleNo;              /* its \sN */
    Boolean outline;            /* it has an \outlinelevel */
    Boolean centre;             /* \qc */
    Boolean mac;                /* \mac: Mac Roman, not Windows' */
    unsigned long high;         /* the first half of a surrogate pair */
    unsigned char headStyle[256 / 8], titleStyle[256 / 8];
    unsigned char tocStyle[256 / 8];    /* a table of contents' */
    short sheetBase;            /* the entry's \sbasedon, or -1 */
    long sheetStyle;            /* the stylesheet entry being read */
    Buf sheetName;
} Rtf;

/* paragraph text t[0..n) with styles st (bits 1 b, 2 i, 4 u, 8 s) as
   Markdown: marks around each run, outside its spaces */
void MdStyled(Buf *o, const unsigned char *t, unsigned char *st, long n)
{
    static const char *mk[4] = { "**", "*", "_", "~~" };
    unsigned char cur = 0;
    long i, j;
    short k;
    /* a space has the styles of both its neighbours (not a space) */
    for (i = 0; i < n; i++)
        if (t[i] == ' ') {
            unsigned char a = i > 0 ? st[i - 1] : 0, both;
            for (j = i + 1; j < n && t[j] == ' '; j++)
                ;
            both = j < n ? a & st[j] : 0;
            for (; i < j; i++)
                st[i] = both;
        }
    for (i = 0; i <= n; i = j) {
        unsigned char want = i < n ? st[i] : 0;
        if (want != cur) {
            for (k = 3; k >= 0; k--)        /* closed in the order opened */
                if (cur & (1 << k))
                    MdPutS(o, mk[k]);
            for (k = 0; k < 4; k++)
                if (want & (1 << k))
                    MdPutS(o, mk[k]);
            cur = want;
        }
        for (j = i + 1; j < n && st[j] == want; j++)
            ;
        if (i < n)
            MdPut(o, t + i, j - i);
    }
}

static unsigned char StyleOf(RState *st)
{
    return (st->b ? 1 : 0) | (st->i ? 2 : 0) | (st->u && !st->link ? 4 : 0) | (st->s ? 8 : 0);
}

static void RtfChar(Rtf *r, RState *st, unsigned long u)
{
    unsigned char sty = StyleOf(st);
    Buf *t = st->foot ? &r->foot : &r->text, *s = st->foot ? &r->fstyle : &r->style;
    long before = t->n, k;
    if (st->skip || st->hid)
        return;
    if (st->sheet) {
        if (u < 0x80)
            MdPutC(&r->sheetName, (unsigned char)u);
        return;
    }
    if (u == '\t')
        u = ' ';
    if (u >= 0xD800 && u < 0xDC00) {    /* an emoji, say, comes as two \u */
        r->high = u;
        return;
    }
    if (u >= 0xDC00 && u < 0xE000) {
        if (!r->high)
            return;
        u = 0x10000 + ((r->high - 0xD800) << 10) + (u - 0xDC00);
    }
    r->high = 0;
    MdPutU(t, u);
    for (k = before; k < t->n; k++)
        MdPutC(s, sty);
}

/* a letter of a \mac file above 127: the Mac Roman byte itself */
static void RtfMac(Rtf *r, RState *st, unsigned char c)
{
    Buf *t = st->foot ? &r->foot : &r->text;
    long was = t->n;
    RtfChar(r, st, '?');
    if (t->n > was)                     /* (not if it's hidden or left out) */
        t->p[t->n - 1] = c;
}

static void RtfPara(Rtf *r, RState *st)
{
    unsigned char f = r->flags;
    Boolean toc = false;
    long i;
    if (st->skip || st->sheet)          /* a header's paragraph, say */
        return;
    if (st->foot) {                     /* a footnote's paragraphs run on */
        RtfChar(r, st, ' ');
        return;
    }
    if (r->styleNo >= 0 && r->styleNo < 256) {
        if (r->headStyle[r->styleNo >> 3] & (1 << (r->styleNo & 7)))
            f |= pHead;
        if (r->titleStyle[r->styleNo >> 3] & (1 << (r->styleNo & 7)))
            f |= pTitle;
        toc = (r->tocStyle[r->styleNo >> 3] & (1 << (r->styleNo & 7))) != 0;
    }
    if (r->outline)
        f |= pHead;
    if (r->centre)
        f |= pCentre;
    for (i = 0; i < r->text.n && r->text.p[i] == ' '; i++)
        ;
    if (i == r->text.n || toc) {
        /* nothing in it: a page break on a line of its own (as Word makes
           them) is the next paragraph's */
        r->text.n = r->style.n = 0;
        return;
    }
    r->made.n = 0;
    MdStyled(&r->made, r->text.p, r->style.p, r->text.n);
    AddPara(r->ps, r->made.p, r->made.n, f);
    if (r->text.err || r->style.err || r->made.err)
        r->ps->err = 1;
    r->text.n = r->style.n = 0;
    r->flags = 0;
}

static Boolean Word(const unsigned char *w, short wn, const char *s)
{
    return wn == (short)strlen(s) && memcmp(w, s, wn) == 0;
}

static void LowerName(Buf *b)
{
    long i;
    for (i = 0; i < b->n; i++)
        if (b->p[i] >= 'A' && b->p[i] <= 'Z')
            b->p[i] += 32;
}

static Boolean Has(Buf *b, const char *s)
{
    long i, m = (long)strlen(s);
    for (i = 0; i + m <= b->n; i++)
        if (memcmp(b->p + i, s, m) == 0)
            return true;
    return false;
}

/* a stylesheet entry ended: is it a heading's style, or the Title's? */
static void SheetEntry(Rtf *r)
{
    long s = r->sheetStyle;
    if (s >= 0 && s < 256 && r->sheetName.n > 0) {
        LowerName(&r->sheetName);
        if (r->sheetName.n >= 3 && memcmp(r->sheetName.p, "toc", 3) == 0)
            r->tocStyle[s >> 3] |= 1 << (s & 7);
        else if (Has(&r->sheetName, "heading") || Has(&r->sheetName, "chapter"))
            r->headStyle[s >> 3] |= 1 << (s & 7);
        else if (r->sheetName.n >= 5 && memcmp(r->sheetName.p, "title", 5) == 0)
            r->titleStyle[s >> 3] |= 1 << (s & 7);
        else if (r->sheetBase >= 0 && r->sheetBase < 256 &&
                 (r->headStyle[r->sheetBase >> 3] & (1 << (r->sheetBase & 7))))
            r->headStyle[s >> 3] |= 1 << (s & 7);   /* a heading of their own */
    }
    r->sheetName.n = 0;
    r->sheetStyle = 0;
    r->sheetBase = -1;
}

static void ParseRtf(const unsigned char *in, long n, Paras *ps)
{
    Rtf r;
    RState stack[kDepth], st;
    short depth = 0;
    long i = 0, skipChars = 0;
    Buf fo = { 0 };

    memset(&r, 0, sizeof(r));
    memset(&st, 0, sizeof(st));
    st.uc = 1;
    r.ps = ps;
    r.styleNo = r.sheetBase = -1;
    while (i < n && !ps->err && !ps->pool.err) {
        unsigned char c = in[i];
        if (c == '{' || c == '}')
            skipChars = 0;              /* (\uN's stand-ins never go past one) */
        if (c == '{') {
            if (depth < kDepth)
                stack[depth] = st;
            depth++;
            i++;
            /* a destination this doesn't know: {\* ... } (LibreOffice
               writes its footnotes so) */
            if (i + 1 < n && in[i] == '\\' && in[i + 1] == '*') {
                if (i + 11 < n && memcmp(in + i + 2, "\\footnote", 9) == 0)
                    i += 2;
                else
                    st.skip = 1;
            }
            continue;
        }
        if (c == '}') {
            if (st.sheet && depth >= 2 && depth - 1 < kDepth && stack[depth - 1].sheet)
                SheetEntry(&r);         /* the end of {\s1 ... name;} */
            if (st.foot && depth > 0 && depth - 1 < kDepth && !stack[depth - 1].foot) {
                /* the footnote ends: ^[its text] in the paragraph */
                RState in2 = st;
                long k, m;
                MdStyled(&fo, r.foot.p, r.fstyle.p, r.foot.n);
                in2.foot = 0;
                in2.skip = 0;
                in2.b = in2.i = in2.u = in2.s = 0;
                m = fo.n;
                while (m > 0 && fo.p[m - 1] == ' ')
                    m--;
                k = 0;
                while (k < m && fo.p[k] == ' ')
                    k++;
                if (m > k) {
                    MdPutS(&r.text, "^[");
                    MdPutC(&r.style, 0);
                    MdPutC(&r.style, 0);
                    MdPut(&r.text, fo.p + k, m - k);
                    while (r.style.n < r.text.n)
                        MdPutC(&r.style, 0);
                    MdPutC(&r.text, ']');
                    MdPutC(&r.style, 0);
                }
                fo.n = 0;
                r.foot.n = r.fstyle.n = 0;
            }
            depth--;
            if (depth >= 0 && depth < kDepth)
                st = stack[depth];
            i++;
            continue;
        }
        if (c == '\r' || c == '\n') {
            i++;
            continue;
        }
        if (c != '\\') {
            /* plain letters, a run at a time */
            if (c < 0x80 && skipChars == 0 && !st.sheet) {
                Buf *t = st.foot ? &r.foot : &r.text, *s = st.foot ? &r.fstyle : &r.style;
                long from = i, k;
                unsigned char sty = StyleOf(&st);
                while (i < n && in[i] < 0x80 && in[i] >= ' ' && in[i] != '\\' && in[i] != '{' && in[i] != '}')
                    i++;
                if (i > from) {
                    if (!st.skip && !st.hid) {
                        r.high = 0;
                        k = i - from;
                        MdPut(t, in + from, k);
                        MdPut(s, in + from, k);       /* (for the room) */
                        if (!s->err)
                            memset(s->p + s->n - k, sty, k);
                    }
                    continue;
                }
            }
            if (skipChars > 0)
                skipChars--;
            else if (st.sheet && c == ';')
                ;
            else if (r.mac && c >= 0x80) {
                if (!st.sheet)
                    RtfMac(&r, &st, c);
            } else
                RtfChar(&r, &st, r.mac ? c : FromCP(c));
            i++;
            continue;
        }
        /* a control */
        i++;
        if (i >= n)
            break;
        c = in[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
            i++;
            if (c == '\'' && i + 1 < n) {
                unsigned int v = 0;
                short k;
                for (k = 0; k < 2; k++) {
                    unsigned char h = in[i + k];
                    v = v * 16 + (h >= 'a' ? h - 'a' + 10 : h >= 'A' ? h - 'A' + 10 : h - '0');
                }
                i += 2;
                if (skipChars > 0) {
                    skipChars--;
                    continue;
                }
                if (r.mac && v >= 0x80) {
                    if (!st.sheet)
                        RtfMac(&r, &st, (unsigned char)v);
                } else
                    RtfChar(&r, &st, FromCP((unsigned char)v));
            } else if (c == '~')
                RtfChar(&r, &st, ' ');
            else if (c == '_')
                RtfChar(&r, &st, '-');
            else if (c == '-')
                ;                       /* an optional hyphen */
            else if (c == '*')
                st.skip = 1;
            else if (c == '\\' || c == '{' || c == '}')
                RtfChar(&r, &st, c);
            else if (c == '\r' || c == '\n')
                RtfPara(&r, &st);
            continue;
        }
        {
            const unsigned char *w = in + i;
            short wn = 0;
            long num = 0;
            Boolean hasNum = false, neg = false, own;
            while (i < n && ((in[i] >= 'a' && in[i] <= 'z') || (in[i] >= 'A' && in[i] <= 'Z')))
                i++, wn++;
            if (i < n && in[i] == '-')
                neg = true, i++;
            while (i < n && in[i] >= '0' && in[i] <= '9')
                num = num * 10 + (in[i++] - '0'), hasNum = true;
            if (neg)
                num = -num;
            if (i < n && in[i] == ' ')
                i++;
            if (Word(w, wn, "bin") && num > 0)
                i = num < n - i ? i + num : n;  /* so many bytes of a picture */
            if (skipChars > 0 && !Word(w, wn, "u")) {
                skipChars--;            /* a control in place of a character */
                continue;
            }
#define W(s) Word(w, wn, s)
            /* the paragraph's own controls, not a header's, a footnote's
               or a style's */
            own = !st.skip && !st.foot && !st.sheet;
            if (W("par") || W("line") || W("cell") || W("nestcell"))
                RtfPara(&r, &st);
            else if (W("page") || W("sect")) {
                if (own) {
                    RtfPara(&r, &st);
                    r.flags |= pBreak;
                }
            } else if (W("sbknone") || W("sbkcol")) {
                if (own && r.text.n == 0)   /* a section on the same page */
                    r.flags &= ~pBreak;
            } else if (W("pagebb")) {
                if (own)
                    r.flags |= pBreak;
            } else if (W("pard")) {
                if (own) {
                    r.styleNo = -1;
                    r.outline = r.centre = false;
                }
            } else if (W("s")) {
                if (st.sheet && !st.skip)
                    r.sheetStyle = num;
                else if (own)
                    r.styleNo = (short)num;
            } else if (W("qc") || W("ql") || W("qr") || W("qj")) {
                if (own)
                    r.centre = w[1] == 'c';
            } else if (W("outlinelevel")) {
                if (own)
                    r.outline = num == 0 || num == 1;
            } else if (W("plain"))
                st.b = st.i = st.u = st.s = 0, st.hid &= ~1;
            else if (W("v"))
                st.hid = !hasNum || num != 0 ? st.hid | 1 : st.hid & ~1;
            else if (W("deleted"))
                st.hid = !hasNum || num != 0 ? st.hid | 2 : st.hid & ~2;
            else if (W("fldrslt"))
                st.link = 1;
            else if (W("sbasedon"))
                r.sheetBase = (short)num;
            else if (W("b"))
                st.b = !hasNum || num != 0;
            else if (W("i"))
                st.i = !hasNum || num != 0;
            else if (W("ul") || W("uld") || W("uldb") || W("ulw"))
                st.u = !hasNum || num != 0;
            else if (W("ulnone"))
                st.u = 0;
            else if (W("strike"))
                st.s = !hasNum || num != 0;
            else if (W("mac"))
                r.mac = true;
            else if (W("uc"))
                st.uc = (unsigned char)num;
            else if (W("u")) {
                RtfChar(&r, &st, (unsigned long)(num < 0 ? num + 65536 : num));
                skipChars = st.uc;
            } else if (W("tab"))
                RtfChar(&r, &st, ' ');
            else if (W("emdash"))
                RtfChar(&r, &st, 0x2014);
            else if (W("endash"))
                RtfChar(&r, &st, 0x2013);
            else if (W("lquote"))
                RtfChar(&r, &st, 0x2018);
            else if (W("rquote"))
                RtfChar(&r, &st, 0x2019);
            else if (W("ldblquote"))
                RtfChar(&r, &st, 0x201C);
            else if (W("rdblquote"))
                RtfChar(&r, &st, 0x201D);
            else if (W("bullet"))
                RtfChar(&r, &st, 0x2022);
            else if (W("stylesheet")) {
                st.sheet = 1;
                r.sheetStyle = 0;
            } else if (W("footnote")) {
                st.foot = 1;
                st.b = st.i = st.u = st.s = 0;
            } else if (W("chftn") || W("fldinst"))
                st.skip = st.skip || W("fldinst");
            else if (W("fonttbl") || W("colortbl") || W("info") || W("pict") ||
                     W("object") || W("header") || W("footer") || W("headerl") ||
                     W("headerr") || W("headerf") || W("footerl") || W("footerr") ||
                     W("footerf") || W("listtable") || W("listoverridetable") ||
                     W("revtbl") || W("rsidtbl") || W("generator") || W("xmlnstbl") ||
                     W("themedata") || W("colorschememapping") || W("latentstyles") ||
                     W("datastore") || W("pn") || W("listtext") || W("filetbl") ||
                     W("annotation") || W("atnid") || W("atnauthor") || W("bkmkstart") ||
                     W("bkmkend") || W("nonshppict") || W("shppict") ||
                     W("fldtype") || W("template") || W("docvar") || W("mmathPr") ||
                     W("background") || W("shp") || W("userprops") || W("pgdsctbl"))
                st.skip = 1;
#undef W
        }
    }
    RtfPara(&r, &st);
    BigRoom(r.text.p, 0);
    BigRoom(r.style.p, 0);
    BigRoom(r.made.p, 0);
    BigRoom(r.foot.p, 0);
    BigRoom(r.fstyle.p, 0);
    BigRoom(r.sheetName.p, 0);
    BigRoom(fo.p, 0);
}

/* ---- text ---- */

static Boolean IsUTF8(const unsigned char *s, long n)
{
    long i = 0;
    while (i < n) {
        unsigned char c = s[i];
        short k;
        if (c < 0x80) {
            i++;
            continue;
        }
        k = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (k < 0 || c == 0xC0 || c == 0xC1 || i + k >= n)
            return false;
        while (k-- > 0)
            if ((s[++i] & 0xC0) != 0x80)
                return false;
        i++;
    }
    return true;
}

/* The file's text in Mac Roman with CR line ends: a new block (*m long,
   from BigRoom if *room, else malloc), or NULL. The file (all, with its text
   at in) goes as soon as it's done with. */
static unsigned char *TextLetters(unsigned char *all, const unsigned char *in, long n,
                                  long *m, Boolean *room)
{
    Buf b = { 0 };
    long i;
    if (n >= 2 && ((in[0] == 0xFF && in[1] == 0xFE) || (in[0] == 0xFE && in[1] == 0xFF))) {
        Boolean le = in[0] == 0xFF;     /* UTF-16 */
        for (i = 2; i + 1 < n; i += 2) {
            unsigned long u = le ? in[i] | (in[i + 1] << 8) : (in[i] << 8) | in[i + 1];
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < n) {
                unsigned long v = le ? in[i + 2] | (in[i + 3] << 8) : (in[i + 2] << 8) | in[i + 3];
                u = 0x10000 + ((u - 0xD800) << 10) + (v - 0xDC00);
                i += 2;
            }
            if (u == '\n' || u == '\r')
                MdPutC(&b, '\r');
            else
                MdPutU(&b, u);
        }
    } else if (!IsUTF8(in, n)) {
        /* Windows' code page, if it has its curly quotes and none of the
           Mac's; otherwise Mac Roman, as it is */
        long win = 0, mac = 0;
        for (i = 0; i < n; i++) {
            if (in[i] >= 0x91 && in[i] <= 0x97)
                win++;
            if (in[i] >= 0xD2 && in[i] <= 0xD5)
                mac++;
        }
        if (win > 0 && mac == 0) {
            for (i = 0; i < n; i++) {
                if (in[i] == '\n' && i > 0 && in[i - 1] == '\r')
                    continue;
                if (in[i] == '\n')
                    MdPutC(&b, '\r');
                else if (in[i] < 0x80)
                    MdPutC(&b, in[i]);
                else
                    MdPutU(&b, FromCP(in[i]));
            }
        }
    }
    if (b.p == NULL && !b.err) {
        unsigned char *raw = (unsigned char *)malloc(n + 1);
        if (raw)
            memcpy(raw, in, n);
        BigRoom(all, 0);
        *room = false;
        *m = n;
        return raw ? FileLetters(raw, m) : NULL;
    }
    BigRoom(all, 0);
    *room = true;
    if (b.err) {
        BigRoom(b.p, 0);
        return NULL;
    }
    *m = b.n;
    return b.p;
}

static Boolean Blank(const unsigned char *t, long n)
{
    long i;
    for (i = 0; i < n; i++)
        if (t[i] != ' ' && t[i] != '\t')
            return false;
    return true;
}

static void ParseText(const unsigned char *t, long n, Boolean markdown, Paras *ps)
{
    long i, lines = 0, blanks = 0, ls;
    Boolean perLine;
    Buf para = { 0 };

    long trail = 0, longLines = 0;
    for (ls = 0, i = 0; i <= n; i++)
        if (i == n || t[i] == '\r') {
            lines++;
            if (Blank(t + ls, i - ls))
                blanks++, trail++;
            else {
                trail = 0;
                if (i - ls > 100)
                    longLines++;
            }
            ls = i + 1;
        }
    lines -= trail;                     /* blank lines at the end don't count */
    blanks -= trail;
    /* a line a paragraph: few blank lines, or lines too long to be a
       hard-wrapped page's */
    perLine = !markdown && lines - blanks > 3 &&
              (blanks * 8 <= lines - blanks || longLines * 2 > lines - blanks);
    for (ls = 0, i = 0; i <= n; i++) {
        long le;
        if (i < n && t[i] != '\r')
            continue;
        le = i;
        if (perLine) {
            if (!Blank(t + ls, le - ls))
                AddPara(ps, t + ls, le - ls, 0);
        } else if (Blank(t + ls, le - ls)) {
            if (para.n)
                AddPara(ps, para.p, para.n, 0);
            para.n = 0;
        } else {
            long a = ls, e = le;
            if (!markdown)          /* a hard-wrapped line joins the last */
                while (a < e && (t[a] == ' ' || t[a] == '\t'))
                    a++;
            /* a Markdown heading is a paragraph of its own */
            if (markdown && t[a] == '#' && para.n) {
                AddPara(ps, para.p, para.n, 0);
                para.n = 0;
            }
            if (para.n)
                MdPutC(&para, markdown ? '\n' : ' ');
            MdPut(&para, t + a, e - a);
            if (markdown && t[a] == '#') {
                AddPara(ps, para.p, para.n, 0);
                para.n = 0;
            }
        }
        ls = i + 1;
    }
    if (para.n)
        AddPara(ps, para.p, para.n, 0);
    BigRoom(para.p, 0);
}

/* ---- chapters ---- */

static unsigned char Lower(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    switch (c) {                        /* Mac Roman's capitals with accents */
    case 0x83: return 0x8E;             /* É */
    case 0xEA: return 0x92;             /* Í */
    case 0xEE: return 0x97;             /* Ó */
    case 0xE7: return 0x87;             /* Á */
    }
    return c;
}

static Boolean IsLetter(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0x80 && c <= 0x9F) ||
           (c >= 0xAE && c <= 0xAF) || (c >= 0xBE && c <= 0xBF) || (c >= 0xCB && c <= 0xCF) ||
           c == 0xD8 || c == 0xD9 || (c >= 0xE5 && c <= 0xEF) || (c >= 0xF1 && c <= 0xF4);
}

/* t without ** and * around it, and without a Markdown heading's #s */
static void Bare(const unsigned char *t, long n, unsigned char *o, long *m)
{
    long i, k = 0;
    while (n > 0 && *t == '#')
        t++, n--;
    for (i = 0; i < n; i++)
        if (t[i] == '*' || (t[i] == '_' && (i == 0 || i == n - 1)))
            ;
        else if (t[i] == '\\' && i + 1 < n && (t[i + 1] == '*' || t[i + 1] == '_'))
            o[k++] = t[++i];
        else
            o[k++] = t[i];
    i = 0;
    while (i < k && o[i] == ' ')
        i++;
    memmove(o, o + i, k - i);
    k -= i;
    while (k > 0 && o[k - 1] == ' ')
        k--;
    if (k > 2 && o[0] == '_' && o[k - 1] == '_') {   /* underlined, inside bold */
        k -= 2;
        memmove(o, o + 1, k);
    }
    *m = k;
}

static const char *const kSpelled[] = {
    "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
    "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen",
    "eighteen", "nineteen", "twenty", "thirty", "forty", "fifty", "sixty",
    "seventy", "eighty", "ninety", "hundred", "first", "second", "third", "last", NULL
};

/* a number at t: "12", "XII", "Twelve", "Twenty-One"; its length, or 0 */
static long NumberAt(const unsigned char *t, long n)
{
    long i = 0, k;
    short w;
    if (n > 0 && t[0] >= '0' && t[0] <= '9') {
        while (i < n && i < 4 && t[i] >= '0' && t[i] <= '9')
            i++;
        return i < n && t[i] >= '0' && t[i] <= '9' ? 0 : i;
    }
    for (k = 0; k < n && k < 8 && strchr("ivxlcIVXLC", t[k]) && t[k]; k++)
        ;
    if (k > 0 && (k == n || !IsLetter(t[k])))
        return k;
    for (;;) {
        Boolean found = false;
        for (w = 0; kSpelled[w]; w++) {
            long m = (long)strlen(kSpelled[w]);
            if (i + m <= n) {
                long j;
                for (j = 0; j < m && Lower(t[i + j]) == (unsigned char)kSpelled[w][j]; j++)
                    ;
                if (j == m && (i + m == n || !IsLetter(t[i + m]))) {
                    i += m;
                    found = true;
                    break;
                }
            }
        }
        if (!found)
            return i;
        if (i < n && (t[i] == '-' || t[i] == ' ') && i + 1 < n && IsLetter(t[i + 1])) {
            long save = i;
            i++;
            {
                long more = 0;
                for (w = 0; kSpelled[w] && !more; w++) {
                    long m = (long)strlen(kSpelled[w]), j;
                    for (j = 0; j < m && i + j < n && Lower(t[i + j]) == (unsigned char)kSpelled[w][j]; j++)
                        ;
                    if (j == m && (i + m == n || !IsLetter(t[i + m])))
                        more = 1;
                }
                if (!more)
                    return save;
            }
        } else
            return i;
    }
}

static const char *const kChapterWords[] = {
    "chapter", "prologue", "epilogue", "part", "book", "interlude",
    "chapitre", "\x8Epilogue", "partie", "cap\x92tulo", "capitulo", "pr\x97logo",
    "prologo", "ep\x92logo", "epilogo", "parte", "capitolo", "kapitel", "prolog",
    "epilog", "teil", "hoofdstuk", "proloog", "epiloog", "deel", NULL
};

/* the chapter word t starts with: its length, or 0 */
static long ChapterWord(const unsigned char *t, long n, short *which)
{
    short w;
    for (w = 0; kChapterWords[w]; w++) {
        long m = (long)strlen(kChapterWords[w]), j;
        if (m > n)
            continue;
        for (j = 0; j < m && Lower(t[j]) == (unsigned char)kChapterWords[w][j]; j++)
            ;
        if (j == m && (m == n || !IsLetter(t[m]))) {
            *which = w;
            return m;
        }
    }
    return 0;
}

static Boolean ReadsAsSentence(const unsigned char *t, long n)
{
    long words = 1, i;
    while (n > 0 && strchr("\"')\xD3\xD5", t[n - 1]) && t[n - 1])
        n--;
    if (n == 0 || !strchr(".!?\xC9", t[n - 1]) || !t[n - 1])
        return false;
    for (i = 0; i < n; i++)
        if (t[i] == ' ')
            words++;
    return words > 2;
}

static Boolean Numeralish(const unsigned char *t, long n)
{
    long k;
    if (n > 0 && t[n - 1] == '.')
        n--;
    k = NumberAt(t, n);
    return k > 0 && k == n && (t[0] < '0' || t[0] > '9' || n <= 3);
}

/* What heading line t (bare) gives as a chapter's title, into o (Pascal,
   at most 200): "Chapter 7: The Mill" gives "The Mill", "Chapter 7"
   nothing, "Prologue" itself, "Part Two" itself. True if it is a numbered
   chapter's line at all. */
static Boolean NumberedHeading(const unsigned char *t, long n, Boolean numerals, unsigned char *o)
{
    short which;
    long k = ChapterWord(t, n, &which), j;
    o[0] = 0;
    if (k > 0) {
        /* chapter, chapitre, capitulo...: a number, then maybe a title */
        static const signed char chapterKind[] = { 0, 6, 9, 10, 16, 17, 21, -1 };
        /* part, book, partie, parte, teil, deel: a number */
        static const signed char partKind[] = { 3, 4, 8, 15, 20, 24, -1 };
        short q;
        Boolean chapter = false, part = false;
        if (n >= 60 || ReadsAsSentence(t, n))
            return false;
        for (q = 0; chapterKind[q] >= 0; q++)
            chapter |= which == chapterKind[q];
        for (q = 0; partKind[q] >= 0; q++)
            part |= which == partKind[q];
        if (!chapter) {
            if (part) {
                j = k;
                while (j < n && t[j] == ' ')
                    j++;
                if (j == n || NumberAt(t + j, n - j) == 0)
                    return false;   /* "Part of it" */
            }
            memcpy(o + 1, t, n > 200 ? 200 : n);    /* Prologue, Part Two: as it is */
            o[0] = (unsigned char)(n > 200 ? 200 : n);
            return true;
        }
        while (k < n && t[k] == ' ')
            k++;
        j = NumberAt(t + k, n - k);
        if (j == 0 && k < n && t[k] != ':')
            return false;               /* "Chapter and verse" */
        k += j;
        while (k < n && strchr(" :.-\xD0\xD1", t[k]) && t[k])
            k++;
        memcpy(o + 1, t + k, n - k > 200 ? 200 : n - k);
        o[0] = (unsigned char)(n - k > 200 ? 200 : n - k);
        return true;
    }
    return numerals && Numeralish(t, n);
}

static Boolean SceneBreak(const unsigned char *t, long n)
{
    long i, marks = 0;
    if (n == 0)
        return false;
    for (i = 0; i < n; i++) {
        unsigned char c = t[i];
        if (c == ' ')
            continue;
        if (!strchr("*#~-\xA5\xD0\xD1", c) || !c)  /* * # ~ - bullet, dashes */
            return false;
        marks++;
    }
    return marks >= 1 && marks <= 7;
}

/* "by Jane Doe": its name's start and length, or 0 */
static long Byline(const unsigned char *t, long n, long *at)
{
    if (n > 3 && n < 64 && Lower(t[0]) == 'b' && Lower(t[1]) == 'y' && t[2] == ' ') {
        *at = 3;
        while (*at < n && t[*at] == ' ')
            (*at)++;
        return n - *at > 1 ? n - *at : 0;
    }
    return 0;
}

static Boolean AllCaps(const unsigned char *t, long n)
{
    long i, caps = 0;
    for (i = 0; i < n; i++) {
        if (t[i] >= 'a' && t[i] <= 'z')
            return false;
        if (t[i] >= 'A' && t[i] <= 'Z')
            caps++;
    }
    return caps >= 2;
}

static Boolean Within(const unsigned char *h, long hn, const unsigned char *x, long xn)
{
    long i;
    for (i = 0; i + xn <= hn; i++)
        if (memcmp(h + i, x, xn) == 0)
            return 1;
    return 0;
}

typedef struct {
    unsigned char title[256];
    long first, n;              /* its paragraphs, by number */
} Chap;

typedef struct {
    Chap *c;
    long n, cap;
    Boolean err;                /* no memory for one */
} Chaps;

static void NewChap(Chaps *cs, const unsigned char *title, long first)
{
    if (cs->n == cs->cap) {
        long c = cs->cap ? cs->cap * 2 : 64;
        Chap *q = (Chap *)realloc(cs->c, c * sizeof(Chap));
        if (!q) {
            cs->err = true;
            return;
        }
        cs->c = q;
        cs->cap = c;
    }
    memcpy(cs->c[cs->n].title, title, title[0] + 1);
    cs->c[cs->n].first = first;
    cs->c[cs->n].n = 0;
    cs->n++;
}

/* Paragraph i's text without its marks, if it is short: its length, or 0 */
static long Line(Paras *ps, long i, unsigned char *bare)
{
    long m = 0;
    if (i < ps->n && ps->p[i].len > 0 && ps->p[i].len < 200)
        Bare(PText(ps, i), ps->p[i].len, bare, &m);
    return m;
}

/* the next paragraph with something in it */
static long NextPara(Paras *ps, long i)
{
    for (i++; i < ps->n && ps->p[i].len == 0; i++)
        ;
    return i;
}

/* A short centred line that could be a chapter's name: words, not a
   sentence, a scene break or a byline. */
static Boolean NameLine(Paras *ps, long i, unsigned char *bare)
{
    long m, k, at, letters = 0;
    if (i >= ps->n || !(ps->p[i].flags & pCentre) || (ps->p[i].flags & (pHead | pTitle)))
        return false;
    m = Line(ps, i, bare);
    if (m < 2 || m > 100 || Byline(bare, m, &at) || Within(bare, m, (const unsigned char *)"^[", 2))
        return false;
    for (k = 0; k < m; k++)
        if (bare[k] == '\n')
            return false;
        else if (IsLetter(bare[k]))
            letters++;
    /* "Who Goes There?" and "There Is a Tide..." are names; "He slept." isn't */
    if (bare[m - 1] == '.' && bare[m - 2] != '.' && !AllCaps(bare, m))
        return false;
    return letters >= 2;
}

/* A page that opens with such a line, and then its text (or, the line
   having a page to itself, a page of text): not a title page or a
   dedication, where more centred lines, or a heading, follow. */
static Boolean NamedPage(Paras *ps, long i, unsigned char *bare)
{
    long j;
    if (!(ps->p[i].flags & pBreak) || !NameLine(ps, i, bare))
        return false;
    j = NextPara(ps, i);
    return j < ps->n && !(ps->p[j].flags & (pCentre | pHead | pTitle));
}

/* What starts a chapter at a page break: any; only one whose first line is
   centred (the book's chapters have headings: a break may be a part's page,
   but as often a note's or a picture's); only a named page (NamedPage). */
enum { kNoBreaks, kAnyBreak, kCentredBreaks, kNamedBreaks };

static short BreakRule(Paras *ps, Boolean numerals, unsigned char *bare)
{
    long i, m, heads = 0, plain = 0, named = 0;
    unsigned char t[256];
    for (i = 0; i < ps->n; i++) {
        Para *p = &ps->p[i];
        m = Line(ps, i, bare);
        if ((p->flags & (pHead | pTitle)) || (m > 0 && NumberedHeading(bare, m, numerals, t)))
            heads++;
        else if (NamedPage(ps, i, bare))
            named++;
        else if (p->flags & pBreak)
            plain++;
    }
    if (heads >= 5 && heads * 2 >= plain + named)
        return kCentredBreaks;
    return named >= 3 && named * 3 >= plain ? kNamedBreaks : kAnyBreak;
}

/* use[i]: paragraph i's part: 0 text, 1 a heading (left out), 2 a scene
   break */
static void Chapterize(Paras *ps, short breaks, Boolean numerals, Chaps *cs,
                       unsigned char *use, unsigned char *bare)
{
    long i, m;
    Boolean last = false, open = false, named = false;
    unsigned char t[256];
    cs->n = 0;
    for (i = 0; i < ps->n; i++) {
        Para *p = &ps->p[i];
        Boolean md = p->len > 1 && PText(ps, i)[0] == '#' &&
                     (PText(ps, i)[1] == ' ' || PText(ps, i)[1] == '#');
        Boolean head, page = false, brk = breaks != kNoBreaks && (p->flags & pBreak);
        if (brk && breaks == kCentredBreaks && open)
            brk = (p->flags & (pCentre | pHead | pTitle)) != 0;
        if (brk && breaks == kNamedBreaks) {
            page = NamedPage(ps, i, bare);
            if (open && !page)
                brk = false;
        }
        m = 0;
        if (md || p->len < 200 || (p->flags & (pHead | pTitle)))
            Bare(PText(ps, i), p->len, bare, &m);
        head = md || (p->flags & (pHead | pTitle)) ||
               (p->len < 200 && NumberedHeading(bare, m, numerals, t));
        use[i] = 0;
        /* the name under a bare "Chapter 7" or "ONE" (one called "Last" too,
           though that can be a number: "Chapter the Last") */
        if (head && last && named && m == 4 && Lower(bare[0]) == 'l' && Lower(bare[1]) == 'a' &&
            Lower(bare[2]) == 's' && Lower(bare[3]) == 't')
            head = false;
        if (!head && !brk && last && named && NameLine(ps, i, bare)) {
            Chap *c = &cs->c[cs->n - 1];
            c->title[0] = (unsigned char)m;
            memcpy(c->title + 1, bare, m);
            use[i] = 1;
            named = false;
            continue;
        }
        if (head || page) {
            Boolean number = p->len < 200 && NumberedHeading(bare, m, numerals, t);
            if (!number) {              /* (a styled heading can still be "Chapter 7: ...") */
                long k = m > 200 ? 200 : m;
                memcpy(t + 1, bare, k);
                t[0] = (unsigned char)k;
            }
            use[i] = 1;
            if (last && open && cs->c[cs->n - 1].n == 0 && !brk) {
                /* a heading right after another: its title grows */
                Chap *c = &cs->c[cs->n - 1];
                if (t[0]) {
                    if (c->title[0] && c->title[0] + 3 + t[0] < 250) {
                        c->title[++c->title[0]] = ' ';
                        c->title[++c->title[0]] = 0xD1;     /* an em dash */
                        c->title[++c->title[0]] = ' ';
                    }
                    if (c->title[0] + t[0] < 250) {
                        memcpy(c->title + 1 + c->title[0], t + 1, t[0]);
                        c->title[0] += t[0];
                    }
                    named = false;
                }
                continue;
            }
            NewChap(cs, t, i + 1);
            if (cs->err)
                return;                 /* no room for it: there may be no chapter at all */
            open = true;
            last = true;
            named = number && t[0] == 0;
            continue;
        }
        if (brk || !open) {
            t[0] = 0;
            NewChap(cs, t, i);
            if (cs->err)
                return;
            open = true;
        }
        if (p->len == 0 && last) {      /* nothing yet under the heading */
            cs->c[cs->n - 1].first = i + 1;
            continue;
        }
        last = false;
        if (SceneBreak(PText(ps, i), p->len))
            use[i] = 2;
        cs->c[cs->n - 1].n = i - cs->c[cs->n - 1].first + 1;
    }
}

/* "12. The Mill": the number, and where the title starts; or 0. "12 The
   Mill" too, if 12 is the next number. */
static long LeadNumber(const unsigned char *t, long n, long next, long *at)
{
    long i = 0, v = 0;
    while (i < n && i < 3 && t[i] >= '0' && t[i] <= '9')
        v = v * 10 + t[i++] - '0';
    if (i == 0)
        return 0;
    while (i < n && t[i] == ' ')
        i++;
    if (i >= n)
        return 0;
    if (strchr(".):", t[i]) && t[i])
        i++;
    else if (v != next || t[i - 1] != ' ')
        return 0;
    while (i < n && t[i] == ' ')
        i++;
    *at = i;
    return i < n ? v : 0;
}

/* Titles numbered by hand, 1, 2, 3 all the way (from 1 again, perhaps, in
   each part), lose their numbers: Nova numbers chapters. */
static void DropNumbers(Chaps *cs)
{
    long k, at = 0, v, was = 0, count = 0;
    for (k = 0; k < cs->n; k++)
        if ((v = LeadNumber(cs->c[k].title + 1, cs->c[k].title[0], was + 1, &at)) > 0) {
            if (v != was + 1 && v != 1)
                return;
            was = v;
            count++;
        }
    if (count < 3)
        return;
    for (was = 0, k = 0; k < cs->n; k++) {
        unsigned char *t = cs->c[k].title;
        if ((v = LeadNumber(t + 1, t[0], was + 1, &at)) > 0) {
            was = v;
            memmove(t + 1, t + 1 + at, t[0] - at);
            t[0] -= (unsigned char)at;
        }
    }
}

static long Words(Paras *ps, unsigned char *use)
{
    long i, j, w = 0;
    for (i = 0; i < ps->n; i++)
        if (use[i] == 0) {
            const unsigned char *t = PText(ps, i);
            Boolean in = false;
            for (j = 0; j < ps->p[i].len; j++) {
                Boolean sp = t[j] == ' ' || t[j] == '\n';
                if (!sp && !in)
                    w++;
                in = !sp;
            }
        }
    return w;
}

/* letters and digits only, lower case: to compare a title with a name */
static long Squash(const unsigned char *t, long n, unsigned char *o)
{
    long i, k = 0;
    for (i = 0; i < n; i++)
        if (IsLetter(t[i]) || (t[i] >= '0' && t[i] <= '9'))
            o[k++] = Lower(t[i]);
    return k;
}

long ManuscriptIn(unsigned char *in, long n, const unsigned char *fileName,
                  unsigned char **out, MsFound *found)
{
    Paras ps;
    Chaps cs = { 0 };
    Buf o = { 0 };
    unsigned char *use = NULL, *bare = NULL, *text = NULL, *all = in;
    long i, k, m, numerals = 0, skipTo = 0, most = 0;
    Boolean markdown = false;
    short rule;
    long fn = fileName ? fileName[0] : 0;

    memset(&ps, 0, sizeof(ps));
    memset(found, 0, sizeof(*found));
    *out = NULL;
    if (fn > 3 && fileName[fn - 2] == '.' && Lower(fileName[fn - 1]) == 'm' && Lower(fileName[fn]) == 'd')
        markdown = true;
    if (fn > 9 && memcmp(fileName + fn - 8, ".markdown", 9) == 0)
        markdown = true;
    while (n > 0 && in[0] == 0xEF && n >= 3 && in[1] == 0xBB && in[2] == 0xBF)
        in += 3, n -= 3;
    if (n >= 5 && memcmp(in, "{\\rtf", 5) == 0) {
        ParseRtf(in, n, &ps);
        BigRoom(all, 0);
    } else {
        long tn;
        Boolean room;
        text = TextLetters(all, in, n, &tn, &room);
        if (!text)
            return -1;
        ParseText(text, tn, markdown, &ps);
        if (room)
            BigRoom(text, 0);
        else
            free(text);
    }
    if (ps.err || ps.pool.err)
        goto fail;

    use = (unsigned char *)calloc(ps.n + 1, 1);
    for (i = 0; i < ps.n; i++)
        if (ps.p[i].len > most)
            most = ps.p[i].len;
    bare = (unsigned char *)malloc(most + 1);
    if (!use || !bare)
        goto fail;

    /* bare numbers are chapters' only if there are at least two */
    for (i = 0; i < ps.n; i++) {
        if (ps.p[i].len >= 200)
            continue;
        Bare(PText(&ps, i), ps.p[i].len, bare, &m);
        if (Numeralish(bare, m))
            numerals++;
    }

    /* the title page: a Title-styled first line, or a short one that is
       the file's name, in capitals, or before a byline; then "by ..." */
    {
        long first = 0;
        while (first < ps.n && ps.p[first].len == 0)
            first++;
        if (first < ps.n) {
            unsigned char sq1[256], sq2[256], b2[256];
            long l1, l2, nameAt, nameLen = 0, by;
            Boolean titled = false, nextHead = false;
            Bare(PText(&ps, first), ps.p[first].len > 250 ? 250 : ps.p[first].len, bare, &m);
            l1 = Squash(bare, m, sq1);
            l2 = fileName ? Squash(fileName + 1, fn, sq2) : 0;
            if (first + 1 < ps.n) {
                long bm;
                unsigned char t[256];
                Bare(PText(&ps, first + 1), ps.p[first + 1].len > 250 ? 250 : ps.p[first + 1].len, b2, &bm);
                nameLen = Byline(b2, bm, &nameAt);
                /* the line before the first chapter's heading, short and
                   not a sentence: the title, as a byline would make it */
                if (nameLen == 0 && m < 60 && ps.p[first + 1].len < 200 &&
                    ((ps.p[first + 1].flags & pHead) ||
                     (ps.p[first + 1].len > 1 && PText(&ps, first + 1)[0] == '#') ||
                     NumberedHeading(b2, bm, numerals >= 2, t)))
                    nextHead = true;
            }
            if (l1 == 8 && memcmp(sq1, "contents", 8) == 0)
                skipTo = first + 1;     /* a contents page's heading, its lines gone */
            else if ((ps.p[first].flags & pTitle) ||
                (m > 0 && m < 90 && !strchr(".!?", bare[m - 1]) &&
                 !(ps.p[first].len > 1 && PText(&ps, first)[0] == '#' && PText(&ps, first)[1] == '#') &&
                 ((l1 > 3 && l2 >= l1 && Within(sq2, l2, sq1, l1)) || nameLen > 0 || nextHead ||
                  /* capitals: but a heading with text under it is a chapter's */
                  (AllCaps(bare, m) && m < 60 &&
                   (!(ps.p[first].flags & pHead) || first + 1 >= ps.n ||
                    (ps.p[first + 1].flags & (pHead | pCentre | pBreak))))))) {
                unsigned char t[256];
                /* not if it's the first chapter's own heading */
                if ((ps.p[first].flags & pTitle) || !NumberedHeading(bare, m, numerals >= 2, t)) {
                    memcpy(found->title + 1, bare, m > 200 ? 200 : m);
                    found->title[0] = (unsigned char)(m > 200 ? 200 : m);
                    titled = true;
                    skipTo = first + 1;
                }
            }
            by = titled ? first + 1 : first;
            if (by < ps.n) {
                long bm;
                Bare(PText(&ps, by), ps.p[by].len > 250 ? 250 : ps.p[by].len, b2, &bm);
                nameLen = Byline(b2, bm, &nameAt);
                if (nameLen > 0) {
                    memcpy(found->author + 1, b2 + nameAt, nameLen > 63 ? 63 : nameLen);
                    found->author[0] = (unsigned char)(nameLen > 63 ? 63 : nameLen);
                    skipTo = by + 1;
                }
            }
        }
    }
    /* what came before is off the page: a paragraph that is gone */
    if (skipTo > 0) {
        memmove(ps.p, ps.p + skipTo, (ps.n - skipTo) * sizeof(Para));
        ps.n -= skipTo;
        if (ps.n > 0)
            ps.p[0].flags &= ~pBreak;
    }

    Chapterize(&ps, rule = BreakRule(&ps, numerals >= 2, bare), numerals >= 2, &cs, use, bare);
    if (rule == kAnyBreak && cs.n > 6 && Words(&ps, use) / cs.n < 250)
        Chapterize(&ps, kNoBreaks, numerals >= 2, &cs, use, bare);
    DropNumbers(&cs);

    /* the book's Markdown */
    for (k = 0; k < cs.n; k++) {
        Chap *c = &cs.c[k];
        MdPutS(&o, c->title[0] ? "# " : "#");
        MdPut(&o, c->title + 1, c->title[0]);
        MdPutS(&o, "\n\n");
        for (i = c->first; i < c->first + c->n; i++) {
            if (use[i] == 1 || ps.p[i].len == 0)
                continue;
            if (use[i] == 2)
                MdPutS(&o, "***");
            else {
                const unsigned char *t = PText(&ps, i);
                /* a line Markdown would take for something else */
                if (ps.p[i].len > 1 && t[0] == '#' && (t[1] == ' ' || t[1] == '#'))
                    MdPutC(&o, '\\');
                MdPut(&o, t, ps.p[i].len);
            }
            MdPutS(&o, "\n\n");
        }
    }
    if (cs.n == 0)
        MdPutS(&o, "#\n\n");
    if (o.err || cs.err)
        goto fail;
    found->chapters = cs.n ? cs.n : 1;
    free(cs.c);
    free(use);
    free(bare);
    free(ps.p);
    BigRoom(ps.pool.p, 0);
    while (o.n > 0 && o.p[o.n - 1] == '\n')
        o.n--;
    MdPutC(&o, '\n');
    MdPutC(&o, 0);                        /* a sentinel, for ImportMarkdown */
    o.n--;
    *out = o.p;
    return o.n;

fail:
    free(cs.c);
    free(use);
    free(bare);
    free(ps.p);
    BigRoom(ps.pool.p, 0);
    BigRoom(o.p, 0);
    return -1;
}
