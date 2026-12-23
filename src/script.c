/*
 * script.c - a screenplay's pages, scenes and speakers, and File > Print
 * for a script.
 *
 * A script page holds 55 lines of Courier 12 on US letter; a page runs
 * about a minute on screen. The pages are set as they print, whatever the
 * window: counted once typing pauses (ScriptIdle) for the page at the
 * caret, the running time and each scene's length in eighths of a page,
 * drawn by Print and written by Export (export.c).
 */
#include "nova.h"

Boolean gScriptContd, gScriptNoTitle;

#define kLetterRows 55   /* lines of Courier 12 on a page, an inch down: US letter */
#define kA4Rows 58       /* ...A4, taller (the same 60 characters across) */
static short kRows = kLetterRows;   /* as last set (ScriptSetPages) */
#define kCols 60         /* characters across: 1.5" in, 1" from the right */

/* ---------------------------------------------------------------- pages

   ScriptPages... below. The script is set on a grid of characters (Courier
   is the same width throughout), row by row, page by page:

     scene heading, action, lyric   column 0, 60 wide
     speaker                        column 22
     parenthetical                  column 16, 25 wide (later lines 17)
     dialogue                       column 10, 35 wide
     transition                     set right; centred text centred
     dual dialogue                  two columns of 29, side by side

   A scene heading isn't left at the foot of a page without two lines after
   it, nor a speaker without two lines of their speech. A speech that runs
   over a page ends with (MORE) and goes on under "NAME (CONT'D)"; it isn't
   broken after a parenthetical. An action paragraph is broken only with
   two lines either side. Dual dialogue is never broken. === starts a new
   page; sections and synopses aren't printed. Page numbers ("2.") at the
   top right from page 2, half an inch down (row -3). The title page, from
   the title lines, isn't numbered.

   The pages go to a sink: drawn (Print), written (Export), or with none
   just counted, for the status line and the sidebar (Measure). Counting
   reads the text plainly, as it is typed, for speed; the others through
   markdown.c with the marks hidden (Visible). */

typedef struct {
    short row, col, len;        /* row in the block */
    long off;                   /* text at E.t + off */
    long at;                    /* E.at then: its paragraph */
    unsigned char kind;
} PLine;

static struct {
    const ScriptSink *k;        /* NULL: counting */
    Boolean stop, contd, raw, gaveWay;
    short poll;
    long pg, row;               /* the page (0 before the first), the next row */
    long pgBase;                /* in an omnibus: the pages before this script */
    long at;                    /* the paragraph being set (counting: where pages start) */
    unsigned char *t, *ts;      /* the block's text and styles */
    long tn, tcap;
    PLine *ln;
    long nl, lcap;
    long *scene;                /* counting: the row each scene starts on */
    long nScene;
} E;

static long AddText(const unsigned char *c, const unsigned char *st, long n)
{
    long off = E.tn, from = -1;
    if (E.t && c >= E.t && c < E.t + E.tn)
        from = c - E.t;                 /* text already here: it may move */
    if (E.tn + n + 16 > E.tcap) {
        long cap = (E.tn + n + 16) * 2;
        unsigned char *a = (unsigned char *)realloc(E.t, cap);
        unsigned char *b = a ? (unsigned char *)realloc(E.ts, cap) : NULL;
        if (a)
            E.t = a;
        if (!b) {
            E.stop = true;
            return off;
        }
        E.ts = b;
        E.tcap = cap;
    }
    if (from >= 0) {
        c = E.t + from;
        st = E.ts + from;
    }
    if (!c) {                           /* room only, filled by the caller */
        E.tn += n;
        return off;
    }
    memcpy(E.t + off, c, n);
    if (st)
        memcpy(E.ts + off, st, n);
    else
        memset(E.ts + off, 0, n);
    E.tn += n;
    return off;
}

static void AddLine(short row, short col, long off, short len, unsigned char kind)
{
    PLine *p;
    if (E.nl >= E.lcap) {
        long cap = E.lcap ? E.lcap * 2 : 64;
        PLine *n = (PLine *)realloc(E.ln, cap * sizeof(PLine));
        if (!n) {
            E.stop = true;
            return;
        }
        E.ln = n;
        E.lcap = cap;
    }
    p = &E.ln[E.nl++];
    p->row = row;
    p->col = col;
    p->len = len;
    p->off = off;
    p->at = E.at;
    p->kind = kind;
}

/* Has line [s, e) a "[[" or "]]" not closed on it? */
static Boolean ScBrackets(long s, long e)
{
    long i, open = 0;
    unsigned char c, prev = 0;
    for (i = s; i < e; i++) {
        c = BufAt(i);
        if (c == '[' && prev == '[') {
            open++;
            c = 0;
        } else if (c == ']' && prev == ']') {
            if (--open < 0)
                return true;
            c = 0;
        }
        prev = c;
    }
    return open != 0;
}

/* The printed text of paragraph [s, e) of this kind, into the block's
   text; its offset, and its length in *n */
