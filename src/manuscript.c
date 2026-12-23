/*
 * manuscript.c - File > Print Manuscript...: the book the way agents and
 * editors ask for it (William Shunn's "proper manuscript format", novel
 * version), as NEO does it.
 *
 * A title page with the writer's contact details at the top left, "about
 * 98,000 words" at the top right, and the title and byline halfway down.
 * Then the story in 12-point Times or Courier, double-spaced, one-inch
 * margins, every paragraph indented half an inch, each chapter on a new
 * page a third of the way down ("Chapter 1", its title under it), "#" for
 * scene breaks, "Surname / TITLE / 1" at the top right of every page but
 * the title page, and "END" after the last line. A book with no chapters
 * gets the short-story layout: the title halfway down page 1 and the text
 * starting under it, the header from page 2.
 *
 * The text is read through markdown.c with the marks hidden and no drop
 * caps; [[placeholders]] and blank lines are left out. The screen's layout
 * isn't touched: the lines here are worked out as they are printed, with
 * the font's widths measured in the printer's port (fractional widths on).
 * The details are kept in Nova Preferences (g.ms).
 */
#include "nova.h"

#define kLineH      24      /* double-spaced 12 point */
#define kIndent     36      /* half an inch */
#define kHeadDrop   36      /* the header: half an inch from the top */

enum { dPrint = 1, dCancel, dName, dAddr1, dAddr2, dPhone, dEmail, dByline,
       dHeadName, dHeadTitle, dTimes, dCourier, dEnd };

/* the page being set */
static struct {
    TPPrPort        port;
    Rect            paper, col;
    short           first, last;    /* the sheets asked for */
    short           sheet;          /* sheets so far */
    short           numBase;        /* page number = sheet - numBase */
    Boolean         open, draw, done;
    short           y;              /* top of the next line */
    short           font, asc, single;
    unsigned short  w[4][256];      /* widths in 1/16 point: plain, bold,
                                       italic, bold italic */
    Str255          head;           /* "Surname / TITLE / " */
} M;

/* a paragraph's printed text: characters, and per character bold (1),
   italic (2) and struck through (4) */
static unsigned char *vc, *vs;
static long vcap;


/* ---------------------------------------------------------------- text */

static void PCopy(unsigned char *dst, const unsigned char *src, short max)
{
    short n = src[0] > max ? max : src[0];
    memcpy(dst + 1, src + 1, n);
    dst[0] = (unsigned char)n;
}

static void Cat(Str255 s, const unsigned char *p, long n)
{
    while (n-- > 0 && s[0] < 255)
        s[++s[0]] = *p++;
}

static void CatC(Str255 s, const char *c)
{
    Cat(s, (const unsigned char *)c, strlen(c));
}

static void CatNum(Str255 s, long n)
{
    char tmp[16];
    int len = 0, digits = 0;
    do {
        if (digits && digits % 3 == 0)
            tmp[len++] = ',';
        tmp[len++] = (char)('0' + n % 10);
        n /= 10;
        digits++;
    } while (n > 0);
    while (len > 0 && s[0] < 255)
        s[++s[0]] = (unsigned char)tmp[--len];
}

static unsigned char Upper(unsigned char c)
{
    /* Mac Roman's accented small letters, 0x87-0x9F, then æ ø œ */
    static const unsigned char up[] = {
        0xE7, 0xCB, 0xE5, 0x80, 0xCC, 0x81, 0x82, 0x83, 0xE9, 0xE6, 0xE8,
        0xEA, 0xED, 0xEB, 0xEC, 0x84, 0xEE, 0xF1, 0xEF, 0x85, 0xCD, 0xF2,
        0xF4, 0xF3, 0x86 };
    if (c >= 'a' && c <= 'z')
        return c - 32;
    if (c >= 0x87 && c <= 0x9F)
        return up[c - 0x87];
    if (c == 0xBE) return 0xAE;
    if (c == 0xBF) return 0xAF;
    if (c == 0xCF) return 0xCE;
    return c;
}

static Boolean EqualNoCase(const unsigned char *a, long n, const char *w)
{
    long i;
    if ((long)strlen(w) != n)
        return false;
    for (i = 0; i < n; i++) {
        unsigned char c = a[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != (unsigned char)w[i])
            return false;
    }
    return true;
}

