/*
 * export.c - File > Export: the book as RTF (to read, or in manuscript
 * format), plain text, Markdown, HTML or EPUB, each in one file.
 *
 * All but Markdown read the book the way Print Manuscript does (through
 * Visible: marks hidden, [[placeholders]] left out) and walk it as a
 * title, chapters ("# " paragraphs), subheadings, paragraphs, scene
 * breaks, quotes and list items; each format turns those into its own
 * markup. Markdown is the book's own text, marks and all, in one file
 * (a book folder's chapters joined).
 *
 * Nova keeps text in Mac Roman, but these files are mostly for modern
 * computers: text, Markdown, HTML and EPUB are written in UTF-8 with LF
 * line ends; RTF writes each accented letter or curly quote both as
 * Unicode (\u, for modern programs) and as its Mac Roman byte (\', for
 * classic ones such as Word 5 and ClarisWorks, which skip the \u). Every
 * file gets its extension (".rtf", ".txt", ".md", ".html", ".epub"), so
 * it opens anywhere, and a Mac type and creator, so it opens here.
 *
 * An EPUB is a zip of XHTML files: the zip is written uncompressed
 * ("stored"), which EPUB allows, so all it needs is each file's CRC-32.
 *
 * A Word file is the RTF, made into .docx (word.c).
 *
 * A NEO book is a folder of files (neoout.c writes them; ExportNeo, here,
 * makes them).
 */
#include "nova.h"
#include "neoout.h"

/* ---------------------------------------------------------------- output */

enum { kEncRaw, kEncUtf8, kEncXml, kEncRtf };

static struct {
    short           ref;
    OSErr           err;
    short           enc;            /* how OChar writes a character */
    Boolean         mem;            /* into m (an EPUB's file) or the file */
    unsigned char  *m;
    long            mlen, mcap;
    long            flen;           /* bytes written to the file so far */
    long            blen;
    unsigned char   buf[8192];
} O;

static void OFlush(void)
{
    long c = O.blen;
    if (!O.err && c > 0)
        if ((O.err = FSWrite(O.ref, &c, O.buf)) == noErr && c != O.blen)
            O.err = ioErr;              /* only part of it */
    O.flen += O.blen;
    O.blen = 0;
}

static void OByte(unsigned char b)
{
    if (O.err)
        return;
    if (O.mem) {
        if (O.mlen == O.mcap) {
            long cap = O.mcap ? O.mcap * 2 : 16384;
            unsigned char *p = (unsigned char *)realloc(O.m, cap);
            if (!p) {
                O.err = memFullErr;
                return;
            }
            O.m = p;
            O.mcap = cap;
        }
        O.m[O.mlen++] = b;
    } else {
        if (O.blen == (long)sizeof(O.buf))
            OFlush();
        O.buf[O.blen++] = b;
    }
}

static void OBytes(const void *p, long n)
{
    const unsigned char *b = (const unsigned char *)p;
    while (n > 0 && !O.err) {
        /* as much as there is room for now; OByte makes more */
        long m = O.mem ? O.mcap - O.mlen : (long)sizeof(O.buf) - O.blen;
        if (m > n)
            m = n;
        if (m > 1) {
            if (O.mem) {
                memcpy(O.m + O.mlen, b, m);
                O.mlen += m;
            } else {
                memcpy(O.buf + O.blen, b, m);
                O.blen += m;
            }
            b += m;
            n -= m;
        } else {
            OByte(*b++);
            n--;
        }
    }
}

/* ASCII markup, as it is */
static void OC(const char *s)
{
    OBytes(s, (long)strlen(s));
}

static void ONum(long n)
{
    char t[16];
    int k = 0;
    if (n < 0) {
        OByte('-');
        n = -n;
    }
    do {
        t[k++] = '0' + n % 10;
        n /= 10;
    } while (n);
    while (k)
        OByte(t[--k]);
}

static void OUtf8(unsigned char c)
{
    unsigned short u;
    if (c < 0x80) {
        OByte(c);
        return;
    }
    u = kRoman[c - 0x80];
    if (u < 0x800) {
        OByte(0xC0 | (u >> 6));
        OByte(0x80 | (u & 0x3F));
    } else {
        OByte(0xE0 | (u >> 12));
        OByte(0x80 | ((u >> 6) & 0x3F));
        OByte(0x80 | (u & 0x3F));
    }
}

/* one character of the book's text, in the current encoding */
static void OChar(unsigned char c)
{
    static const char hex[] = "0123456789abcdef";
    switch (O.enc) {
    case kEncRaw:
        OByte(c);
        break;
    case kEncUtf8:
        OUtf8(c);
        break;
    case kEncXml:
        if (c == '&')       OC("&amp;");
        else if (c == '<')  OC("&lt;");
        else if (c == '>')  OC("&gt;");
        else if (c == '"')  OC("&quot;");
        else                OUtf8(c);
        break;
    case kEncRtf:
        if (c == '\\' || c == '{' || c == '}') {
            OByte('\\');
            OByte(c);
        } else if (c < 0x80) {
            OByte(c);
        } else {
            long u = kRoman[c - 0x80];
            OC("\\u");
            ONum(u > 32767 ? u - 65536 : u);
            OC("\\'");
            OByte(hex[c >> 4]);
            OByte(hex[c & 15]);
        }
        break;
    }
}

/* a character Mac Roman lacks, kept in the text as "&#x142;" */
static void OUnicode(unsigned long u)
{
    unsigned char t[4];
    short k, i;
    switch (O.enc) {
    case kEncUtf8:
    case kEncXml:
        k = PutUTF8(u, t);
        for (i = 0; i < k; i++)
            OByte(t[i]);
        break;
    case kEncRtf:               /* \u takes 16 bits: two halves above that */
        if (u > 0xFFFF) {
            u -= 0x10000;
            OC("\\u");
            ONum((long)(0xD800 + (u >> 10)) - 65536);
            OC("?");
            u = 0xDC00 + (u & 0x3FF);
        }
        OC("\\u");
        ONum(u > 32767 ? (long)u - 65536 : (long)u);
        OC("?");
        break;
    }
}

static void OText(const unsigned char *c, long n)
{
    static unsigned char odd[256];      /* letters some encoding writes otherwise */
    unsigned long u;
    short k;
    if (!odd[0]) {
        for (k = 0; k < 256; k++)
            odd[k] = k < ' ' || k >= 0x7F || k == '&' || k == '<' || k == '>' || k == '"' ||
                     k == '\\' || k == '{' || k == '}';
    }
    while (n > 0) {
        if (!odd[*c]) {                 /* plain letters, all together */
            const unsigned char *from = c;
            while (n > 0 && !odd[*c])
                c++, n--;
            OBytes(from, c - from);
            continue;
        }
        if (*c == '&' && O.enc != kEncRaw && (k = EntityAt(c, n, &u)) != 0) {
            OUnicode(u);
            c += k;
            n -= k;
            continue;
        }
        OChar(*c++);
        n--;
    }
}

static void OPStr(const unsigned char *p)
{
    OText(p + 1, p[0]);
}

/* ---------------------------------------------------------------- the book

   Walk() reads the book and calls the format's functions in turn. */

enum { kListNone, kListBullet, kListNumber };

typedef struct {
    void (*begin)(void);
    void (*chapter)(short num, const unsigned char *c, const unsigned char *s, long n);
    void (*heading)(short level, const unsigned char *c, const unsigned char *s, long n);
    /* kind: PK_BODY, PK_FLUSH (first is then true), PK_QUOTE, PK_POEM
       (X.gap says what stands before it) or PK_LIST (with list and
       skip, the length of its "• " or "1. ") */
    void (*para)(int kind, Boolean first, short list, short skip,
                 const unsigned char *c, const unsigned char *s, long n);
    void (*brk)(void);
    void (*end)(void);
    /* an omnibus' book: num, its title */
    void (*book)(short num, const unsigned char *c, const unsigned char *s, long n);
    /* a chapter's footnotes, at its end (X.end...); none: the format sets
       them where they are (RTF) */
    void (*notes)(void);
    /* a page with no heading starts: a shared one, or the book's own text
       after them (pages.c); label names it in an EPUB's contents */
    void (*page)(const unsigned char *label);
} Format;

static struct {
    short           kind;
    Str255          title, by;
    long            words;
    Boolean         chapters;
    short           list;           /* the list being written, for HTML */
    short           gap;            /* before this paragraph: kGapNone, kGapVerse
                                       (verse meets prose) or kGapStanza */
    Boolean         centre;         /* a dedication's paragraph (pages.c) */
    short           fk;             /* the paragraph's next footnote (VisibleNote) */
    unsigned char  *endC, *endS;    /* the chapter's footnotes so far, one after */
    long            endLen, endCap; /* another: endNum, endAt, endN */
    long           *endNum, *endAt;
    long            endN, endNCap;
} X;

/* footnote k of the paragraph Visible() last made, kept for the chapter's
   end */
static void EndAdd(short k)
{
    unsigned char *c, *st;
    long n, num;
    VisibleNote(k, &c, &st, &n, &num);
    if (X.endLen + n > X.endCap) {
        long cap = X.endCap + n + 1024;
        unsigned char *a = (unsigned char *)realloc(X.endC, cap), *b;
        if (!a)
            goto full;
        X.endC = a;
        b = (unsigned char *)realloc(X.endS, cap);
        if (!b)
            goto full;
        X.endS = b;
        X.endCap = cap;
    }
    if (X.endN >= X.endNCap) {
        long cap = X.endNCap + 32;
        long *a = (long *)realloc(X.endNum, cap * sizeof(long)), *b;
        if (!a)
            goto full;
        X.endNum = a;
        b = (long *)realloc(X.endAt, cap * sizeof(long));
        if (!b)
            goto full;
        X.endAt = b;
        X.endNCap = cap;
    }
    memcpy(X.endC + X.endLen, c, n);
    memcpy(X.endS + X.endLen, st, n);
    X.endAt[X.endN] = X.endLen;
    X.endNum[X.endN++] = num;
    X.endLen += n;
    return;
full:
    if (!O.err)
        O.err = memFullErr;             /* not a file with notes missing */
}

/* the chapter's footnotes written, if the format puts them at its end */
static void EndFlush(const Format *f)
{
    if (X.endN > 0 && f->notes)
        f->notes();
    X.endN = X.endLen = 0;
}

static void EndFree(void)
{
    free(X.endC);
    free(X.endS);
    free(X.endNum);
    free(X.endAt);
    X.endC = X.endS = NULL;
    X.endNum = X.endAt = NULL;
    X.endLen = X.endCap = X.endN = X.endNCap = 0;
}

/* note k of the chapter's: [*c, *c + *n), its styles, its number */
static void EndNote(long k, unsigned char **c, unsigned char **st, long *n, long *num)
{
    *c = X.endC + X.endAt[k];
    *st = X.endS + X.endAt[k];
    *n = (k + 1 < X.endN ? X.endAt[k + 1] : X.endLen) - X.endAt[k];
    *num = X.endNum[k];
}

enum { kGapNone, kGapVerse, kGapStanza };

/* a list item's mark: "• " (Visible's, for "- ") or "12. " */
static short ListMark(const unsigned char *c, long n, short *skip)
{
    long i = 0;
    *skip = 0;
    if (n >= 2 && c[0] == 0xA5 && c[1] == ' ') {
        *skip = 2;
        return kListBullet;
    }
    while (i < n && i < 9 && c[i] >= '0' && c[i] <= '9')
        i++;
    if (i > 0 && i + 1 < n && (c[i] == '.' || c[i] == ')') && c[i + 1] == ' ') {
        *skip = (short)(i + 2);
        return kListNumber;
    }
    return kListNone;
}