static long ScFetch(long s, long e, int kind, long *n)
{
    long off = E.tn, i, t, u;
    /* boneyard, or a [[note]] that may run on from a line or onto one:
       the exact way, as printed (rare enough) */
    if ((E.k && !E.raw) || BoneAny(s, e) || ScBrackets(s, e)) {
        ParaInfo *pi = GetPara(s, e);
        *n = Visible(pi);
        return AddText(VisibleText(), VisibleStyles(), *n);
    }
    /* counting: the typed text less its marks, near enough. Copied in
       one go, then tidied where it lies */
    {
        long len = e - s, j;
        unsigned char *p, sp = 1, c;
        Boolean out = false;
        if (len <= 0) {
            *n = 0;
            return off;
        }
        AddText(NULL, NULL, len);
        if (E.stop) {
            *n = 0;
            return off;
        }
        p = E.t + off;
        BufCopy(s, len, p);
        memset(E.ts + off, 0, len);
        t = 0;
        u = len;
        while (t < u && (p[t] == ' ' || p[t] == '\t'))
            t++;
        while (u > t && p[u - 1] == ' ')
            u--;
        if (t < u) {
            c = p[t];
            if ((kind == PK_CHAR && c == '@') || (kind == PK_ACTION && c == '!') ||
                (kind == PK_SCENE && c == '.') || (kind == PK_LYRIC && c == '~') ||
                ((kind == PK_TRANS || kind == PK_CENTER) && c == '>'))
                t++;
            if (kind == PK_CHAR || kind == PK_CENTER) {
                long v = u, k;          /* the mark at the end, [[notes]] after it or not */
                while (v - t >= 4 && p[v - 1] == ']' && p[v - 2] == ']') {
                    for (k = v - 4; k >= t && !(p[k] == '[' && p[k + 1] == '['); k--)
                        ;
                    if (k < t)
                        break;
                    for (v = k; v > t && p[v - 1] == ' '; v--)
                        ;
                }
                if (v > t && p[v - 1] == (kind == PK_CHAR ? '^' : '<'))
                    p[v - 1] = ' ';
            }
        }
        for (i = t, j = 0; i < u; i++) {
            c = p[i];
            if (c == '[' && i + 1 < u && p[i + 1] == '[') {
                long k = i + 2;
                while (k + 1 < u && !(p[k] == ']' && p[k + 1] == ']'))
                    k++;
                if (k + 1 < u) {
                    i = k + 1;          /* a [[note]]: not printed */
                    out = true;
                    continue;
                }
            }
            if (c == '\t')
                c = ' ';
            if (c == '*' || c == '_' || (c == ' ' && sp))
                continue;
            if (out && j > 0 && p[j - 1] == ' ' && NoteCloses(c))
                j--;                    /* (as Visible) */
            out = false;
            sp = c == ' ';
            p[j++] = c;
        }
        while (j > 0 && p[j - 1] == ' ')
            j--;
        *n = j;
        E.tn = off + j;
    }
    return off;
}

/* Lines of text [off, off + n) set w wide, from row on: at col (later lines
   at col2), or with align 1 centred in [col, col + w), 2 set right. Rows. */
static short Wrap(long off, long n, short w, short col, short col2, short align, short row,
                  unsigned char kind)
{
    long i = 0, j, br;
    short rows = 0, x;
    if (w < 4)
        w = 4;
    if (n == 0)
        return 0;                       /* nothing printed: a [[note]] */
    while (i < n) {
        while (i < n && E.t[off + i] == ' ')
            i++;
        if (i >= n)
            break;
        j = i + w;
        if (j >= n)
            j = n;
        else {
            for (br = j; br > i && E.t[off + br] != ' '; br--)
                ;
            if (br > i)
                j = br;
        }
        br = j;
        while (br > i && E.t[off + br - 1] == ' ')
            br--;
        x = rows ? col2 : col;
        if (align == 1)
            x = col + (w - (short)(br - i)) / 2;
        else if (align == 2)
            x = col + w - (short)(br - i);
        if (x < 0)
            x = 0;
        AddLine(row + rows, x, off + i, (short)(br - i), kind);
        rows++;
        i = j;
    }
    return rows;
}

static void Emit(short row, short col, const unsigned char *c, const unsigned char *st, long n)
{
    if (E.k && !E.stop)
        E.k->line(row, col, c, st, n);
}

static void NewPage(void)
{
    if (!E.k) {                         /* counting: where each page starts */
        long cap = g.pagePosCap;
        if (E.pg >= cap) {
            long *np;
            cap = cap ? cap * 2 : 64;
            np = (long *)realloc(g.pagePos, cap * sizeof(long));
            if (np) {
                g.pagePos = np;
                g.pagePosCap = cap;
            }
        }
        if (E.pg < g.pagePosCap)
            g.pagePos[E.pg] = E.at;
    }
    E.pg++;
    E.row = 0;
    if (E.k && !E.stop) {
        if (!E.k->page(E.pg))
            E.stop = true;
        else if (E.pg - E.pgBase > 1) {    /* each script's pages from 1 */
            Str255 num;
            unsigned char st[16];
            NumToString(E.pg - E.pgBase, num);
            num[++num[0]] = '.';
            memset(st, 0, sizeof st);
            Emit(-3, kCols - num[0], num + 1, st, num[0]);
        }
    }
}

/* The block's rows [from, to) on the page from its next row; a page full,
   on the next */