/* The book's title: its window's, without a file name's extension. */
void BookTitle(Str255 t)
{
    static const char *ext[] = { ".md", ".markdown", ".txt", ".text", ".nova", ".fountain", NULL };
    short k;
    GetWTitle(g.win, t);
    for (k = 0; ext[k]; k++) {
        short n = (short)strlen(ext[k]);
        if (t[0] > n && EqualNoCase(t + 1 + t[0] - n, n, ext[k])) {
            t[0] -= n;
            break;
        }
    }
    while (t[0] > 0 && t[t[0]] == ' ')
        t[0]--;
}

/* The surname for the header: the last word of the name, past a suffix
   ("Jr.", "III"), as NEO does. */
static void Surname(Str255 out, const unsigned char *name)
{
    static const char *suffix[] = { "jr", "sr", "ii", "iii", "iv", "v", "phd",
                                    "md", "esq", NULL };
    short e = name[0], s;
    out[0] = 0;
    for (;;) {
        short k;
        Boolean suf = false;
        while (e > 0 && (name[e] == ' ' || name[e] == ','))
            e--;
        if (e == 0)
            return;
        s = e;
        while (s > 1 && name[s - 1] != ' ' && name[s - 1] != ',')
            s--;
        for (k = 0; suffix[k]; k++) {
            short n = e - s + 1;
            if (name[e] == '.')
                n--;
            if (EqualNoCase(name + s, n, suffix[k]))
                suf = true;
        }
        if (!suf || s == 1) {
            /* the only word left is kept, even if it looks like a suffix */
            Cat(out, name + s, e - s + 1);
            return;
        }
        e = s - 1;
    }
}

static void HeaderTitleFor(Str255 out, const unsigned char *title)
{
    short i;
    PCopy(out, title, 63);
    for (i = 1; i <= out[0]; i++)
        out[i] = Upper(out[i]);
}

/* A word count as a manuscript gives it: to the nearest thousand from ten
   thousand words up, to the nearest hundred below that. */
static long RoundWords(long n)
{
    if (n >= 10000)
        return (n + 500) / 1000 * 1000;
    if (n >= 100)
        return (n + 50) / 100 * 100;
    return n;
}

void WordsText(Str255 s, long words)
{
    s[0] = 0;
    CatC(s, "about ");
    CatNum(s, RoundWords(words));
    CatC(s, RoundWords(words) == 1 ? " word" : " words");
}

/* ---------------------------------------------------------------- dialog */

static void SetText(DialogPtr d, short item, const unsigned char *s)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(d, item, &type, &h, &r);
    SetDialogItemText(h, s);
}

static void GetText(DialogPtr d, short item, Str63 out)
{
    short type;
    Handle h;
    Rect r;
    Str255 s;
    GetDialogItem(d, item, &type, &h, &r);
    GetDialogItemText(h, s);
    while (s[0] > 0 && s[s[0]] == ' ')
        s[0]--;
    PCopy(out, s, 63);
}

static void SetCheck(DialogPtr d, short item, Boolean on)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(d, item, &type, &h, &r);
    SetControlValue((ControlHandle)h, on ? 1 : 0);
}

/* The byline a book gets when it has none of its own: its shelf's pen
   name, or the one last used, or the writer's name. */
static Boolean DefaultByline(Str255 out)
{
    if (g.hasFile && BookPenName(&g.spec, out))
        return true;
    PCopy(out, g.ms.byline[0] ? g.ms.byline : g.ms.name, 63);
    return false;
}

/* The book's byline: its own, or as above. Before pen names every book
   printed kept the byline it was given, which was mostly the one last
   used: that one gives way to a pen name. */
void Byline(Str255 out)
{
    Boolean pen = DefaultByline(out);
    if (g.msBook.byline[0] &&
        !(pen && EqualString(g.msBook.byline, g.ms.byline, true, true)))
        PCopy(out, g.msBook.byline, 63);
}

/* The header's name and title: the book's own, or the byline's surname
   and the book's title in capitals. */
void HeadName(Str255 out)
{
    Str255 by;
    if (g.msBook.headName[0]) {
        PCopy(out, g.msBook.headName, 63);
        return;
    }
    Byline(by);
    Surname(out, by);
}

void HeadTitle(Str255 out, const unsigned char *title)
{
    if (g.msBook.headTitle[0])
        PCopy(out, g.msBook.headTitle, 63);
    else
        HeaderTitleFor(out, title);
}

/* The details, starting from those kept: false if cancelled. The
   writer's and the font go to Nova Preferences; the byline and header to
   the book (written with its state at once, if it has a file). */
