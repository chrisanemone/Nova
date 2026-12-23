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


typedef struct {
    short           version;
    short           pad;
    unsigned long   baseDay;
    long            baseWords;
    long            selStart;
    long            top;            /* version 1: line number of the top
                                       line; 2: its text position */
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
   card's note "<!-- ... -->" has none.
   cls: 0 = other, 1 = separator, 2 = letter. A table and a direct walk over
   the text on each side of the gap keep this quick for a whole book. */
static unsigned char cls[256];

static long CountSpan(const unsigned char *p, const unsigned char *e,
                      Boolean *inTok, Boolean *hasWord, short *cm)
{
    long n = 0;
    Boolean t = *inTok, w = *hasWord;
    short c = *cm;
    while (p < e) {
        unsigned char ch = *p++, k = cls[ch];
        if (c == 9) {                   /* a book's title, in an omnibus */
            if (ch == CR)
                c = 0;
            continue;
        }
        if (ch == kBookMark) {
            if (w)
                n++;
            t = w = false;
            c = 9;
            continue;
        }
        if (c) {
            /* in a card's note "<!-- ... -->": not words. It ends at "-->",
               or at the end of its paragraph. c counts the dashes seen + 1. */
            if (ch == '>' && c >= 3)
                c = 0;
            else if (ch == CR)
                c = 0;
            else
                c = ch == '-' ? (c < 3 ? c + 1 : 3) : 1;
            continue;
        }
        if (k == 1) {
            if (w)
                n++;
            t = w = false;
        } else if (ch == '<' && e - p >= 3 && p[0] == '!' && p[1] == '-' && p[2] == '-') {
            if (w)
                n++;
            t = w = false;
            p += 3;
            c = 1;
        } else {
            t = true;
            if (k == 2)
                w = true;
        }
    }
    *inTok = t;
    *hasWord = w;
    *cm = c;
    return n;
}

long CountRange(long a, long b)
{
    long n = 0, gap = g.gapEnd - g.gapStart;
    Boolean inTok = false, hasWord = false;
    short cm = 0;

    if (!cls['a']) {
        int c;
        for (c = 0; c < 256; c++)
            cls[c] = IsSep(c) ? 1 : IsLetter(c) ? 2 : 0;
    }
    if (a < g.gapStart)
        n += CountSpan(g.buf + a, g.buf + (b < g.gapStart ? b : g.gapStart), &inTok, &hasWord, &cm);
    if (b > g.gapStart) {
        long s = a > g.gapStart ? a : g.gapStart;
        n += CountSpan(g.buf + s + gap, g.buf + b + gap, &inTok, &hasWord, &cm);
    }
    if (inTok && hasWord)
        n++;
    return n;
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

void WordsIdle(unsigned long until)
{
    long len = BufLen(), e;
    while (g.wordsPending) {
        e = ParaEnd(g.wcPos + 8192 < len ? g.wcPos + 8192 : len);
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
                item = starts && !single && in[c] != '>';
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
        } else {
            for (k = 0; k < 3 && ls < le && in[ls] == ' '; k++)
                ls++;
            if (!open || lastSingle || BlockStart(in + ls, le - ls, &single)) {
                inList = BlockStart(in + ls, le - ls, &single) && !single && in[ls] != '>';
                listAt = k;
                if (m > 0)
                    out[m++] = CR;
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

    memset(st, 0, sizeof(*st));
    memset(&g.msBook, 0, sizeof(MsBook));
    SetResLoad(true);
    rf = FSpOpenResFile(spec, fsRdPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kStateType, 128);
    if (h && GetHandleSize(h) >= (long)sizeof(DocState))
        memcpy(st, *h, sizeof(DocState));
    h = Get1Resource(kMsType, 128);
    if (h && GetHandleSize(h) >= (long)sizeof(MsBook))
        memcpy(&g.msBook, *h, sizeof(MsBook));
    g.bookGoal = 0;
    g.bookColour = 0;
    h = Get1Resource(kCountType, 128);
    if (h && GetHandleSize(h) >= 2 * (long)sizeof(long))
        g.bookGoal = ((long *)*h)[1];
    if (h && GetHandleSize(h) >= 3 * (long)sizeof(long))
        g.bookColour = ((long *)*h)[2];
    g.nDismissed = 0;
    h = Get1Resource(kRideType, 128);
    if (h) {
        long n = GetHandleSize(h) / (long)sizeof(unsigned long);
        if (n > kMaxDismissed)
            n = kMaxDismissed;
        memcpy(g.dismissed, *h, n * sizeof(unsigned long));
        g.nDismissed = (short)n;
    }
    HistoryRead();                      /* its words day by day */
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

/* Reads a single-file book into the text buffer. */
static Boolean ReadSingle(FSSpec *spec)
{
    short ref;
    long eof, m;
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
    err = FSRead(ref, &eof, raw);
    FSClose(ref);
    if (err && err != eofErr) {
        free(raw);
        ErrorAlert("Nova couldn't read that file.", err);
        return false;
    }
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
    Fence   fence;
    Boolean any, done;
    OSErr   err;
} wr;
static unsigned char wbuf[16384];

static void WrFlush(void)
{
    long c = wr.len;
    if (!wr.err && c > 0)
        wr.err = FSWrite(wr.ref, &c, wbuf);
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
    memset(&wr.fence, 0, sizeof(wr.fence));
    wr.any = wr.done = false;
    wr.err = SetEOF(ref, 0);
    if (!wr.err)
        wr.err = SetFPos(ref, fsFromStart, 0);
    return wr.err;
}

OSErr WrErr(void)
{
    return wr.err;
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
        } else if (kind != PK_EMPTY) {
            if (wr.any)
                WrBreak(kind == PK_LIST && wr.prevKind == PK_LIST ? 1 : 2);
            WrText(s, e - s);
            wr.any = true;
            wr.prevKind = kind;
        }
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
        long v[3];
        v[0] = g.wordsPending ? -1 : g.words;   /* -1: the library counts them */
        v[1] = g.bookGoal;
        v[2] = g.bookColour;
        if (PtrToHand(v, &h, sizeof(v)) == noErr) {
            AddResource(h, kCountType, 128, "\p");
            WriteResource(h);
        }
    }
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

static const char *const kTails[4] = { " Darlings.md", " Cards.md", " Words.md",
                                       " Statistics.csv" };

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

    for (t = 0; t < 4; t++) {           /* most names end otherwise */
        n = strlen(kTails[t]);
        if (name[0] > n) {
            for (i = 0; i < n; i++)
                low[i] = name[name[0] - n + 1 + i] | 0x20;
            if (low[1] == (kTails[t][1] | 0x20) && !memcmp(low + 2, kTails[t] + 2, n - 2))
                break;
        }
    }
    if (t == 4)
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
    FSSpec tmp;
    short ref;
    OSErr err, cerr;
    long k = ToUTF8(data, n, NULL);
    unsigned char *u = (unsigned char *)malloc(k + 1);

    if (!u)
        return memFullErr;
    ToUTF8(data, n, u);
    err = MakeTemp(f, &tmp);
    if (err) {
        free(u);
        return err;
    }
    err = FSpOpenDF(&tmp, fsRdWrPerm, &ref);
    if (!err) {
        err = FSWrite(ref, &k, u);
        cerr = FSClose(ref);
        if (!err)
            err = cerr;
    }
    free(u);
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
    FlushVol(NULL, target->vRefNum);
    return noErr;
}

static void AutosaveCancel(void);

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
        return WriteFile(target);
    }
    if (MakeTemp(target, &tmp) != noErr)
        return WriteFile(target);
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

static void AutosaveDone(OSErr err)
{
    g.lastSaveTick = TickCount();
    if (err == noErr) {
        g.dirty = false;
    } else if (!g.autosaveWarned) {
        g.autosaveWarned = true;
        ErrorAlert(err == fLckdErr ? kLockedMsg :
                   "Nova couldn't autosave the book. Your writing is still open; "
                   "try Save As to put it somewhere else.", err);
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
        g.win = (WindowPtr)NewCWindow(NULL, &r, "\pUntitled", false, noGrowDocProc,
                                      (WindowPtr)-1, true, 0);
    else
        g.win = NewWindow(NULL, &r, "\pUntitled", false, noGrowDocProc, (WindowPtr)-1, true, 0);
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
    HistoryForget();
    OmniForget();
    SideForget();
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

static void Reveal(void)
{
    g.viewTick = TickCount();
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

    if (IsSeriesFile(given))            /* a series' file: its omnibus */
        return OmnibusOpen(given);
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
    Boolean oldLooseDirty;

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
        ErrorAlert(err == fLckdErr ? kLockedMsg : "Nova couldn't save the book.", err);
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