static void EmitRows(short from, short to)
{
    short r;
    long i;
    for (r = from; r < to && !E.stop; r++) {
        if (E.pg == 0 || E.row >= kRows)
            NewPage();
        for (i = 0; i < E.nl; i++)
            if (E.ln[i].row == r)
                Emit((short)E.row, E.ln[i].col, E.t + E.ln[i].off, E.ts + E.ln[i].off,
                     E.ln[i].len);
        E.row++;
    }
}

static short BlockRows(void)
{
    short r = 0;
    long i;
    for (i = 0; i < E.nl; i++)
        if (E.ln[i].row + 1 > r)
            r = E.ln[i].row + 1;
    return r;
}

/* A page starting at the block's row r: at that row's paragraph */
static void AtRow(long r)
{
    long i;
    for (i = 0; i < E.nl; i++)
        if (E.ln[i].row == r) {
            E.at = E.ln[i].at;
            return;
        }
}

static void Clear(void)
{
    E.tn = 0;
    E.nl = 0;
}

/* A block of rows that keeps keep rows together (all, if keep is 0), and
   may break where split says (an action paragraph) */
static void Place(short keep, Boolean split)
{
    short rows = BlockRows(), room;
    if (E.pg == 0 || E.row >= kRows)
        NewPage();
    room = (short)(kRows - E.row);
    if (keep == 0 || keep > rows)
        keep = rows;
    if (rows <= room) {
        EmitRows(0, rows);
        return;
    }
    if (split && rows >= 4 && room >= 2 && rows - room >= 2) {
        EmitRows(0, room);
        NewPage();
        EmitRows(room, rows);
        return;
    }
    if (keep > room && E.row > 0)
        NewPage();
    EmitRows(0, rows);
}

/* A speaker's name from the block's text: without the extension */
static void NameOf(long off, long n, Str255 t)
{
    long i;
    for (i = 0; i < n && E.t[off + i] != '('; i++)
        ;
    while (i > 0 && E.t[off + i - 1] == ' ')
        i--;
    t[0] = (unsigned char)(i > 60 ? 60 : i);
    memcpy(t + 1, E.t + off, t[0]);
}

static Boolean HasContd(long off, long n)
{
    long i;
    for (i = 0; i + 5 < n; i++)
        if ((E.t[off + i] | 0x20) == 'c' && (E.t[off + i + 1] | 0x20) == 'o' &&
            (E.t[off + i + 2] | 0x20) == 'n' && (E.t[off + i + 3] | 0x20) == 't' &&
            (E.t[off + i + 4] == '\'' || E.t[off + i + 4] == 0xD5))
            return true;
    return false;
}

/* The column a speaker's line n long starts at: further left if it
   wouldn't fit otherwise */
static short CueCol(long n)
{
    return n <= kCols - 22 ? 22 : n < kCols ? (short)(kCols - n) : 0;
}

/* The speech whose speaker's line is at line li: its lines from row 0 in
   [col, col + w) (dual: a column of 29), the speaker's name centred in a
   dual column. Returns the line after it; *cue and *cueN its speaker's text. */
static long Speech(long li, short base, Boolean dual, long *cue, long *cueN)
{
    long s = LineStart(li), e = ParaEnd(s), n, off;
    short row = 1;
    off = ScFetch(s, e, PK_CHAR, &n);
    *cue = off;
    *cueN = n;
    if (dual) {
        row = Wrap(off, n, 29, base, base, 1, 0, PK_CHAR);
        if (row < 1)
            row = 1;
    } else
        AddLine(0, CueCol(n), off, (short)(n > kCols ? kCols : n), PK_CHAR);
    for (li++; li < g.nLines; li++) {
        TLine *L = &g.lines[li];
        if (!(L->flags & LF_FIRST) || L->kind == PK_BONE)
            continue;                   /* (the boneyard: not there) */
        if (L->kind != PK_PAREN && L->kind != PK_DIALOG)
            break;
        E.at = s = LineStart(li);
        e = ParaEnd(s);
        off = ScFetch(s, e, L->kind, &n);
        if (L->kind == PK_PAREN)
            row += dual ? Wrap(off, n, 24, base + 2, base + 3, 0, row, PK_PAREN)
                        : Wrap(off, n, 25, 16, 17, 0, row, PK_PAREN);
        else
            row += dual ? Wrap(off, n, 28, base, base, 0, row, PK_DIALOG)
                        : Wrap(off, n, 35, 10, 10, 0, row, PK_DIALOG);
    }
    return li;
}

/* Was the paragraph before line li blank (or the title page, or none),
   boneyard lines not counting? Then a line printing nothing takes the
   blank line after it with it. */
static Boolean BlankBefore(long li)
{
    long j = li - 1;
    while (j >= 0 && (!(g.lines[j].flags & LF_FIRST) || g.lines[j].kind == PK_BONE))
        j--;
    return j < 0 || g.lines[j].kind == PK_EMPTY || g.lines[j].kind == PK_TITLE ||
           g.lines[j].kind == PK_BOOK;
}

/* The next paragraph's first line from li, or g.nLines */
static long NextPara(long li)
{
    while (li < g.nLines && !(g.lines[li].flags & LF_FIRST))
        li++;
    return li;
}