Boolean AskDetails(const unsigned char *title, long words, Boolean forExport)
{
    DialogPtr d = GetNewDialog(170, NULL, (WindowPtr)-1);
    Str255 s, by, surname, headTitle, dflt;
    Boolean pen;
    Boolean courier = g.ms.courier, end = !g.ms.noEnd;
    short item;

    if (!d)
        return false;
    if (forExport) {                 /* the same details, for File > Export */
        short t;
        Handle h;
        Rect r;
        SetWTitle(d, "\pExport Manuscript");
        GetDialogItem(d, dPrint, &t, &h, &r);
        SetControlTitle((ControlHandle)h, "\pExport\xC9");
    }
    Byline(by);
    Surname(surname, by);
    HeaderTitleFor(headTitle, title);
    WordsText(s, words);
    ParamText(s, "\p", "\p", "\p");
    SetText(d, dName, g.ms.name);
    SetText(d, dAddr1, g.ms.addr1);
    SetText(d, dAddr2, g.ms.addr2);
    SetText(d, dPhone, g.ms.phone);
    SetText(d, dEmail, g.ms.email);
    SetText(d, dByline, by);
    HeadName(s);
    SetText(d, dHeadName, s);
    HeadTitle(s, title);
    SetText(d, dHeadTitle, s);
    SetCheck(d, dTimes, !courier);
    SetCheck(d, dCourier, courier);
    SetCheck(d, dEnd, end);
    SelectDialogItemText(d, g.ms.name[0] ? dByline : dName, 0, 32767);
    SetDialogDefaultItem(d, dPrint);
    SetDialogCancelItem(d, dCancel);
    ShowWindow(d);
    for (;;) {
        ModalDialog(NULL, &item);
        if (item == dCancel) {
            LeavePort(d);
            DisposeDialog(d);
            return false;
        }
        if (item == dTimes || item == dCourier) {
            courier = item == dCourier;
            SetCheck(d, dTimes, !courier);
            SetCheck(d, dCourier, courier);
        } else if (item == dEnd) {
            end = !end;
            SetCheck(d, dEnd, end);
        } else if (item == dPrint) {
            break;
        }
    }
    GetText(d, dName, g.ms.name);
    GetText(d, dAddr1, g.ms.addr1);
    GetText(d, dAddr2, g.ms.addr2);
    GetText(d, dPhone, g.ms.phone);
    GetText(d, dEmail, g.ms.email);
    pen = DefaultByline(dflt);
    GetText(d, dByline, g.msBook.byline);
    if (EqualString(g.msBook.byline, dflt, true, true))
        g.msBook.byline[0] = 0;     /* kept only where it isn't the usual */
    else if (!pen)              /* the one to start other books with (cleared: none, or it would come back) */
        PCopy(g.ms.byline, g.msBook.byline, 63);
    /* the header's name and title are kept only where they differ from
       what Nova would choose; the name follows a changed byline unless
       it was changed itself */
    GetText(d, dHeadName, s);
    if (EqualString(s, surname, true, true) || s[0] == 0)
        g.msBook.headName[0] = 0;
    else
        PCopy(g.msBook.headName, s, 63);
    GetText(d, dHeadTitle, s);
    if (EqualString(s, headTitle, true, true) || s[0] == 0)
        g.msBook.headTitle[0] = 0;
    else
        PCopy(g.msBook.headTitle, s, 63);
    g.ms.courier = courier;
    g.ms.noEnd = !end;
    LeavePort(d);
    DisposeDialog(d);
    SavePrefs();
    if (g.hasFile)
        WriteState(&g.spec);
    return true;
}

/* ---------------------------------------------------------------- pages */

static void Face(short f)
{
    TextFont(M.font);
    TextSize(12);
    TextFace((f & 1 ? bold : 0) | (f & 2 ? italic : 0));
}

static void MeasureWidths(void)
{
    char run[16];
    short f, c;
    FontInfo fi;
    for (f = 0; f < 4; f++) {
        Face(f);
        for (c = 0; c < 256; c++) {
            memset(run, c < ' ' ? ' ' : c, 16);
            M.w[f][c] = (unsigned short)TextWidth(run, 0, 16);
        }
    }
    Face(0);
    GetFontInfo(&fi);
    M.asc = fi.ascent;
    M.single = fi.ascent + fi.descent + fi.leading;
}

static long Width16(const unsigned char *c, const unsigned char *s, long n)
{
    long w = 0;
    while (n-- > 0)
        w += M.w[*s++ & 3][*c++];
    return w;
}

static void EndPage(void)
{
    if (M.open && M.draw)
        PrClosePage(M.port);
    M.open = false;
}

