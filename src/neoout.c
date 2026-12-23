/*
 * neoout.c - File > Export > NEO Book: a book written as NEO keeps its
 * own, the other way about from neo.c. A folder:
 *
 *   book.json              title, chapters in order, their names, kinds and
 *                          outline notes, loose cards, days written
 *   chapters/ch-*.html     a chapter each: <p>s
 *   notes.html, notes-ch-*.html    the notes pages
 *   darlings.json          passages cut, newest first
 *   stickies.json          the placeholders' words
 *   outline.html           empty (NEO writes one with each book)
 *
 * All in UTF-8. The Mac's side (the folder, the files) is export.c's; this
 * only calls open, put and close, so tests/run.py can run it: a book
 * written here and read by neo.c again must come back the same.
 *
 * Nothing is kept of what is written. The parts of a chapter that go in
 * other files (its sections' notes, its placeholders) are written by going
 * through the chapter again with only those let out (W.mode), and get the
 * same ids each time because they are counted the same way. A chapter
 * with none (the first time through counts them) isn't gone through again.
 *
 * What NEO hasn't got: a quotation becomes NEO's quote style ("poetry"),
 * a subheading a bold line, a list item a line with a bullet.
 */
#include "nova.h"
#include "neoout.h"
#include "unnumb.h"

/* what a page is, in NEO's names (chapterKinds) */
enum { uChapter, uPrologue, uEpilogue, uPart, uUnnumbered, uThanks, uAbout,
       uCopyright, uDedication, uEpigraph };
static const char *const kindName[] = { "chapter", "prologue", "epilogue", "part", "unnumbered",
    "acknowledgments", "about", "copyright", "dedication", "epigraph" };

typedef struct {
    long    head;               /* its "# " line, or -1 */
    long    a, b;               /* its text: paragraphs that start in [a, b) */
    long    number;             /* Chapter 3's, or 0 */
    long    sec, nSec;          /* its sections' notes, the ids before them and how many */
    long    stick, nStick;      /* its placeholders, likewise */
    short   kind;
    Boolean noted;              /* its page of notes is written */
} Unit;

/* what is let out: the page, or only what other files want of it */
enum { mPage, mSections, mStickies };

static struct {
    NeoSave *n;
    Unit    *u;
    long     nu, cap;
    short    mode;
    Boolean  json;              /* inside a JSON string: escape for it */
    Boolean  any;               /* (a list: something is in it already) */
    Boolean  plainPage;         /* notes, cards: no footnotes or placeholders of NEO's */
    long     nSec, nStick;      /* ids given so far */
    long     words;
    Boolean  inWord;
    int      last;              /* the paragraph before: PK_POEM or PK_QUOTE, or neither */
    Boolean  gap;               /* an empty one came since */
    Boolean  bad;               /* out of memory */
} W;

/* ---------------------------------------------------------------- letters */

/* one byte of UTF-8, or of markup */
static void OutB(unsigned char b)
{
    if (W.mode != mPage)
        return;
    if (W.json) {
        if (b == '"' || b == '\\')
            W.n->put('\\');
        else if (b < ' ') {
            W.n->put('\\');
            b = b == '\n' ? 'n' : b == '\t' ? 't' : 'r';
        }
    }
    W.n->put(b);
}

static void S(const char *s)
{
    while (*s)
        OutB((unsigned char)*s++);
}

static void Uni(unsigned long u)
{
    if (u < 0x80)
        OutB((unsigned char)u);
    else if (u < 0x800) {
        OutB((unsigned char)(0xC0 | (u >> 6)));
        OutB((unsigned char)(0x80 | (u & 0x3F)));
    } else if (u < 0x10000) {
        OutB((unsigned char)(0xE0 | (u >> 12)));
        OutB((unsigned char)(0x80 | ((u >> 6) & 0x3F)));
        OutB((unsigned char)(0x80 | (u & 0x3F)));
    } else {
        OutB((unsigned char)(0xF0 | (u >> 18)));
        OutB((unsigned char)(0x80 | ((u >> 12) & 0x3F)));
        OutB((unsigned char)(0x80 | ((u >> 6) & 0x3F)));
        OutB((unsigned char)(0x80 | (u & 0x3F)));
    }
}

/* the letter at t[0..n), an entity ("&#x142;") or Mac Roman; how long it is */
static short Letter(const unsigned char *t, long n, unsigned long *u)
{
    short k = t[0] == '&' ? EntityAt(t, n, u) : 0;
    if (k)
        return k;
    *u = t[0] < 0x80 ? t[0] : kRoman[t[0] - 0x80];
    return 1;
}

static void Html1(unsigned long u)
{
    if (u == '<')
        S("&lt;");
    else if (u == '>')
        S("&gt;");
    else if (u == '&')
        S("&amp;");
    else
        Uni(u);
    if (u == ' ' || u == 0xA0 || u == 0x2014)
        W.inWord = false;
    else if (!W.inWord) {
        W.inWord = true;
        W.words++;
    }
}

static void Number(long v)
{
    char t[14];
    int k = 0;
    if (v < 0) {
        OutB('-');
        v = -v;
    }
    do {
        t[k++] = '0' + v % 10;
        v /= 10;
    } while (v);
    while (k)
        OutB(t[--k]);
}

static void Digits(long v, short n)
{
    long p = 1;
    while (--n > 0)
        p *= 10;
    for (; p; p /= 10)
        OutB((unsigned char)('0' + v / p % 10));
}

/* an id: "ch-t1abcdxy-0003" */
static void Id(const char *what, long k)
{
    S(what);
    OutB('-');
    S(W.n->stamp);
    OutB('-');
    Digits(k, 4);
}

/* text, Mac Roman, as a JSON string */
static void Str(const unsigned char *t, long n)
{
    long i = 0;
    unsigned long u;
    OutB('"');
    W.json = true;
    while (i < n) {
        i += Letter(t + i, n - i, &u);
        Uni(u == CR ? '\n' : u);
    }
    W.json = false;
    OutB('"');
}