/* Sets a speech (or two side by side) whose first line is li; returns the
   line after it */
static long SetSpeech(long li, Str255 last)
{
    long cue, cueN, cue2, cue2N, after, b, i, r, rows, k;
    long contOff = -1, contN = 0, moreOff;
    unsigned char st[16];
    Str255 nm;

    Clear();
    after = Speech(li, 0, false, &cue, &cueN);
    /* a second speaker "NAME ^" after one blank line: side by side */
    b = NextPara(after);
    if (b < g.nLines && g.lines[b].kind == PK_EMPTY) {
        long c2 = NextPara(b + 1);
        if (c2 < g.nLines && g.lines[c2].kind == PK_CHAR &&
            ScriptCueDual(LineStart(c2), ParaEnd(LineStart(c2)))) {
            Clear();
            Speech(li, 0, true, &cue, &cueN);
            after = Speech(c2, 31, true, &cue2, &cue2N);
            AtRow(0);
            Place(0, false);
            NameOf(cue2, cue2N, last);
            return after;
        }
    }
    /* the same speaker again after action: "(CONT'D)", if asked */
    NameOf(cue, cueN, nm);
    if (E.contd && last[0] && EqualString(nm, last, false, true) && !HasContd(cue, cueN)) {
        long o = AddText(E.t + cue, E.ts + cue, cueN);
        AddText((const unsigned char *)" (CONT'D)", NULL, 9);
        for (i = 0; i < E.nl; i++)
            if (E.ln[i].row == 0) {
                E.ln[i].off = o;
                E.ln[i].col = CueCol(cueN + 9);
                E.ln[i].len = (short)(cueN + 9 > kCols ? kCols : cueN + 9);
            }
        cue = o;
        cueN += 9;
    }
    memcpy(last, nm, nm[0] + 1);
    rows = BlockRows();
    AtRow(0);                           /* (Speech left it at its last line) */
    if (E.pg == 0 || E.row >= kRows)
        NewPage();
    if (rows <= kRows - E.row) {
        EmitRows(0, (short)rows);
        return after;
    }
    /* over a page: (MORE), and the speaker again with (CONT'D) */
    moreOff = AddText((const unsigned char *)"(MORE)", NULL, 6);
    if (!HasContd(cue, cueN)) {         /* "EDWARD (V.O.) (CONT'D)" */
        contOff = AddText(E.t + cue, E.ts + cue, cueN);
        AddText((const unsigned char *)" (CONT'D)", NULL, 9);
        contN = cueN + 9;
    } else {
        contOff = cue;
        contN = cueN;
    }
    memset(st, 0, sizeof st);
    r = 1;
    for (;;) {
        short room = (short)(kRows - E.row);
        long left = rows - r;
        if (E.stop)
            break;
        if (1 + left <= room) {
            if (r == 1)
                EmitRows(0, 1);
            else
                Emit((short)E.row++, CueCol(contN), E.t + contOff, E.ts + contOff,
                     contN > kCols ? kCols : contN);
            EmitRows((short)r, (short)rows);
            break;
        }
        k = room - 2;                   /* the speaker's line and (MORE) */
        while (k > 0 && r + k - 1 < rows) {
            for (i = 0; i < E.nl && E.ln[i].row != r + k - 1; i++)
                ;
            if (i < E.nl && E.ln[i].kind == PK_PAREN)
                k--;                    /* not straight after a parenthetical */
            else
                break;
        }
        if (k < 2 && E.row > 0) {
            NewPage();
            continue;
        }
        if (k < 1)
            k = 1;
        if (r == 1)
            EmitRows(0, 1);
        else
            Emit((short)E.row++, CueCol(contN), E.t + contOff, E.ts + contOff,
                     contN > kCols ? kCols : contN);
        EmitRows((short)r, (short)(r + k));
        Emit((short)E.row++, 22, E.t + moreOff, st, 6);
        AtRow(r + k);
        NewPage();
        r += k;
    }
    return after;
}

/* The title page: Title, Credit, Author(s) and Source centred a third of
   the way down; Contact at the foot on the left, Draft date on the right.
   From line from: the top, or in an omnibus the line after a script's
   title, so each script has its own. */