static void DrawHeader(void)
{
    Str255 s;
    PCopy(s, M.head, 255);
    CatNum(s, M.sheet - M.numBase);
    Face(0);
    MoveTo(M.col.right - StringWidth(s), M.paper.top + kHeadDrop + M.asc);
    DrawString(s);
}

/* The next sheet: with the header, unless it's a title page. */
static void NewPage(Boolean header)
{
    EndPage();
    if (PrError() != noErr) {
        M.done = true;
        return;
    }
    M.sheet++;
    if (M.sheet > M.last) {
        M.done = true;
        return;
    }
    M.draw = M.sheet >= M.first;
    M.open = true;
    M.y = M.col.top;
    if (M.draw) {
        PrOpenPage(M.port, NULL);
        if (PrError() != noErr) {
            M.open = false;
            M.done = true;
            return;
        }
        SetPort(&M.port->gPort);
        ForeColor(blackColor);
        BackColor(whiteColor);
        PenNormal();
        ClipRect(&M.port->gPort.portRect);
        if (header)
            DrawHeader();
    }
}

/* Room for h more points on this page, or the next one. */
static void Room(short h)
{
    if (!M.open || M.y + h > M.col.bottom)
        NewPage(true);
}

/* Draws n characters at x (points into the column) on the line at M.y. */
static void DrawRun(const unsigned char *c, const unsigned char *s, long n, short x, short base)
{
    long i = 0;
    if (!M.draw)
        return;
    MoveTo(M.col.left + x, base);
    while (i < n) {
        long j = i;
        Point a, b;
        while (j < n && s[j] == s[i])
            j++;
        Face(s[i] & 3);
        GetPen(&a);
        if (s[i] & S_FOOT) {            /* a footnote's number: small, raised */
            TextSize(8);
            MoveTo(a.h, base - 5);
            DrawText((Ptr)(c + i), 0, (short)(j - i));
            MoveTo(a.h + (short)(Width16(c + i, s + i, j - i) / 16), base);
            i = j;
            continue;
        }
        DrawText((Ptr)(c + i), 0, (short)(j - i));
        if (s[i] & (S_STRIKE | S_UNDER)) {
            GetPen(&b);
            if (s[i] & S_STRIKE) {
                MoveTo(a.h, base - 4);
                LineTo(b.h, base - 4);
            }
            if (s[i] & S_UNDER) {
                MoveTo(a.h, base + 2);
                LineTo(b.h, base + 2);
            }
            MoveTo(b.h, b.v);
        }
        i = j;
    }
}

/* Sets n characters as lines: the first starting at x0, the others at x1,
   each ending by right; centred if asked. */
static void SetLines(const unsigned char *c, const unsigned char *s, long n,
                     short x0, short x1, short right, Boolean centre)
{
    long i = 0;
    short x = x0;
    long width = M.col.right - M.col.left;
    while (i < n && !M.done) {
        long avail = (width - x - right) * 16L, w = 0, j = i, sp = -1, end, next;
        while (j < n) {
            long cw = M.w[s[j] & 3][c[j]];
            if (c[j] == ' ')
                sp = j;
            if (w + cw > avail && j > i)
                break;
            w += cw;
            j++;
        }
        if (j < n && sp > i) {      /* break at the last space */
            end = sp;
            next = sp + 1;
        } else {
            end = j;
            next = j;
        }
        Room(kLineH);
        if (M.done)
            return;
        if (centre)
            x = (short)((width * 16L - Width16(c + i, s + i, end - i)) / 32);
        DrawRun(c + i, s + i, end - i, x, M.y + M.asc);
        M.y += kLineH;
        i = next;
        x = x1;
    }
}

static void SetCentred(const unsigned char *str)
{
    unsigned char sty[256];
    memset(sty, 0, str[0]);
    SetLines(str + 1, sty, str[0], 0, 0, 0, true);
}

/* A paragraph's footnotes, as Visible() found them (gFootExport on): each
   one's words and styles, in vnc/vns from vnAt[k], vnLen[k] long, and
   its number through the book. Where each was, the text has kFootMark. */
static unsigned char *vnc, *vns;
static long vnCap, vnAt[kMaxFoot], vnLen[kMaxFoot], vnNum[kMaxFoot];
static short vnN;

short VisibleNotes(void) { return vnN; }

void VisibleNote(short k, unsigned char **c, unsigned char **s, long *n, long *num)
{
    *c = vnc + vnAt[k];
    *s = vns + vnAt[k];
    *n = vnLen[k];
    *num = vnNum[k];
}