static void Walk(const Format *f)
{
    long len = BufLen(), s = 0, e, n;
    short num = 0, book = 0;
    Boolean first = true, empty = false;
    int last = PK_EMPTY;                /* the last paragraph given, for X.gap */

    f->begin();
    while (s <= len && !O.err) {
        ParaInfo *pi;
        int kind, at = PageStarts(s);
        unsigned char *c, *st;
        if (at >= 0 && gPages.p[at].bare && f->page) {
            EndFlush(f);
            f->page(gPages.p[at].label);
            first = true;
            empty = false;
            last = PK_H1;
        }
        X.centre = PageCentred(s) != 0;
        e = ParaEnd(s);
        pi = GetPara(s, e);
        kind = pi->kind;
        n = kind == PK_EMPTY ? 0 : Visible(pi);
        c = VisibleText();
        st = VisibleStyles();
        X.fk = 0;
        if (kind == PK_EMPTY)
            empty = true;
        if (kind == PK_BOOK || kind == PK_H1)
            EndFlush(f);                /* the chapter before: its notes */
        if (kind == PK_BOOK) {
            f->book(++book, c, st, n);
            num = 0;                    /* each book counts its chapters */
            first = true;
            last = kind;
        } else if (kind == PK_H1) {
            f->chapter(TitleIsUnnumbered(pi) ? 0 : ++num, c, st, n);
            first = true;
            last = kind;
        } else if (kind == PK_BREAK) {
            f->brk();
            first = true;
            last = kind;
        } else if (n > 0 || kind == PK_POEM) {
            if (kind == PK_H2 || kind == PK_H3) {
                f->heading(kind == PK_H2 ? 2 : 3, c, st, n);
                first = true;
            } else if (kind == PK_POEM && n == 0) {
                empty = true;           /* "|" alone: a stanza's end */
                s = e + 1;
                continue;
            } else {
                short skip = 0, list = kListNone;
                if (kind == PK_LIST)
                    list = ListMark(c, n, &skip);
                else if (kind != PK_QUOTE && kind != PK_POEM && kind != PK_FLUSH)
                    kind = PK_BODY;
                X.gap = kGapNone;
                if (kind == PK_POEM && last == PK_POEM)
                    X.gap = empty ? kGapStanza : kGapNone;
                else if ((kind == PK_POEM) != (last == PK_POEM) &&
                         (last == PK_POEM || last == PK_BODY || last == PK_FLUSH ||
                          last == PK_QUOTE || last == PK_LIST))
                    X.gap = kGapVerse;
                if (empty && kind == PK_FLUSH && last == PK_FLUSH && InPages(s))
                    X.gap = kGapStanza;     /* a copyright page's blank lines */
                f->para(kind, first || kind == PK_FLUSH, list, skip, c, st, n);
                X.gap = kGapNone;
                first = kind == PK_POEM;    /* prose after verse: flush, as on screen */
            }
            last = kind;
        }
        if (kind != PK_EMPTY)
            empty = false;
        if (f->notes) {
            short k;
            for (k = 0; kind != PK_EMPTY && k < VisibleNotes(); k++)
                EndAdd(k);
        }
        s = e + 1;
    }
    EndFlush(f);
    EndFree();
    f->end();
}

/* ---------------------------------------------------------------- RTF */

/* a footnote's own font and size: 10 point in a book, the manuscript's
   font at 12 point in a manuscript (DoExport) */
static const char *rtfFootFont = "\\f0\\fs20";

static void RtfRuns(const unsigned char *c, const unsigned char *s, long n)
{
    long i = 0, j;
    while (i < n) {
        for (j = i; j < n && s[j] == s[i]; j++)
            ;
        if (s[i] & S_FOOT) {
            /* footnotes: the word processor numbers them and sets them at
               the foot of the page */
            for (; i < j; i++) {
                unsigned char *fc, *fs;
                long fn, num;
                if (X.fk >= VisibleNotes())
                    continue;
                VisibleNote(X.fk++, &fc, &fs, &fn, &num);
                OC("{\\super\\chftn}{\\footnote\\pard\\plain\\s0");
                OC(rtfFootFont);
                OC("{\\super\\chftn} ");
                RtfRuns(fc, fs, fn);
                OC("}");
            }
            continue;
        }
        if (s[i]) {
            OByte('{');
            if (s[i] & ST_BOLD)   OC("\\b");
            if (s[i] & ST_ITALIC) OC("\\i");
            if (s[i] & S_STRIKE)  OC("\\strike");
            if (s[i] & S_UNDER)   OC("\\ul");
            OByte(' ');
            OText(c + i, j - i);
            OByte('}');
        } else {
            OText(c + i, j - i);
        }
        i = j;
    }
}

static void RtfStart(Boolean courier)
{
    O.enc = kEncRtf;
    OC("{\\rtf1\\mac\\ansicpg10000\\uc1\\deff");
    OC(courier ? "1" : "0");
    OC("\n{\\fonttbl{\\f0\\froman\\fcharset77 Times;}{\\f1\\fmodern\\fcharset77 Courier;}}\n");
    OC("{\\stylesheet{\\s0\\f0\\fs24 Normal;}"
       "{\\s1\\qc\\sb480\\sa240\\keepn\\b\\f0\\fs32 heading 1;}"
       "{\\s2\\qc\\sb360\\sa120\\keepn\\b\\f0\\fs28 heading 2;}"
       "{\\s3\\qc\\sb240\\sa120\\keepn\\i\\f0\\fs24 heading 3;}"
       "{\\s4\\qc\\sb2880\\sa240\\keepn\\b\\f0\\fs40 Title;}}\n");
    OC("{\\info{\\title ");
    OPStr(X.title);
    OByte('}');
    if (X.by[0]) {
        OC("{\\author ");
        OPStr(X.by);
        OByte('}');
    }
    OC(PaperA4() ? "}\n\\paperw11906\\paperh16838" : "}\n\\paperw12240\\paperh15840");
    OC("\\margl1440\\margr1440\\margt1440\\margb1440\\widowctrl\\ftnbj\n");
}

/* To read: Times, a title page of sorts, chapters as real headings (Word's
   navigation pane and outline see them), each on a new page. */

static Boolean rtfStarted;          /* the story has begun */

static void RBegin(void)
{
    RtfStart(false);
    OC("\\pard\\plain\\s4\\qc\\sb2880\\sa240\\keepn\\b\\f0\\fs40 ");
    OPStr(X.title);
    OC("\\par\n");
    if (X.by[0]) {
        OC("\\pard\\plain\\qc\\sa480\\f0\\fs28 by ");
        OPStr(X.by);
        OC("\\par\n");
    }
    rtfStarted = false;
}

static void RChapter(short num, const unsigned char *c, const unsigned char *s, long n)
{
    OC("\\pard\\plain\\s1\\qc\\pagebb\\sb1440\\sa480\\keepn\\b\\f0\\fs32");
    OC(g.omni ? "\\outlinelevel1 " : "\\outlinelevel0 ");   /* under its book */
    if (num) {
        OC("Chapter ");
        ONum(num);
        OC("\\line ");
    }
    RtfRuns(c, s, n);
    OC("\\par\n");
    rtfStarted = true;
}

static void RHeading(short level, const unsigned char *c, const unsigned char *s, long n)
{
    OC(level == 2 ? "\\pard\\plain\\s2\\qc\\sb360\\sa120\\keepn\\outlinelevel1\\b\\f0\\fs28 "
                  : "\\pard\\plain\\s3\\qc\\sb240\\sa120\\keepn\\outlinelevel2\\i\\f0\\fs24 ");
    RtfRuns(c, s, n);
    OC("\\par\n");
}

static void RPara(int kind, Boolean first, short list, short skip,
                  const unsigned char *c, const unsigned char *s, long n)
{
    if (!rtfStarted && X.chapters) {    /* text before the first chapter */
        OC("\\pard\\plain\\par\\page\n");
        rtfStarted = true;
    }
    OC("\\pard\\plain\\s0\\sl360\\slmult1\\f0\\fs24");
    if (X.centre)
        OC("\\qc");
    if (X.gap == kGapStanza)
        OC("\\sb360");
    else if (X.gap == kGapVerse)
        OC("\\sb180");
    if (kind == PK_QUOTE)
        OC("\\li720\\ri720\\sb120\\sa120 ");
    else if (kind == PK_POEM)
        OC("\\li1080\\fi-360\\ri720 ");   /* a long line's rest further in */
    else if (kind == PK_LIST && list != kListNone) {
        OC("\\li720\\fi-360\\tx720 ");
        OText(c, skip - 1);         /* "•" or "12." */
        OC("\\tab ");
        c += skip;
        s += skip;
        n -= skip;
    } else if (kind == PK_LIST)
        OC("\\li720 ");
    else
        OC(first ? "\\fi0 " : "\\fi360 ");
    RtfRuns(c, s, n);
    OC("\\par\n");
}

static void RBreak(void)
{
    OC("\\pard\\plain\\qc\\sb120\\sa120\\sl360\\slmult1\\f0\\fs24 *\\tab *\\tab *\\par\n");
}

static void REnd(void)
{
    OC("}\n");
}

static void RBook(short num, const unsigned char *c, const unsigned char *s, long n)
{
    OC("\\pard\\plain\\s1\\qc\\pagebb\\sb2880\\sa240\\keepn\\outlinelevel0\\b\\f0\\fs36 Book ");
    ONum(num);
    OC("\\line ");
    RtfRuns(c, s, n);
    OC("\\par\n");
    rtfStarted = true;
}

static void RPage(const unsigned char *label)
{
    /* a dedication: a third of the way down */
    OC(label[0] == 10 && memcmp(label + 1, "Dedication", 10) == 0
                           ? "\\pard\\plain\\pagebb\\sb2880\\f0\\fs24\\par\n"
                           : "\\pard\\plain\\pagebb\\f0\\fs24\\par\n");
    rtfStarted = true;
}

static const Format kRtf = { RBegin, RChapter, RHeading, RPara, RBreak, REnd, RBook, NULL, RPage };

/* In manuscript format, as Print Manuscript lays it out: the title page
   (its own section, no header), then the story double-spaced in 12-point
   Times or Courier with "Surname / TITLE / n" at the top right, page 1
   being the story's first; each chapter on a new page a third down. A
   short story (no chapters) starts under its title, and the title page
   is page 1, without the header. */

static struct {
    Str255      head;
    const char *f;                  /* "\\f0" or "\\f1" */
    Boolean     started, newPage;
} RM;

static void RMHeader(void)
{
    OC("{\\header\\pard\\plain\\qr");
    OC(RM.f);
    OC("\\fs24 ");
    OPStr(RM.head);
    OC("\\chpgn\\par}");
}

static void RMLine(const char *fmt)     /* a double-spaced paragraph */
{
    OC("\\pard\\plain\\sl480\\slmult1");
    OC(RM.f);
    OC("\\fs24");
    OC(fmt);
    OByte(' ');
}