static void TitlePage(long from)
{
    enum { tTitle, tCredit, tAuthor, tSource, tDate, tContact, tNotes, tCopy, tNone };
    long li, s, e, n, off, i, sl[64], sn[64];
    short key = tNone, slot[64], ns = 0, row, j, k, any = 0;

    Clear();
    E.raw = true;                       /* the keys, though hidden on screen */
    for (li = from; li < g.nLines && ns < 64; li++) {
        TLine *L = &g.lines[li];
        if (!(L->flags & LF_FIRST))
            continue;
        if (L->kind == PK_EMPTY && any)
            break;
        if (L->kind == PK_BOOK && li > from)
            break;                      /* the next script's */
        if (L->kind != PK_TITLE)
            continue;
        any = 1;
        s = LineStart(li);
        e = ParaEnd(s);
        off = ScFetch(s, e, PK_TITLE, &n);
        i = 0;
        if (BufAt(s) != ' ' && BufAt(s) != '\t') {      /* "Key: value" */
            static const char *const keys[] = { "title", "credit", "author", "source",
                                                "draft date", "contact", "notes",
                                                "copyright", NULL };
            for (i = 0; i < n && E.t[off + i] != ':'; i++)
                ;
            key = tNone;
            for (j = 0; keys[j]; j++) {
                short m = (short)strlen(keys[j]);
                for (k = 0; k < m && k < i && (E.t[off + k] | 0x20) == keys[j][k]; k++)
                    ;
                if (k == m && (i == m || (j == tAuthor && i == m + 1)))
                    key = j;
            }
            i++;
        }
        while (i < n && (E.t[off + i] == ' ' || E.t[off + i] == '\t'))
            i++;
        while (n > i && (E.t[off + n - 1] == ' ' || E.t[off + n - 1] == '\t'))
            n--;
        if (key != tNone && i < n) {
            slot[ns] = key;
            sl[ns] = off + i;
            sn[ns] = n - i;
            ns++;
        }
    }
    E.raw = false;
    if (!ns)
        return;
    if (!E.k->page(0)) {
        E.stop = true;
        return;
    }
    /* As in Fountain's own sample: the title, then credit and author
       together, then the source, a blank line apart, a third of the way
       down; at the foot, contact and copyright on the left, notes and the
       draft date on the right (on the same rows if they fit side by side,
       the right ones above if not) */
    row = 18;
    for (j = tTitle; j <= tSource; j++) {
        Boolean put = false;
        for (k = 0; k < ns; k++)
            if (slot[k] == j) {
                short w = (short)(sn[k] > kCols ? kCols : sn[k]);
                Emit(row++, (kCols - w) / 2, E.t + sl[k], E.ts + sl[k], w);
                put = true;
            }
        if (put && j != tCredit)
            row++;
    }
    {
        short nl = 0, nr = 0, wl = 0, wr = 0, top;
        for (k = 0; k < ns; k++) {
            short w = (short)(sn[k] > kCols ? kCols : sn[k]);
            if (slot[k] == tContact || slot[k] == tCopy) {
                nl++;
                if (w > wl)
                    wl = w;
            } else if (slot[k] == tNotes || slot[k] == tDate) {
                nr++;
                if (w > wr)
                    wr = w;
            }
        }
        row = (short)(kRows - nl);
        for (j = tContact; j <= tCopy; j += tCopy - tContact)
            for (k = 0; k < ns; k++)
                if (slot[k] == j) {
                    short w = (short)(sn[k] > kCols ? kCols : sn[k]);
                    Emit(row++, 0, E.t + sl[k], E.ts + sl[k], w);
                }
        top = (short)(nl && wl + wr + 2 > kCols ? kRows - nl - 1 - nr : kRows - nr);
        for (j = tNotes, row = top; j >= tDate; j -= tNotes - tDate)
            for (k = 0; k < ns; k++)
                if (slot[k] == j) {
                    short w = (short)(sn[k] > kCols ? kCols : sn[k]);
                    Emit(row++, kCols - w, E.t + sl[k], E.ts + sl[k], w);
                }
    }
}

/* Where each scene ends, if before the next one starts: in an omnibus, a
   script's last scene ends at the next script's title (which starts a
   page) rather than at its first scene. -1: at the next scene. */
static long *scEnd;
static long scEndCap;

/* In an omnibus: where each script's title is, and the pages before it,
   so the status line counts each script's pages from 1, as it prints */
static long *bkPos, *bkPg;
static long nBk, bkCap;

