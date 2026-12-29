/*
 * doc.c - books on disk.
 *
 * A book is one Markdown text file (type TEXT, creator NOVa). In memory each
 * paragraph is one CR-terminated line; on disk paragraphs are separated by a
 * blank line, as Markdown expects, so other Markdown apps read it correctly.
 *
 * Saving is crash-safe: the book is written to a temporary file, which is then
 * swapped with the real one (FSpExchangeFiles). The first save of a session
 * keeps the previous version as "<name> backup".
 *
 * The resource fork holds a small 'FOst' resource with the caret position and
 * the word count at the start of today, for the daily goal.
 */
#include "nova.h"

/* A big block: from Nova's own memory if it can, or else borrowed from
   the system's spare memory ("temporary memory", System 7 on), which
   Nova's own share can't grow into. *temp: the borrowed handle, or NULL. */
static Boolean CanBorrow(void)
{
    static short can = -1;
    long r;
    if (can < 0)
        can = Gestalt(gestaltOSAttr, &r) == noErr && (r & (1L << gestaltRealTempMemory)) ? 1 : 0;
    return can;
}

void *BigNew(long size, Handle *temp)
{
    void *p = malloc(size);
    OSErr err;
    Handle h;
    *temp = NULL;
    if (p || !CanBorrow())
        return p;
    h = TempNewHandle(size, &err);
    if (!h)
        return NULL;
    HLock(h);
    *temp = h;
    return *h;
}

void BigFree(void *p, Handle temp)
{
    if (temp)
        DisposeHandle(temp);
    else if (p)
        free(p);
}

/* realloc for a big block that only lasts a moment (a manuscript being
   brought in, a Word file's): n bytes, or free it when n is 0. From
   kRoomBig up it is borrowed from outside Nova's memory if the Mac has
   some to spare, which leaves Nova's for the book. */
#define kRoomBig 49152L
typedef struct {
    Handle temp;                        /* borrowed, or NULL */
    long size;
} RoomHead;

void *BigRoom(void *p, long n)
{
    RoomHead *h = p ? (RoomHead *)p - 1 : NULL, *q = NULL;
    Handle temp = h ? h->temp : NULL;
    long all = n + sizeof(RoomHead);
    OSErr err;

    if (n == 0) {
        if (temp)
            DisposeHandle(temp);
        else if (h)
            free(h);
        return NULL;
    }
    if (temp) {
        HUnlock(temp);
        SetHandleSize(temp, all);
        err = MemError();
        HLock(temp);
        if (err == noErr) {
            h = (RoomHead *)*temp;
            h->size = n;
            return h + 1;
        }
        h = (RoomHead *)*temp;
    } else if (h && n < kRoomBig) {
        q = (RoomHead *)realloc(h, all);
        if (!q)
            return NULL;
        q->size = n;
        return q + 1;
    }
    /* a new block */
    temp = NULL;
    if (n >= kRoomBig && CanBorrow()) {
        temp = TempNewHandle(all, &err);
        if (temp) {
            HLock(temp);
            q = (RoomHead *)*temp;
        }
    }
    if (!q && h && !h->temp) {          /* its own block, made bigger */
        q = (RoomHead *)realloc(h, all);
        if (q)
            q->size = n;
        return q ? q + 1 : NULL;
    }
    if (!q)
        q = (RoomHead *)malloc(all);
    if (!q)
        return NULL;
    q->temp = temp;
    q->size = n;
    if (h) {
        BlockMoveData(h + 1, q + 1, h->size < n ? h->size : n);
        if (h->temp)
            DisposeHandle(h->temp);
        else
            free(h);
    }
    return q + 1;
}


typedef struct {
    short           version;
    short           pad;
    unsigned long   baseDay;
    long            baseWords;
    long            selStart;
    long            top;            /* version 1: line number of the top
                                       line; 2: its text position */
    short           hasRect;        /* added later (older ones end here): */
    short           pad2;
    Rect            winRect;        /* the window, if sized by hand */
} DocState;


unsigned long Today(void)
{
    unsigned long secs;
    GetDateTime(&secs);
    return secs / 86400UL;
}

/* ---------------------------------------------------------------- words */

static Boolean IsLetter(unsigned char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return true;
    if (c >= 0x80) {
        switch (c) {
        case 0xA5: case 0xC7: case 0xC8: case 0xC9: case 0xCA:
        case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xE1:
            return false;
        }
        return true;
    }
    return false;
}

static Boolean IsSep(unsigned char c)
{
    return c == ' ' || c == CR || c == '\t' || c == 0xCA || c == 0xD0 || c == 0xD1;
}

/* A word is a run of non-separators containing at least one letter; a
   card's note "<!-- ... -->" has none, nor has a [[placeholder]].
   cls: 0 = other, 1 = separator, 2 = letter. A table and a direct walk over
   the text on each side of the gap keep this quick for a whole book. */
static unsigned char cls[256];

enum { cNone = 0, /* 1-3: in a card's note */ cSynopsis = 8, cTitle, cEscape };

typedef struct {
    Boolean inTok, hasWord, bol, code;  /* (code: inside `...`) */
    short   c;                          /* what it is in, of the above */
    const unsigned char *p2, *e2;       /* the text past the gap, still to come */
} Counting;

/* The k-th character on from p, past the gap if need be; -1 at the end */
static int Ahead(const Counting *s, const unsigned char *p, const unsigned char *e, long k)
{
    if (k < e - p)
        return p[k];
    k -= e - p;
    return s->p2 && k < s->e2 - s->p2 ? s->p2[k] : -1;
}

/* On by k characters, past the gap if need be */
static void Skip(Counting *s, const unsigned char **p, const unsigned char *e, long k)
{
    if (k > e - *p) {
        s->p2 += k - (e - *p);
        *p = e;
    } else
        *p += k;
}

/* How far on the paragraph's next "`" is, from the k-th on from p; -1: none */
static long CodeEnd(const Counting *s, const unsigned char *p, const unsigned char *e, long k)
{
    int c;
    for (; (c = Ahead(s, p, e, k)) >= 0 && c != CR; k++)
        if (c == '`')
            return k;
    return -1;
}

/* How long the placeholder at p is, "[[" to "]]", or 0 if it's none. As the
   page has it (ParseMarks): closed in the same paragraph, or in a script
   before a blank line, with no other "[[" first; a "]]" in `code` or after a
   "\" doesn't close it. */
static long PlaceLen(const Counting *s, const unsigned char *p, const unsigned char *e)
{
    long k, code = -1;                  /* code: where the "`...`" k is in ends */
    int c, next;
    for (k = 2; (c = Ahead(s, p, e, k)) >= 0; k++) {
        next = Ahead(s, p, e, k + 1);
        if (c == '[' && next == '[')
            return 0;
        if (k <= code)
            continue;
        if (c == ']' && next == ']')
            return k + 2;
        if (c == '\\' && next != CR && next != '[')
            k++;
        else if (c == '`' && !g.script)
            code = CodeEnd(s, p, e, k + 1);
        else if (c == CR && (!g.script || next == CR || next == kBookMark))
            return 0;
    }
    return 0;
}

static long CountSpan(const unsigned char *p, const unsigned char *e, Counting *s)
{
    long n = 0;
    Boolean t = s->inTok, w = s->hasWord, b = s->bol;
    short c = s->c;
    while (p < e) {
        unsigned char ch = *p++, k = cls[ch];
        Boolean wasB = b;
        b = ch == CR;
        if (b)
            s->code = false;
        if (c) {
            if (c == cEscape) {         /* after a "\": no bracket or code */
                c = cNone;
                if (ch == '[' || ch == '`' || ch == '\\') {
                    t = true;
                    continue;
                }                       /* (else as any other) */
            } else {
                if (c >= cSynopsis) {
                    if (ch == CR)       /* a script's synopsis, or a book's */
                        c = cNone;      /* title in an omnibus: not words */
                } else if ((ch == '>' && c >= 3) || ch == CR)
                    /* in a card's note "<!-- ... -->": not words. It ends at
                       "-->", or at the end of its paragraph. c counts the
                       dashes seen + 1. */
                    c = cNone;
                else
                    c = ch == '-' ? (c < 3 ? c + 1 : 3) : 1;
                continue;
            }
        }
        if (k == 2) {
            t = w = true;
            continue;
        }
        if (k == 1) {
            if (w)
                n++;
            t = w = false;
            continue;
        }
        if (ch == '`' && !g.script)     /* no marks inside code */
            s->code = !s->code && CodeEnd(s, p, e, 0) >= 0;
        else if (ch == '[' && !s->code) {
            long m = Ahead(s, p, e, 0) == '[' ? PlaceLen(s, p - 1, e) - 1 : 0;
            if (m > 0) {                /* the word round it, if any, goes on */
                Skip(s, &p, e, m);
                continue;
            }
        } else if (ch == '\\' && !s->code)
            c = cEscape;
        else if ((wasB && ch == '=' && g.script) || ch == kBookMark) {
            if (w)
                n++;
            t = w = false;
            c = ch == '=' ? cSynopsis : cTitle; /* ("= What happens", a card's note) */
            continue;
        } else if (ch == '<' && Ahead(s, p, e, 0) == '!' && Ahead(s, p, e, 1) == '-' &&
                   Ahead(s, p, e, 2) == '-') {
            if (w)
                n++;
            t = w = false;
            Skip(s, &p, e, 3);
            c = 1;
            continue;
        }
        t = true;
    }
    s->inTok = t;
    s->hasWord = w;
    s->c = c;
    s->bol = b;
    return n;
}