static void RMBegin(void)
{
    Str255 s;
    const unsigned char *lines[5];
    short n = 0, i;

    RtfStart(g.ms.courier);
    if (X.chapters)
        OC("\\sectd\n");
    else {
        OC("\\sectd\\titlepg");
        RMHeader();
        OC("{\\headerf\\pard\\plain\\par}\n");
    }
    lines[n++] = g.ms.name;
    if (g.ms.addr1[0]) lines[n++] = g.ms.addr1;
    if (g.ms.addr2[0]) lines[n++] = g.ms.addr2;
    if (g.ms.phone[0]) lines[n++] = g.ms.phone;
    if (g.ms.email[0]) lines[n++] = g.ms.email;
    WordsText(s, X.words);
    for (i = 0; i < n; i++) {
        OC("\\pard\\plain\\tqr\\tx9360");
        OC(RM.f);
        OC("\\fs24 ");
        OPStr(lines[i]);
        if (i == 0) {
            OC("\\tab ");
            OPStr(s);
        }
        OC("\\par\n");
    }
    /* the title halfway down the paper: 5.5" from the top, the text
       starting at 1", under the contact block */
    OC("\\pard\\plain\\qc\\sl480\\slmult1");
    OC(RM.f);
    OC("\\fs24\\sb");
    ONum(5040L - 240L * n);
    OByte(' ');
    OPStr(X.title);
    OC("\\par\n");
    if (X.by[0]) {
        RMLine("\\qc");
        OC("by ");
        OPStr(X.by);
        OC("\\par\n");
    }
    RM.started = !X.chapters;
    if (!X.chapters)
        OC("\\pard\\plain\\sl480\\slmult1\\par\n");     /* a blank line */
    RM.newPage = false;
}

/* the story's first page: a new section, numbered from 1, with the header */
static void RMStart(void)
{
    if (RM.started)
        return;
    OC("\\sect\\sectd\\sbkpage\\pgnrestart\\pgnstarts1");
    RMHeader();
    OByte('\n');
    RM.started = true;
    RM.newPage = false;             /* the section break is the new page */
}

static void RMChapter(short num, const unsigned char *c, const unsigned char *s, long n)
{
    Boolean fresh = !RM.started;
    RMStart();
    /* a third of the way down the paper: 3.67" from the top, so 2.67"
       below the top margin */
    RMLine(fresh ? "\\qc\\sb3840" : "\\qc\\pagebb\\sb3840");
    if (num) {
        OC("Chapter ");
        ONum(num);
        OC("\\par\n");
        RMLine("\\qc");
    }
    RtfRuns(c, s, n);
    OC("\\par\n");
    RMLine("");
    OC("\\par\n");                  /* a blank line before the text */
}

static void RMHeading(short level, const unsigned char *c, const unsigned char *s, long n)
{
    RMStart();
    RMLine("\\qc\\keepn");
    RtfRuns(c, s, n);
    OC("\\par\n");
}

static void RMPara(int kind, Boolean first, short list, short skip,
                   const unsigned char *c, const unsigned char *s, long n)
{
    RMStart();
    if (X.gap == kGapStanza) {          /* a blank line between stanzas */
        RMLine("");
        OC("\\par\n");
    }
    if (kind == PK_QUOTE)
        RMLine("\\li720\\ri720");
    else if (kind == PK_POEM)
        RMLine("\\li1440\\fi-720\\ri720");
    else if (kind == PK_LIST)
        RMLine("\\li720");
    else if (kind == PK_FLUSH)
        RMLine("");
    else
        RMLine("\\fi720");
    RtfRuns(c, s, n);
    OC("\\par\n");
}

static void RMBreak(void)
{
    if (!RM.started)
        return;
    RMLine("\\qc");
    OC("#\\par\n");
}

static void RMEnd(void)
{
    if (!g.ms.noEnd) {
        RMLine("");
        OC("\\par\n");
        RMLine("\\qc\\keepn");
        OC("END\\par\n");
    }
    OC("}\n");
}

static void RMBook(short num, const unsigned char *c, const unsigned char *s, long n)
{
    Boolean fresh = !RM.started;
    RMStart();
    RMLine(fresh ? "\\qc\\sb3840" : "\\qc\\pagebb\\sb3840");
    OC("Book ");
    ONum(num);
    OC("\\par\n");
    RMLine("\\qc");
    RtfRuns(c, s, n);
    OC("\\par\n");
}

static const Format kRtfMs = { RMBegin, RMChapter, RMHeading, RMPara, RMBreak, RMEnd, RMBook };

/* ---------------------------------------------------------------- text */

static Boolean txtAny;
static int txtPrev;

static void TSep(int kind)
{
    if (txtAny)
        OC(ParasTouch(txtPrev, kind, X.gap == kGapStanza) ? "\n" : "\n\n");
    txtAny = true;
    txtPrev = kind;
}

static void TBegin(void)
{
    O.enc = kEncUtf8;
    OPStr(X.title);
    OByte('\n');
    if (X.by[0]) {
        OC("by ");
        OPStr(X.by);
        OByte('\n');
    }
    txtAny = true;
    txtPrev = PK_H1;
}

static void TRuns(const unsigned char *c, const unsigned char *s, long n);

static void TChapter(short num, const unsigned char *c, const unsigned char *s, long n)
{
    TSep(PK_H1);
    OByte('\n');                    /* chapters stand further apart */
    if (num) {
        OC("Chapter ");
        ONum(num);
        OByte('\n');
    }
    TRuns(c, s, n);
}

static void THeading(short level, const unsigned char *c, const unsigned char *s, long n)
{
    TSep(PK_H2);
    TRuns(c, s, n);
}

/* text with its footnotes' numbers, as [1] */
static void TRuns(const unsigned char *c, const unsigned char *s, long n)
{
    long i = 0, j;
    while (i < n) {
        for (j = i; j < n && !(s[j] & S_FOOT); j++)
            ;
        OText(c + i, j - i);
        if (j < n) {
            unsigned char *fc, *fs;
            long fn, num;
            if (X.fk < VisibleNotes()) {
                VisibleNote(X.fk++, &fc, &fs, &fn, &num);
                OByte('[');
                ONum(num);
                OByte(']');
            }
            j++;
        }
        i = j;
    }
}

static void TPara(int kind, Boolean first, short list, short skip,
                  const unsigned char *c, const unsigned char *s, long n)
{
    TSep(kind);
    if (kind == PK_QUOTE || kind == PK_POEM)
        OC("    ");
    TRuns(c, s, n);
}

/* the chapter's footnotes, at its end */
static void TNotes(void)
{
    long k, n, num;
    unsigned char *c, *st;
    TSep(PK_H2);
    OC("Notes");
    for (k = 0; k < X.endN; k++) {
        EndNote(k, &c, &st, &n, &num);
        TSep(PK_BODY);
        ONum(num);
        OC(". ");
        OText(c, n);
    }
}

static void TBreak(void)
{
    TSep(PK_BREAK);
    OC("* * *");
}

static void TEnd(void)
{
    OByte('\n');
}

static void TBook(short num, const unsigned char *c, const unsigned char *s, long n)
{
    TSep(PK_H1);
    OC("\n\n");                    /* books stand further apart still */
    OC("Book ");
    ONum(num);
    OByte('\n');
    OText(c, n);
    OByte('\n');
}

static void TPage(const unsigned char *label)
{
    (void)label;
    OC("\n\n");                    /* further apart, as chapters are */
    txtPrev = PK_H1;
}

static const Format kText = { TBegin, TChapter, THeading, TPara, TBreak, TEnd, TBook, TNotes, TPage };

/* ---------------------------------------------------------------- HTML

   The body is the same for HTML and EPUB (XHTML, so every tag is closed). */

/* a footnote's number in the text, linked to its note at the chapter's
   end and back */
static void HFootRef(long num)
{
    OC("<sup><a class=\"fn\" id=\"fr");
    ONum(num);
    OC("\" href=\"#fn");
    ONum(num);
    OC("\">");
    ONum(num);
    OC("</a></sup>");
}

static void HRuns(const unsigned char *c, const unsigned char *s, long n)
{
    long i = 0, j;
    while (i < n) {
        for (j = i; j < n && s[j] == s[i]; j++)
            ;
        if (s[i] & S_FOOT) {
            for (; i < j; i++) {
                unsigned char *fc, *fs;
                long fn, num;
                if (X.fk < VisibleNotes()) {
                    VisibleNote(X.fk++, &fc, &fs, &fn, &num);
                    HFootRef(num);
                }
            }
            continue;
        }
        if (s[i] & S_UNDER)   OC("<u>");
        if (s[i] & S_STRIKE)  OC("<s>");
        if (s[i] & ST_BOLD)   OC("<strong>");
        if (s[i] & ST_ITALIC) OC("<em>");
        OText(c + i, j - i);
        if (s[i] & ST_ITALIC) OC("</em>");
        if (s[i] & ST_BOLD)   OC("</strong>");
        if (s[i] & S_STRIKE)  OC("</s>");
        if (s[i] & S_UNDER)   OC("</u>");
        i = j;
    }
}

/* open or close <ul>/<ol>; num is the first item's own number, as a list
   goes on after a paragraph between two items */
static void HList(short list, long num)
{
    if (X.list == list)
        return;
    if (X.list == kListBullet) OC("</ul>\n");
    if (X.list == kListNumber) OC("</ol>\n");
    if (list == kListBullet)   OC("<ul>\n");
    if (list == kListNumber) {
        OC("<ol");
        if (num != 1) {
            OC(" start=\"");
            ONum(num);
            OC("\"");
        }
        OC(">\n");
    }
    X.list = list;
}

static const char kCss[] =
    "body { max-width: 36em; margin: 2em auto; padding: 0 1em;"
    " font-family: Georgia, \"Times New Roman\", serif; line-height: 1.6; }\n"
    "h1, h2, h3, h4 { text-align: center; font-weight: normal; }\n"
    "h1.title { font-size: 2em; margin: 3em 0 0.5em; }\n"
    "p.byline { text-align: center; text-indent: 0; font-style: italic; margin-bottom: 4em; }\n"
    "p.centre { text-align: center; text-indent: 0; }\n"
    "div.page { margin-top: 4em; }\n"
    "h2 { font-size: 1.5em; margin: 3em 0 1.5em; }\n"
    "h2 .num { display: block; font-size: 0.6em; letter-spacing: 0.1em;"
    " text-transform: uppercase; }\n"
    "h3 { font-size: 1.2em; margin: 2em 0 1em; }\n"
    "h4 { font-size: 1em; font-style: italic; margin: 1.5em 0 0.5em; }\n"
    "p { margin: 0; text-indent: 1.5em; }\n"
    "p.first, blockquote p, li p { text-indent: 0; }\n"
    "p.verse { margin: 0 2em 0 3em; text-indent: -1em; }\n"
    "p.gap, blockquote.gap { margin-top: 0.8em; }\n"
    "p.stanza { margin-top: 1.6em; }\n"
    "a.fn { text-decoration: none; }\n"
    "aside.notes { margin: 2em 0 0; padding-top: 0.5em; border-top: 1px solid #999;"
    " font-size: 0.9em; }\n"
    "aside.notes ol { margin: 0 0 0 2em; padding: 0; }\n"
    "p.break { text-align: center; text-indent: 0; margin: 1em 0; }\n"
    "blockquote { margin: 1em 2em; }\n"
    "ul, ol { margin: 0.5em 0 0.5em 2em; padding: 0; }\n";

static void HTitle(void)
{
    OC("<h1 class=\"title\">");
    OPStr(X.title);
    OC("</h1>\n");
    if (X.by[0]) {
        OC("<p class=\"byline\">by ");
        OPStr(X.by);
        OC("</p>\n");
    }
}