/* Sets the whole script to sink k (NULL: counts it) */
void ScriptSetPages(const ScriptSink *k)
{
    long li, s, e, n, off;
    Str255 last;
    TLine *L;

    E.k = k;
    E.stop = false;
    kRows = PaperA4() ? kA4Rows : kLetterRows;
    E.contd = gScriptContd;
    E.pg = E.row = 0;
    E.pgBase = 0;
    E.at = 0;
    if (!k)
        nBk = 0;
    E.nScene = 0;
    last[0] = 0;
    if (k && !gScriptNoTitle)
        TitlePage(0);
    E.gaveWay = false;
    for (li = 0; li < g.nLines && !E.stop;) {
        L = &g.lines[li];
        if (!(L->flags & LF_FIRST)) {
            li++;
            continue;
        }
        if (!k && ++E.poll >= 40) {     /* counting: a key or a click comes first */
            E.poll = 0;
            if (ScriptUserWaiting()) {
                E.stop = E.gaveWay = true;
                break;
            }
        }
        E.at = s = LineStart(li);
        e = ParaEnd(s);
        switch (L->kind) {
        case PK_EMPTY:
            if (E.pg > 0 && E.row > 0 && E.row < kRows)
                E.row++;                /* (none at the top of a page) */
            li++;
            continue;
        case PK_TITLE:
        case PK_SECTION:
        case PK_SYNOPSIS:
            li++;
            continue;
        case PK_BOOK:                   /* the next script, in an omnibus: */
            if (!k && E.nScene > 0 && E.nScene <= scEndCap)
                scEnd[E.nScene - 1] = E.pg > 0 ? (E.pg - 1) * kRows + E.row : 0;
            if (E.pg > 0 && E.row > 0)  /* on a page of its own, */
                E.row = kRows;
            E.pgBase = E.pg;            /* numbered from 1 */
            if (!k) {
                if (nBk >= bkCap) {
                    long c = bkCap ? bkCap * 2 : 16;
                    long *np = (long *)realloc(bkPos, c * sizeof(long));
                    long *nq = np ? (long *)realloc(bkPg, c * sizeof(long)) : NULL;
                    if (np) bkPos = np;
                    if (nq) {
                        bkPg = nq;
                        bkCap = c;
                    }
                }
                if (nBk < bkCap) {
                    bkPos[nBk] = LineStart(li);
                    bkPg[nBk++] = E.pg;
                }
            }
            if (k && !gScriptNoTitle && E.pg > 0)
                TitlePage(li + 1);      /* after its title page */
            li++;
            continue;
        case PK_BONE: {                 /* the boneyard: as if not there */
            Boolean blank = BlankBefore(li);
            while (li < g.nLines && (!(g.lines[li].flags & LF_FIRST) ||
                                     g.lines[li].kind == PK_BONE))
                li++;
            if (blank && li < g.nLines && g.lines[li].kind == PK_EMPTY)
                li = NextPara(li + 1);
            continue;
        }
        case PK_PGBRK:
            if (E.pg > 0 && E.row > 0)
                E.row = kRows;
            li++;
            continue;
        case PK_CHAR:
            li = SetSpeech(li, last);
            continue;
        }
        Clear();
        off = ScFetch(s, e, L->kind, &n);
        if (n == 0) {                   /* only a [[note]]: no trace, nor its blank line */
            Boolean blank = BlankBefore(li);
            li = NextPara(li + 1);
            if (blank && li < g.nLines && g.lines[li].kind == PK_EMPTY)
                li = NextPara(li + 1);
            continue;
        }
        switch (L->kind) {
        case PK_SCENE:
            last[0] = 0;                /* a new scene: no one has spoken */
            Wrap(off, n, kCols, 0, 0, 0, 0, PK_SCENE);
            if (E.pg == 0 || E.row + BlockRows() + 2 > kRows)
                NewPage();
            if (!k) {                   /* counting: where the scene starts */
                long cap = g.sceneRowCap;
                if (E.nScene >= cap) {
                    long *np;
                    cap = cap ? cap * 2 : 64;
                    np = (long *)realloc(g.sceneRow, cap * sizeof(long));
                    if (np) {
                        g.sceneRow = np;
                        g.sceneRowCap = cap;
                    }
                }
                if (scEndCap < g.sceneRowCap) {
                    long *ne = (long *)realloc(scEnd, g.sceneRowCap * sizeof(long));
                    if (ne) {
                        scEnd = ne;
                        scEndCap = g.sceneRowCap;
                    }
                }
                if (E.nScene < scEndCap)
                    scEnd[E.nScene] = -1;
                if (E.nScene < g.sceneRowCap)
                    g.sceneRow[E.nScene++] = (E.pg - 1) * kRows + E.row;
            }
            EmitRows(0, BlockRows());
            break;
        case PK_TRANS:
            Wrap(off, n, kCols, 0, 0, 2, 0, PK_TRANS);
            Place(0, false);
            break;
        case PK_CENTER:
            Wrap(off, n, kCols, 0, 0, 1, 0, PK_CENTER);
            Place(0, false);
            break;
        case PK_PAREN:
        case PK_DIALOG:                 /* (with no speaker) */
            Wrap(off, n, 35, 10, 10, 0, 0, L->kind);
            Place(0, false);
            break;
        default:
            Wrap(off, n, kCols, 0, 0, 0, 0, PK_ACTION);
            Place(2, true);
            break;
        }
        li = NextPara(li + 1);
    }
    if (!k && !E.gaveWay) {
        g.scriptLines = E.pg > 0 ? (E.pg - 1) * kRows + E.row : 0;
        g.scriptPages = E.pg;
        g.scriptA4 = kRows == kA4Rows;
        g.nSceneRow = E.nScene;
        g.nPagePos = E.pg < g.pagePosCap ? E.pg : g.pagePosCap;
    }
    Clear();
}

/* Counts the pages, and each scene's eighths; false if it gave way to
   the keyboard or the mouse (to be counted at the next pause) */
static Boolean Measure(void)
{
    long c, n;
    RebuildChapters();
    ScriptSetPages(NULL);
    if (E.gaveWay)
        return false;
    for (c = 0; c < g.nChaps && c < g.nSceneRow; c++) {
        if (c < scEndCap && scEnd[c] >= 0)
            n = scEnd[c] - g.sceneRow[c];
        else
            n = (c + 1 < g.nSceneRow ? g.sceneRow[c + 1] : g.scriptLines) - g.sceneRow[c];
        g.chaps[c].eighths = (short)((n * 8 + kRows / 2) / kRows);
        if (g.chaps[c].eighths < 1)
            g.chaps[c].eighths = 1;
    }
    return true;
}