static void PStr(const unsigned char *p)
{
    Str(p + 1, p ? p[0] : 0);
}

/* the comma before a list's next thing, and its line */
static void Next(short in)
{
    if (W.any)
        OutB(',');
    W.any = true;
    OutB('\n');
    while (in-- > 0)
        OutB(' ');
}

/* the next thing in a list only one mode writes */
static void Only(short in)
{
    W.mode = mPage;
    Next(in);
}

/* ---- another text in the buffer's place for a while: the notes, a
   darling, a card, read by the same rules as the book ---- */

static struct {
    unsigned char *buf;
    long size, a, b;
    long *fnPos, fnN, fnCap;
    Boolean fnReady;
} lent;

static void Lend(unsigned char *t, long n)
{
    lent.buf = g.buf;
    lent.size = g.bufSize;
    lent.a = g.gapStart;
    lent.b = g.gapEnd;
    lent.fnPos = g.fnPos;
    lent.fnN = g.fnN;
    lent.fnCap = g.fnCap;
    lent.fnReady = g.fnReady;
    g.buf = t;
    g.bufSize = n;
    g.gapStart = g.gapEnd = n;
    g.fnPos = NULL;
    g.fnN = g.fnCap = 0;
    g.fnReady = false;
    ParaCacheFlush();
}

static void Back(void)
{
    FootFree();
    g.buf = lent.buf;
    g.bufSize = lent.size;
    g.gapStart = lent.a;
    g.gapEnd = lent.b;
    g.fnPos = lent.fnPos;
    g.fnN = lent.fnN;
    g.fnCap = lent.fnCap;
    g.fnReady = lent.fnReady;
    ParaCacheFlush();
}

/* ---------------------------------------------------------------- a paragraph */

static void Tags(unsigned char st, Boolean on)
{
    static const struct { unsigned char bit; char t; } tag[4] = {
        { ST_BOLD, 'b' }, { ST_ITALIC, 'i' }, { ST_UNDER, 'u' }, { ST_STRIKE, 's' } };
    short k;
    for (k = 0; k < 4; k++) {
        short j = on ? k : 3 - k;
        if (st & tag[j].bit) {
            S(on ? "<" : "</");
            OutB((unsigned char)tag[j].t);
            OutB('>');
        }
    }
}

/* [a, b) of the paragraph without its marks, in a quoted attribute */
static void Attr(ParaInfo *pi, long a, long b)
{
    long i = a;
    unsigned long u;
    while (i < b) {
        if (pi->st[i] & ST_MARK) {
            if (pi->ch[i] == '[' || (pi->ch[i] == ']' && i + 1 < b))
                OutB(pi->ch[i]);        /* a placeholder in a footnote */
            i++;
            continue;
        }
        i += Letter(pi->ch + i, b - i, &u);
        if (u == '"')
            S("&quot;");
        else if (u == '&')
            S("&amp;");
        else if (u == '<')
            S("&lt;");
        else if (u == '>')
            S("&gt;");
        else
            Uni(u);
    }
}

static void Foot(ParaInfo *pi, short k)
{
    S("<span class=\"fn\" contenteditable=\"false\" data-note=\"");
    Attr(pi, pi->footA[k] + 2, pi->footB[k]);
    S("\">\xE2\x80\x8B</span>");
}

static long theUnit;            /* whose page is being written, from 0 */

static void Sticky(ParaInfo *pi, short k)
{
    W.nStick++;
    S("<span class=\"ph-mark\" data-sid=\"");
    Id("s", W.nStick);
    S("\" contenteditable=\"false\">\xE2\x9A\x91</span>");
    if (W.mode == mStickies) {
        Only(2);
        S("{\n    \"id\": \"");
        Id("s", W.nStick);
        S("\",\n    \"chapterId\": \"");
        Id("ch", theUnit + 1);
        S("\",\n    \"text\": ");
        Str(pi->ch + pi->noteA[k], pi->noteB[k] - pi->noteA[k]);
        S(",\n    \"resolved\": false\n  }");
        W.mode = mStickies;
    }
}

/* The paragraph's words from letter i, with their styles, footnotes and
   placeholders. extras: only the last two (a heading's, which NEO's
   titles can't hold). */
static void Runs(ParaInfo *pi, long i, unsigned char more, Boolean extras)
{
    long n = pi->end - pi->start;
    unsigned char now = 0, st;
    unsigned long u;
    short k;

    W.inWord = false;
    while (i < n) {
        if (!W.plainPage) {
            for (k = 0; k < pi->nFoot && pi->footA[k] != i; k++)
                ;
            if (k < pi->nFoot) {
                Tags(now, false);
                now = 0;
                Foot(pi, k);
                i = pi->footB[k] + 1;
                continue;
            }
            for (k = 0; k < pi->nNotes && pi->noteA[k] - 2 != i; k++)
                ;
            if (k < pi->nNotes && !pi->noteCut[k]) {
                Tags(now, false);
                now = 0;
                Sticky(pi, k);
                i = pi->noteB[k] + 2;
                continue;
            }
        }
        if (extras) {
            i++;
            continue;
        }
        if (pi->st[i] & ST_MARK) {      /* in notes, [[ ]] and ^[ ] stay as typed */
            unsigned char c = pi->ch[i];
            if (W.plainPage && (c == '[' || c == ']' || c == '^'))
                Html1(c);
            i++;
            continue;
        }
        st = (pi->st[i] & (ST_BOLD | ST_ITALIC | ST_UNDER | ST_STRIKE)) | more;
        if (st != now) {
            Tags(now, false);
            Tags(st, true);
            now = st;
        }
        {
            unsigned char c = pi->ch[i];
            if (c > ' ' && c < 0x80 && c != '&' && c != '<' && c != '>' && W.inWord) {
                OutB(c);                /* most letters: a slow Mac feels it */
                i++;
                continue;
            }
        }
        i += Letter(pi->ch + i, n - i, &u);
        Html1(u);
    }
    Tags(now, false);
}