static void FillClasses(void)
{
    int c;
    if (cls['a'])
        return;
    for (c = 0; c < 256; c++)
        cls[c] = IsSep(c) ? 1 : IsLetter(c) ? 2 : 0;
}

/* Words in a file's n letters (t is changed): what the open book's count
   would be, for a book the library shows before Nova has saved it. */
long CountLetters(unsigned char *t, long n, Boolean script)
{
    Boolean was = g.script;
    Counting s = { false, false, true, false, cNone, NULL, NULL };
    long i, w;

    FillClasses();
    for (i = 0; i < n; i++)
        if (t[i] == 10)
            t[i] = CR;
    if (script)
        BlankBoneyard(t, n);
    g.script = script;                  /* (CountSpan goes by it) */
    w = CountSpan(t, t + n, &s);
    g.script = was;
    return w + s.hasWord;
}

/* Words in [a, b) of a script with boneyard in it: counted in a copy with
   spaces over that, as CountLetters does a file. -1: no memory. */
static long CountBoned(long a, long b)
{
    unsigned char *t = (unsigned char *)malloc(b - a + 1);
    Counting s = { false, false, true, false, cNone, NULL, NULL };
    long n, i, x, y;

    if (!t)
        return -1;
    BufCopy(a, b - a, t);
    for (i = 0; i < g.nBone; i++) {
        x = g.bone[2 * i] > a ? g.bone[2 * i] : a;
        y = g.bone[2 * i + 1] < b ? g.bone[2 * i + 1] : b;
        for (; x < y; x++)
            if (t[x - a] != CR)
                t[x - a] = ' ';
    }
    s.bol = a == 0 || BufAt(a - 1) == CR;
    n = CountSpan(t, t + (b - a), &s);
    free(t);
    return n + s.hasWord;
}

/* Words in [a, b): whole paragraphs, or in a script whole blocks (a
   placeholder may go on from line to line) */
long CountRange(long a, long b)
{
    long n, gap = g.gapEnd - g.gapStart;
    Counting s = { false, false, true, false, cNone, NULL, NULL };

    FillClasses();
    if (g.script && BoneAny(a, b) && (n = CountBoned(a, b)) >= 0)
        return n;                       /* (BoneAny: g.bone up to date) */
    n = 0;
    s.bol = a == 0 || BufAt(a - 1) == CR;
    if (b > g.gapStart) {
        s.p2 = g.buf + (a > g.gapStart ? a : g.gapStart) + gap;
        s.e2 = g.buf + b + gap;
    }
    if (a < g.gapStart)
        n += CountSpan(g.buf + a, g.buf + (b < g.gapStart ? b : g.gapStart), &s);
    if (s.p2) {
        const unsigned char *p = s.p2, *e = s.e2;
        s.p2 = s.e2 = NULL;
        n += CountSpan(p, e, &s);
    }
    return n + s.hasWord;
}

/* Counting a long book takes a second or two on a slow Mac, so after
   opening it is counted in idle time (WordsIdle), a few paragraphs at a
   time, while the status line says so. [0, g.wcPos) is counted: g.wcCount. */

static void StartCounting(Boolean setBase)
{
    g.wordsPending = true;
    g.words = 0;
    g.wcPos = g.wcCount = g.wcTyped = 0;
    g.wcBase = setBase;
}

/* What's counted changed all through (the boneyard did): again, keeping
   today's starting point */
void WordsRecount(void)
{
    StartCounting(false);
}

void WordsIdle(unsigned long until)
{
    long len = BufLen(), e;
    while (g.wordsPending) {
        e = ParaEnd(g.wcPos + 8192 < len ? g.wcPos + 8192 : len);
        if (g.script)
            e = ScriptBlockEnd(e);      /* (CountRange) */
        g.wcCount += CountRange(g.wcPos, e);
        g.wcPos = e + 1;
        if (g.wcPos > len) {
            g.words = g.wcCount;
            g.wordsPending = false;
            if (g.wcBase)     /* words typed meanwhile count for today */
                g.baseWords = g.words - g.wcTyped;
            break;
        }
        if (until && TickCount() >= until)
            break;
    }
}

/* An edit changed the paragraphs [wa, oldEnd] by dChars characters and
   dWords words. */
void WordsEdited(long wa, long oldEnd, long dChars, long dWords)
{
    if (!g.wordsPending) {
        g.words += dWords;
        return;
    }
    g.wcTyped += dWords;
    if (oldEnd < g.wcPos) {           /* all in the counted part */
        g.wcCount += dWords;
        g.wcPos += dChars;
    } else if (wa < g.wcPos) {        /* across where counting is: again */
        g.wcPos = g.wcCount = 0;
    }                               /* else: not counted yet */
}

/* What was just brought in wasn't written today: today starts from here. */
void WordsBroughtIn(void)
{
    WordsIdle(0);                       /* (all counted) */
    g.baseDay = Today();
    g.baseWords = g.words;
}

long TodayWords(void)
{
    unsigned long today = Today();
    if (g.wordsPending)
        return 0;
    if (today != g.baseDay) {
        g.baseDay = today;
        g.baseWords = g.words;
    }
    return g.words > g.baseWords ? g.words - g.baseWords : 0;
}

/* ---------------------------------------------------------------- reading */

static Boolean IsBlank(const unsigned char *p, long n)
{
    long i;
    for (i = 0; i < n; i++)
        if (p[i] != ' ' && p[i] != '\t')
            return false;
    return true;
}

/* Does this Markdown line start a block of its own? *single is set for
   blocks that are always one line (headings, scene breaks). */
static Boolean BlockStart(const unsigned char *p, long n, Boolean *single)
{
    long i, count = 0;
    unsigned char c;

    *single = false;
    if (n == 0)
        return false;
    c = p[0];
    if (c == '#') {
        *single = true;
        return true;
    }
    if (c == '*' || c == '-' || c == '_') {
        Boolean ok = true;
        for (i = 0; i < n; i++) {
            if (p[i] == c)
                count++;
            else if (p[i] != ' ') {
                ok = false;
                break;
            }
        }
        if (ok && count >= 3) {
            *single = true;
            return true;
        }
    }
    if ((c == '-' || c == '*' || c == '+') && n >= 2 && p[1] == ' ')
        return true;
    if (c >= '0' && c <= '9') {
        for (i = 0; i < n && i < 9 && p[i] >= '0' && p[i] <= '9'; i++)
            ;
        if (i + 1 < n && (p[i] == '.' || p[i] == ')') && p[i + 1] == ' ')
            return true;
    }
    if (c == '>')
        return true;
    /* "| " a line of verse: a line to itself, joined to nothing; "^ "
       a flush paragraph starts afresh */
    if ((c == '|' || c == '^') && (n == 1 || p[1] == ' ')) {
        *single = c == '|';
        return true;
    }
    return false;
}

/* ---- blocks of code ----

   From a line of three or more ` or ~ to the next such line. Nova shows
   their lines as plain paragraphs, but reads and writes them one to a line,
   blank ones too, so that the file comes out as it went in. */

/* If [p, p + n) is such a line, how many marks it has (else 0). *bare if
   there's nothing after them: only such a line ends a block. */
static short FenceLine(const unsigned char *p, long n, unsigned char *mark, Boolean *bare)
{
    long i = 0, k;
    while (i < n && i < 64 && (p[i] == ' ' || p[i] == '\t'))
        i++;
    if (i + 3 > n || (p[i] != '`' && p[i] != '~'))
        return 0;
    for (k = i; k < n && k < 64 && p[k] == p[i]; k++)
        ;
    if (k - i < 3)
        return 0;
    *mark = p[i];
    i = k - i;
    *bare = n <= 64 && IsBlank(p + k, n - k);
    for (; k < n && k < 64; k++)
        if (p[k] == '`' && *mark == '`')
            return 0;                   /* ```code``` within a line */
    return (short)i;
}

/* The same for the book's paragraph [s, e). */
static short FencePara(long s, long e, unsigned char *mark, Boolean *bare)
{
    unsigned char t[65];
    long n = e - s < 65 ? e - s : 65;
    if (n < 3 || ((t[0] = BufAt(s)) != '`' && t[0] != '~' && t[0] != ' '))
        return 0;
    BufCopy(s, n, t);
    return FenceLine(t, n, mark, bare);
}

/* Where paragraph [s, e) stands as the text up to end is written: 1 starts a
   block of code, 2 is in one (or ends it), 0 neither. f is cleared first. */
int FenceStep(Fence *f, long s, long e, long end)
{
    unsigned char c;
    Boolean bare;
    short n = FencePara(s, e, &c, &bare);

    if (f->mark) {
        if (n >= f->len && c == f->mark && bare)
            f->mark = 0;
        return 2;
    }
    if (n == 0 || (f->no[c == '~'] && n >= f->no[c == '~']))
        return 0;
    f->len = n;
    f->mark = c;
    while (e < end) {                   /* only if it ends */
        s = e + 1;
        e = ParaEnd(s);
        n = FencePara(s, e, &c, &bare);
        if (n >= f->len && c == f->mark && bare)
            return 1;
    }
    f->no[f->mark == '~'] = f->len;      /* (don't look again) */
    f->mark = 0;
    return 0;
}