/* Once typing pauses: counted again if the script has changed */
void ScriptIdle(void)
{
    if (!g.script || (g.scriptVer == g.editCount && g.scriptA4 == PaperA4()) || g.nPend > 0 ||
        TickCount() - g.lastEditTick < 45)
        return;
    if (!Measure())
        return;
    g.scriptVer = g.editCount;
    g.statusCache[0] = 0;
    DrawStatus(false);
    SideDraw(true);
}

/* Pages in all (0 until counted), and the page pos is on */
long ScriptPages(void)
{
    return g.scriptVer < 0 ? 0 : g.scriptPages;
}

static long PageAt(long pos)
{
    long lo = 0, hi = g.nPagePos - 1, mid;
    if (g.scriptVer < 0 || g.nPagePos == 0)
        return 0;
    while (lo < hi) {
        mid = (lo + hi + 1) / 2;
        if (g.pagePos[mid] <= pos)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo + 1;
}

/* The page pos is on, and (*of) the pages in all; in an omnibus, of the
   script pos is in, as each script's pages are numbered */
long ScriptPageAt(long pos, long *of)
{
    long p = PageAt(pos), b = -1, i;
    *of = ScriptPages();
    if (!g.omni || p == 0)
        return p;
    for (i = 0; i < nBk && bkPos[i] <= pos; i++)
        b = i;
    if (b < 0)
        return p;
    *of = (b + 1 < nBk ? bkPg[b + 1] : g.scriptPages) - bkPg[b];
    p -= bkPg[b];
    return p < 1 ? 1 : p;
}

/* The running time, a page a minute: "1 hr 52 min" */
void ScriptTime(Str255 t)
{
    /* a US letter page a minute, whatever the paper: A4's longer pages
       don't make the film shorter */
    short rows = kLetterRows;
    long min = (g.scriptLines + rows / 2) / rows;
    if (min == 0 && g.scriptLines > 0)
        min = 1;                        /* half a page: not "0 min" */
    Str255 n;
    t[0] = 0;
    if (min >= 60) {
        NumToString(min / 60, n);
        memcpy(t + 1, n + 1, n[0]);
        t[0] = n[0];
        memcpy(t + 1 + t[0], " hr ", 4);
        t[0] += 4;
        min %= 60;
    }
    NumToString(min, n);
    memcpy(t + 1 + t[0], n + 1, n[0]);
    t[0] += n[0];
    memcpy(t + 1 + t[0], " min", 4);
    t[0] += 4;
}

/* A scene's length: "3/8", "1 2/8", "2" ("" until counted) */
void ScriptEighths(long c, Str255 t)
{
    short e = g.chaps[c].eighths;
    Str255 n;
    t[0] = 0;
    if (g.scriptVer < 0 || e <= 0)
        return;
    if (e >= 8) {
        NumToString(e / 8, n);
        memcpy(t + 1, n + 1, n[0]);
        t[0] = n[0];
        if (e % 8)
            t[++t[0]] = ' ';
    }
    if (e % 8) {
        t[++t[0]] = (unsigned char)('0' + e % 8);
        t[++t[0]] = '/';
        t[++t[0]] = '8';
    }
}

/* A speaker's name from their line [s, e): without "@", " ^" or an
   extension like "(V.O.)" */
static void CueName(long s, long e, Str255 t)
{
    long i;
    while (s < e && BufAt(s) == ' ')
        s++;
    if (s < e && BufAt(s) == '@')
        s++;
    for (i = s; i < e && BufAt(i) != '(' && BufAt(i) != '^'; i++)
        ;
    while (i > s && BufAt(i - 1) == ' ')
        i--;
    t[0] = 0;
    for (; s < i && t[0] < 60; s++)
        t[++t[0]] = BufAt(s);
}

static unsigned char GhUp(unsigned char c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* A speaker's name being typed at pos (the end of the first line of a
   block, two letters or more, in capitals or after "@"): the rest of the
   name of whoever speaks most often in the script whose name starts so,
   into rest. False if none, or if what's typed is a name already. */
Boolean ScriptGhost(long pos, Str255 rest)
{
    enum { kMax = 24 };
    struct { Str63 nm; short n; } cand[kMax];
    short nc = 0, best = -1, i, j;
    long ps, t, li, me, s, k, len;
    unsigned char typed[64], first;
    Boolean at = false, exact = false;

    if (!g.script || pos != ParaEnd(pos))
        return false;
    ps = ParaStart(pos);
    if (ScriptBlockStart(ps) != ps)
        return false;                   /* not where a speaker goes */
    for (t = ps; t < pos && BufAt(t) == ' '; t++)
        ;
    if (t < pos && BufAt(t) == '@') {
        at = true;
        t++;
    }
    len = pos - t;
    if (len < 2 || len > 40)
        return false;
    for (k = 0; k < len; k++) {
        unsigned char c = BufAt(t + k);
        if (c == '(' || c == '^' || (!at && c >= 'a' && c <= 'z'))
            return false;               /* an extension, or not a name */
        typed[k] = GhUp(c);
    }
    first = typed[0];
    if (!((first >= 'A' && first <= 'Z') || first >= 0x80))
        return false;
    me = LineOfPos(pos);
    for (li = 0; li < g.nLines; li++) {
        TLine *L = &g.lines[li];
        Str255 nm;
        if (L->kind != PK_CHAR || !(L->flags & LF_FIRST) || li == me)
            continue;
        s = LineStart(li);
        for (k = s; BufAt(k) == ' ' || BufAt(k) == '@'; k++)
            ;
        if (GhUp(BufAt(k)) != first)
            continue;                   /* (quick: most don't start so) */
        CueName(s, ParaEnd(s), nm);
        if (nm[0] < len || nm[0] > 63)
            continue;
        for (k = 0; k < len && GhUp(nm[k + 1]) == typed[k]; k++)
            ;
        if (k < len)
            continue;
        if (nm[0] == len) {
            exact = true;
            break;
        }
        if (!at)
            for (k = 1; k <= nm[0] && !(nm[k] >= 'a' && nm[k] <= 'z'); k++)
                ;
        if (!at && k <= nm[0])
            continue;                   /* needs "@" to be typed */
        for (i = 0; i < nc && !EqualString(cand[i].nm, nm, false, true); i++)
            ;
        if (i == nc) {
            if (nc == kMax)
                continue;
            memcpy(cand[i].nm, nm, nm[0] + 1);
            cand[i].n = 0;
            nc++;
        }
        cand[i].n++;
    }
    if (exact)
        return false;
    for (i = 0; i < nc; i++)
        if (best < 0 || cand[i].n > cand[best].n)
            best = i;
    if (best < 0)
        return false;
    rest[0] = 0;
    for (j = (short)len + 1; j <= cand[best].nm[0]; j++)
        rest[++rest[0]] = at ? cand[best].nm[j] : GhUp(cand[best].nm[j]);
    return rest[0] > 0;
}

/* The speaker who answers, for an empty line at pos just after a speech:
   whoever spoke before the last speaker. False if none. */
Boolean ScriptNextSpeaker(long pos, Str255 name)
{
    long li = LineOfPos(pos), i, s;
    Str255 last, nm;
    short seen = 0;

    last[0] = 0;
    for (i = li - 1; i >= 0 && g.lines[i].kind == PK_EMPTY; i--)
        ;
    if (i < 0 || (g.lines[i].kind != PK_DIALOG && g.lines[i].kind != PK_PAREN))
        return false;                   /* not after a speech */
    for (; i >= 0 && li - i < 400; i--) {
        TLine *L = &g.lines[i];
        if (L->kind == PK_SCENE)
            break;                      /* only this scene's speakers */
        if (L->kind != PK_CHAR || !(L->flags & LF_FIRST))
            continue;
        s = LineStart(i);
        CueName(s, ParaEnd(s), nm);
        if (nm[0] == 0)
            continue;
        if (!seen++) {
            memcpy(last, nm, nm[0] + 1);
        } else if (!EqualString(nm, last, false, true)) {
            memcpy(name, nm, nm[0] + 1);
            return true;
        }
    }
    return false;
}



/* Spaces over a file's boneyard (slash-star to star-slash, or to the end
   if not closed), its line breaks kept: for counting its scenes */
void BlankBoneyard(unsigned char *t, long len)
{
    long k, open = -1;
    for (k = 0; k + 1 < len || (open >= 0 && k < len); k++) {
        if (open < 0) {
            if (t[k] == '/' && t[k + 1] == '*') {
                long j = k + 2;         /* never closed: not boneyard (bone.c) */
                while (j + 1 < len && !(t[j] == '*' && t[j + 1] == '/'))
                    j++;
                if (j + 1 >= len)
                    return;
                open = k;
                t[k] = ' ';
                t[++k] = ' ';
            }
        } else {
            if (t[k] == '*' && k + 1 < len && t[k + 1] == '/') {
                t[k] = t[k + 1] = ' ';
                k++;
                open = -1;
            } else if (t[k] != CR && t[k] != '\n')
                t[k] = ' ';
        }
    }
}

/* Whether the line at i of the text p (le: its end; lines end in CR or
   LF) is a scene heading, as the page reads one (markdown.c): after a
   blank line (or first), INT., EXT., EST., I/E and the like, or forced
   with "." (not "..."). For text not in the buffer: History's old copies,
   a script's scenes on the Library's Get Info. */
Boolean SceneLine(const unsigned char *p, long i, long le)
{
    static const char *const heads[] = { "INT./EXT", "INT/EXT", "INT", "EXT", "EST", "I/E", NULL };
    short h, k;
    unsigned char c;

    if (i > 0) {
        long j = i - 1;                 /* the line before: empty? */
        if (p[j] == 10 && j > 0 && p[j - 1] == CR)
            j--;
        if (j > 0 && p[j - 1] != CR && p[j - 1] != 10)
            return false;
    }
    if (le - i >= 2 && p[i] == '.' && p[i + 1] != '.')
        return true;
    for (h = 0; heads[h]; h++) {
        for (k = 0; heads[h][k] && i + k < le; k++) {
            c = p[i + k];
            if (c >= 'a' && c <= 'z')
                c -= 32;
            if (c != (unsigned char)heads[h][k])
                break;
        }
        if (!heads[h][k] && i + k < le && (p[i + k] == '.' || p[i + k] == ' '))
            return true;
    }
    return false;
}