/* footnote q's words, [a, b) of the paragraph, into vnc/vns as Visible
   sets text */
static void VisibleFoot(ParaInfo *pi, long a, long b, long num)
{
    long i, k, at;
    short note = 0;
    if (vnN >= kMaxFoot)
        return;
    if (vnCap < (vnN ? vnAt[vnN - 1] + vnLen[vnN - 1] : 0) + (b - a) + 4) {
        long cap = vnCap + (b - a) + 256;
        unsigned char *x = (unsigned char *)realloc(vnc, cap), *y;
        if (!x)
            return;
        vnc = x;
        y = (unsigned char *)realloc(vns, cap);
        if (!y)
            return;
        vns = y;
        vnCap = cap;
    }
    at = k = vnN ? vnAt[vnN - 1] + vnLen[vnN - 1] : 0;
    while (note < pi->nNotes && pi->noteA[note] < a)
        note++;
    for (i = a; i < b; i++) {
        unsigned char c = pi->ch[i], st = pi->st[i];
        if (note < pi->nNotes && i >= pi->noteA[note] - 2) {
            i = pi->noteB[note++] + 1;  /* a [[placeholder]]: not printed */
            continue;
        }
        if (st & ST_HIDE)
            continue;
        if (c == '\t')
            c = ' ';
        if (c == ' ' && (k == at || vnc[k - 1] == ' '))
            continue;
        vnc[k] = c;
        vns[k++] = (st & (ST_BOLD | ST_ITALIC)) | (st & ST_STRIKE ? S_STRIKE : 0) |
                   (st & ST_UNDER ? S_UNDER : 0);
    }
    while (k > at && vnc[k - 1] == ' ')
        k--;
    vnAt[vnN] = at;
    vnLen[vnN] = k - at;
    vnNum[vnN] = num;
    vnN++;
}

/* The paragraph's printed text into vc/vs: its hidden marks, its
   [[placeholders]] and runs of spaces left out (a card's note: nothing).
   Returns its length. Footnotes (with gFootExport) leave kFootMark, and
   their words go to VisibleNote. */
static long vpAt[kMaxNotes];            /* where in the printed text its */
static short vpWhich[kMaxNotes], vpN;   /* [[notes]] were, and which */

/* The [[notes]] that began in the paragraph Visible() last read: how
   many, each one's place in the printed text and its number in pi */
short VisiblePins(const long **at, const short **which)
{
    *at = vpAt;
    *which = vpWhich;
    return vpN;
}

long Visible(ParaInfo *pi)
{
    long n = pi->end - pi->start, i, k = 0, from = 0;
    short note = 0, foot = 0;
    Boolean out = false;                /* a [[note]] just left out */

    vnN = vpN = 0;

    if (pi->kind == PK_CARD)
        return 0;                       /* a card's note: never printed */

    if (vcap < n + 4) {
        unsigned char *a = (unsigned char *)realloc(vc, n + 256);
        unsigned char *b;
        if (!a)
            return 0;
        vc = a;
        b = (unsigned char *)realloc(vs, n + 256);
        if (!b)
            return 0;
        vs = b;
        vcap = n + 256;
    }
    from = pi->kind == PK_LIST ? pi->prefix - 2 : 0;
    if (pi->kind == PK_LIST &&
        (pi->ch[from] == '-' || pi->ch[from] == '*' || pi->ch[from] == '+')) {
        vc[k] = 0xA5;                   /* a bullet in place of the mark */
        vs[k++] = 0;
        vc[k] = ' ';
        vs[k++] = 0;
        from = pi->prefix;
    } else
        from = 0;
    for (i = from; i < n; i++) {
        unsigned char c = pi->ch[i], st = pi->st[i];
        if (note < pi->nNotes &&
            i >= pi->noteA[note] - ((pi->noteCut[note] & 1) ? 0 : 2)) {
            if (!(pi->noteCut[note] & 1) && vpN < kMaxNotes) {
                vpAt[vpN] = k > 0 && vc[k - 1] == ' ' ? k - 1 : k;
                vpWhich[vpN++] = note;
            }
            /* past "]]" (or to the line's end, if it goes on) */
            i = pi->noteB[note] + ((pi->noteCut[note] & 2) ? -1 : 1);
            note++;
            out = true;
            continue;
        }
        if (gFootExport && foot < pi->nFoot && i == pi->footA[foot]) {
            if (out && k > 0 && vc[k - 1] == ' ')
                k--;
            out = false;
            vc[k] = kFootMark;          /* a footnote: its words aside */
            vs[k++] = S_FOOT;
            VisibleFoot(pi, i + 2, pi->footB[foot], pi->footNum[foot]);
            i = pi->footB[foot];
            while (note < pi->nNotes && pi->noteA[note] < i)
                note++;                 /* (those in it: VisibleFoot's) */
            foot++;
            continue;
        }
        if (st & ST_HIDE)
            continue;
        if (g.script && (st & ST_BONE))
            continue;                   /* the boneyard: never printed */
        if (c == '\t')
            c = ' ';
        if (c == ' ' && (k == 0 || vc[k - 1] == ' '))
            continue;
        if (out && k > 0 && vc[k - 1] == ' ' && NoteCloses(c))
            k--;                        /* no space before the ")" after it */
        out = false;
        vc[k] = c;
        vs[k++] = (st & (ST_BOLD | ST_ITALIC)) | (st & ST_STRIKE ? S_STRIKE : 0) |
                  (st & ST_UNDER ? S_UNDER : 0);
    }
    while (k > 0 && vc[k - 1] == ' ')
        k--;
    return k;
}