static Boolean FenceEnds(const unsigned char *in, long i, long n, unsigned char mark, short len)
{
    unsigned char c;
    Boolean bare;
    while (i < n) {
        long ls = i;
        while (i < n && in[i] != CR && in[i] != '\n')
            i++;
        if (FenceLine(in + ls, i - ls, &c, &bare) >= len && c == mark && bare)
            return true;
        i++;
    }
    return false;
}

/* Converts Markdown text to one-paragraph-per-line. Returns the new length,
   at most max (which must be at least n): an indent of tabs becomes spaces
   as far as there's room. in[n] must hold a control character (a sentinel
   for the line scan).

   An indent is kept where it means something: an item of a list inside a
   list, what belongs to an item, and a line of code (four spaces). Each of
   those starts a paragraph. */
/* A screenplay (a .fountain file) comes in line for line: in Fountain a
   blank line means something (a name with a line under it is a speaker; a
   blank line between makes it action), so a line is a paragraph and a
   blank line an empty one, and the file is written back the same way
   (WrSome). Only line ends become CRs, tabs four spaces, and other control
   characters go, as in a book; the file's last line end is the writer's. */
long ImportScript(const unsigned char *in, long n, unsigned char *out, long max)
{
    long i, m = 0;
    unsigned char c;
    for (i = 0; i < n && m < max - 4; i++) {
        c = in[i];
        if (c == CR || c == '\n') {
            if (c == CR && i + 1 < n && in[i + 1] == '\n')
                i++;
            out[m++] = CR;
        } else if (c == '\t') {
            memcpy(out + m, "    ", 4);
            m += 4;
        } else if (c >= 0x20)
            out[m++] = c;
    }
    if (m > 0 && out[m - 1] == CR)
        m--;
    return m;
}

long ImportMarkdown(const unsigned char *in, long n, unsigned char *out, long max)
{
    long i = 0, m = 0, ls, le, k, c, ind, listAt = 0;
    Boolean open = false, lastSingle = false, single, ctl;
    Boolean inList = false, code = false, starts, item, nested, keep, bare, ended, joins;
    Boolean poem = false;               /* the last paragraph: a line of verse */
    unsigned char fence = 0, mark;
    short fenceLen = 0, no[2] = { 0, 0 }, len;

    while (i < n) {
        /* find the end of the line, noting any tab or control character;
           most lines have none and are copied in one move */
        ls = i;
        ctl = false;
        for (;;) {
            const unsigned char *p = in + i;
            while (*p >= 0x20)          /* stops at the sentinel at in[n] */
                p++;
            i = p - in;
            if (i >= n || in[i] == CR || in[i] == '\n')
                break;
            ctl = true;
            i++;
        }
        le = i;
        if (i < n) {
            if (in[i] == CR && i + 1 < n && in[i + 1] == '\n')
                i++;
            i++;
        }

        while (le > ls && (in[le - 1] == ' ' || in[le - 1] == '\t'))
            le--;
        if (!fence && IsBlank(in + ls, le - ls)) {
            open = false;
            continue;
        }

        keep = fence != 0;
        ended = false;
        ind = 0;
        c = ls;
        if (keep || in[ls] == ' ' || in[ls] == '\t' || in[ls] == '`' || in[ls] == '~') {
            for (; c < le && (in[c] == ' ' || in[c] == '\t'); c++)
                ind = in[c] == '\t' ? (ind | 3) + 1 : ind + 1;
            len = FenceLine(in + c, le - c, &mark, &bare);
            if (fence) {
                if (len >= fenceLen && mark == fence && bare) {
                    fence = 0;
                    ended = true;
                } else if (le > ls && in[ls] == '#' && (le == ls + 1 || in[ls + 1] == ' '))
                    ind = 1;            /* a comment, not a chapter */
            } else if (len > 0 && !(no[mark == '~'] && len >= no[mark == '~'])) {
                if (FenceEnds(in, i, n, mark, len)) {
                    fence = mark;
                    fenceLen = len;
                    keep = true;
                    code = false;
                    if (ind < listAt + 2)
                        inList = false;
                } else
                    no[mark == '~'] = len;
            }
            if (!keep && ind >= 2) {
                starts = BlockStart(in + c, le - c, &single);
                item = starts && !single && in[c] != '>' && in[c] != '^';
                nested = inList && ind >= listAt + 2;
                joins = open && !lastSingle;
                if (item && (nested || (ind >= 4 && !joins))) {
                    keep = true;
                    code = false;
                    if (!inList) {
                        inList = true;
                        listAt = 0;
                    }
                } else if (joins ? code && ind >= 4 : ind >= 4 || (nested && !starts)) {
                    keep = true;
                    code = true;
                }
            }
        }

        if (keep) {
            if (m > 0)
                out[m++] = CR;
            if (ind > c - ls && m + ind + (n - c) > max)
                ind = c - ls;           /* no room to make it longer */
            for (k = 0; k < ind; k++)
                out[m++] = ' ';
            ls = c;
            lastSingle = false;
            poem = false;
        } else {
            for (k = 0; k < 3 && ls < le && in[ls] == ' '; k++)
                ls++;
            if (!open || lastSingle || BlockStart(in + ls, le - ls, &single)) {
                Boolean verse = in[ls] == '|' && (le - ls == 1 || in[ls + 1] == ' ');
                inList = BlockStart(in + ls, le - ls, &single) && !single && in[ls] != '>' &&
                         in[ls] != '^';
                listAt = k;
                if (m > 0) {
                    /* verse after verse with a blank line between: a new
                       stanza, kept as an empty paragraph */
                    if (verse && poem && !open)
                        out[m++] = CR;
                    out[m++] = CR;
                }
                poem = verse;
                lastSingle = single;
            } else {
                while (ls < le && (in[ls] == ' ' || in[ls] == '\t'))
                    ls++;
                out[m++] = ' ';
            }
            code = false;
        }
        if (!ctl) {
            MemMove(out + m, in + ls, le - ls);
            m += le - ls;
        } else {
            for (k = ls; k < le; k++) {
                unsigned char ch = in[k];
                if (ch == '\t')
                    ch = ' ';
                else if (ch < 0x20)
                    continue;
                out[m++] = ch;
            }
        }
        open = !ended;
    }
    return m;
}

static void ReadState(FSSpec *spec, DocState *st)
{
    short rf;
    Handle h;
    BookSet s;

    memset(st, 0, sizeof(*st));
    memset(&s, 0, sizeof(s));
    SetResLoad(true);
    rf = OpenState(spec);
    if (rf == -1) {
        SetOpened(spec, &s);
        return;
    }
    h = Get1Resource(kStateType, 128);
    if (h && GetHandleSize(h) >= (long)offsetof(DocState, hasRect)) {
        long n = GetHandleSize(h);      /* an older one is shorter */
        memcpy(st, *h, n < (long)sizeof(DocState) ? n : (long)sizeof(DocState));
    }
    SetFromFork(&s);
    HistoryRead();                      /* its words day by day */
    CloseResFile(rf);
    UseResFile(g.appResFile);
    SetOpened(spec, &s);                /* its settings file, over the fork's */
}

/* Reads a single-file book into the text buffer. */
static Boolean ReadSingle(FSSpec *spec)
{
    short ref;
    long eof, size, m;
    OSErr err;
    unsigned char *raw;

    err = FSpOpenDF(spec, fsRdPerm, &ref);
    if (err) {
        ErrorAlert("Nova couldn't open that file.", err);
        return false;
    }
    GetEOF(ref, &eof);
    raw = (unsigned char *)malloc(eof + 1);
    if (!raw) {
        FSClose(ref);
        ErrorAlert("There isn't enough memory to open that book. "
                   "Try giving Nova more memory in its Get Info window.", 0);
        return false;
    }
    size = eof;
    g.known.date = FileDate(spec);
    err = FSRead(ref, &eof, raw);
    FSClose(ref);
    if (!err || err == eofErr)
        err = eof == size ? noErr : ioErr;      /* (only part of it) */
    if (err) {
        free(raw);
        ErrorAlert("Nova couldn't read that file.", err);
        return false;
    }
    g.known.size = eof;
    g.known.sum = SumBytes(0, raw, eof);
    raw = FileLetters(raw, &eof);   /* UTF-8 to Mac Roman */
    if (!raw) {
        ErrorAlert("There isn't enough memory to open that book. "
                   "Try giving Nova more memory in its Get Info window.", 0);
        return false;
    }
    raw[eof] = CR;                  /* sentinel for ImportMarkdown */

    /* Import straight into the text buffer: the result is hardly ever longer
       than the file, since every separator it adds replaces a line break. */
    if (!BufInit(eof + 32768)) {
        free(raw);
        ErrorAlert("There isn't enough memory to open that book. "
                   "Try giving Nova more memory in its Get Info window.", 0);
        BufInit(16384);
        return false;
    }
    g.script = IsScriptName(spec->name);
    m = g.script ? ImportScript(raw, eof, g.buf, eof + 32768 - 16)
                 : ImportMarkdown(raw, eof, g.buf, eof + 32768 - 16);
    free(raw);
    g.gapStart = m;                 /* the text fills the front of the buffer */
    g.editCount++;
    g.folderBook = false;
    return true;
}