/* The heading whose footnotes and placeholders wait for the chapter's
   first paragraph; -1: none */
static long extra = -1;

static void Extras(void)
{
    long s = extra;
    if (s < 0)
        return;
    extra = -1;
    Runs(GetPara(s, ParaEnd(s)), 0, 0, true);
}

static void Open(const char *cls, long sec)
{
    S("<p");
    if (cls) {
        S(" class=\"");
        S(cls);
        OutB('"');
    }
    if (sec) {
        S(" data-sec-id=\"");
        Id("sec", sec);
        OutB('"');
    }
    OutB('>');
}

/* One paragraph that isn't a break, a heading or a note. False: nothing
   in it. sec: the section whose first it is, or 0 */
static Boolean Para(ParaInfo *pi, long sec)
{
    long from = pi->prefix, i;
    long n = pi->end - pi->start;
    const char *cls = NULL;
    unsigned char more = 0;

    switch (pi->kind) {
    case PK_EMPTY:
        W.gap = true;
        return false;
    case PK_POEM:
        if (n <= from) {                /* between two verses */
            W.gap = true;
            return false;
        }
        cls = "poetry";
        break;
    case PK_QUOTE:
        cls = "poetry";
        break;
    case PK_FLUSH:
        cls = "flush";
        break;
    case PK_LIST:
        cls = W.plainPage ? NULL : "flush";
        break;
    case PK_H1:
    case PK_H2:
    case PK_H3:
        cls = "flush";
        more = ST_BOLD;
        break;
    }
    if (n <= from)
        return false;
    /* two verses, or a quotation and a verse, would run together */
    if ((pi->kind == PK_POEM && (W.last == PK_QUOTE || (W.last == PK_POEM && W.gap))) ||
        (pi->kind == PK_QUOTE && W.last == PK_POEM))
        S("<p class=\"poetry\"><br></p>");
    W.last = pi->kind;
    W.gap = false;
    Open(cls, sec);
    if (pi->kind == PK_LIST) {
        for (i = 0; i < from && pi->ch[i] == ' '; i++)
            ;
        if (pi->ch[i] >= '0' && pi->ch[i] <= '9')
            from = i;                   /* "1. ": as it is */
        else
            S(W.plainPage ? "- " : "\xE2\x80\xA2 ");
    }
    Runs(pi, from, more, false);
    Extras();
    S("</p>");
    return true;
}

/* a card's note, without its "<!-- -->", after what others came before */
static void CardWords(ParaInfo *pi, Boolean more)
{
    long a = pi->prefix, b = pi->end - pi->start;
    unsigned long u;
    while (b > a && pi->ch[b - 1] == ' ')
        b--;
    b -= 3;
    while (b > a && pi->ch[b - 1] == ' ')
        b--;
    if (more && b > a)
        S(" / ");
    while (a < b) {
        a += Letter(pi->ch + a, b - a, &u);
        if (!W.json)                    /* on the page itself */
            Html1(u);
        else
            Uni(u);
    }
}

/* The notes of the section that starts at s, up to its end; whether it has
   one, and any text. */
static Boolean Section(long s, long end, Boolean *text, Boolean write)
{
    Boolean has = false;
    short pre;
    *text = false;
    while (s < end) {
        long e = ParaEnd(s);
        int kind = ParaKind(s, e, &pre);
        if (kind == PK_BREAK)
            break;
        if (kind == PK_CARD) {
            ParaInfo *pi = GetPara(s, e);
            if (e - s > pre + 3) {
                if (write)
                    CardWords(pi, has);
                has = true;
            }
        } else if (kind != PK_EMPTY && e - s > pre)
            *text = true;
        s = e + 1;
    }
    return has;
}

/* A chapter's page; or, by W.mode, only what other files want of it */
static void ChapterBody(long k)
{
    Unit *u = &W.u[k];
    long s = u->a, sec = 0;
    Boolean any = false, text;
    short want = W.mode;

    theUnit = k;
    W.last = PK_EMPTY;
    extra = -1;
    if (u->head >= 0) {
        ParaInfo *pi = GetPara(u->head, ParaEnd(u->head));
        if (pi->nFoot > 0 || pi->nNotes > 0)
            extra = u->head;
        if (u->kind == uPart) {         /* its first line is its title */
            long i = pi->prefix, n = pi->end - pi->start;
            while (i < n && pi->ch[i] != ':')
                i++;
            for (i++; i < n && pi->ch[i] == ' '; i++)
                ;
            if (i < n) {
                extra = -1;
                S("<p>");
                Runs(pi, i, 0, false);
                S("</p>");
                any = true;
            }
        }
    }
    while (s < u->b) {
        long e = ParaEnd(s);
        ParaInfo *pi = GetPara(s, e);
        if (pi->kind == PK_BREAK) {
            Boolean note = Section(e + 1, u->b, &text, false);
            W.last = PK_BREAK;
            sec = 0;
            if (note) {
                sec = ++W.nSec;
                if (want == mSections) {
                    Only(6);
                    S("{\n        \"id\": \"");
                    Id("sec", sec);
                    S("\",\n        \"text\": \"");
                    W.json = true;
                    Section(e + 1, u->b, &text, true);
                    W.json = false;
                    S("\"\n      }");
                    W.mode = want;
                }
            }
            if (note && !text) {        /* planned, not written */
                S("<p class=\"scene-break\" data-sec-brk=\"");
                Id("sec", sec);
                S("\">***</p><p class=\"ghost\" data-sec-id=\"");
                Id("sec", sec);
                S("\">");
                Section(e + 1, u->b, &text, true);
                S("</p>");
                sec = 0;
            } else
                S("<p class=\"scene-break\">***</p>");
            any = true;
        } else if (pi->kind != PK_CARD && Para(pi, sec)) {
            any = true;
            sec = 0;
        }
        s = e + 1;
    }
    if (extra >= 0) {
        S("<p>");
        Extras();
        S("</p>");
    } else if (!any)
        S("<p><br></p>");
}