/* the text and styles Visible() last made */
unsigned char *VisibleText(void)   { return vc; }
unsigned char *VisibleStyles(void) { return vs; }

/* verse: the last paragraph set was a line of it; an empty one since */
static Boolean msVerse, msGap;

/* The chapter's footnotes, set under "Notes" at its end: each "12. " and
   its words, one after another in msC/msS, from msAt[k] */
static unsigned char *msC, *msS;
static long msLen, msCap, *msAt, msN, msNCap;

static void MsEndAdd(short k)
{
    unsigned char *c, *st;
    long n, num, i;
    Str255 t;
    VisibleNote(k, &c, &st, &n, &num);
    NumToString(num, t);
    t[++t[0]] = '.';
    t[++t[0]] = ' ';
    if (msLen + n + t[0] > msCap) {
        long cap = msCap + n + 1024;
        unsigned char *a = (unsigned char *)realloc(msC, cap), *b;
        if (!a)
            return;
        msC = a;
        b = (unsigned char *)realloc(msS, cap);
        if (!b)
            return;
        msS = b;
        msCap = cap;
    }
    if (msN >= msNCap) {
        long *a = (long *)realloc(msAt, (msNCap + 32) * sizeof(long));
        if (!a)
            return;
        msAt = a;
        msNCap += 32;
    }
    msAt[msN++] = msLen;
    for (i = 1; i <= t[0]; i++) {
        msC[msLen] = t[i];
        msS[msLen++] = 0;
    }
    memcpy(msC + msLen, c, n);
    memcpy(msS + msLen, st, n);
    msLen += n;
}

static void SetCentred(const unsigned char *str);

static void MsEndFlush(void)
{
    long k;
    unsigned char t[8];
    if (msN > 0 && !M.done) {
        Room(3 * kLineH);
        M.y += kLineH;
        t[0] = 5;
        memcpy(t + 1, "Notes", 5);
        SetCentred(t);
        for (k = 0; k < msN && !M.done; k++) {
            long e = k + 1 < msN ? msAt[k + 1] : msLen;
            SetLines(msC + msAt[k], msS + msAt[k], e - msAt[k], 0, 0, 0, false);
        }
    }
    msN = msLen = 0;
}

static void MsEndFree(void)
{
    free(msC);
    free(msS);
    free(msAt);
    msC = msS = NULL;
    msAt = NULL;
    msLen = msCap = msN = msNCap = 0;
}

/* vc/vs with each footnote's place (kFootMark) made its number, styled
   S_FOOT; returns the new length */
static long MsFeet(long n)
{
    long i, k = 0, extra = 0;
    short f = 0;
    unsigned char *c2, *s2;
    for (i = 0; i < n; i++)
        if (vs[i] & S_FOOT)
            extra += 5;
    if (!extra)
        return n;
    c2 = (unsigned char *)malloc(n + extra);
    s2 = (unsigned char *)malloc(n + extra);
    if (!c2 || !s2) {
        free(c2);
        free(s2);
        return n;
    }
    for (i = 0; i < n; i++) {
        if (vs[i] & S_FOOT) {
            Str255 t;
            short j;
            unsigned char *fc, *fs;
            long fn, num = 0;
            if (f < VisibleNotes())
                VisibleNote(f++, &fc, &fs, &fn, &num);
            NumToString(num, t);
            for (j = 1; j <= t[0]; j++) {
                c2[k] = t[j];
                s2[k++] = S_FOOT;
            }
        } else {
            c2[k] = vc[i];
            s2[k++] = vs[i];
        }
    }
    if (vcap < k + 4) {
        unsigned char *a = (unsigned char *)realloc(vc, k + 256), *b;
        if (a) {
            vc = a;
            b = (unsigned char *)realloc(vs, k + 256);
            if (b) {
                vs = b;
                vcap = k + 256;
            }
        }
    }
    if (vcap >= k + 4) {
        memcpy(vc, c2, k);
        memcpy(vs, s2, k);
        n = k;
    }
    free(c2);
    free(s2);
    return n;
}