static void AfterLoad(FSSpec *spec);

static Boolean LoadFile(FSSpec *spec)
{
    g.script = false;
    g.scriptVer = -1;
    MarkFiles(spec, IsBookFile(spec), &g.mark);     /* before they are read */
    if (!(IsBookFile(spec) ? BookRead(spec) : ReadSingle(spec)))
        return false;
    AfterLoad(spec);
    return true;
}

/* The text is in: its state from spec's resource fork, and the layout. */
static void AfterLoad(FSSpec *spec)
{
    DocState st;

    g.chgAny = false;
    g.savedLen = BufLen();

    ReadState(spec, &st);
    g.sized = (st.version == 2 && st.hasRect && st.winRect.right - st.winRect.left > 0 &&
               st.winRect.bottom - st.winRect.top > 0);
    if (g.sized)
        g.normRect = st.winRect;
    g.placed = false;                   /* Reveal puts it there (an Untitled
                                           window it came into too) */
    if ((st.version == 1 || st.version == 2) && st.baseDay == Today()) {
        g.baseDay = st.baseDay;
        g.baseWords = st.baseWords;
        StartCounting(false);
    } else {
        g.baseDay = Today();
        StartCounting(true);
    }
    g.selStart = g.selEnd = g.anchor =
        ((st.version == 1 || st.version == 2) && st.selStart >= 0 && st.selStart <= BufLen())
        ? st.selStart : 0;
    /* Lay out only what is on screen now, the rest in idle time. Version 1
       saved the top as a line number, which means nothing until the whole
       book is laid out: Reveal shows the caret instead. */
    if (g.script)
        ViewSetup();                    /* a script's column is a page of Courier */
    LayoutLazyAt((st.version == 2 && st.top >= 0 && st.top <= BufLen()) ? st.top : 0);
    if (g.top > MaxTop())
        g.top = MaxTop();
}

/* ---------------------------------------------------------------- writing

   The writer turns the text into the file's Markdown a paragraph at a
   time: empty paragraphs are left out and the others get a blank line
   between them, except between list items and in blocks of code. It can stop after a few ticks
   and carry on later, so that an autosave runs in slices between events:
   writing a long book takes seconds on a slow Mac, and typing must not
   wait for it. */

static struct {
    short   ref;
    long    pos;            /* the next paragraph to write */
    long    end;            /* where to stop: the end of the text written */
    long    len;            /* bytes waiting in wbuf */
    int     prevKind;
    Boolean gap;            /* an empty paragraph since the last written */
    Fence   fence;
    Boolean any, done;
    OSErr   err;
    long    total;          /* bytes written, and their sum */
    unsigned long sum;
} wr;
static unsigned char wbuf[16384];

/* A number made from n bytes at p, after h, the one for those before them
   (0 at first): other bytes hardly ever make the same */
unsigned long SumBytes(unsigned long h, const unsigned char *p, long n)
{
    const unsigned char *e = p + n;
    while (p < e)
        h = ((h << 5) + h) ^ *p++;
    return h;
}

static void WrFlush(void)
{
    long c = wr.len;
    if (!wr.err && c > 0) {
        wr.err = FSWrite(wr.ref, &c, wbuf);
        if (!wr.err && c != wr.len)
            wr.err = ioErr;             /* only part of it */
        wr.sum = SumBytes(wr.sum, wbuf, c);
        wr.total += c;
    }
    wr.len = 0;
}

/* a separator: one or two line ends (LF, as modern Macs write them) */
static void WrBreak(short n)
{
    if (wr.len + n > (long)sizeof(wbuf))
        WrFlush();
    while (n-- > 0)
        wbuf[wr.len++] = 0x0A;
}

/* the text [s, s + n) of the book (a paragraph or part of one), in UTF-8 */
static void WrText(long s, long n)
{
    unsigned char piece[1024];
    long k, j;

    while (n > 0 && !wr.err) {
        k = n > (long)sizeof(piece) ? (long)sizeof(piece) : n;
        BufCopy(s, k, piece);
        /* an entity ("&#x142;") cut off at the end waits for the next piece */
        if (k < n)
            for (j = k - 1; j > 0 && j >= k - 12; j--)
                if (piece[j] == '&') {
                    k = j;
                    break;
                }
        if (wr.len + 3 * k > (long)sizeof(wbuf))
            WrFlush();
        wr.len += ToUTF8(piece, k, wbuf + wr.len);
        s += k;
        n -= k;
    }
}

/* Starts writing the text [from, to) to the open file ref; to is the end
   of the last paragraph written (a CR, or the end of the book). */
OSErr WrBegin(short ref, long from, long to)
{
    wr.ref = ref;
    wr.pos = from;
    wr.end = to;
    wr.len = 0;
    wr.prevKind = PK_EMPTY;
    wr.gap = false;
    memset(&wr.fence, 0, sizeof(wr.fence));
    wr.any = wr.done = false;
    wr.total = 0;
    wr.sum = 0;
    wr.err = SetEOF(ref, 0);
    if (!wr.err)
        wr.err = SetFPos(ref, fsFromStart, 0);
    return wr.err;
}

OSErr WrErr(void)
{
    return wr.err;
}

/* What the file just written holds; its date is found when it's in place. */
void WrKnown(FileKnown *k)
{
    k->size = wr.total;
    k->sum = wr.sum;
    k->date = 0;
}

/* Writes paragraphs until the whole text is written, or until TickCount()
   reaches until (0: no limit). True when finished or failed (wr.err). */
Boolean WrSome(unsigned long until)
{
    long s, e;
    int kind;
    short pre;

    while (!wr.done && !wr.err) {
        s = wr.pos;
        e = ParaEnd(s);
        if (g.script) {                 /* a screenplay: line for line */
            if (wr.any)
                WrBreak(1);
            WrText(s, e - s);
            wr.any = wr.any || e > s || e < wr.end;
            if (e >= wr.end) {
                if (wr.any)
                    WrBreak(1);
                WrFlush();
                wr.done = true;
            } else {
                wr.pos = e + 1;
                if (until && TickCount() >= until)
                    break;
            }
            continue;
        }
        kind = ParaKind(s, e, &pre);
        if (FenceStep(&wr.fence, s, e, wr.end) == 2) {      /* as it is */
            WrBreak(1);
            WrText(s, e - s);
            wr.prevKind = PK_BODY;
            wr.gap = false;
        } else if (kind != PK_EMPTY) {
            if (wr.any)
                WrBreak(ParasTouch(wr.prevKind, kind, wr.gap) ? 1 : 2);
            WrText(s, e - s);
            wr.any = true;
            wr.prevKind = kind;
            wr.gap = false;
        } else
            wr.gap = true;
        if (e >= wr.end) {
            if (wr.any)
                WrBreak(1);
            WrFlush();
            wr.done = true;
        } else {
            wr.pos = e + 1;
            if (until && TickCount() >= until)
                break;
        }
    }
    return wr.done || wr.err;
}