/* ---------------------------------------------------------------- the pages */

/* [s, e)'s words with no marks, at most max */
static long Flat(long s, long e, unsigned char *out, long max)
{
    ParaInfo *pi = GetPara(s, e);
    long i, n = 0;
    short f;
    for (i = pi->prefix; i < e - s && n < max; i++) {
        for (f = 0; f < pi->nFoot; f++)
            if (i >= pi->footA[f] && i <= pi->footB[f])
                break;
        if (f < pi->nFoot)
            continue;
        for (f = 0; f < pi->nNotes; f++)
            if (i >= pi->noteA[f] && i < pi->noteB[f])
                break;
        if (f < pi->nNotes || (pi->st[i] & ST_MARK) || (pi->ch[i] == ' ' && (n == 0 || out[n - 1] == ' ')))
            continue;
        out[n++] = pi->ch[i];
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    return n;
}

static Boolean Same(const unsigned char *t, long n, const char *w)
{
    return NameIs(t, n, w) == n && n == (long)strlen(w);
}

static Unit *Add(long head, long a, short kind)
{
    Unit *u;
    if (W.nu == W.cap) {
        long cap = W.cap + 64;
        u = (Unit *)realloc(W.u, cap * sizeof(Unit));
        if (!u) {
            W.bad = true;
            return NULL;
        }
        W.u = u;
        W.cap = cap;
    }
    u = &W.u[W.nu++];
    u->head = head;
    u->a = u->b = a;
    u->number = 0;
    u->kind = kind;
    u->noted = false;
    return u;
}

/* What a chapter is, by its name */
static short KindOf(const unsigned char *t, long n, Boolean shared)
{
    if (NameIs(t, n, "prologue") > 0)
        return uPrologue;
    if (NameIs(t, n, "epilogue") > 0)
        return uEpilogue;
    if (Same(t, n, "acknowledgments") || Same(t, n, "acknowledgements"))
        return uThanks;
    if (Same(t, n, "about the author"))
        return uAbout;
    if (Same(t, n, "copyright"))
        return uCopyright;
    if (Same(t, n, "dedication"))
        return uDedication;
    if (Same(t, n, "epigraph"))
        return uEpigraph;
    if (UnnumberedName(t, n))
        return (t[0] | 32) == 'p' && (t[1] | 32) == 'a' ? uPart : uUnnumbered;
    return shared ? uUnnumbered : uChapter;
}

/* What a page with no heading is, by what it says */
static short Guess(long a, long b)
{
    unsigned char t[400];
    long n, i;
    while (a < b && BufAt(a) == CR)
        a++;
    n = b - a < (long)sizeof(t) ? b - a : (long)sizeof(t);
    if (n <= 0)
        return uEpigraph;
    if (b - a > 1500)
        return uUnnumbered;             /* the story has begun, with no heading */
    BufCopy(a, n, t);
    for (i = 0; i < n; i++)
        if (t[i] == 0xA9 || (i + 8 <= n && memcmp(t + i, "opyright", 8) == 0) ||
            (i + 4 <= n && memcmp(t + i, "ISBN", 4) == 0))
            return uCopyright;
    i = t[0] == '^' && n > 2 ? 2 : 0;
    while (i < n && (t[i] == '*' || t[i] == '_'))
        i++;
    if (b - a < 200 && (memcmp(t + i, "For ", 4) == 0 || memcmp(t + i, "To ", 3) == 0 ||
                        memcmp(t + i, "In memory", 9) == 0))
        return uDedication;
    return uEpigraph;
}

/* The book as NEO's pages: a page for each "# " heading, for each of the
   shared pages, and for each section before the first chapter */
static void Units(void)
{
    long len = BufLen(), s, e, number = 0;
    Boolean chapters = false, front = false;
    unsigned char t[256];
    Unit *u = NULL;
    short pre;

    for (s = 0; s < len && !chapters; s = ParaEnd(s) + 1)
        if (!InPages(s) && BufAt(s) == '#' && ParaKind(s, ParaEnd(s), &pre) == PK_H1)
            chapters = true;
    for (s = 0; s < len && !W.bad; s = e + 1) {
        int at = PageStarts(s), kind;
        e = ParaEnd(s);
        kind = ParaKind(s, e, &pre);
        if (kind == PK_H1) {
            long n = Flat(s, e, t, sizeof(t));
            u = Add(s, e + 1, KindOf(t, n, InPages(s)));
            if (u && u->kind == uChapter)
                u->number = ++number;
            front = false;
        } else if (at >= 0 && gPages.p[at].bare && InPages(s)) {
            u = Add(-1, s, uEpigraph);
            if (u) {
                const unsigned char *l = gPages.p[at].label;
                u->kind = KindOf(l + 1, l[0], true);
                if (u->kind == uUnnumbered)
                    u->kind = uEpigraph;
            }
            front = false;
        } else if (!InPages(s) && (!u || (at >= 0 && s == gPages.front))) {
            if (kind == PK_EMPTY || (chapters && kind == PK_BREAK)) {
                u = NULL;               /* not begun yet */
                continue;
            }
            u = Add(-1, s, chapters ? uEpigraph : uChapter);
            if (u && !chapters)
                u->number = ++number;
            front = chapters;
        } else if (front && kind == PK_BREAK) {     /* the next page before chapter 1 */
            u = NULL;
            continue;
        }
        if (u)
            u->b = e < len ? e + 1 : len;
    }
    for (s = 0; s < W.nu; s++)
        if (W.u[s].kind == uEpigraph && W.u[s].head < 0 && !InPages(W.u[s].a))
            W.u[s].kind = Guess(W.u[s].a, W.u[s].b);
}

/* A page's name as Nova's other files have it: its heading, or "Chapter 3" */
static long NameOf(Unit *u, unsigned char *t, long max)
{
    long n = u->head >= 0 ? Flat(u->head, ParaEnd(u->head), t, max) : 0;
    if (n == 0 && u->number > 0) {
        char d[14];
        long v = u->number;
        int k = 0;
        memcpy(t, "Chapter ", 8);
        for (n = 8; v; v /= 10)
            d[k++] = '0' + v % 10;
        while (k)
            t[n++] = d[--k];
    }
    return n;
}

/* ---------------------------------------------------------------- notes */

/* the paragraphs of t, one after another */
static long Paras(unsigned char *t, long n, Boolean bare)
{
    long s = 0, e, k = 0;
    Lend(t, n);
    W.plainPage = true;
    W.last = PK_EMPTY;
    while (s < n) {
        ParaInfo *pi;
        e = ParaEnd(s);
        pi = GetPara(s, e);
        if (pi->kind == PK_BREAK)
            S("<p>***</p>");
        else if (pi->kind == PK_CARD)
            ;
        else if (bare)                  /* the only one: no <p> */
            Runs(pi, pi->prefix, 0, false), k++;
        else if (Para(pi, 0))
            k++;
        s = e + 1;
    }
    W.plainPage = false;
    Back();
    return k;
}

/* the page that starts at i (after its "## " line, or the file's start):
   where the next one's "## " is */
static long NotesTo(long i)
{
    unsigned char *f = W.n->notes;
    long n = W.n->notesN;
    while (i < n && !(f[i] == '#' && i + 2 < n && f[i + 1] == '#' && f[i + 2] == ' ' &&
                      (i == 0 || f[i - 1] == CR))) {
        while (i < n && f[i] != CR)
            i++;
        i++;
    }
    return i < n ? i : n;
}

/* "Subtitle: " at the top of the book's own notes, where neo.c put it */
static long TopLine(long a, long b, const char *what, long *from, long *to)
{
    unsigned char *f = W.n->notes;
    long k = strlen(what);
    *from = *to = a;
    if (a + k >= b || memcmp(f + a, what, k) != 0)
        return a;
    *from = a + k;
    for (a += k; a < b && f[a] != CR; a++)
        ;
    *to = a;
    while (a < b && f[a] == CR)
        a++;
    return a;
}

static long subA, subB, serA, serB, noteA, noteB;   /* in the notes file */

static void NotesTop(void)
{
    unsigned char *f = W.n->notes;
    long i = 0, n = f ? W.n->notesN : 0;
    subA = subB = serA = serB = noteA = noteB = 0;
    if (n == 0)
        return;
    while (i < n && (f[i] == CR || f[i] == ' '))
        i++;
    if (i + 4 <= n && memcmp(f + i, "<!--", 4) == 0) {
        while (i + 3 <= n && memcmp(f + i, "-->", 3) != 0)
            i++;
        i += 3;
        while (i < n && (f[i] == CR || f[i] == ' '))
            i++;
    }
    if (i > n)
        i = n;
    noteB = NotesTo(i);
    i = TopLine(i, noteB, "Subtitle: ", &subA, &subB);
    noteA = TopLine(i, noteB, "Series: ", &serA, &serB);
}

static void Notes(void)
{
    unsigned char *f = W.n->notes, t[256];
    long i, k, a, b, e, n;
    short pass;

    W.n->open("notes.html");
    if (noteB > noteA)
        Paras(f + noteA, noteB - noteA, false);
    /* each chapter's on its own page; one no chapter has now goes on the
       book's, under its name */
    for (pass = 0; pass < 2; pass++) {
        for (i = noteB; f && i < W.n->notesN; i = b) {
            for (e = i; e < W.n->notesN && f[e] != CR; e++)
                ;
            a = e < W.n->notesN ? e + 1 : e;
            b = NotesTo(a);
            i += 3;
            while (e > i && f[e - 1] == ' ')
                e--;
            for (k = 0; k < W.nu; k++) {
                if (InPages(W.u[k].a) || W.u[k].noted)
                    continue;
                n = NameOf(&W.u[k], t, 47);
                if (n == e - i && n > 0 && memcmp(t, f + i, n) == 0)
                    break;
            }
            if (pass == 0) {
                if (k < W.nu)
                    W.u[k].noted = true;
                else {
                    S("<p class=\"flush\"><b>");
                    for (n = i; n < e;) {
                        unsigned long u;
                        n += Letter(f + n, e - n, &u);
                        Html1(u);
                    }
                    S("</b></p>");
                    Paras(f + a, b - a, false);
                }
            } else if (k < W.nu) {
                char name[48];
                long d = k + 1;
                short j;
                W.u[k].noted = true;
                strcpy(name, "notes-ch-");
                strcat(name, W.n->stamp);
                strcat(name, "-0000.html");
                for (j = (short)strlen(name) - 6; d; d /= 10)
                    name[j--] = '0' + d % 10;
                W.n->open(name);
                Paras(f + a, b - a, false);
                W.n->close();
            }
        }
        if (pass == 0) {
            W.n->close();
            for (k = 0; k < W.nu; k++)
                W.u[k].noted = false;
        }
    }
}

/* ---------------------------------------------------------------- darlings */

/* The words just before a cut, or just after it (Nova keeps 60 letters of
   its Markdown), as NEO looks for them: with no marks, paragraphs run
   together. Cut short at anything NEO has in another way. */
static void Anchor(const unsigned char *f, long a, long b, Boolean before)
{
    unsigned char t[200];
    long n = 0, i, from = 0, to;
    Boolean line = !before;             /* (the first line's start isn't here) */

    for (i = a; i < b && n < (long)sizeof(t) - 1; i++) {
        unsigned char c = f[i];
        if (c == '\\' && i + 1 < b)
            c = f[++i] == 'r' ? CR : f[i];
        t[n++] = c;
    }
    to = n;
    /* what stands for something else: a mark that isn't a letter's own */
    for (i = 0; i < n; i++) {
        long e;
        if (i == 0 ? line : t[i - 1] == CR) {
            for (e = i; e < n && t[e] != CR; e++)
                ;
            if (t[i] == '#' || t[i] == '<' || t[i] == '>' || (e - i >= 3 && (memcmp(t + i, "***", 3) == 0 ||
                memcmp(t + i, "---", 3) == 0))) {
                if (before)
                    from = e < n ? e + 1 : n;
                else if (i < to)
                    to = i;
            }
            if ((t[i] == '^' || t[i] == '|') && i + 1 < n && t[i + 1] == ' ')
                t[i] = t[i + 1] = CR;       /* no letters there */
        }
        if (t[i] == '[' || t[i] == ']' || t[i] == '\\' || t[i] == '`') {
            if (before)
                from = i + 1;
            else if (i < to)
                to = i > 0 && t[i - 1] == '^' ? i - 1 : i;
        }
    }
    if (before && to > 0 && t[to - 1] == '^')
        to--;
    for (i = n = from; i < to; i++) {
        unsigned char c = t[i];
        if (c == CR || c == '*' || (c == '~' && ((i > 0 && t[i - 1] == '~') || (i + 1 < to && t[i + 1] == '~'))) ||
            (c == '_' && (i == 0 || i + 1 >= to || t[i - 1] <= ' ' || t[i + 1] <= ' ' ||
                          strchr(".,;:!?)\"", t[i + 1]))))
            continue;
        t[n++] = c;
    }
    if (n > from)
        Str(t + from, n - from);
    else
        S("null");
}

static Boolean Head(const unsigned char *f, long a, long e, const char *key, long *va, long *vb)
{
    long k = strlen(key);
    if (a + k > e || memcmp(f + a, key, k) != 0)
        return false;
    *va = a + k;
    *vb = e;
    return true;
}

/* "Tue, Dec 8, 2026 9:41 PM" as NEO keeps it, in Greenwich's time; the
   export's own time if it can't be read */
static void Date(const unsigned char *f, long a, long b)
{
    static const char mon[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    static const char len[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    long m = 0, d = 0, y = 0, h = -1, mi = 0, i, k, v, at;
    Boolean pm = false, am = false;

    for (i = a; i < b; i++) {
        if ((f[i] | 32) >= 'a' && (f[i] | 32) <= 'z' && f[i] < 0x80) {
            for (k = i; k < b && (f[k] | 32) >= 'a' && (f[k] | 32) <= 'z'; k++)
                ;
            if (k - i >= 3 && !m) {
                for (v = 0; v < 12; v++)
                    if ((f[i] | 32) == mon[3 * v] && (f[i + 1] | 32) == mon[3 * v + 1] &&
                        (f[i + 2] | 32) == mon[3 * v + 2])
                        m = v + 1;
            } else if (k - i == 2 && (f[i + 1] | 32) == 'm') {
                pm = (f[i] | 32) == 'p';
                am = !pm;
            }
            i = k - 1;
        } else if (f[i] >= '0' && f[i] <= '9') {
            for (k = i, v = 0; k < b && f[k] >= '0' && f[k] <= '9'; k++)
                v = v * 10 + f[k] - '0';
            if (k < b && f[k] == ':' && h < 0)
                h = v;
            else if (i > a && f[i - 1] == ':')
                mi = v;
            else if (v > 31)
                y = v;
            else if (!d)
                d = v;
            i = k - 1;
        }
    }
    if (y < 100 && y > 0)
        y += y < 40 ? 2000 : 1900;
    if (!m || !d || d > 31 || y < 1900 || y > 9999) {
        S(W.n->now);
        return;
    }
    if (h < 0)
        h = 12;
    else if (pm && h < 12)
        h += 12;
    else if (am && h == 12)
        h = 0;
    at = h * 60 + mi - W.n->zone;
#define DAYS (len[m - 1] + (m == 2 && y % 4 == 0))
    if (at < 0) {
        at += 1440;
        if (--d < 1) {
            if (--m < 1)
                m = 12, y--;
            d = DAYS;
        }
    } else if (at >= 1440) {
        at -= 1440;
        if (++d > DAYS) {
            d = 1;
            if (++m > 12)
                m = 1, y++;
        }
    }
    Digits(y, 4);
    OutB('-');
    Digits(m, 2);
    OutB('-');
    Digits(d, 2);
    OutB('T');
    Digits(at / 60, 2);
    OutB(':');
    Digits(at % 60, 2);
    S(":00.000Z");
}

/* t's words alone, a blank line between paragraphs */
static void PlainWords(unsigned char *t, long n)
{
    long s = 0, i;
    Boolean any = false;
    unsigned long u;
    Lend(t, n);
    while (s < n) {
        long e = ParaEnd(s);
        ParaInfo *pi = GetPara(s, e);
        if (e > s && pi->kind != PK_CARD) {
            if (any)
                Uni('\n'), Uni('\n');
            any = true;
            for (i = pi->kind == PK_BREAK ? 0 : pi->prefix; i < e - s;) {
                if (pi->kind != PK_BREAK && (pi->st[i] & ST_MARK)) {
                    i++;
                    continue;
                }
                i += Letter(pi->ch + i, e - s - i, &u);
                Uni(u);
            }
        }
        s = e + 1;
    }
    Back();
}

static void Darlings(void)
{
    static const char head[] = "<!-- darling\r";
    unsigned char *f = W.n->darl, t[256];
    long n = f ? W.n->darlN : 0, i, count = 0;

    W.n->open("darlings.json");
    OutB('[');
    W.any = false;
    for (i = 0; i < n;) {
        long date[2] = { 0, 0 }, from[2] = { 0, 0 }, bef[2] = { 0, 0 }, aft[2] = { 0, 0 };
        long j, e, a, b, k, q, m;
        if ((i > 0 && f[i - 1] != CR) || i + 13 > n || memcmp(f + i, head, 13) != 0) {
            i++;
            continue;
        }
        for (j = i + 13; j < n && !(j + 3 <= n && memcmp(f + j, "-->", 3) == 0); j = e + 1) {
            for (e = j; e < n && f[e] != CR; e++)
                ;
            if (!Head(f, j, e, "date: ", &date[0], &date[1]) && !Head(f, j, e, "from: ", &from[0], &from[1]) &&
                !Head(f, j, e, "before: ", &bef[0], &bef[1]))
                Head(f, j, e, "after: ", &aft[0], &aft[1]);
        }
        a = j + 4 < n ? j + 4 : n;
        for (b = a; b < n && !(f[b] == '<' && f[b - 1] == CR && b + 13 <= n && memcmp(f + b, head, 13) == 0); b++)
            ;
        i = b;
        while (b > a && f[b - 1] == CR)
            b--;
        if (b == a)
            continue;
        /* its chapter, by the name it was cut from ("3. The Weir") */
        for (q = from[0]; q < from[1] && f[q] >= '0' && f[q] <= '9'; q++)
            ;
        q = q > from[0] && q + 1 < from[1] && f[q] == '.' && f[q + 1] == ' ' ? q + 2 : from[0];
        for (k = 0; k < W.nu; k++) {
            m = NameOf(&W.u[k], t, 120);
            if (m > 0 && !InPages(W.u[k].a) && ((m == from[1] - q && memcmp(t, f + q, m) == 0) ||
                (m == from[1] - from[0] && memcmp(t, f + from[0], m) == 0)))
                break;
        }
        Next(2);
        S("{\n    \"id\": \"");
        Id("d", ++count);
        S("\",\n    \"html\": \"");
        W.json = true;
        for (q = a; q < b && f[q] != CR; q++)
            ;
        Paras(f + a, b - a, q == b && !strchr("|^>#", f[a]));
        W.json = false;
        S("\",\n    \"text\": \"");
        W.json = true;
        PlainWords(f + a, b - a);
        W.json = false;
        S("\",\n    \"chapterId\": ");
        if (k < W.nu) {
            OutB('"');
            Id("ch", k + 1);
            OutB('"');
        } else
            S("null");
        S(",\n    \"chapterLabel\": ");
        Str(f + from[0], from[1] - from[0]);
        S(",\n    \"anchorPrefix\": ");
        Anchor(f, bef[0], bef[1], true);
        S(",\n    \"anchorSuffix\": ");
        Anchor(f, aft[0], aft[1], false);
        S(",\n    \"date\": \"");
        Date(f, date[0], date[1]);
        S("\"\n  }");
    }
    S(W.any ? "\n]" : "]");
    W.n->close();
}

/* ---------------------------------------------------------------- book.json */

static void Key(const char *k)
{
    S(",\n  \"");
    S(k);
    S("\": ");
}

static void EndList(const char *end)
{
    S(W.any ? "\n  " : "");
    S(end);
}

/* The loose cards: each a "***" line, its note, and any text */
static void Loose(void)
{
    unsigned char *f = W.n->cards;
    long n = f ? W.n->cardsN : 0, i = 0, k = 0;

    Key("looseCards");
    OutB('[');
    W.any = false;
    while (i < n) {
        long a, b;
        Boolean text, note;
        if (!((i == 0 || f[i - 1] == CR) && i + 3 <= n && memcmp(f + i, "***", 3) == 0 &&
              (i + 3 == n || f[i + 3] == CR))) {
            i++;
            continue;
        }
        a = i + 3 < n ? i + 4 : n;
        for (b = a; b < n && !(f[b - 1] == CR && b + 3 <= n && memcmp(f + b, "***", 3) == 0 &&
                               (b + 3 == n || f[b + 3] == CR)); b++)
            ;
        i = b;
        Lend(f + a, b - a);
        note = Section(0, b - a, &text, false);
        Back();
        if (!note && !text)
            continue;
        Next(4);
        S("{\n      \"id\": \"");
        Id("lc", ++k);
        S("\",\n      \"text\": \"");
        W.json = true;
        Lend(f + a, b - a);
        Section(0, b - a, &text, true);
        Back();
        W.json = false;
        OutB('"');
        if (text) {
            S(",\n      \"html\": \"");
            W.json = true;
            W.words = 0;
            Paras(f + a, b - a, false);
            W.json = false;
            S("\",\n      \"words\": ");
            Number(W.words);
        }
        S("\n    }");
    }
    EndList("]");
}

/* The days written: Statistics.csv's "2026-12-08,1200,1950,..." */
static void Days(void)
{
    unsigned char *f = W.n->stats;
    long n = f ? W.n->statsN : 0, i, e;

    Key("dailyCounts");
    OutB('{');
    W.any = false;
    for (i = 0; i < n; i = e + 1) {
        long v[3] = { 0, 0, 0 }, k, j = i + 11;
        for (e = i; e < n && f[e] != CR; e++)
            ;
        if (e - i < 13 || f[i] < '0' || f[i] > '9' || f[i + 4] != '-' || f[i + 7] != '-' || f[i + 10] != ',')
            continue;
        for (k = 0; k < 3; k++, j++)
            for (; j < e && f[j] >= '0' && f[j] <= '9'; j++)
                v[k] = v[k] * 10 + f[j] - '0';
        /* NEO's words for a day are the end less the start, below 0 if older
           ones were cut: Nova keeps those written beside a start of 0 */
        if (v[2] > 0 && v[1] - v[0] < v[2])
            v[0] = v[1] - v[2];
        Next(4);
        Str(f + i, 10);
        S(": {\n      \"start\": ");
        Number(v[0]);
        S(",\n      \"end\": ");
        Number(v[1]);
        S("\n    }");
    }
    EndList("}");
}

static void BookJson(void)
{
    unsigned char t[256];
    long k, n, i;
    Boolean text;

    W.n->open("book.json");
    S("{\n  \"id\": ");
    PStr(W.n->folder);
    Key("title");
    PStr(W.n->title[0] ? W.n->title : (const unsigned char *)"\010Untitled");
    Key("subtitle");
    Str(W.n->notes + subA, subB - subA);
    Key("series");
    if (serB > serA)
        Str(W.n->notes + serA, serB - serA);
    else
        PStr(W.n->series);
    Key("author");
    PStr(W.n->author[0] ? W.n->author : (const unsigned char *)"\011Anonymous");
    Key("wordGoal");
    Number(W.n->goal > 0 ? W.n->goal : 0);
    Key("created");
    OutB('"');
    S(W.n->now);
    OutB('"');
    Key("modified");
    OutB('"');
    S(W.n->now);
    OutB('"');
    Key("chapterOrder");
    OutB('[');
    W.any = false;
    for (k = 0; k < W.nu; k++) {
        Next(4);
        OutB('"');
        Id("ch", k + 1);
        OutB('"');
    }
    EndList("]");
    Key("tabNames");
    S("{\n    \"notes\": \"Notes\",\n    \"outline\": \"Outline\"\n  }");

    Key("chapterTitles");
    OutB('{');
    W.any = false;
    for (k = 0; k < W.nu; k++) {
        Unit *u = &W.u[k];
        if (u->head < 0 || u->kind == uPart || u->kind >= uThanks)
            continue;
        n = Flat(u->head, ParaEnd(u->head), t, sizeof(t));
        i = 0;
        if (u->kind == uPrologue || u->kind == uEpilogue)
            for (i = 8; i < n && (t[i] == ':' || t[i] == ' '); i++)
                ;
        if (i >= n)
            continue;
        Next(4);
        OutB('"');
        Id("ch", k + 1);
        S("\": ");
        Str(t + i, n - i);
    }
    EndList("}");

    Key("chapterKinds");
    OutB('{');
    W.any = false;
    for (k = 0; k < W.nu; k++)
        if (W.u[k].kind != uChapter) {
            Next(4);
            OutB('"');
            Id("ch", k + 1);
            S("\": \"");
            S(kindName[W.u[k].kind]);
            OutB('"');
        }
    EndList("}");

    Key("chapterNotes");
    OutB('{');
    W.any = false;
    for (k = 0; k < W.nu; k++)
        if (Section(W.u[k].a, W.u[k].b, &text, false)) {
            Next(4);
            OutB('"');
            Id("ch", k + 1);
            S("\": \"");
            W.json = true;
            Section(W.u[k].a, W.u[k].b, &text, true);
            W.json = false;
            OutB('"');
        }
    EndList("}");

    Key("sectionNotes");
    OutB('{');
    {
        Boolean first = true;
        for (k = 0; k < W.nu; k++) {
            if (W.u[k].nSec == 0)
                continue;
            W.nSec = W.u[k].sec;
            S(first ? "\n    \"" : ",\n    \"");
            first = false;
            Id("ch", k + 1);
            S("\": [");
            W.any = false;
            W.mode = mSections;
            ChapterBody(k);
            W.mode = mPage;
            S("\n    ]");
        }
        S(first ? "}" : "\n  }");
    }
    Loose();
    Days();
    Key("wordCount");
    Number(W.n->words);
    S("\n}");
    W.n->close();
}

/* ---------------------------------------------------------------- the book */

int NeoWrite(NeoSave *n)
{
    long k, d;
    char name[48];
    short j;

    memset(&W, 0, sizeof(W));
    W.n = n;
    Units();
    if (W.nu == 0 && !W.bad)
        Add(-1, BufLen(), uChapter);
    if (W.bad) {
        free(W.u);
        return 1;
    }
    for (k = 0; k < W.nu; k++) {
        strcpy(name, "chapters/ch-");
        strcat(name, n->stamp);
        strcat(name, "-0000.html");
        for (j = (short)strlen(name) - 6, d = k + 1; d; d /= 10)
            name[j--] = '0' + d % 10;
        n->open(name);
        W.u[k].sec = W.nSec;
        W.u[k].stick = W.nStick;
        ChapterBody(k);
        W.u[k].nSec = W.nSec - W.u[k].sec;
        W.u[k].nStick = W.nStick - W.u[k].stick;
        n->close();
    }
    n->open("stickies.json");
    OutB('[');
    W.any = false;
    W.mode = mStickies;
    for (k = 0; k < W.nu; k++)
        if (W.u[k].nStick > 0) {
            W.nStick = W.u[k].stick;
            ChapterBody(k);
        }
    W.mode = mPage;
    S(W.any ? "\n]" : "]");
    n->close();
    NotesTop();
    Notes();
    n->open("outline.html");
    n->close();
    Darlings();
    BookJson();                         /* last: a folder without it is no book */
    free(W.u);
    W.u = NULL;
    return W.bad;
}

void NeoFolder(const unsigned char *title, const char *stamp, unsigned char *out)
{
    static const char plain[] = "aacenouaaaaaaceeeeiiiinooooouuuu";
    short n, i, max = (short)(31 - 5 - 1 - strlen(stamp));
    memcpy(out + 1, "book-", 5);
    n = 5;
    for (i = 1; i <= title[0] && n < 5 + max; i++) {
        unsigned char c = title[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c >= 0x80 && c < 0xA0)
            c = plain[c - 0x80];
        else if (c == 0xCB || c == 0xCC)
            c = 'a';
        else if (c == 0xCD)
            c = 'o';
        if (c == '\'' || c == 0xD5)
            continue;                   /* "Ada's" is "adas" */
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out[1 + n++] = c;
        else if (out[n] != '-')
            out[1 + n++] = '-';
    }
    if (i <= title[0] && title[i] != ' ' && out[n] != '-') {    /* cut: at a whole word */
        short k = n;
        while (k > 5 && out[k] != '-')
            k--;
        if (k > 5)
            n = k;
    }
    if (out[n] != '-')
        out[1 + n++] = '-';
    memcpy(out + 1 + n, stamp, strlen(stamp));
    out[0] = (unsigned char)(n + strlen(stamp));
}