static void HChapterBody(short num, const unsigned char *c, const unsigned char *s, long n)
{
    HList(kListNone, 0);
    OC("<h2>");
    if (num) {
        OC("<span class=\"num\">Chapter ");
        ONum(num);
        OC("</span>");
    }
    HRuns(c, s, n);
    OC("</h2>\n");
}

static void HHeading(short level, const unsigned char *c, const unsigned char *s, long n)
{
    HList(kListNone, 0);
    OC(level == 2 ? "<h3>" : "<h4>");
    HRuns(c, s, n);
    OC(level == 2 ? "</h3>\n" : "</h4>\n");
}

static void HPara(int kind, Boolean first, short list, short skip,
                  const unsigned char *c, const unsigned char *s, long n)
{
    if (kind == PK_LIST && list != kListNone) {
        long num = 0;
        short i;
        for (i = 0; i < skip && c[i] >= '0' && c[i] <= '9'; i++)
            num = num * 10 + (c[i] - '0');
        HList(list, num);
        OC("<li>");
        HRuns(c + skip, s + skip, n - skip);
        OC("</li>\n");
        return;
    }
    HList(kListNone, 0);
    if (kind == PK_QUOTE)
        OC(X.gap ? "<blockquote class=\"gap\"><p>" : "<blockquote><p>");
    else if (kind == PK_POEM)
        OC(X.gap == kGapStanza ? "<p class=\"verse stanza\">" :
           X.gap ? "<p class=\"verse gap\">" : "<p class=\"verse\">");
    else if (X.centre)
        OC(X.gap ? "<p class=\"centre gap\">" : "<p class=\"centre\">");
    else if (first || kind == PK_LIST)
        OC(X.gap ? "<p class=\"first gap\">" : "<p class=\"first\">");
    else
        OC(X.gap ? "<p class=\"gap\">" : "<p>");
    HRuns(c, s, n);
    OC(kind == PK_QUOTE ? "</p></blockquote>\n" : "</p>\n");
}

/* the chapter's footnotes, at its end */
static void HNotes(void)
{
    long k, n, num;
    unsigned char *c, *st;
    HList(kListNone, 0);
    OC("<aside class=\"notes\"><ol>\n");
    for (k = 0; k < X.endN; k++) {
        EndNote(k, &c, &st, &n, &num);
        OC("<li id=\"fn");
        ONum(num);
        OC("\" value=\"");
        ONum(num);
        OC("\">");
        HRuns(c, st, n);
        OC(" <a href=\"#fr");
        ONum(num);
        OC("\">&#8617;</a></li>\n");
    }
    OC("</ol></aside>\n");
}

static void HBreak(void)
{
    HList(kListNone, 0);
    OC("<p class=\"break\">* * *</p>\n");
}

static void HBegin(void)
{
    O.enc = kEncXml;
    X.list = kListNone;
    OC("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\" />\n<title>");
    OPStr(X.title);
    OC("</title>\n");
    if (X.by[0]) {
        OC("<meta name=\"author\" content=\"");
        OPStr(X.by);
        OC("\" />\n");
    }
    OC("<style>\n");
    OC(kCss);
    OC("</style>\n</head>\n<body>\n");
    HTitle();
}

static void HEnd(void)
{
    HList(kListNone, 0);
    OC("</body>\n</html>\n");
}

static void HBook(short num, const unsigned char *c, const unsigned char *s, long n)
{
    HList(kListNone, 0);
    OC("<h1 class=\"book\"><span class=\"num\">Book ");
    ONum(num);
    OC("</span>");
    HRuns(c, s, n);
    OC("</h1>\n");
}

static void HPage(const unsigned char *label)
{
    (void)label;
    HList(kListNone, 0);
    OC("<div class=\"page\"></div>\n");
}

static const Format kHtml = { HBegin, HChapterBody, HHeading, HPara, HBreak, HEnd, HBook, HNotes, HPage };

/* ---------------------------------------------------------------- EPUB */

typedef struct {
    char            name[24];       /* in the zip */
    unsigned long   crc, size, offset;
} ZipEnt;

static ZipEnt *zents;
static short nZ, capZ;
static unsigned short zTime, zDate;
static unsigned long crcTab[256];