/* The title page: the contact block single-spaced at the top left with
   the word count at the right of its first line, then the title and
   byline halfway down. */
static void TitlePage(const unsigned char *title, long words)
{
    const unsigned char *lines[5];
    short n = 0, i, base;
    Str255 s;

    NewPage(false);
    if (M.done)
        return;
    lines[n++] = g.ms.name;
    if (g.ms.addr1[0]) lines[n++] = g.ms.addr1;
    if (g.ms.addr2[0]) lines[n++] = g.ms.addr2;
    if (g.ms.phone[0]) lines[n++] = g.ms.phone;
    if (g.ms.email[0]) lines[n++] = g.ms.email;
    if (M.draw) {
        Face(0);
        base = M.col.top + M.asc;
        for (i = 0; i < n; i++, base += M.single) {
            MoveTo(M.col.left, base);
            DrawString(lines[i]);
        }
        WordsText(s, words);
        MoveTo(M.col.right - StringWidth(s), M.col.top + M.asc);
        DrawString(s);
    }
    M.y = M.paper.top + (M.paper.bottom - M.paper.top) / 2 - kLineH;
    SetCentred(title);
    {
        Str255 by;
        Byline(by);
        if (by[0]) {
            s[0] = 0;
            CatC(s, "by ");
            Cat(s, by + 1, by[0]);
            SetCentred(s);
        }
    }
}

/* Is there a chapter heading anywhere? */
Boolean HasChapters(long len)
{
    long s = 0, e;
    short pre;
    while (s <= len) {
        e = ParaEnd(s);
        if (ParaKind(s, e, &pre) == PK_H1)
            return true;
        s = e + 1;
    }
    return false;
}

static void SetBook(const unsigned char *title, long words)
{
    long len = BufLen(), s = 0, e, n;
    Boolean chapters = HasChapters(len), started = false;
    short num = 0, book = 0;
    Str255 t;

    TitlePage(title, words);
    if (chapters) {
        M.numBase = 1;          /* the story's first page is page 1 */
    } else {
        M.numBase = 0;          /* the title page is page 1 */
        M.y += kLineH;
        started = true;
    }
    msVerse = msGap = false;
    while (s <= len && !M.done) {
        ParaInfo *pi;
        int kind;
        e = ParaEnd(s);
        pi = GetPara(s, e);
        kind = pi->kind;
        n = kind == PK_EMPTY ? 0 : Visible(pi);
        n = MsFeet(n);
        if (kind == PK_BOOK || kind == PK_H1)
            MsEndFlush();               /* the chapter before: its notes */
        if (kind == PK_BOOK) {
            /* an omnibus' book: a page of its own, "Book 2" and its title
               a third of the way down; its chapters counted from 1 */
            NewPage(true);
            if (M.done)
                break;
            {
                short third = M.paper.top + (M.paper.bottom - M.paper.top) / 3;
                if (M.y < third)
                    M.y = third;
            }
            t[0] = 0;
            CatC(t, "Book ");
            CatNum(t, ++book);
            SetCentred(t);
            SetLines(vc, vs, n, 0, 0, 0, true);
            num = 0;
            started = true;
        } else if (kind == PK_H1) {
            NewPage(true);
            if (M.done)
                break;
            {
                short third = M.paper.top + (M.paper.bottom - M.paper.top) / 3;
                if (M.y < third)
                    M.y = third;
            }
            if (!TitleIsUnnumbered(pi)) {
                t[0] = 0;
                CatC(t, "Chapter ");
                CatNum(t, ++num);
                SetCentred(t);
            }
            SetLines(vc, vs, n, 0, 0, 0, true);
            M.y += kLineH;          /* a blank line before the text */
            started = true;
        } else if (kind == PK_BREAK) {
            if (started) {
                t[0] = 1;
                t[1] = '#';
                SetCentred(t);
            }
        } else if (n > 0) {
            if (!started) {         /* text before the first chapter */
                NewPage(true);
                started = true;
            }
            switch (kind) {
            case PK_H2:
            case PK_H3:
                Room(2 * kLineH);   /* with a line of what follows */
                SetLines(vc, vs, n, 0, 0, 0, true);
                break;
            case PK_QUOTE:
                SetLines(vc, vs, n, kIndent, kIndent, kIndent, false);
                break;
            case PK_POEM:               /* a long line's rest further in */
                if (msVerse && msGap)
                    M.y += kLineH;      /* a blank line between stanzas */
                SetLines(vc, vs, n, kIndent, 2 * kIndent, kIndent, false);
                break;
            case PK_FLUSH:
                SetLines(vc, vs, n, 0, 0, 0, false);
                break;
            case PK_LIST:
                SetLines(vc, vs, n, kIndent, kIndent, 0, false);
                break;
            default:
                SetLines(vc, vs, n, kIndent, 0, 0, false);
                break;
            }
        }
        {
            short k;
            for (k = 0; kind != PK_EMPTY && k < VisibleNotes(); k++)
                MsEndAdd(k);
        }
        if (kind == PK_EMPTY || (kind == PK_POEM && n == 0))
            msGap = true;               /* (an empty paragraph, or "|" alone) */
        else {
            msVerse = kind == PK_POEM;
            msGap = false;
        }
        s = e + 1;
    }
    MsEndFlush();
    MsEndFree();
    if (!g.ms.noEnd && !M.done) {
        Room(2 * kLineH);
        M.y += kLineH;
        t[0] = 0;
        CatC(t, "END");
        SetCentred(t);
    }
    EndPage();
}