void WriteState(FSSpec *spec)
{
    short rf;
    Handle h;
    DocState st;
    FInfo fi;

    SetKeep();                          /* its settings file: g.spec's, always */
    if (BookFileGone(spec))
        return;                         /* only a save puts it back (BookFileBack) */
    /* making the resource fork resets the file's type: keep a book file
       a book file */
    if (FSpGetFInfo(spec, &fi) != noErr)
        fi.fdType = 0;
    FSpCreateResFile(spec, kCreator, kDocType, smSystemScript);
    if (fi.fdType == kBookType || g.omni) {     /* or a series' file */
        FInfo now;
        if (FSpGetFInfo(spec, &now) == noErr && now.fdType != fi.fdType) {
            now.fdType = fi.fdType;
            FSpSetFInfo(spec, &now);
        }
    }
    rf = FSpOpenResFile(spec, fsRdWrPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kStateType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    memset(&st, 0, sizeof(st));
    st.version = 2;
    /* today's start isn't known until the words are counted: no day then */
    st.baseDay = g.wordsPending && g.wcBase ? 0 : g.baseDay;
    st.baseWords = g.baseWords;
    st.selStart = g.selStart;
    st.top = g.nLines > 0 ? LineStart(g.top) : 0;     /* a text position */
    /* the window's size (spec may be the new copy of the file, about to
       take its place) */
    if (g.sized) {
        st.hasRect = 1;
        st.winRect = g.normRect;
    }
    if (PtrToHand(&st, &h, sizeof(st)) == noErr) {
        AddResource(h, kStateType, 128, "\p");
        WriteResource(h);
    }
    /* the manuscript's byline and header, if the book has its own */
    h = Get1Resource(kMsType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    if ((g.msBook.byline[0] || g.msBook.headName[0] || g.msBook.headTitle[0]) &&
        PtrToHand(&g.msBook, &h, sizeof(MsBook)) == noErr) {
        AddResource(h, kMsType, 128, "\p");
        WriteResource(h);
    }
    /* the words and the word goal, for the library's covers */
    h = Get1Resource(kCountType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    {
        long v[kCountN];
        v[0] = g.wordsPending ? -1 : g.words;   /* -1: the library counts them */
        v[1] = g.bookGoal;
        v[2] = g.bookColour;
        v[3] = g.bookNoPages;
        v[4] = g.bookDesign;
        if (PtrToHand(v, &h, sizeof(v)) == noErr) {
            AddResource(h, kCountType, 128, "\p");
            WriteResource(h);
        }
    }
    if (!g.omni)
        MarkPut(&g.mark);               /* the files they were counted in */
    HistoryWrite();                     /* today's words into the history */
    /* the notes dismissed from under the writing */
    h = Get1Resource(kRideType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    if (g.nDismissed > 0 &&
        PtrToHand(g.dismissed, &h, g.nDismissed * sizeof(unsigned long)) == noErr) {
        AddResource(h, kRideType, 128, "\p");
        WriteResource(h);
    }
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

static OSErr WriteFile(FSSpec *spec)
{
    short ref;
    OSErr err = FSpOpenDF(spec, fsRdWrPerm, &ref);
    if (err)
        return err;
    if (WrBegin(ref, 0, BufLen()) == noErr)
        WrSome(0);
    err = wr.err;
    FSClose(ref);
    if (!err) {
        FlushVol(NULL, spec->vRefNum);
        MarkFiles(spec, false, &g.mark);
        WriteState(spec);
    }
    return err;
}

void MakeName(Str63 dst, ConstStr255Param base, short keep, const char *suffix)
{
    short n = base[0] < keep ? base[0] : keep;
    memcpy(dst + 1, base + 1, n);
    dst[0] = (unsigned char)n;
    while (*suffix && dst[0] < 31)
        dst[++dst[0]] = (unsigned char)*suffix++;
}

/* ---- files kept beside a single-file book ----

   "<name> Darlings.md" and the rest. A file name holds 31 characters, so
   a long book name is cut to fit. Two books can be the same up to there
   ("The Long Winter Part One", "...Part Two"), so a cut name ends with a
   code made from the whole one: "The Long Winter~4KX Darlings.md". */

static Boolean HasMd(ConstStr255Param s)
{
    short n = s[0];
    return n > 3 && s[n - 2] == '.' && (s[n - 1] | 0x20) == 'm' && (s[n] | 0x20) == 'd';
}

/* Is name a Final Draft script's, "<title>.fdx"? */
Boolean IsFdxName(ConstStr255Param s)
{
    return s[0] > 4 && s[s[0] - 3] == '.' && (s[s[0] - 2] | 0x20) == 'f' &&
           (s[s[0] - 1] | 0x20) == 'd' && (s[s[0]] | 0x20) == 'x';
}

/* Is name a screenplay's, "<title>.fountain"? */
Boolean IsScriptName(ConstStr255Param s)
{
    static const char ext[] = ".fountain";
    short n = s[0], i;
    if (n <= 9)
        return false;
    for (i = 0; i < 9; i++)
        if ((s[n - 8 + i] | 0x20) != ext[i])
            return false;
    return true;
}

/* The length of a single-file book's extension (".md", ".fountain"), or 0 */
short BookExt(ConstStr255Param s)
{
    return HasMd(s) ? 3 : IsScriptName(s) ? 9 : 0;
}

/* MakeName, with the code if base has to be cut. */
void CutName(Str63 dst, ConstStr255Param base, short keep, const char *suffix)
{
    static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    unsigned long h = 5381;
    short i;

    if (base[0] <= keep) {
        MakeName(dst, base, keep, suffix);
        return;
    }
    for (i = 1; i <= base[0]; i++)      /* a name's capitals don't matter */
        h = h * 33 + (base[i] >= 'a' && base[i] <= 'z' ? base[i] - 32 : base[i]);
    MakeName(dst, base, keep - 4, "~");
    for (i = 0; i < 3; i++) {
        dst[++dst[0]] = (unsigned char)digits[h % 36];
        h /= 36;
    }
    while (*suffix && dst[0] < 31)
        dst[++dst[0]] = (unsigned char)*suffix++;
}

#define kNTails 7
static const char *const kTails[kNTails] = { " Darlings.md", " Cards.md", " Words.md",
                                             " Statistics.csv", " Journal.md", " Notes.md",
                                             " Settings.txt" };

/* The name of the file with this tail that goes with the book file book.
   Before the code was added, a cut name had none (old). */
void CompanionName(ConstStr255Param book, const char *tail, Boolean old, Str63 out)
{
    Str255 base;
    short keep = 31 - strlen(tail);
    memcpy(base, book, book[0] + 1);
    base[0] -= BookExt(base);
    if (old)
        MakeName(out, base, keep, tail);
    else
        CutName(out, base, keep, tail);
}

/* Whether name, in the folder dir, is a file kept beside a book there. */
Boolean IsCompanion(short vRef, long dir, ConstStr255Param name)
{
    CInfoPBRec pb;
    Str63 nm, c;
    short i, t, n;
    char low[16];

    for (t = 0; t < kNTails; t++) {     /* most names end otherwise */
        n = strlen(kTails[t]);
        if (name[0] > n) {
            for (i = 0; i < n; i++)
                low[i] = name[name[0] - n + 1 + i] | 0x20;
            if (low[1] == (kTails[t][1] | 0x20) && !memcmp(low + 2, kTails[t] + 2, n - 2))
                break;
        }
    }
    if (t == kNTails)
        return false;
    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = nm;
        pb.hFileInfo.ioVRefNum = vRef;
        pb.hFileInfo.ioDirID = dir;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            return false;
        if ((pb.hFileInfo.ioFlAttrib & ioDirMask) || !BookExt(nm))
            continue;
        CompanionName(nm, kTails[t], false, c);
        if (EqualString(c, name, false, true))
            return true;
        CompanionName(nm, kTails[t], true, c);
        if (EqualString(c, name, false, true))
            return true;
    }
}

/* Is s a script in a folder of its own, "<title>:<title>.fountain"? Its
   companions are then named as in a book folder ("Darlings.md"), and its
   backups go in "Backups" there. */
Boolean InScriptFolder(const FSSpec *s)
{
    CInfoPBRec pb;
    Str63 dir, t;

    if (!IsScriptName(s->name))
        return false;
    memset(&pb, 0, sizeof(pb));
    dir[0] = 0;
    pb.dirInfo.ioNamePtr = dir;
    pb.dirInfo.ioVRefNum = s->vRefNum;
    pb.dirInfo.ioFDirIndex = -1;
    pb.dirInfo.ioDrDirID = s->parID;
    if (PBGetCatInfoSync(&pb) != noErr)
        return false;
    memcpy(t, s->name, s->name[0] + 1);
    t[0] -= 9;
    return EqualString(t, dir, false, true);
}

/* The file with this tail for the single-file book: noErr if it's there,
   fnfErr if not yet (f says where it goes).

   A file with the old cut name, from an earlier Nova, gets the new name
   here. If other books' names are cut to the same, they all shared it:
   each is given a copy first, so nothing in it is lost to any of them. (A
   book whose name just fits keeps the file: it was always its own.) */
OSErr Companion(FSSpec *book, const char *tail, FSSpec *f)
{
    Str63 name, old, nm, theirs;
    FSSpec o, x;
    CInfoPBRec pb;
    Str63 *others = NULL, *no;
    short i, n = 0, k;
    OSErr err;

    if (InScriptFolder(book)) {         /* "Darlings.md" beside it */
        name[0] = strlen(tail) - 1;
        memcpy(name + 1, tail + 1, name[0]);
        return FSMakeFSSpec(book->vRefNum, book->parID, name, f);
    }
    CompanionName(book->name, tail, false, name);
    err = FSMakeFSSpec(book->vRefNum, book->parID, name, f);
    CompanionName(book->name, tail, true, old);
    if (err != fnfErr || EqualString(name, old, false, true) ||
        FSMakeFSSpec(book->vRefNum, book->parID, old, &o) != noErr)
        return err;

    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = nm;
        pb.hFileInfo.ioVRefNum = book->vRefNum;
        pb.hFileInfo.ioDirID = book->parID;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        if ((pb.hFileInfo.ioFlAttrib & ioDirMask) || !HasMd(nm) ||
            EqualString(nm, book->name, false, true) ||
            IsCompanion(book->vRefNum, book->parID, nm))
            continue;
        CompanionName(nm, tail, true, theirs);
        if (!EqualString(theirs, old, false, true))
            continue;
        CompanionName(nm, tail, false, theirs);
        if (EqualString(theirs, old, false, true)) {
            if (others) free(others);
            return fnfErr;              /* that book's own */
        }
        no = (Str63 *)realloc(others, (n + 1) * sizeof(Str63));
        if (!no)
            goto shared;
        others = no;
        memcpy(others[n++], theirs, 64);
    }
    for (k = 0; k < n; k++)
        if (FSMakeFSSpec(book->vRefNum, book->parID, others[k], &x) == fnfErr &&
            CopyFile(&o, book->vRefNum, book->parID, others[k]) != noErr)
            goto shared;
    if (FSpRename(&o, name) != noErr)
        goto shared;
    if (others) free(others);
    FlushVol(NULL, book->vRefNum);
    return FSMakeFSSpec(book->vRefNum, book->parID, name, f);

shared:                                 /* a full or locked disk: as before */
    if (others) free(others);
    *f = o;
    return noErr;
}

/* Creates an unused "Nova temp N" beside target. A save keeps one for each
   changed chapter until its end, so there must be numbers for the longest
   book; counting on from the last one used finds a free one at once. */
#define kMaxTemp 9999
OSErr MakeTemp(FSSpec *target, FSSpec *tmp)
{
    static short last;
    Str63 name;
    short i;
    OSErr err = noErr;
    for (i = 0; i < kMaxTemp; i++) {
        Str255 num;
        last = last < kMaxTemp ? last + 1 : 1;
        NumToString(last, num);
        MakeName(name, "\pNova temp ", 10, "");
        memcpy(name + 1 + name[0], num + 1, num[0]);
        name[0] += num[0];
        err = FSMakeFSSpec(target->vRefNum, target->parID, name, tmp);
        if (err == fnfErr)
            return FSpCreate(tmp, kCreator, kDocType, smSystemScript);
        if (err)
            return err;
    }
    return dupFNErr;                    /* every number is taken */
}

/* Puts the finished file tmp in f's place (or where f will be, if there is
   no f yet). If this fails, f is as it was and tmp is deleted. */
OSErr SwapFile(FSSpec *tmp, FSSpec *f)
{
    FInfo fi;
    OSErr err = FSpGetFInfo(f, &fi);

    if (err == noErr) {
        if (FSpExchangeFiles(tmp, f) == noErr) {
            FSpDelete(tmp);             /* now the old text */
            return noErr;
        }
        /* this volume can't swap files: the old one goes, now that the
           new one is whole (a locked one stays: an error) */
        err = FSpDelete(f);
        if (err == noErr)
            return FSpRename(tmp, f->name);     /* if not, tmp has the text */
    } else if (err == fnfErr)
        err = FSpRename(tmp, f->name);
    if (err)
        FSpDelete(tmp);
    return err;
}

/* Writes text data (Mac Roman, CR line ends) as the whole of file f, in
   UTF-8 with LF: into a temporary file first, then swapped in, so a full
   disk leaves the old file alone. */
OSErr StoreFile(FSSpec *f, const unsigned char *data, long n)
{
    OSErr err;
    long k = ToUTF8(data, n, NULL);
    unsigned char *u = (unsigned char *)malloc(k + 1);

    if (!u)
        return memFullErr;
    ToUTF8(data, n, u);
    err = StoreBytes(f, u, k);
    free(u);
    return err;
}

/* The same, for k bytes as they are. */
OSErr StoreBytes(FSSpec *f, const unsigned char *u, long k)
{
    FSSpec tmp;
    short ref;
    long went = k;
    OSErr cerr, err = MakeTemp(f, &tmp);

    if (err)
        return err;
    err = FSpOpenDF(&tmp, fsRdWrPerm, &ref);
    if (!err) {
        err = FSWrite(ref, &went, u);
        if (!err && went != k)
            err = ioErr;                /* only part of it */
        cerr = FSClose(ref);
        if (!err)
            err = cerr;
    }
    if (err)
        FSpDelete(&tmp);
    else
        err = SwapFile(&tmp, f);
    FlushVol(NULL, f->vRefNum);
    return err;
}

/* As FSpExchangeFiles, for a volume that can't do that: the old file steps
   aside, the new one gets its name, and tmp is then the old one. There is a
   whole copy of the book on the disk all along; if this fails, target is as
   it was. */
static OSErr SwapNames(FSSpec *tmp, FSSpec *target)
{
    FSSpec old = *target, aside;
    OSErr err = MakeTemp(target, &aside);       /* an unused name */
    if (!err)
        err = FSpDelete(&aside);
    if (!err)
        err = FSpRename(&old, aside.name);
    if (err)
        return err;
    err = FSpRename(tmp, target->name);
    if (err)
        FSpRename(&aside, target->name);
    else
        *tmp = aside;
    return err;
}

/* tmp holds the new book: swap it in for target, keeping the previous
   version as the backup on the first save of a session. */
static OSErr SwapIn(FSSpec *tmp, FSSpec *target)
{
    FInfo fi;
    FSSpec bak;
    Str63 name;
    OSErr err;

    err = KeepOutside(target, false, &g.known);
    if (err) {
        FSpDelete(tmp);
        return err;
    }
    err = FSpExchangeFiles(tmp, target);
    if (err)
        err = SwapNames(tmp, target);
    if (err) {
        FSpDelete(tmp);
        return err;
    }

    /* tmp now holds the previous version */
    if (!g.backupDone) {
        CutName(name, target->name, 24, " backup");
        if (FSMakeFSSpec(target->vRefNum, target->parID, name, &bak) == noErr)
            FSpDelete(&bak);
        if (FSpRename(tmp, name) != noErr)
            FSpDelete(tmp);
        g.backupDone = true;
    } else {
        FSpDelete(tmp);
    }

    if (FSpGetFInfo(target, &fi) == noErr) {
        fi.fdCreator = kCreator;
        fi.fdType = kDocType;
        FSpSetFInfo(target, &fi);
    }
    WrKnown(&g.known);
    g.known.date = FileDate(target);
    FlushVol(NULL, target->vRefNum);
    return noErr;
}

static void AutosaveCancel(void);

/* Writes the book straight into its file. */
static OSErr WriteOver(FSSpec *target)
{
    OSErr err = WriteFile(target);
    WrKnown(&g.known);
    g.known.date = FileDate(target);
    return err;
}

/* Saves the whole book at once. */
static OSErr DocWrite(FSSpec *target)
{
    FInfo fi;
    FSSpec tmp;
    OSErr err;

    AutosaveCancel();
    if (target == &g.spec) {
        /* the loose cards first (loose.c): if they can't be saved, writing
           moved to them must not leave the chapters' files */
        err = LooseSave();
        if (err)
            return err;
    }
    if (g.folderBook) {             /* target is g.spec, the book file */
        err = BookSaveBegin();
        if (!err) {
            BookSaveStep(0);
            err = BookSaveEnd();
        }
        return err;
    }
    if (FSpGetFInfo(target, &fi) != noErr) {
        err = FSpCreate(target, kCreator, kDocType, smSystemScript);
        if (err)
            return err;
        return WriteOver(target);
    }
    if (MakeTemp(target, &tmp) != noErr) {
        err = KeepOutside(target, false, &g.known);
        return err ? err : WriteOver(target);
    }
    err = WriteFile(&tmp);
    if (err) {
        FSpDelete(&tmp);
        return err;
    }
    return SwapIn(&tmp, target);
}

/* ---------------------------------------------------------------- autosave

   Runs in slices from DocIdle. It starts after a 2 s pause in typing,
   writes a couple of ticks' worth of paragraphs into a temporary file on
   each call, and swaps the file in when done. An edit while it runs
   abandons it, as the text it was writing has changed; the next pause
   starts again. Saving, closing and quitting cancel it first. */

static struct {
    Boolean         on;
    Boolean         chapters;   /* a book folder: chapters.c does the work */
    WindowPtr       win;        /* the book being saved */
    FSSpec          tmp;
    short           ref;
    unsigned long   edits;      /* g.editCount when it started */
} as;

Boolean AutosaveBusy(void)
{
    return as.on;
}

static void AutosaveCancel(void)
{
    if (!as.on)
        return;
    if (as.chapters) {
        BookSaveCancel();
    } else {
        FSClose(as.ref);
        FSpDelete(&as.tmp);
    }
    as.on = false;
}

static const char kLockedMsg[] =
    "Nova couldn't save the book, because one of its files is locked. Your writing is still "
    "open. Find the file in the Finder, choose Get Info, turn off Locked and save again.";

/* Says that a save failed; msg if it's for no special reason. */
static void SaveFailed(OSErr err, const char *msg)
{
    if (err == kOutsideErr)
        ErrorAlert("Another program may have changed this book, and Nova couldn't put a copy of "
                   "the changed file in its backups. So that nothing is lost, the book wasn't "
                   "saved. Your writing is still open.", keepErr);
    else
        ErrorAlert(err == fLckdErr ? kLockedMsg : msg, err);
}

static void AutosaveDone(OSErr err)
{
    g.lastSaveTick = TickCount();
    if (err == noErr) {
        g.dirty = false;
    } else if (!g.autosaveWarned) {
        g.autosaveWarned = true;
        SaveFailed(err, "Nova couldn't autosave the book. Your writing is still open; "
                   "try Save As to put it somewhere else.");
    }
}

static void AutosaveStart(void)
{
    FInfo fi;
    OSErr err;

    err = LooseSave();              /* the loose cards first (loose.c) */
    if (err) {
        AutosaveDone(err);          /* the chapters wait, as in DocWrite */
        return;
    }
    if (g.folderBook) {
        err = BookSaveBegin();
        if (err) {
            AutosaveDone(err);
            return;
        }
        as.on = true;
        as.chapters = true;
        as.win = g.win;
        as.edits = g.editCount;
        return;
    }
    as.chapters = false;

    if (FSpGetFInfo(&g.spec, &fi) != noErr || MakeTemp(&g.spec, &as.tmp) != noErr) {
        /* the book has gone, or no temporary file can be made beside it */
        AutosaveDone(DocWrite(&g.spec));
        return;
    }
    err = FSpOpenDF(&as.tmp, fsRdWrPerm, &as.ref);
    if (err) {
        FSpDelete(&as.tmp);
        AutosaveDone(err);
        return;
    }
    as.on = true;
    as.win = g.win;
    as.edits = g.editCount;
    if (WrBegin(as.ref, 0, BufLen()) != noErr) {
        err = wr.err;
        AutosaveCancel();
        AutosaveDone(err);
    }
}

static void AutosaveStep(void)
{
    OSErr err;

    if (g.editCount != as.edits) {
        AutosaveCancel();
        return;
    }
    if (as.chapters) {
        if (!BookSaveStep(TickCount() + 2))
            return;
        as.on = false;
        AutosaveDone(BookSaveEnd());
        return;
    }
    if (!WrSome(TickCount() + 2))
        return;
    err = wr.err;
    FSClose(as.ref);
    as.on = false;
    if (!err) {
        FlushVol(NULL, as.tmp.vRefNum);
        MarkFiles(&as.tmp, false, &g.mark);
        WriteState(&as.tmp);
        err = SwapIn(&as.tmp, &g.spec);
    } else {
        FSpDelete(&as.tmp);
    }
    AutosaveDone(err);
}

/* ---------------------------------------------------------------- window */

static Boolean MakeWindow(void)
{
    Rect r;
    long qdv;
    FullWindowRect(&r);
    /* a colour window where Color QuickDraw is (the SE/30 too), for the
       dark page's colours */
    if (Gestalt(gestaltQuickdrawVersion, &qdv) == noErr && qdv >= gestalt8BitQD)
        g.win = (WindowPtr)NewCWindow(NULL, &r, "\pUntitled", false, zoomDocProc,
                                      (WindowPtr)-1, true, 0);
    else
        g.win = NewWindow(NULL, &r, "\pUntitled", false, zoomDocProc, (WindowPtr)-1, true, 0);
    if (!g.win)
        return false;
    SetPort(g.win);
    PageWinColor();
    g.vbar = NULL;
    if (!g.fontsMeasured) {
        MeasureFonts();
        g.fontsMeasured = true;
    }
    ViewSetup();
    g.statusCache[0] = 0;
    return true;
}

static void ResetDocState(void)
{
    UndoClear();
    g.top = 0;
    g.selStart = g.selEnd = g.anchor = 0;
    g.goalValid = false;
    g.caretOn = false;
    g.dirty = false;
    g.backupDone = false;
    g.lastEditTick = g.lastSaveTick = TickCount();
    g.wordsDirty = false;
    g.wordsPending = false;
    g.chapDirty = true;
    g.revealStart = -1;
    g.dotPara = -1;
    g.fnOpen = -1;
    g.rideStart = g.ridePara = -1;
    g.nDismissed = 0;
    g.readOnly = false;
}

/* QuickDraw keeps drawing into the current port, so it must never be
   left on a window that is going: colour calls (BackColor) made with no
   window open would then write into the freed memory, which the Memory
   Manager may already have reused (a crash opening the next book). Before
   disposing of w, move the current port off it, to a port of Nova's own
   that is never disposed. */
void LeavePort(WindowPtr w)
{
    static GrafPort home;
    static Boolean open;
    GrafPtr p;

    GetPort(&p);
    if (p != (GrafPtr)w)
        return;
    if (!open) {
        OpenPort(&home);        /* makes it the current port too */
        open = true;
    }
    SetPort(&home);
}

/* Frees everything the book in g holds, and its window. */
static void FreeBook(void)
{
    NotesForget();                  /* (needs the text: first) */
    SprintForget(g.win);
    BackupForget(g.win);
    if (g.win) {
        HideCaret();
        LeavePort(g.win);
        DisposeWindow(g.win);
        g.win = NULL;
    }
    UndoClear();
    if (g.undo) free(g.undo);
    if (g.redo) free(g.redo);
    BufFree();
    if (g.lines) free(g.lines);
    if (g.chaps) free(g.chaps);
    if (g.pagePos) free(g.pagePos);
    if (g.sceneRow) free(g.sceneRow);
    g.pagePos = g.sceneRow = NULL;
    g.nPagePos = g.pagePosCap = g.nSceneRow = g.sceneRowCap = 0;
    HistoryForget();
    OmniForget();
    SideForget();
    BoneFree();
    FootFree();
    CardsForget();
    LooseForget();
    SpellForget();
    BookForget();
    BookRemove();
    BookUseFront();
}

/* A new book with an empty window, in g. */
static Boolean AddBook(void)
{
    if (!BookAdd())
        return false;
    if (!MakeWindow()) {
        ErrorAlert("There isn't enough memory for another window.", 0);
        FreeBook();
        return false;
    }
    return true;
}

/* The window as wide as the page (with the chapter list and scroll bar),
   in the middle of the screen, and a little shorter than it. */
static void ContentRect(Rect *r)
{
    Rect f;
    short col, tw, w, side, gap;
    FullWindowRect(&f);
    if (g.script) {
        short cw = g.widths[SC_SCRIPT][0]['M'];
        col = cw > 0 ? cw * 60 : 420;
    } else
        col = g.fontSize * 42;
    tw = col + 96 > 600 ? col + 96 : col + 44;      /* ViewSetup's margins */
    side = g.showSide ? 124 : 0;
    w = side + tw + 15;
    if (g.showSide && w > 640)          /* SideWidth's wider list */
        w += 170 - 124;
    if (w > f.right - f.left)
        w = f.right - f.left;
    gap = (f.bottom - f.top) / 16;
    r->left = f.left + (f.right - f.left - w) / 2;
    r->right = r->left + w;
    r->top = f.top;
    r->bottom = f.bottom - gap;
}

/* The window where it goes out of full screen: the size chosen for it,
   or its page's width. */
void DocPlace(void)
{
    Rect r;
    if (!g.win || FullScreen())
        return;
    if (g.sized) {
        r = g.normRect;
        FitRect(&r);
    } else
        ContentRect(&r);
    WindowTo(g.win, &r);
}

/* Sized, zoomed or moved by hand: remembered (in the book's state). */
void DocSized(void)
{
    if (!g.win || FullScreen())
        return;
    g.sized = true;
    WindowRectOf(g.win, &g.normRect);
}

static void Reveal(void)
{
    g.viewTick = TickCount();
    if (!g.placed) {
        g.placed = true;
        if (!FullScreen()) {
            DocPlace();
            Relayout();
        }
    }
    ShowWindow(g.win);
    SelectWindow(g.win);
    SetPort(g.win);
    InvalRect(&g.win->portRect);
    UpdateScrollbar();
    EnsureVisible(g.selStart);
    AdjustMenus();
}

/* The window's title: a book folder's name, or the file's. */
static void SetTitle(void)
{
    Str255 t;
    if (g.folderBook)
        BookName(&g.spec, t);
    else
        memcpy(t, g.spec.name, g.spec.name[0] + 1);
    if (g.omni && t[0] < 240) {         /* "The Tides Omnibus" */
        memcpy(t + 1 + t[0], " Omnibus", 8);
        t[0] += 8;
    }
    SetWTitle(g.win, t);
}

Boolean DocNew(void)
{
    if (!AddBook())
        return false;
    ResetDocState();
    if (!BufInit(32768)) {
        ErrorAlert("There isn't enough memory for a new book.", 0);
        FreeBook();
        return false;
    }
    LayoutAll();
    g.hasFile = false;
    g.words = 0;
    g.baseDay = Today();
    g.baseWords = 0;
    SetWTitle(g.win, "\pUntitled");
    Reveal();
    return true;
}

Boolean DocOpen(FSSpec *given)
{
    Boolean reuse;
    short i;
    FSSpec book = *given, *spec = &book;

    /* a series' file: its omnibus (one left in a book's folder: the book) */
    if (IsSeriesFile(given) && !FindBookIn(given->vRefNum, given->parID, &book))
        return OmnibusOpen(given);
    if (IsFdxName(given->name))         /* Final Draft: a new script in the Library */
        return LibraryImportFdx(given);
    /* a book folder, or a chapter file, opens the whole book */
    if (ResolveBook(&book) < 0) {
        ErrorAlert("That folder isn't a Nova book: there is no book file in it.", 0);
        return false;
    }

    for (i = 0; i < BookCount(); i++) {
        Globals *b = BookPeek(i);
        if (b->hasFile && spec->vRefNum == b->spec.vRefNum && spec->parID == b->spec.parID &&
            EqualString(spec->name, b->spec.name, false, true)) {
            SelectWindow(b->win);   /* already open */
            return true;
        }
    }
    {                                   /* open in its series' omnibus */
        short which;
        i = OmniHolding(spec, &which);
        if (i >= 0) {
            SelectWindow(BookPeek(i)->win);
            BookUse(i);
            OmniShowBook(which);
            BookUseFront();
            return true;
        }
    }
    /* an untouched Untitled window in front makes way for the book */
    BookUseFront();
    reuse = g.win && FrontWindow() == g.win && !g.hasFile && !g.dirty && BufLen() == 0;
    if (!reuse && !AddBook())
        return false;

    ResetDocState();
    SetWatch();
    if (!LoadFile(spec)) {
        InitCursor();
        if (!reuse) {
            FreeBook();
            return false;
        }
        BufInit(16384);
        LayoutAll();
        g.hasFile = false;
        g.words = 0;
        SetWTitle(g.win, "\pUntitled");
        Reveal();
        return false;
    }
    InitCursor();
    g.spec = *spec;
    g.hasFile = true;
    HistoryLoad();                      /* its Statistics.csv */
    SetTitle();
    Reveal();
    return true;
}

/* A series' omnibus (omnibus.c): its n books, v (kept by the book from
   now on), read into one window. g.spec is the series' file. */
Boolean DocOpenOmnibus(FSSpec *series, BookVol *v, short n, BookVol *lead)
{
    BookUseFront();
    if (!AddBook())
        return false;
    ResetDocState();
    g.script = n > 0 && IsScriptName(v[0].spec.name);  /* a series is all one kind */
    g.scriptVer = -1;
    if (!OmniRead(v, n, lead)) {
        FreeBook();
        return false;
    }
    g.omni = true;
    g.vols = v;
    g.nVols = n;
    g.hasLead = lead != NULL;
    if (lead)
        g.lead = *lead;
    AfterLoad(series);
    g.spec = *series;
    g.hasFile = true;
    HistoryLoad();                      /* each book's Statistics.csv */
    SetTitle();
    Reveal();
    return true;
}

/* Nova Help: the guide (src/help.md, built in as 'NOhp' 128) opened as a
   book that can be read but not changed or saved: no file, and g.readOnly
   stops every edit (EditReplace, LooseEdit, a card's editor). Keyboard
   Shortcuts is its last chapter. */
void HelpOpen(Boolean shortcuts)
{
    Handle h;
    long n, m;
    unsigned char *raw;
    short i;

    for (i = 0; i < BookCount(); i++)
        if (BookPeek(i)->readOnly) {        /* already open */
            SelectWindow(BookPeek(i)->win);
            BookUseFront();
            if (g.readOnly) {
                SetPort(g.win);
                if (shortcuts) {
                    RebuildChapters();
                    if (g.nChaps > 0)
                        GotoChapter(g.nChaps - 1);
                }
            }
            return;
        }
    h = GetResource('NOhp', 128);
    if (!h) {
        ErrorAlert("Nova's help is missing from the application.", ResError());
        return;
    }
    n = GetHandleSize(h);
    raw = (unsigned char *)malloc(n + 1);
    if (!raw) {
        ReleaseResource(h);
        ErrorAlert("There isn't enough memory to open Nova Help.", 0);
        return;
    }
    memcpy(raw, *h, n);
    ReleaseResource(h);
    raw = FileLetters(raw, &n);
    if (!raw) {
        ErrorAlert("There isn't enough memory to open Nova Help.", 0);
        return;
    }
    raw[n] = CR;
    if (!AddBook()) {
        free(raw);
        return;
    }
    ResetDocState();
    SetWatch();
    if (!BufInit(n + 32768)) {
        free(raw);
        InitCursor();
        ErrorAlert("There isn't enough memory to open Nova Help.", 0);
        FreeBook();
        return;
    }
    m = ImportMarkdown(raw, n, g.buf, n + 32768 - 16);
    free(raw);
    g.gapStart = m;
    g.editCount++;
    g.folderBook = false;
    g.hasFile = false;
    g.readOnly = true;
    g.chgAny = false;
    g.savedLen = BufLen();
    g.baseDay = Today();
    StartCounting(true);
    LayoutLazyAt(0);
    InitCursor();
    SetWTitle(g.win, "\pNova Help");
    Reveal();
    if (shortcuts) {
        RebuildChapters();
        if (g.nChaps > 0)
            GotoChapter(g.nChaps - 1);
    }
}

/* Save As makes a book folder, with a file for each chapter. A book
   opened from a single file is left as it was. */
Boolean DocSaveAs(void)
{
    StandardFileReply reply;
    OSErr err;
    Str255 name;
    FSSpec book, oldSpec = g.spec;
    SegRec *oldSegs = g.segs;
    long oldN = g.nSegs;
    Boolean oldFolder = g.folderBook, oldRewrite = g.rewriteAll, oldHas = g.hasFile;
    Boolean oldLooseDirty, oldKept = g.setKept;
    BookSet oldSet = g.setWas;
    FSSpec sets;

    PStrFromC(name, "Untitled");
    if (g.hasFile && g.folderBook) {
        BookName(&g.spec, name);
    } else if (g.hasFile) {
        memcpy(name, g.spec.name, g.spec.name[0] + 1);
        if (name[0] > 3 && name[name[0] - 2] == '.' && (name[name[0] - 1] | 0x20) == 'm' &&
            (name[name[0]] | 0x20) == 'd')
            name[0] -= 3;
    }
    StandardPutFile("\pSave this book (a folder) as:", name, &reply);
    if (!reply.sfGood)
        return false;
    SetWatch();
    LooseRetry();
    if (!LooseLoad()) {             /* from where they were, to go along */
        InitCursor();
        ErrorAlert("Nova couldn't read the book's loose cards, so they won't be "
                   "in the new copy. Their file stays with the old one.", g.looseErr);
        SetWatch();
    }
    err = reply.sfReplacing ? dupFNErr : BookCreate(&reply.sfFile, &book);
    if (err) {
        InitCursor();
        ErrorAlert(err == dupFNErr
                   ? "There is already a file or folder with that name there. "
                     "Choose another name."
                   : "Nova couldn't make the book folder.", err == dupFNErr ? 0 : err);
        return false;
    }
    oldLooseDirty = g.looseDirty;
    if (!oldHas)
        g.bookDesign = NewDesign(0);    /* a new book's cover */
    /* its settings file goes along: it may have lines that Nova doesn't
       know, or a name too long to show */
    if (oldHas && (oldFolder ? FSMakeFSSpec(oldSpec.vRefNum, oldSpec.parID, "\pSettings.txt", &sets)
                             : Companion(&oldSpec, " Settings.txt", &sets)) == noErr)
        CopyFile(&sets, book.vRefNum, book.parID, "\pSettings.txt");
    g.setKept = false;
    g.spec = book;
    g.folderBook = true;
    g.segs = NULL;
    g.nSegs = 0;
    g.rewriteAll = true;
    g.looseDirty = g.looseLen > 0;
    g.hasFile = true;               /* (the loose cards' file needs it) */
    err = DocWrite(&g.spec);
    InitCursor();
    if (err) {
        /* as it was: no half-made folder (Nova made it just now), and the
           loose cards, if they had changed, still to be saved beside the
           book itself */
        DeleteItem(reply.sfFile.vRefNum, reply.sfFile.parID, reply.sfFile.name);
        FlushVol(NULL, reply.sfFile.vRefNum);
        g.looseDirty = oldLooseDirty;
        BookForget();
        g.spec = oldSpec;
        g.segs = oldSegs;
        g.nSegs = oldN;
        g.folderBook = oldFolder;
        g.rewriteAll = oldRewrite;
        g.hasFile = oldHas;
        g.setWas = oldSet;
        g.setKept = oldKept;
        ErrorAlert("Nova couldn't save the book.", err);
        return false;
    }
    if (oldSegs)
        free(oldSegs);
    LooseRetry();                   /* the new folder has no unreadable file */
    g.hasFile = true;
    g.dirty = false;
    g.lastSaveTick = TickCount();
    SetTitle();
    AdjustMenus();
    return true;
}

Boolean DocSave(void)
{
    OSErr err;
    CardsCommit();                  /* a note being written on a card */
    if (!g.hasFile)
        return DocSaveAs();
    SetWatch();
    err = DocWrite(&g.spec);
    InitCursor();
    if (err) {
        SaveFailed(err, "Nova couldn't save the book.");
        return false;
    }
    g.dirty = false;
    g.lastSaveTick = TickCount();
    g.autosaveWarned = false;
    return true;
}

/* Returns false if the user cancelled. */
Boolean DocClose(void)
{
    short item;

    if (!g.win)
        return true;
    ReadAloudClosing();
    CardsCommit();
    AutosaveCancel();
    if (g.dirty) {
        Str255 t;
        GetWTitle(g.win, t);
        ParamText(t, "\p", "\p", "\p");
        InitCursor();
        item = CautionAlert(129, NULL);
        if (item == 2)
            return false;
        if (item == 1 && !DocSave())
            return false;
    } else if (g.hasFile) {
        WriteState(&g.spec);    /* remember the caret and today's start */
    }
    FreeBook();
    AdjustMenus();
    return true;
}

/* Closes every book, the front one first. False if the user cancelled. */
Boolean DocCloseAll(void)
{
    while (BookCount() > 0) {
        BookUseFront();
        if (BookCurrent() < 0)
            BookUse(0);         /* the library is in front: any book left */
        if (g.dirty) {
            /* show the book that is asked about: bring it to the front,
               and draw it now, as closing the others may have uncovered it */
            if (FrontWindow() != g.win)
                SelectWindow(g.win);
            SetPort(g.win);
            BeginUpdate(g.win);
            DrawAll();
            DrawControls(g.win);
            EndUpdate(g.win);
        }
        if (!DocClose())
            return false;
    }
    return true;
}

/* ---------------------------------------------------------------- idle */

void DocIdle(void)
{
    unsigned long now = TickCount();

    if (!g.win)
        return;
    if (as.on) {
        if (as.win == g.win)
            AutosaveStep();
    } else if (g.hasFile && g.dirty && now - g.lastEditTick > 120 && now - g.lastSaveTick > 20 * 60)
        AutosaveStart();
    BackupIdle();
    if (g.active)
        DrawStatus(false);
}