static unsigned long Crc32(const unsigned char *p, long n)
{
    unsigned long c = 0xFFFFFFFFUL;
    if (!crcTab[1]) {
        unsigned long k, v;
        short b;
        for (k = 0; k < 256; k++) {
            v = k;
            for (b = 0; b < 8; b++)
                v = v & 1 ? 0xEDB88320UL ^ (v >> 1) : v >> 1;
            crcTab[k] = v;
        }
    }
    while (n-- > 0)
        c = crcTab[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFUL;
}

static void O16(unsigned short v) { OByte(v & 0xFF); OByte(v >> 8); }
static void O32(unsigned long v)  { O16(v & 0xFFFF); O16(v >> 16); }

/* Starts the next file of the zip: what follows goes into memory. */
static void ZBegin(void)
{
    O.mem = true;
    O.mlen = 0;
}

/* Ends it: its local header and bytes into the file. */
static void ZEnd(const char *name)
{
    ZipEnt *z;
    short nlen = (short)strlen(name);
    unsigned char *data;
    long size;

    O.mem = false;
    if (O.err)
        return;
    if (nZ == capZ) {
        ZipEnt *p = (ZipEnt *)realloc(zents, (capZ + 32) * sizeof(ZipEnt));
        if (!p) {
            O.err = memFullErr;
            return;
        }
        zents = p;
        capZ += 32;
    }
    data = O.m;
    size = O.mlen;
    z = &zents[nZ++];
    strcpy(z->name, name);
    z->crc = Crc32(data, size);
    z->size = size;
    z->offset = O.flen + O.blen;
    O32(0x04034B50UL);
    O16(10);                        /* version needed: 1.0, stored */
    O16(0);                         /* flags */
    O16(0);                         /* method: stored */
    O16(zTime);
    O16(zDate);
    O32(z->crc);
    O32(size);
    O32(size);
    O16(nlen);
    O16(0);                         /* no extra field */
    OBytes(name, nlen);
    OBytes(data, size);
}

static void ZFinish(void)
{
    unsigned long start = O.flen + O.blen, end;
    short i;
    for (i = 0; i < nZ; i++) {
        ZipEnt *z = &zents[i];
        short nlen = (short)strlen(z->name);
        O32(0x02014B50UL);
        O16(20);                    /* made by: 2.0 */
        O16(10);
        O16(0);
        O16(0);
        O16(zTime);
        O16(zDate);
        O32(z->crc);
        O32(z->size);
        O32(z->size);
        O16(nlen);
        O16(0);
        O16(0);                     /* no comment */
        O16(0);                     /* disk */
        O16(0);                     /* internal attributes */
        O32(0);                     /* external attributes */
        O32(z->offset);
        OBytes(z->name, nlen);
    }
    end = O.flen + O.blen;
    O32(0x06054B50UL);
    O16(0);
    O16(0);
    O16(nZ);
    O16(nZ);
    O32(end - start);
    O32(start);
    O16(0);
}

/* the book's sections: its title page, then one file per chapter (and
   one for any text before the first) */
typedef struct {
    Str255      label;              /* for the table of contents */
} Section;

static Section *secs;
static short nSecs, capSecs;
static Boolean secOpen;
static char uuid[48];             /* "urn:uuid:" + 36 */

static void SecName(short i, char *out)     /* "s01.xhtml" */
{
    out[0] = 's';
    out[1] = '0' + i / 100 % 10;
    out[2] = '0' + i / 10 % 10;
    out[3] = '0' + i % 10;
    strcpy(out + 4, ".xhtml");
}

static void XhtmlHead(const unsigned char *title)
{
    OC("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE html>\n"
       "<html xmlns=\"http://www.w3.org/1999/xhtml\" "
       "xmlns:epub=\"http://www.idpf.org/2007/ops\" lang=\"en\" xml:lang=\"en\">\n"
       "<head>\n<meta charset=\"utf-8\" />\n<title>");
    OPStr(title);
    OC("</title>\n<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\" />\n"
       "</head>\n<body>\n");
}

static void SecClose(void)
{
    char name[24];
    if (!secOpen)
        return;
    HList(kListNone, 0);
    OC("</body>\n</html>\n");
    strcpy(name, "OEBPS/");
    SecName(nSecs, name + 6);
    ZEnd(name);
    secOpen = false;
}

/* Starts the next section, labelled in the contents with label (n
   characters of c), or with the book's title. */
static void SecOpen(short num, const unsigned char *c, long n)
{
    Section *sc;
    SecClose();
    if (O.err)
        return;
    if (nSecs + 1 >= capSecs) {
        Section *p = (Section *)realloc(secs, (capSecs + 32) * sizeof(Section));
        if (!p) {
            O.err = memFullErr;
            return;
        }
        secs = p;
        capSecs += 32;
    }
    sc = &secs[++nSecs];            /* secs[0] is the title page */
    sc->label[0] = 0;
    if (num) {
        static const char ch[] = "Chapter ";
        long v = num, k;
        char t[8];
        short m = 0;
        memcpy(sc->label + 1, ch, 8);
        sc->label[0] = 8;
        do { t[m++] = '0' + v % 10; v /= 10; } while (v);
        while (m) sc->label[++sc->label[0]] = t[--m];
        if (n > 0) {
            sc->label[++sc->label[0]] = ':';
            sc->label[++sc->label[0]] = ' ';
        }
        for (k = 0; k < n && sc->label[0] < 255; k++)
            if (c[k] != kFootMark)      /* (a footnote on the title) */
                sc->label[++sc->label[0]] = c[k];
    } else if (n > 0) {
        long k;
        for (k = 0; k < n && sc->label[0] < 255; k++)
            if (c[k] != kFootMark)
                sc->label[++sc->label[0]] = c[k];
    } else {
        memcpy(sc->label, X.title, X.title[0] + 1);
    }
    ZBegin();
    XhtmlHead(sc->label);
    X.list = kListNone;
    secOpen = true;
}

static void EBegin(void)
{
    O.enc = kEncXml;
    nSecs = 0;
    secOpen = false;
    /* the title page */
    ZBegin();
    XhtmlHead(X.title);
    HTitle();
    OC("</body>\n</html>\n");
    ZEnd("OEBPS/s000.xhtml");
}

static void EChapter(short num, const unsigned char *c, const unsigned char *s, long n)
{
    SecOpen(num, c, n);
    HChapterBody(num, c, s, n);
}

static void EHeading(short level, const unsigned char *c, const unsigned char *s, long n)
{
    if (!secOpen)
        SecOpen(0, NULL, 0);
    HHeading(level, c, s, n);
}

static void EPara(int kind, Boolean first, short list, short skip,
                  const unsigned char *c, const unsigned char *s, long n)
{
    if (!secOpen)
        SecOpen(0, NULL, 0);
    HPara(kind, first, list, skip, c, s, n);
}

static void EBreak(void)
{
    if (secOpen)
        HBreak();
}

static void EEnd(void)
{
    SecClose();
}

static void EBook(short num, const unsigned char *c, const unsigned char *s, long n)
{
    SecOpen(0, c, n);               /* a section of its own: its title page */
    HBook(num, c, s, n);
}

static void EPage(const unsigned char *label)
{
    SecOpen(0, label + 1, label[0]);
    OC("<div class=\"page\"></div>\n");
}

static const Format kEpub = { EBegin, EChapter, EHeading, EPara, EBreak, EEnd, EBook, HNotes, EPage };

/* "2026-12-10T05:00:00Z" (the Mac's clock, taken as it is) and the zip's
   DOS date and time */
static void Stamp(char *iso)
{
    unsigned long secs;
    DateTimeRec d;
    short v[6], i, k = 0;
    GetDateTime(&secs);
    SecondsToDate(secs, &d);
    zTime = (d.hour << 11) | (d.minute << 5) | (d.second / 2);
    zDate = ((d.year - 1980) << 9) | (d.month << 5) | d.day;
    v[0] = d.year; v[1] = d.month; v[2] = d.day;
    v[3] = d.hour; v[4] = d.minute; v[5] = d.second;
    for (i = 0; i < 6; i++) {
        if (i == 0) {
            iso[k++] = '0' + v[0] / 1000;
            iso[k++] = '0' + v[0] / 100 % 10;
        }
        iso[k++] = '0' + v[i] / 10 % 10;
        iso[k++] = '0' + v[i] % 10;
        iso[k++] = i < 2 ? '-' : i == 2 ? 'T' : i < 5 ? ':' : 'Z';
    }
    iso[k] = 0;
}

/* a random (version 4) UUID, from the clock and the mouse */
static void MakeUuid(void)
{
    static const char hex[] = "0123456789abcdef";
    unsigned long secs, a, b;
    Point pt;
    short i, k = 0;
    GetDateTime(&secs);
    GetMouse(&pt);
    qd.randSeed = (long)(secs ^ TickCount() ^ ((long)pt.h << 16) ^ pt.v);
    strcpy(uuid, "urn:uuid:");
    k = 9;
    for (i = 0; i < 32; i++) {
        a = (unsigned short)Random();
        b = a & 15;
        if (i == 12) b = 4;
        if (i == 16) b = 8 | (a & 3);
        uuid[k++] = hex[b];
        if (i == 7 || i == 11 || i == 15 || i == 19)
            uuid[k++] = '-';
    }
    uuid[k] = 0;
}

static void WriteEpub(void)
{
    char iso[24], name[24];
    short i;

    nZ = 0;
    Stamp(iso);
    MakeUuid();

    ZBegin();
    OC("application/epub+zip");
    ZEnd("mimetype");               /* first, as EPUB requires */

    ZBegin();
    OC("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
       "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
       "<rootfiles>\n<rootfile full-path=\"OEBPS/content.opf\" "
       "media-type=\"application/oebps-package+xml\"/>\n</rootfiles>\n</container>\n");
    ZEnd("META-INF/container.xml");

    ZBegin();
    OC(kCss);
    ZEnd("OEBPS/style.css");

    Walk(&kEpub);
    if (O.err)
        return;

    /* the contents, for EPUB 3 readers (nav) and older ones (NCX) */
    O.enc = kEncXml;
    ZBegin();
    XhtmlHead(X.title);
    OC("<nav epub:type=\"toc\" id=\"toc\">\n<h1>Contents</h1>\n<ol>\n");
    for (i = 1; i <= nSecs; i++) {
        SecName(i, name);
        OC("<li><a href=\"");
        OC(name);
        OC("\">");
        OPStr(secs[i].label);
        OC("</a></li>\n");
    }
    OC("</ol>\n</nav>\n</body>\n</html>\n");
    ZEnd("OEBPS/nav.xhtml");

    ZBegin();
    OC("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
       "<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\">\n"
       "<head><meta name=\"dtb:uid\" content=\"");
    OC(uuid);
    OC("\"/></head>\n<docTitle><text>");
    OPStr(X.title);
    OC("</text></docTitle>\n<navMap>\n");
    for (i = 1; i <= nSecs; i++) {
        SecName(i, name);
        OC("<navPoint id=\"n");
        ONum(i);
        OC("\" playOrder=\"");
        ONum(i);
        OC("\"><navLabel><text>");
        OPStr(secs[i].label);
        OC("</text></navLabel><content src=\"");
        OC(name);
        OC("\"/></navPoint>\n");
    }
    OC("</navMap>\n</ncx>\n");
    ZEnd("OEBPS/toc.ncx");

    ZBegin();
    OC("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
       "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" "
       "unique-identifier=\"bookid\">\n"
       "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">\n"
       "<dc:identifier id=\"bookid\">");
    OC(uuid);
    OC("</dc:identifier>\n<dc:title>");
    OPStr(X.title);
    OC("</dc:title>\n");
    if (X.by[0]) {
        OC("<dc:creator>");
        OPStr(X.by);
        OC("</dc:creator>\n");
    }
    OC("<dc:language>en</dc:language>\n<meta property=\"dcterms:modified\">");
    OC(iso);
    OC("</meta>\n</metadata>\n<manifest>\n"
       "<item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>\n"
       "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>\n"
       "<item id=\"css\" href=\"style.css\" media-type=\"text/css\"/>\n");
    for (i = 0; i <= nSecs; i++) {
        SecName(i, name);
        OC("<item id=\"s");
        ONum(i);
        OC("\" href=\"");
        OC(name);
        OC("\" media-type=\"application/xhtml+xml\"/>\n");
    }
    OC("</manifest>\n<spine toc=\"ncx\">\n");
    for (i = 0; i <= nSecs; i++) {
        OC("<itemref idref=\"s");
        ONum(i);
        OC("\"/>\n");
    }
    OC("</spine>\n</package>\n");
    ZEnd("OEBPS/content.opf");

    ZFinish();
}

/* ---------------------------------------------------------------- Markdown */

/* The book's own text, as Nova saves it (a blank line between paragraphs,
   none between list items or in blocks of code), in UTF-8. The shared
   pages (pages.c) all get headings here, to show where each starts. */
static void WriteMarkdown(void)
{
    long len = BufLen(), s = 0, e, k;
    int kind, prev = PK_EMPTY;
    short pre;
    Boolean any = false, gap = false;
    Fence fence;
    int in;
    unsigned char chunk[256];

    memset(&fence, 0, sizeof(fence));
    O.enc = kEncUtf8;
    while (s <= len && !O.err) {
        int at = PageStarts(s);
        if (at >= 0 && gPages.p[at].bare) {
            OC(any ? "\n\n# " : "# ");
            OPStr(gPages.p[at].label);
            any = true;
            prev = PK_H1;
            gap = false;
        }
        e = ParaEnd(s);
        kind = ParaKind(s, e, &pre);
        in = FenceStep(&fence, s, e, len);
        if (in == 2 || kind != PK_EMPTY) {
            long from = s, m;
            if (any)
                OC(in == 2 || ParasTouch(prev, kind, gap) ? "\n" : "\n\n");
            /* an omnibus: each book's title a "# " heading, and the
               headings under it one level down */
            if (in != 2 && kind == PK_BOOK) {
                OC("# ");
                from = s + pre;
            } else if (in != 2 && g.omni && !InPages(s) &&
                       (kind == PK_H1 || kind == PK_H2 || kind == PK_H3))
                OByte('#');
            for (k = from; k < e; k += m) {
                m = e - k < (long)sizeof(chunk) ? e - k : (long)sizeof(chunk);
                BufCopy(k, m, chunk);
                if (k + m < e) {        /* not through a "&#x142;" */
                    long q;
                    for (q = m - 1; q > m - 12 && chunk[q] != '&' && chunk[q] != ';'; q--)
                        ;
                    if (chunk[q] == '&')
                        m = q;
                }
                OText(chunk, m);
            }
            any = true;
            prev = in == 2 ? PK_BODY : kind;
            gap = false;
        } else
            gap = true;
        s = e + 1;
    }
    if (any)
        OByte('\n');
}

/* ---------------------------------------------------------------- a script

   A script's pages as script.c sets them for print, line for line: each
   page a grid of 60 characters (Courier is the same width throughout, so
   spaces place the columns). Plain text: a form feed between pages. RTF:
   Courier 12 on US letter, 1.5 inches in from the left, each line a
   paragraph of exactly 12 points, the page number's line in the top half
   inch, \page between pages. */

#define kGridRows 61            /* the page number's line, two blank, 55 (A4: 58) */
#define kGridCols 64

static struct {
    unsigned char c[kGridRows][kGridCols], s[kGridRows][kGridCols];
    Boolean any, rtf, last;
    long pages;
} SG;

static void SGFlush(void)
{
    short r, n, i, j;
    if (!SG.any)
        return;
    short rows = PaperA4() ? 61 : 58;  /* the page's own lines */
    if (SG.pages++)
        OC(SG.rtf ? "\\page\n" : "\f");
    if (SG.last && !SG.rtf)             /* the text ends with the last line */
        while (rows > 0) {
            for (n = 0; n < kGridCols && SG.c[rows - 1][n] == ' '; n++)
                ;
            if (n < kGridCols)
                break;
            rows--;
        }
    for (r = 0; r < rows; r++) {
        for (n = kGridCols; n > 0 && SG.c[r][n - 1] == ' '; n--)
            ;
        if (!SG.rtf) {
            OText(SG.c[r], n);
            OByte('\n');
            continue;
        }
        OC("\\pard\\sl-240\\slmult0 ");
        for (i = 0; i < n; i = j) {
            unsigned char st = SG.s[r][i];
            for (j = i; j < n && SG.s[r][j] == st; j++)
                ;
            if (st & 1) OC("\\b ");
            if (st & 2) OC("\\i ");
            if (st & S_UNDER) OC("\\ul ");
            if (st & S_STRIKE) OC("\\strike ");
            OText(SG.c[r] + i, j - i);
            if (st & 1) OC("\\b0 ");
            if (st & 2) OC("\\i0 ");
            if (st & S_UNDER) OC("\\ulnone ");
            if (st & S_STRIKE) OC("\\strike0 ");
        }
        OC("\\par\n");
    }
    SG.any = false;
}

static Boolean SGPage(long n)
{
    (void)n;
    SGFlush();
    memset(SG.c, ' ', sizeof SG.c);
    memset(SG.s, 0, sizeof SG.s);
    SG.any = true;
    return O.err == noErr;
}

static void SGLine(short row, short col, const unsigned char *c, const unsigned char *st, long n)
{
    long i;
    row += 3;
    if (row < 0 || row >= kGridRows || col < 0)
        return;
    for (i = 0; i < n && col + i < kGridCols; i++) {
        SG.c[row][col + i] = c[i];
        SG.s[row][col + i] = st[i];
    }
}

static const ScriptSink kGridSink = { SGPage, SGLine };

static void WriteScript(Boolean rtf)
{
    memset(&SG, 0, sizeof SG);
    SG.rtf = rtf;
    if (rtf) {
        O.enc = kEncRtf;
        OC("{\\rtf1\\mac\\ansicpg10000\\uc1\\deff0\n"
           "{\\fonttbl{\\f0\\fmodern\\fcharset77 Courier;}}\n{\\info{\\title ");
        OPStr(X.title);
        /* A4: narrower, so the right margin is 3/4 inch for the 60
           characters (6 inches) after 1.5 inches. Both 1/36 inch less
           than that: in Courier New, 60 letters are a hair over 6 inches,
           and a full line would wrap */
        OC(PaperA4() ? "}}\n\\paperw11906\\paperh16838\\margl2160\\margr1040"
                     : "}}\n\\paperw12240\\paperh15840\\margl2160\\margr1400");
        OC("\\margt720\\margb720\\f0\\fs24\n");
    } else
        O.enc = kEncUtf8;
    ScriptSetPages(&kGridSink);
    SG.last = true;
    SGFlush();
    if (rtf)
        OC("}\n");
}

/* ---------------------------------------------------------------- Final Draft

   A script as a Final Draft file (.fdx): XML, each line of the script a
   <Paragraph> of its kind, with its text as printed (marks left out) in runs of <Text Style="Bold+Italic+Underline">. Final Draft
   does the layout itself, from the kinds: so a scene heading's or a
   lyric's own bold or italic isn't written. Dual dialogue goes in a
   <DualDialogue> paragraph, === makes the next paragraph start a page,
   and the title lines make a <TitlePage>. Sections and synopses are left
   out. */

static void FdxRuns(const unsigned char *c, const unsigned char *st, long n, unsigned char mask)
{
    long i = 0, j;
    while (i < n) {
        unsigned char f = st[i] & mask;
        for (j = i; j < n && (st[j] & mask) == f; j++)
            ;
        OC("<Text");
        if (f) {
            Boolean any = false;
            OC(" Style=\"");
            if (f & 1) { OC("Bold"); any = true; }
            if (f & 2) { if (any) OByte('+'); OC("Italic"); any = true; }
            if (f & S_UNDER) { if (any) OByte('+'); OC("Underline"); }
            OByte('"');
        }
        OByte('>');
        OText(c + i, j - i);
        i = j;
        OC("</Text>");
    }
    if (n == 0)
        OC("<Text></Text>");
}

static long FdxNext(long li)
{
    while (li < g.nLines && (!(g.lines[li].flags & LF_FIRST) || g.lines[li].kind == PK_BONE))
        li++;                           /* (the boneyard: none of the script) */
    return li;
}

/* Its [[notes]] (as Final Draft 13 writes them, 2026-12-22): one on a line
   of its own is a paragraph of the kind Note, hidden and not printed; one
   in a line is a <ScriptNote> in the list after the script, at a place
   counted in letters from the script's start, one more for each
   paragraph's end. A whole dual dialogue counts as 3 letters there, and
   nothing in it can be pointed at: its notes go to where it starts. */

typedef struct {
    long at;                            /* its place; -1 not known yet */
    long a, b;                          /* its words in the script */
} FdxNote;

static struct {
    FdxNote *v;
    long n, cap, at;                    /* at: letters written so far */
    Boolean dual;
} F;

/* Letters as Final Draft counts them in n of the script's */
static long FdxCount(const unsigned char *c, long n)
{
    long u = 0;
    unsigned long x;
    short k;
    while (n > 0) {
        if (*c == '&' && (k = EntityAt(c, n, &x)) != 0) {
            u += x > 0xFFFF ? 2 : 1;
            c += k;
            n -= k;
        } else {
            u++;
            c++;
            n--;
        }
    }
    return u;
}

/* The notes of pi, whose printed text (Visible) has n letters */
static void FdxNoteAdd(ParaInfo *pi, long n, Boolean open)
{
    const long *at;
    const short *which;
    short k, m = VisiblePins(&at, &which);
    for (k = 0; k < m; k++) {
        if (F.n == F.cap) {
            long c = F.cap ? F.cap * 2 : 32;
            FdxNote *v = (FdxNote *)realloc(F.v, c * sizeof(FdxNote));
            if (!v) {
                O.err = memFullErr;
                return;
            }
            F.v = v;
            F.cap = c;
        }
        F.v[F.n].a = NoteStart(pi, which[k]) + 2;
        F.v[F.n].b = NoteEnd(pi, which[k]) - 2;
        F.v[F.n].at = !open ? -1 : F.dual ? F.at
                    : F.at + FdxCount(VisibleText(), at[k] < n ? at[k] : n);
        F.n++;
    }
}

/* Note k's words, each line of it between pre and post (one line, if they
   are NULL) */
static long FdxNoteText(long k, const char *pre, const char *post)
{
    long n = F.v[k].b - F.v[k].a, i, j, u = 0;
    unsigned char *t;
    if (n < 0)
        n = 0;
    t = (unsigned char *)malloc(n + 1);
    if (!t) {
        O.err = memFullErr;
        return 0;
    }
    BufCopy(F.v[k].a, n, t);
    if (!pre)
        for (i = 0; i < n; i++)
            if (t[i] == '\r' || t[i] == '\n')
                t[i] = ' ';
    for (i = 0; i <= n; i = j + 1) {
        for (j = i; j < n && t[j] != '\r' && t[j] != '\n'; j++)
            ;
        if (pre) OC(pre);
        OText(t + i, j - i);
        u += FdxCount(t + i, j - i);
        if (post) OC(post);
    }
    free(t);
    return u;
}

/* The list of pinned notes, after the script */
static void FdxNotes(void)
{
    long k;
    char when[17];
    if (F.n > 0) {
        DateTimeRec d;
        MachineLocation loc;
        unsigned long secs;
        long gmt;
        short i, v[6];
        /* the time by Greenwich, as Final Draft has it */
        ReadLocation(&loc);
        gmt = loc.u.gmtDelta & 0x00FFFFFF;
        if (gmt & 0x00800000)
            gmt |= 0xFF000000;
        GetDateTime(&secs);
        SecondsToDate(secs - gmt, &d);
        v[0] = d.year / 100; v[1] = d.year % 100; v[2] = d.month; v[3] = d.day;
        for (i = 0; i < 4; i++) {
            when[i * 2] = '0' + v[i] / 10;
            when[i * 2 + 1] = '0' + v[i] % 10;
        }
        when[8] = 'T';
        v[0] = d.hour; v[1] = d.minute; v[2] = d.second;
        for (i = 0; i < 3; i++) {
            when[9 + i * 2] = '0' + v[i] / 10;
            when[10 + i * 2] = '0' + v[i] % 10;
        }
        when[15] = 0;
        OC("<ScriptNotes>\n");
        for (k = 0; k < F.n; k++) {
            OC("<ScriptNote Color=\"#EBEB62627B7B\" DateModified=\"");
            OC(when);
            OC("\" DateTime=\"");
            OC(when);
            OC("\" Id=\"");
            ONum(k + 1);
            OC("\" Name=\"\" Range=\"");
            ONum(F.v[k].at);
            OByte(',');
            ONum(F.v[k].at);
            OC("\" Type=\"General\">");
            FdxNoteText(k, "<Paragraph><Text>", "</Text></Paragraph>");
            OC("</ScriptNote>\n");
        }
        OC("</ScriptNotes>\n");
    }
    free(F.v);
    memset(&F, 0, sizeof F);
}

/* One paragraph of type t (with align, if not NULL) from the script line
   at li, taking in the lines straight after it of the same kind (a block
   of action, a speech's lines, a lyric): Final Draft keeps those in one
   paragraph, with a newline at each break (tried in Final Draft 13: a
   line separator, U+2028, came out as a space; separate Action
   paragraphs get blank lines between them). A line with
   nothing printed (only a [[note]]) adds nothing, but its notes are kept.
   Returns the line after. */
static long FdxPara(const char *t, const char *align, Boolean *newPage, long li,
                    unsigned char mask)
{
    int kind = g.lines[li].kind;
    long first = F.n, k;                /* this paragraph's notes: from first on */
    Boolean open = false, joined = kind == PK_ACTION || kind == PK_DIALOG ||
                                   kind == PK_LYRIC || kind == PK_CENTER;
    do {
        long s = LineStart(li);
        ParaInfo *pi = GetPara(s, ParaEnd(s));
        long n = Visible(pi);
        if (n > 0 || (!open && !joined)) {
            if (!open) {
                OC("<Paragraph");
                if (align) {
                    OC(" Alignment=\"");
                    OC(align);
                    OByte('"');
                }
                if (*newPage)
                    OC(" StartsNewPage=\"Yes\"");
                OC(" Type=\"");
                OC(t);
                OC("\">");
                open = true;
                *newPage = false;
                for (k = first; k < F.n; k++)
                    F.v[k].at = F.at;   /* (on lines before the first printed) */
            } else {
                OC("<Text>\n</Text>");     /* a line break, as Final Draft reads it */
                if (!F.dual)
                    F.at++;
            }
            FdxRuns(VisibleText(), VisibleStyles(), n, mask);
            FdxNoteAdd(pi, n, true);
            if (!F.dual)
                F.at += FdxCount(VisibleText(), n);
        } else
            FdxNoteAdd(pi, 0, open);
        li = FdxNext(li + 1);
    } while (joined && li < g.nLines && g.lines[li].kind == kind);
    if (open) {
        OC("</Paragraph>\n");
        if (!F.dual)
            F.at++;
    } else if (kind == PK_ACTION) {     /* only notes: paragraphs of their kind */
        for (k = first; k < F.n && !O.err; k++) {
            OC("<Paragraph Type=\"Note\"><Text>");
            F.at += FdxNoteText(k, NULL, NULL) + 1;
            OC("</Text></Paragraph>\n");
        }
        F.n = first;
    } else
        for (k = first; k < F.n; k++)   /* in a speech: the line before's */
            F.v[k].at = F.dual || F.at == 0 ? F.at : F.at - 1;
    return li;
}

#define kStyles (1 | 2 | S_UNDER)

/* The speech whose speaker is at line li; the line after it */
static long FdxSpeech(long li, Boolean *newPage)
{
    li = FdxPara("Character", NULL, newPage, li, kStyles);
    while (li < g.nLines) {
        int k = g.lines[li].kind;
        if (k != PK_PAREN && k != PK_DIALOG)
            break;
        li = FdxPara(k == PK_PAREN ? "Parenthetical" : "Dialogue", NULL, newPage, li, kStyles);
    }
    return li;
}

/* The title page: the title lines, "Key: value" or an indented line going
   on with the last key's value */
static void FdxTitle(void)
{
    enum { tTitle, tCredit, tAuthor, tSource, tDate, tContact, tNotes, tCopy, tNone };
    static const char *const keys[] = { "title", "credit", "author", "source",
                                        "draft date", "contact", "notes", "copyright",
                                        NULL };
    long li, s, e, n, i, ns = 0, sl[48], sn[48];
    short key = tNone, slot[48], j, k;
    Boolean any = false;
    unsigned char *buf = (unsigned char *)malloc(16384);
    long used = 0;

    if (!buf)
        return;
    for (li = 0; li < g.nLines && ns < 48; li++) {
        TLine *L = &g.lines[li];
        if (!(L->flags & LF_FIRST))
            continue;
        if (L->kind == PK_EMPTY && any)
            break;
        if (L->kind == PK_BOOK && li > 0)
            break;                      /* (an omnibus: the first script's only) */
        if (L->kind != PK_TITLE)
            continue;
        any = true;
        s = LineStart(li);
        e = ParaEnd(s);
        n = e - s;
        if (n > 1000 || used + n > 16384)
            continue;
        BufCopy(s, n, buf + used);
        i = 0;
        if (buf[used] != ' ' && buf[used] != '\t') {
            for (i = 0; i < n && buf[used + i] != ':'; i++)
                ;
            key = tNone;
            for (j = 0; keys[j]; j++) {
                short m = (short)strlen(keys[j]);
                for (k = 0; k < m && k < i && (buf[used + k] | 0x20) == keys[j][k]; k++)
                    ;
                if (k == m && (i == m || (j == tAuthor && i == m + 1)))
                    key = j;
            }
            i++;
        }
        while (i < n && (buf[used + i] == ' ' || buf[used + i] == '\t'))
            i++;
        while (n > i && (buf[used + n - 1] == ' ' || buf[used + n - 1] == '\t'))
            n--;
        if (key != tNone && i < n) {
            slot[ns] = key;
            sl[ns] = used + i;
            sn[ns] = n - i;
            ns++;
            used += n;
        }
    }
    if (ns) {
        /* Laid out as Nova prints it (51 lines here, as Final Draft's title
           page holds fewer than Nova's 55; tried in Final Draft 13): the centred
           lines from line 18, the title, credit and author, and source a
           blank line apart; at the foot notes and draft date on the right,
           then contact and copyright on the left, said to be Left, or Final
           Draft carries Right on to them (it can't put left and right on
           one line) */
        static const short order[] = { tNotes, tDate, -1, tContact, tCopy };
        short row = 18, nb = 0, gap;
        OC("<TitlePage>\n<Content>\n");
        for (j = 0; j < 18; j++)
            OC("<Paragraph Type=\"Action\"><Text></Text></Paragraph>\n");
        for (j = tTitle; j <= tSource; j++) {
            Boolean put = false;
            for (k = 0; k < ns; k++)
                if (slot[k] == j) {
                    OC("<Paragraph Alignment=\"Center\" Type=\"Action\"><Text>");
                    for (i = n = 0; i < sn[k]; i++)
                        if (buf[sl[k] + i] != '*' && buf[sl[k] + i] != '_')
                            buf[sl[k] + n++] = buf[sl[k] + i];
                    OText(buf + sl[k], n);
                    OC("</Text></Paragraph>\n");
                    row++;
                    put = true;
                }
            if (put && j != tCredit) {
                OC("<Paragraph Type=\"Action\"><Text></Text></Paragraph>\n");
                row++;
            }
        }
        for (k = 0; k < ns; k++)
            if (slot[k] >= tDate && slot[k] <= tCopy)
                nb++;
        gap = (short)(51 - row - nb - 1);   /* Final Draft's title page holds
                                               about 53 lines: room to spare */
        for (j = 0; j < gap; j++)
            OC("<Paragraph Type=\"Action\"><Text></Text></Paragraph>\n");
        for (j = 0; j < 5; j++) {
            if (order[j] < 0) {
                OC("<Paragraph Type=\"Action\"><Text></Text></Paragraph>\n");
                continue;
            }
            for (k = 0; k < ns; k++)
                if (slot[k] == order[j]) {
                    OC(order[j] == tNotes || order[j] == tDate
                           ? "<Paragraph Alignment=\"Right\" Type=\"Action\"><Text>"
                           : "<Paragraph Alignment=\"Left\" Type=\"Action\"><Text>");
                    OText(buf + sl[k], sn[k]);
                    OC("</Text></Paragraph>\n");
                }
        }
        OC("</Content>\n</TitlePage>\n");
    }
    free(buf);
}

static void WriteFdx(void)
{
    long li;
    Boolean newPage = false;

    O.enc = kEncXml;
    memset(&F, 0, sizeof F);
    /* version 6 is Final Draft 13's: it looks for the list of notes */
    OC("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>\n"
       "<FinalDraft DocumentType=\"Script\" Template=\"No\" Version=\"6\">\n<Content>\n");
    for (li = FdxNext(0); li < g.nLines && !O.err;) {
        switch (g.lines[li].kind) {
        case PK_EMPTY:
        case PK_TITLE:
        case PK_SECTION:
        case PK_SYNOPSIS:
            li = FdxNext(li + 1);
            break;
        case PK_PGBRK:
            newPage = true;
            li = FdxNext(li + 1);
            break;
        case PK_BOOK:                   /* an omnibus: each script on a new page, */
            newPage = li > FdxNext(0);  /* its title centred at the top */
            li = FdxPara("Action", "Center", &newPage, li, kStyles);
            break;
        case PK_CHAR: {
            long after = FdxNext(li + 1), c2;
            while (after < g.nLines && (g.lines[after].kind == PK_PAREN ||
                                        g.lines[after].kind == PK_DIALOG))
                after = FdxNext(after + 1);
            c2 = after < g.nLines && g.lines[after].kind == PK_EMPTY ? FdxNext(after + 1)
                                                                       : g.nLines;
            if (c2 < g.nLines && g.lines[c2].kind == PK_CHAR &&
                ScriptCueDual(LineStart(c2), ParaEnd(LineStart(c2)))) {
                OC("<Paragraph");
                if (newPage)
                    OC(" StartsNewPage=\"Yes\"");
                OC(">\n<DualDialogue>\n");
                newPage = false;
                F.dual = true;
                FdxSpeech(li, &newPage);
                li = FdxSpeech(c2, &newPage);
                F.dual = false;
                F.at += 3;
                OC("</DualDialogue>\n</Paragraph>\n");
            } else
                li = FdxSpeech(li, &newPage);
            break;
        }
        case PK_SCENE:
            li = FdxPara("Scene Heading", NULL, &newPage, li, 2 | S_UNDER);
            break;
        case PK_TRANS:
            li = FdxPara("Transition", NULL, &newPage, li, kStyles);
            break;
        case PK_CENTER:
            li = FdxPara("Action", "Center", &newPage, li, kStyles);
            break;
        case PK_PAREN:
            li = FdxPara("Parenthetical", NULL, &newPage, li, kStyles);
            break;
        case PK_DIALOG:
            li = FdxPara("Dialogue", NULL, &newPage, li, kStyles);
            break;
        case PK_LYRIC:
            li = FdxPara("Lyrics", NULL, &newPage, li, 1 | S_UNDER);
            break;
        default:
            li = FdxPara("Action", NULL, &newPage, li, kStyles);
            break;
        }
    }
    OC("</Content>\n");
    FdxTitle();
    FdxNotes();
    OC("</FinalDraft>\n");
}

/* ---------------------------------------------------------------- File > Export */

static const struct {
    const char *ext;
    OSType      type, creator;
    const char *prompt;
} kKinds[] = {
    { "", 0, 0, "" },
    { ".rtf",  'TEXT', 'MSWD', "Export the book as RTF:" },   /* (a script: "the script") */
    { ".rtf",  'TEXT', 'MSWD', "Export the manuscript as RTF:" },
    { ".docx", 'WXBN', 'MSWD', "Export the book as a Word file:" },  /* (a script: "the script") */
    { ".docx", 'WXBN', 'MSWD', "Export the manuscript as Word:" },
    { ".txt",  'TEXT', 'ttxt', "Export the book as plain text:" },
    { ".md",   'TEXT', 'ttxt', "Export the book as Markdown:" },
    { ".html", 'TEXT', 'MOSS', "Export the book as HTML:" },
    { ".epub", 'BINA', '????', "Export the book as EPUB:" },
    { ".fdx",  'TEXT', 'ttxt', "Export for Final Draft:" }
};

static Boolean HasExt(ConstStr255Param name, const char *ext)
{
    short n = (short)strlen(ext), i;
    if (name[0] < n)
        return false;
    for (i = 0; i < n; i++) {
        unsigned char a = name[name[0] - n + 1 + i], b = (unsigned char)ext[i];
        if (a >= 'A' && a <= 'Z')
            a += 'a' - 'A';
        if (a != b)
            return false;
    }
    return true;
}

/* base (at most 31 characters with the extension) + ext */
static void WithExt(ConstStr255Param base, const char *ext, Str63 out)
{
    short e = (short)strlen(ext), n = base[0];
    if (n > 31 - e)
        n = 31 - e;
    memcpy(out + 1, base + 1, n);
    memcpy(out + 1 + n, ext, e);
    out[0] = (unsigned char)(n + e);
}

/* ---- the text as printed, till Unplain: marks hidden, no drop caps, the
   shared pages round it ---- */

static struct {
    Boolean marks, caps;
    long reveal, dot;
} was;

static OSErr Plain(Boolean pages)
{
    was.marks = g.showMarks;
    was.caps = g.dropCaps;
    was.reveal = g.revealStart;
    was.dot = g.dotPara;
    g.dotPara = -1;
    g.showMarks = false;
    g.dropCaps = false;
    g.revealStart = -1;
    gFootExport = true;                 /* footnotes: their words, not shut */
    ParaCacheFlush();
    X.chapters = HasChapters(BufLen());
    if (pages && PagesIn(X.title, X.by) < 0)
        return memFullErr;
    ParaCacheFlush();
    return noErr;
}

static void Unplain(void)
{
    PagesOut();
    gFootExport = false;
    g.showMarks = was.marks;
    g.dropCaps = was.caps;
    g.revealStart = was.reveal;
    g.dotPara = was.dot;
    ParaCacheFlush();
}

/* ---- a NEO book ---- */

static FSSpec neoDir;           /* the folder made; parID is what's inside it */
static long neoChapters;        /* the folder "chapters" in it */

static void NOpen(const char *name)
{
    long dir = neoDir.parID;
    Str63 p;
    O.ref = 0;
    O.blen = O.flen = 0;
    O.mem = false;
    if (O.err)
        return;
    if (memcmp(name, "chapters/", 9) == 0) {
        name += 9;
        dir = neoChapters;
    }
    PStrFromC(p, name);
    O.err = HCreate(neoDir.vRefNum, dir, p, 'ttxt', 'TEXT');
    if (!O.err)
        O.err = HOpenDF(neoDir.vRefNum, dir, p, fsRdWrPerm, &O.ref);
    if (O.err)
        O.ref = 0;
}

static void NClose(void)
{
    OSErr err;
    if (!O.ref)
        return;
    OFlush();
    err = FSClose(O.ref);
    O.ref = 0;
    if (!O.err)
        O.err = err;
}

/* Everything in folder dir, which this export made, deleted */
static void Empty(short vRef, long dir)
{
    CInfoPBRec pb;
    Str63 name;
    for (;;) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRef;
        pb.hFileInfo.ioDirID = dir;
        pb.hFileInfo.ioFDirIndex = 1;
        if (PBGetCatInfoSync(&pb) != noErr)
            return;
        if (pb.hFileInfo.ioFlAttrib & ioDirMask)
            Empty(vRef, pb.dirInfo.ioDrDirID);
        if (HDelete(vRef, dir, name) != noErr)
            return;
    }
}