void DoPrintManuscript(void)
{
    Str255 title, name;
    long words;
    short first, last, fnum;
    Boolean marks, caps;
    long reveal;
    OSErr err = noErr;
    GrafPtr oldPort;

    if (!g.win)
        return;
    words = g.wordsPending ? CountRange(0, BufLen()) : g.words;
    if (words == 0) {
        ErrorAlert("There's no story to print yet.", 0);
        return;
    }
    BookTitle(title);
    if (!AskDetails(title, words, false))
        return;
    if (!PrintJob(&first, &last))
        return;

    GetPort(&oldPort);
    SetWatch();
    HideCaret();
    memset(&M, 0, sizeof(M));
    M.first = first;
    M.last = last;
    PrintPaper(&M.paper, &M.col);
    {
        Rect page = M.col;
        M.col.left = M.paper.left + 72;
        M.col.top = M.paper.top + 72;
        M.col.right = M.paper.right - 72;
        M.col.bottom = M.paper.bottom - 72;
        if (M.col.left < page.left) M.col.left = page.left;
        if (M.col.top < page.top) M.col.top = page.top;
        if (M.col.right > page.right) M.col.right = page.right;
        if (M.col.bottom > page.bottom) M.col.bottom = page.bottom;
    }
    GetFNum(g.ms.courier ? "\pCourier" : "\pTimes", &fnum);
    M.font = fnum ? fnum : g.fontNum;
    /* "Surname / TITLE / " */
    HeadName(name);
    M.head[0] = 0;
    if (name[0]) {
        Cat(M.head, name + 1, name[0]);
        CatC(M.head, " / ");
    }
    {
        Str255 ht;
        HeadTitle(ht, title);
        Cat(M.head, ht + 1, ht[0]);
    }
    CatC(M.head, " / ");

    /* the text as printed: marks hidden, no drop caps */
    marks = g.showMarks;
    caps = g.dropCaps;
    reveal = g.revealStart;
    g.showMarks = false;
    g.dropCaps = false;
    g.revealStart = -1;
    gFootExport = true;                 /* footnotes: their words, not shut */
    ParaCacheFlush();

    M.port = PrintOpen();
    if (PrError() == noErr) {
        SetPort(&M.port->gPort);
        MeasureWidths();
        SetBook(title, words);
    }
    err = PrintClose(M.port, noErr);

    gFootExport = false;
    g.showMarks = marks;
    g.dropCaps = caps;
    g.revealStart = reveal;
    ParaCacheFlush();
    SetPort(oldPort);
    InitCursor();
    if (g.win)
        SetPort(g.win);
    if (err != noErr && err != iPrAbort)
        ErrorAlert("Nova couldn't print the manuscript.", err);
}