/* The book's file " Notes.md", say, as Mac Roman with CR line ends; NULL
   if it has none, or *err */
static unsigned char *BesideBook(const char *tail, long *n, OSErr *err)
{
    FSSpec f;
    Str63 name;
    short ref;
    unsigned char *t;
    OSErr e;

    *n = 0;
    if (*err || !g.hasFile)
        return NULL;
    if (g.folderBook) {
        PStrFromC(name, tail + 1);
        e = FSMakeFSSpec(g.spec.vRefNum, g.spec.parID, name, &f);
    } else
        e = Companion(&g.spec, tail, &f);
    if (!e)
        e = FSpOpenDF(&f, fsRdPerm, &ref);
    if (e) {
        if (e != fnfErr)
            *err = e;
        return NULL;
    }
    t = NULL;
    e = GetEOF(ref, n);
    if (!e && !(t = (unsigned char *)malloc(*n + 2)))
        e = memFullErr;
    if (!e)
        e = FSRead(ref, n, t);
    FSClose(ref);
    if (!e && !(t = FileLetters(t, n)))
        e = memFullErr;
    if (e) {
        free(t);
        *n = 0;
        *err = e;
        return NULL;
    }
    return t;
}

static void ExportNeo(void)
{
    StandardFileReply reply;
    NeoSave s;
    Str63 name, series;
    char stamp[10], now[32];
    unsigned long secs, t;
    DateTimeRec d;
    short i, v[6], k;
    long dir;
    OSErr err;

    GetDateTime(&secs);
    /* seconds since 1904 in letters, and the ticks: no other export's */
    stamp[8] = 0;
    for (i = 7, t = TickCount() % 1296; i >= 6; i--, t /= 36)
        stamp[i] = "0123456789abcdefghijklmnopqrstuvwxyz"[t % 36];
    for (t = secs % 2176782336UL; i >= 0; i--, t /= 36)
        stamp[i] = "0123456789abcdefghijklmnopqrstuvwxyz"[t % 36];
    SecondsToDate(secs - (long)ZoneMinutes() * 60, &d);
    v[0] = d.year; v[1] = d.month; v[2] = d.day;
    v[3] = d.hour; v[4] = d.minute; v[5] = d.second;
    for (i = k = 0; i < 6; i++) {
        if (i == 0) {
            now[k++] = '0' + v[0] / 1000;
            now[k++] = '0' + v[0] / 100 % 10;
        }
        now[k++] = '0' + v[i] / 10 % 10;
        now[k++] = '0' + v[i] % 10;
        now[k++] = i < 2 ? '-' : i == 2 ? 'T' : i < 5 ? ':' : '.';
    }
    strcpy(now + k, "000Z");

    NeoFolder(X.title, stamp, name);
    for (;;) {
        StandardPutFile("\pExport as a NEO book folder:", name, &reply);
        if (g.win)
            SetPort(g.win);
        if (!reply.sfGood)
            return;
        memcpy(name, reply.sfFile.name, reply.sfFile.name[0] + 1);
        /* NEO looks only in folders whose names start so */
        if (name[0] < 6 || memcmp(name + 1, "book-", 5) != 0) {
            if (name[0] > 26)
                name[0] = 26;
            memmove(name + 6, name + 1, name[0]);
            memcpy(name + 1, "book-", 5);
            name[0] += 5;
        }
        err = FSMakeFSSpec(reply.sfFile.vRefNum, reply.sfFile.parID, name, &neoDir);
        if (err == fnfErr)
            break;
        if (err) {
            ErrorAlert("Nova couldn't make the folder.", err);
            return;
        }
        ErrorAlert("There's already something of that name there. Give the NEO book another name.", 0);
    }

    SetWatch();
    HideCaret();
    NotesNow();
    memset(&s, 0, sizeof(s));
    memset(&O, 0, sizeof(O));
    BookSeries(series);
    s.title = X.title;
    s.author = X.by;
    s.series = series;
    s.folder = name;
    s.stamp = stamp;
    s.now = now;
    s.zone = ZoneMinutes();
    s.goal = g.bookGoal;
    s.words = X.words;
    err = noErr;
    s.notes = BesideBook(" Notes.md", &s.notesN, &err);
    s.darl = BesideBook(" Darlings.md", &s.darlN, &err);
    s.stats = BesideBook(" Statistics.csv", &s.statsN, &err);
    if (!err && !LooseLoad())
        err = g.looseErr ? g.looseErr : memFullErr;
    s.cards = g.loose;
    s.cardsN = g.looseLen;
    s.open = NOpen;
    s.put = OByte;
    s.close = NClose;
    if (!err) {
        err = FSpDirCreate(&neoDir, smSystemScript, &dir);
        if (!err) {
            FSSpec made = neoDir;
            neoDir.parID = dir;         /* from here on, the inside */
            err = DirCreate(made.vRefNum, dir, "\pchapters", &neoChapters);
            if (!err)
                err = Plain(true);
            if (!err) {
                if (NeoWrite(&s) != 0 && !O.err)
                    O.err = memFullErr;
                err = O.err;
            }
            if (gFootExport)
                Unplain();
            if (err) {                  /* no half a book */
                Empty(made.vRefNum, dir);
                FSpDelete(&made);
            }
            FlushVol(NULL, made.vRefNum);
        }
    }
    free(s.notes);
    free(s.darl);
    free(s.stats);
    InitCursor();
    if (err)
        ErrorAlert(err == memFullErr
                   ? "There isn't enough memory to export the book. "
                     "Try giving Nova more memory in its Get Info window."
                   : "Nova couldn't export the book.", err);
    if (g.win)
        SetPort(g.win);
}

/* The RTF in O.ref, *tmp, made into a Word file, which takes its place:
   O.ref and *tmp are then the Word file's */
static OSErr ToWord(FSSpec *tmp, char *why)
{
    FSSpec word;
    FInfo fi;
    short ref;
    OSErr err = MakeTemp(tmp, &word);
    if (err)
        return err;
    if (FSpGetFInfo(tmp, &fi) == noErr)
        FSpSetFInfo(&word, &fi);
    err = FSpOpenDF(&word, fsRdWrPerm, &ref);
    if (!err) {
        err = WordMake(O.ref, ref, why);
        if (err)
            FSClose(ref);
    }
    if (err) {
        FSpDelete(&word);
        return err;
    }
    FSClose(O.ref);
    FSpDelete(tmp);
    O.ref = ref;
    *tmp = word;
    return noErr;
}

void DoExport(short kind)
{
    short out;                          /* the kind asked for */
    char why[200];
    StandardFileReply reply;
    Str63 name;
    FSSpec spec, tmp;
    FInfo fi;
    OSErr err;

    if (!g.win || kind < kExRTF || kind > kExNEO)
        return;
    if (kind == kExWord || kind == kExWordMs) {     /* RTF, made into .docx at the end */
        out = kind;
        kind = kind == kExWord ? kExRTF : kExRTFMs;
    } else
        out = kind;
    memset(&X, 0, sizeof(X));
    X.kind = kind;
    BookTitle(X.title);
    Byline(X.by);
    if (kind == kExRTFMs || BufLen() > 0)
        X.words = g.wordsPending ? CountRange(0, BufLen()) : g.words;
    if (kind == kExNEO) {
        if (!g.script && !g.omni)
            ExportNeo();
        return;
    }
    if (kind == kExFDX && !g.script)
        return;
    if (g.script) {
        if (kind != kExRTF && kind != kExText && kind != kExFDX)
            return;
        if (BufLen() == 0) {
            ErrorAlert("There's no script to export yet.", 0);
            return;
        }
        if (kind != kExFDX && !ScriptAsk(true))
            return;
    }
    if (kind == kExRTFMs) {
        if (X.words == 0) {
            ErrorAlert("There's no story to export yet.", 0);
            return;
        }
        if (!AskDetails(X.title, X.words, true))
            return;
        Byline(X.by);               /* as just given */
    }

    WithExt(X.title, kKinds[out].ext, name);
    for (;;) {
        Str255 prompt;
        Str63 full;
        PStrFromC(prompt, g.script && kind != kExFDX
                              ? (out == kExWord ? "Export the script as a Word file:"
                                 : kind == kExRTF ? "Export the script as RTF:"
                                                : "Export the script as plain text:")
                              : kKinds[out].prompt);
        StandardPutFile(prompt, name, &reply);
        if (g.win)
            SetPort(g.win);
        if (!reply.sfGood)
            return;
        spec = reply.sfFile;
        if (HasExt(spec.name, kKinds[out].ext))
            break;
        /* the extension it needs to open on other computers: the dialog
           hasn't asked about a file of that name, so ask here */
        WithExt(spec.name, kKinds[out].ext, full);
        if (FSMakeFSSpec(spec.vRefNum, spec.parID, full, &spec) != noErr)
            break;                      /* none yet (or an error, met below) */
        ParamText(full, "\p", "\p", "\p");
        InitCursor();
        if (CautionAlert(153, NULL) == 2)
            break;
        memcpy(name, full, full[0] + 1);    /* choose again */
    }

    /* into a temporary file first: the one it replaces stays as it was
       until the export is whole */
    SetWatch();
    HideCaret();
    err = MakeTemp(&spec, &tmp);
    if (!err) {
        err = FSpGetFInfo(&tmp, &fi);
        if (!err) {
            fi.fdType = kKinds[out].type;
            fi.fdCreator = kKinds[out].creator;
            err = FSpSetFInfo(&tmp, &fi);
        }
        if (!err)
            err = FSpOpenDF(&tmp, fsRdWrPerm, &O.ref);
        if (err)
            FSpDelete(&tmp);
    }
    if (err) {
        InitCursor();
        ErrorAlert("Nova couldn't make the file.", err);
        return;
    }
    O.err = SetEOF(O.ref, 0);
    O.mem = false;
    O.blen = 0;
    O.flen = 0;
    O.mlen = 0;
    O.enc = kEncRaw;

    err = Plain(kind != kExRTFMs);
    if (!O.err)
        O.err = err;

    if (O.err)
        ;
    else if (kind == kExFDX)
        WriteFdx();
    else if (g.script)
        WriteScript(kind == kExRTF);
    else switch (kind) {
    case kExRTF:
        Walk(&kRtf);
        break;
    case kExRTFMs:
        memset(&RM, 0, sizeof(RM));
        RM.f = g.ms.courier ? "\\f1" : "\\f0";
        {
            Str255 nm, ht;
            HeadName(nm);
            HeadTitle(ht, X.title);
            if (nm[0]) {
                memcpy(RM.head, nm, nm[0] + 1);
                RM.head[++RM.head[0]] = ' ';
                RM.head[++RM.head[0]] = '/';
                RM.head[++RM.head[0]] = ' ';
            }
            memcpy(RM.head + RM.head[0] + 1, ht + 1, ht[0]);
            RM.head[0] += ht[0];
            RM.head[++RM.head[0]] = ' ';
            RM.head[++RM.head[0]] = '/';
            RM.head[++RM.head[0]] = ' ';
        }
        rtfFootFont = g.ms.courier ? "\\f1\\fs24" : "\\f0\\fs24";
        Walk(&kRtfMs);
        rtfFootFont = "\\f0\\fs20";
        break;
    case kExText:
        Walk(&kText);
        break;
    case kExMarkdown:
        WriteMarkdown();
        break;
    case kExHTML:
        Walk(&kHtml);
        break;
    case kExEPUB:
        WriteEpub();
        break;
    }
    OFlush();

    Unplain();

    why[0] = 0;
    if (out != kind && !O.err)
        O.err = ToWord(&tmp, why);
    err = FSClose(O.ref);
    if (O.err)
        err = O.err;
    if (err)
        FSpDelete(&tmp);
    else
        err = SwapFile(&tmp, &spec);
    if (!err && FSpGetFInfo(&spec, &fi) == noErr) {
        /* (a file swapped into keeps its old type) */
        fi.fdType = kKinds[out].type;
        fi.fdCreator = kKinds[out].creator;
        FSpSetFInfo(&spec, &fi);
    }
    if (O.m) {
        free(O.m);
        O.m = NULL;
        O.mcap = 0;
    }
    if (zents) {
        free(zents);
        zents = NULL;
        capZ = 0;
    }
    if (secs) {
        free(secs);
        secs = NULL;
        capSecs = 0;
    }
    FlushVol(NULL, spec.vRefNum);
    InitCursor();
    if (err) {
        ErrorAlert(why[0] ? why : err == memFullErr
                   ? "There isn't enough memory to export the book. "
                     "Try giving Nova more memory in its Get Info window."
                   : "Nova couldn't export the book.", why[0] ? 0 : err);
    }
    if (g.win)
        SetPort(g.win);
}
