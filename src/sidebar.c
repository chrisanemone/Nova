/*
 * sidebar.c - the list down the left of the window: chapters or
 * placeholders, chosen by the two tabs at its top (or the Book menu).
 *
 * Chapters: one row per chapter heading, the one holding the caret
 * highlighted, a dot on those with placeholders in them. Clicking a row
 * goes to that chapter; dragging a row up or down moves the chapter, text
 * and all (one edit, so Undo puts it back; a book folder renumbers its
 * chapter files at the next save).
 *
 * Placeholders: one row per [[note]], in book order, after its chapter's
 * number; in an omnibus under each book's title, which hides them too. Clicking one selects it, as Next Placeholder does. The list is
 * found again when typing pauses (a quick memchr through the book).
 *
 * Book > Chapter List (Command-L) and Placeholder List (Command-K) show
 * one or the other, or hide the sidebar, for every book.
 */
#include "nova.h"

#define kRowH   16
#define kTopPad 2
#define kHeadH  18      /* the tabs */

static ControlActionUPP sideUPP;

short SideWidth(void)
{
    if (!g.showSide || !g.win)
        return 0;
    return g.win->portRect.right - g.win->portRect.left > 640 ? 170 : 124;
}

/* the rows, below the tabs and left of the list's scroll bar */
static void ListRect(Rect *r)
{
    *r = g.sideRect;
    r->top += kHeadH;
    r->right -= 16;
}

static void HeadRect(Rect *r)
{
    *r = g.sideRect;
    r->bottom = r->top + kHeadH;
}

/* ---- in an omnibus, each book's title is a row too, its chapters under it ---- */

static Boolean Books(void)
{
    return g.omni && g.nBooks > 0;
}

/* A book's chapters can be hidden in the list (its arrow): up to 64. */
static Boolean Shut(short b)
{
    return b < 64 && (g.bookShut[b >> 5] & (1UL << (b & 31)));
}

static long BookEndChap(short b)
{
    return b + 1 < g.nBooks ? g.bookFirst[b + 1] : g.nChaps;
}

static long BookRows(short b)
{
    return 1 + (Shut(b) ? 0 : BookEndChap(b) - g.bookFirst[b]);
}

/* Row row: chapter (returned), or book *book's title (-1 returned). Past
   the end: g.nChaps. */
static long RowChapter(long row, short *book)
{
    short b;
    *book = -1;
    if (!Books() || row < g.bookFirst[0])
        return row;
    row -= g.bookFirst[0];
    for (b = 0; b < g.nBooks; b++) {
        long n;
        if (row == 0) {
            *book = b;
            return -1;
        }
        row--;
        n = Shut(b) ? 0 : BookEndChap(b) - g.bookFirst[b];
        if (row < n)
            return g.bookFirst[b] + row;
        row -= n;
    }
    return g.nChaps;
}

/* Chapter c's row; in a hidden book, its title's. */
static long ChapterRow(long c)
{
    short b;
    long r;
    if (!Books() || c < g.bookFirst[0])
        return c;
    r = g.bookFirst[0];
    for (b = 0; b < g.nBooks; b++) {
        if (c < BookEndChap(b) || b == g.nBooks - 1)
            return Shut(b) ? r : r + 1 + (c - g.bookFirst[b]);
        r += BookRows(b);
    }
    return r;
}

/* The book holding chapter c (or line li if c < 0), or -1. */
static short BookOfLine(long li)
{
    short b, k = -1;
    for (b = 0; b < g.nBooks; b++)
        if (g.bookLines[b] <= li)
            k = b;
    return k;
}

/* ---- placeholders in an omnibus: under their book's title (an arrow
   hides them, as on the Chapters tab); any before the first book first */

static short NoteBook(long n)
{
    return BookOfLine(LineOfPos(g.noteList[n].pos));
}

/* Row `row`'s placeholder, or -1 with *bk its book's title row */
static long NoteRowAt(long row, short *bk)
{
    long n, r = 0;
    short b, last = -1;
    *bk = -1;
    for (n = 0; n < g.nNoteList; n++) {
        b = NoteBook(n);
        if (b != last && b >= 0) {          /* a new book: its title */
            last = b;
            if (r++ == row) {
                *bk = b;
                return -1;
            }
        }
        if (b >= 0 && Shut(b))
            continue;
        if (r++ == row)
            return n;
    }
    return -1;
}

static long NoteRows(void)
{
    long n, r = 0;
    short b, last = -1;
    for (n = 0; n < g.nNoteList; n++) {
        b = NoteBook(n);
        if (b != last && b >= 0) {
            last = b;
            r++;
        }
        if (b < 0 || !Shut(b))
            r++;
    }
    return r;
}

/* the row showing placeholder `note` (its book's title if that's shut) */
static long NoteRowOf(long note)
{
    long n, r = 0;
    short b, last = -1;
    if (note < 0)
        return -1;
    for (n = 0; n < g.nNoteList; n++) {
        b = NoteBook(n);
        if (b != last && b >= 0) {
            last = b;
            r++;
        }
        if (n == note)
            return b >= 0 && Shut(b) ? r - 1 : r;
        if (b < 0 || !Shut(b))
            r++;
    }
    return -1;
}

static long Count(void)
{
    long n;
    short b;
    if (g.sideNotes)
        return Books() ? NoteRows() : g.nNoteList;
    if (!Books())
        return g.nChaps;
    n = g.bookFirst[0];
    for (b = 0; b < g.nBooks; b++)
        n += BookRows(b);
    return n;
}

/* Is the Option key down? (key code 0x3A in the key map) */
static Boolean OptionDown(void)
{
    KeyMap k;
    GetKeys(k);
    return (((unsigned char *)k)[0x3A >> 3] >> (0x3A & 7)) & 1;
}

/* A book's arrow: pointing right when its chapters are hidden, down when
   they show. */
static void DrawArrow(short x, short y, Boolean shut)
{
    short k;
    for (k = 0; k < 4; k++)
        if (shut) {
            MoveTo(x + k, y + k);
            LineTo(x + k, y + 6 - k);
        } else {
            MoveTo(x + k, y + 1 + k);
            LineTo(x + 6 - k, y + 1 + k);
        }
}

/* The row of the caret's chapter, or of its book's title when it is in
   the title or before the book's first chapter. */
static long CurrentRow(void)
{
    long c = CurrentChapter();
    if (Books()) {
        short b = BookOfLine(LineOfPos(g.selStart));
        if (b >= 0 && (c < g.bookFirst[b] || Shut(b))) {
            long r = g.bookFirst[0];
            short k;
            for (k = 0; k < b; k++)
                r += BookRows(k);
            return r;
        }
    }
    return c < 0 ? -1 : ChapterRow(c);
}

static long Rows(void)
{
    Rect r;
    ListRect(&r);
    return (r.bottom - r.top - kTopPad) / kRowH;
}

static long MaxSideTop(void)
{
    long m = Count() - Rows();
    return m > 0 ? m : 0;
}

void SideSetup(void)
{
    short w = SideWidth();
    Rect sb;

    if (w == 0) {
        SetRect(&g.sideRect, 0, 0, 0, 0);
        if (g.sideBar)
            HideControl(g.sideBar);
        return;
    }
    g.sideRect = g.win->portRect;
    g.sideRect.right = g.sideRect.left + w;
    g.sideRect.bottom = g.statusRect.top;
    /* its right edge is the line between the list and the text */
    SetRect(&sb, g.sideRect.right - 16, g.sideRect.top + kHeadH - 1,
            g.sideRect.right, g.sideRect.bottom + 1);
    if (g.sideBar) {
        MoveControl(g.sideBar, sb.left, sb.top);
        SizeControl(g.sideBar, sb.right - sb.left, sb.bottom - sb.top);
        ShowControl(g.sideBar);
    } else {
        g.sideBar = NewControl(g.win, &sb, "\p", true, 0, 0, 0, BarProc(), 0);
        if (g.sideBar && !g.active)
            HiliteControl(g.sideBar, 255);
    }
    g.sideVersion = -1;
}

/* The ink and the page swapped, for the current row and tab: amber on
   black becomes black on amber (InvertRect would give blue on white). On
   a white page it is the same as inverting. */
static void SwapColours(void)
{
    if ((((CGrafPtr)g.win)->portVersion & 0xC000) == 0xC000) {
        RGBColor f, b;
        GetForeColor(&f);
        GetBackColor(&b);
        RGBForeColor(&b);
        RGBBackColor(&f);
    } else {
        long f = g.win->fgColor, b = g.win->bkColor;
        ForeColor(b);
        BackColor(f);
    }
}

/* "3. The Harbour", or the title alone for Prologue and Epilogue */
void ChapterLabel(long i, Str255 t)
{
    long s, e, k;
    ParaInfo *pi;
    Str255 num;
    Boolean any = false;

    t[0] = 0;
    LineParaRange(g.chaps[i].line, &s, &e);
    pi = GetPara(s, e);
    if (g.chaps[i].number > 0) {
        NumToString(g.chaps[i].number, num);
        memcpy(t + 1, num + 1, num[0]);
        t[0] = num[0];
        t[++t[0]] = '.';
        t[++t[0]] = ' ';
    }
    for (k = pi->prefix; k < e - s && t[0] < 120; k++) {
        short f;
        for (f = 0; f < pi->nFoot; f++)
            if (k >= pi->footA[f] && k <= pi->footB[f])
                break;
        if (f < pi->nFoot)
            continue;                   /* a footnote: not in the name */
        if (pi->st[k] & (ST_MARK | ST_HIDE))
            continue;
        if (pi->ch[k] != ' ' || any)
            t[++t[0]] = pi->ch[k];
        any = true;
    }
    if (!any) {
        if (g.chaps[i].number > 0) {
            PStrFromC(t, g.script ? "Scene " : "Chapter ");
            memcpy(t + 1 + t[0], num + 1, num[0]);
            t[0] += num[0];
        } else {
            PStrFromC(t, "Untitled");
        }
    }
}

long CurrentChapter(void)
{
    return g.nChaps ? ChapterOfLine(LineOfPos(g.selStart)) : -1;
}

/* ---------------------------------------------------------------- notes */

void SideForget(void)
{
    if (g.noteList)
        free(g.noteList);
    g.noteList = NULL;
    g.nNoteList = g.noteListCap = 0;
}

/* Finds every [[note]] in the book again. */
static void FindNotes(void)
{
    long len = BufLen(), p = 0, i, s, e, n = 0, a, b;
    unsigned long sum = 0;
    short k;
    ParaInfo *pi;
    NoteRec r;
    Boolean same;

    RebuildChapters();
    same = true;
    while ((i = FindNoteOpen(p, len)) >= 0) {
        s = ParaStart(i);
        e = ParaEnd(i);
        pi = GetParaNotes(s, e);
        for (k = 0; k < pi->nNotes; k++) {
            if (pi->noteCut[k] & 1)
                continue;               /* (listed from the line it begins on) */
            r.pos = s + pi->noteA[k] - 2;
            r.len = NoteEnd(pi, k) - r.pos;
            r.chap = ChapterOfLine(LineOfPos(r.pos));
            for (a = r.pos + 2, b = r.pos + r.len - 2; a < b; a++)
                sum = (sum << 1 | sum >> 31) + BufAt(a);
            if (n >= g.noteListCap) {
                long cap = g.noteListCap ? g.noteListCap * 2 : 32;
                NoteRec *nl = (NoteRec *)realloc(g.noteList, cap * sizeof(NoteRec));
                if (!nl)
                    goto done;
                g.noteList = nl;
                g.noteListCap = cap;
            }
            if (n >= g.nNoteList || memcmp(&g.noteList[n], &r, sizeof(r)) != 0)
                same = false;
            g.noteList[n++] = r;
        }
        p = e + 1;
    }
done:
    if (n != g.nNoteList || sum != g.noteListSum)
        same = false;
    g.nNoteList = n;
    g.noteListSum = sum;
    g.noteListEdit = g.editCount + 1;
    if (!same)
        g.noteListVersion++;
}

static Boolean NotesStale(void)
{
    return g.noteListEdit != g.editCount + 1;
}

/* the note holding the caret, or -1 */
static long CurrentNote(void)
{
    long lo = 0, hi = g.nNoteList - 1, mid;
    while (lo <= hi) {
        mid = (lo + hi) / 2;
        if (g.noteList[mid].pos + g.noteList[mid].len < g.selStart)
            lo = mid + 1;
        else if (g.noteList[mid].pos > g.selStart)
            hi = mid - 1;
        else
            return mid;
    }
    return -1;
}

/* "2. check the tide tables" */
static void NoteLabel(long i, Str255 t)
{
    NoteRec *r = &g.noteList[i];
    long c = r->chap, n = r->len - 4;
    Str255 head;
    short q;

    t[0] = 0;
    if (c >= 0 && c < g.nChaps) {
        if (g.chaps[c].number > 0) {
            NumToString(g.chaps[c].number, t);
            t[++t[0]] = '.';
        } else {
            ChapterLabel(c, head);
            if (head[0] > 20)
                head[0] = 20;
            memcpy(t + 1, head + 1, head[0]);
            t[0] = head[0];
            t[++t[0]] = ':';
        }
        t[++t[0]] = ' ';
    }
    if (n <= 0) {
        memcpy(t + 1 + t[0], "(empty)", 7);
        t[0] += 7;
        return;
    }
    if (n > 200 - t[0])
        n = 200 - t[0];
    BufCopy(r->pos + 2, n, t + 1 + t[0]);
    for (q = 1 + t[0]; q <= t[0] + n; q++)
        if (t[q] == CR)
            t[q] = ' ';                 /* a note over lines: on one */
    t[0] += (unsigned char)n;
}

static Boolean ChapterHasNote(long c)
{
    long i;
    for (i = 0; i < g.nNoteList; i++)
        if (g.noteList[i].chap == c)
            return true;
    return false;
}

/* ---------------------------------------------------------------- drawing */

static void DrawHead(void)
{
    Rect hr, r;
    short w1, w2, mid;

    HeadRect(&hr);
    ClipRect(&hr);
    EraseRect(&hr);
    TextFont(kFontIDGeneva);
    TextSize(10);
    TextFace(0);
    w1 = StringWidth(g.script ? "\pScenes" : "\pChapters");
    w2 = StringWidth("\pPlaceholders");
    mid = hr.left + (short)((long)(hr.right - hr.left) * (w1 + 8) / (w1 + w2 + 16));
    SetRect(&r, g.sideNotes ? mid : hr.left, hr.top,
            g.sideNotes ? hr.right - 1 : mid, hr.bottom - 1);
    if (!g.sideNotes) {                     /* the chosen tab: swapped */
        SwapColours();
        EraseRect(&r);
    }
    MoveTo(hr.left + (mid - hr.left - w1) / 2, hr.top + 12);
    DrawString(g.script ? "\pScenes" : "\pChapters");
    if (!g.sideNotes)
        SwapColours();
    if (g.sideNotes) {
        SwapColours();
        EraseRect(&r);
    }
    MoveTo(mid + (hr.right - mid - w2) / 2, hr.top + 12);
    DrawString("\pPlaceholders");
    if (g.sideNotes)
        SwapColours();
    MoveTo(hr.left, hr.bottom - 1);
    LineTo(hr.right - 1, hr.bottom - 1);
    MoveTo(mid, hr.top);
    LineTo(mid, hr.bottom - 1);
    MoveTo(hr.right - 1, hr.top);
    LineTo(hr.right - 1, hr.bottom - 1);
}

void SideDraw(Boolean force)
{
    Rect lr, r;
    long i, cur, rows, max, count;
    short y, room, indent;
    Str255 t;

    if (!g.win || !g.showSide || !g.sideBar)
        return;
    RebuildChapters();
    if (g.noteListEdit == 0)
        FindNotes();                        /* just opened */
    cur = g.sideNotes ? (Books() ? NoteRowOf(CurrentNote()) : CurrentNote()) : CurrentRow();
    if (!force && g.sideVersion == g.chapMenuVersion && g.sideNoteVer == g.noteListVersion &&
        g.sideCur == cur)
        return;
    count = Count();

    rows = Rows();
    if (cur != g.sideCur && cur >= 0) {         /* keep it in sight */
        if (cur < g.sideTop)
            g.sideTop = cur;
        else if (cur >= g.sideTop + rows)
            g.sideTop = cur - rows + 1;
    }
    g.sideVersion = g.chapMenuVersion;
    g.sideNoteVer = g.noteListVersion;
    g.sideCur = cur;
    max = MaxSideTop();
    if (g.sideTop > max)
        g.sideTop = max;
    if (g.sideTop < 0)
        g.sideTop = 0;
    if (GetControlMaximum(g.sideBar) != max)
        SetControlMaximum(g.sideBar, (short)max);
    if (GetControlValue(g.sideBar) != g.sideTop)
        SetControlValue(g.sideBar, (short)g.sideTop);

    ViewPageColors();                       /* the page's colours, as NEO */
    DrawHead();
    ListRect(&lr);
    ClipRect(&lr);
    EraseRect(&lr);
    TextFont(kFontIDGeneva);
    TextSize(10);
    TextFace(0);
    y = lr.top + kTopPad;
    if (count == 0) {
        MoveTo(lr.left + 6, y + 11);
        DrawString(g.sideNotes ? "\pNo placeholders" : g.script ? "\pNo scenes yet" :
                   "\pNo chapters yet");
    }
    for (i = g.sideTop; i < count && y + kRowH <= lr.bottom; i++, y += kRowH) {
        room = lr.right - lr.left - 10;
        if (i == cur) {                     /* the current one: swapped */
            SwapColours();
            SetRect(&r, lr.left, y, lr.right, y + kRowH);
            EraseRect(&r);
        }
        indent = 0;
        if (g.sideNotes && !Books())
            NoteLabel(i, t);
        else {
            short bk;
            long c = g.sideNotes ? NoteRowAt(i, &bk) : RowChapter(i, &bk);
            if (bk >= 0) {                  /* a book's title, in bold */
                long s, e, k;
                ParaInfo *pi;
                LineParaRange(g.bookLines[bk], &s, &e);
                pi = GetPara(s, e);
                t[0] = 0;
                for (k = pi->prefix; k < e - s && t[0] < 120; k++)
                    t[++t[0]] = pi->ch[k];
                TextFace(bold);
                DrawArrow(lr.left + 4, y + 5, Shut(bk));
                indent = 9;
            } else if (g.sideNotes) {
                NoteLabel(c, t);
                if (NoteBook(c) >= 0)
                    indent = 13;
            } else {
                short right = lr.right - 4;
                ChapterLabel(c, t);
                if (g.script) {         /* a scene's length, at the right */
                    Str255 e8;
                    short w;
                    ScriptEighths(c, e8);
                    if (e8[0]) {
                        w = StringWidth(e8);
                        MoveTo(right - w, y + 12);
                        DrawString(e8);
                        room -= w + 6;
                        right -= w + 4; /* the dot goes before it */
                    }
                }
                if (ChapterHasNote(c)) {
                    SetRect(&r, right - 6, y + 5, right, y + 11);
                    PaintOval(&r);
                    room -= 10;
                }
                if (Books())
                    indent = 13;
            }
        }
        TruncString(room - indent, t, truncEnd);
        MoveTo(lr.left + 6 + indent, y + 12);
        DrawString(t);
        TextFace(0);
        if (i == cur)
            SwapColours();
    }
    ClipRect(&g.win->portRect);
    ViewPlainColors();
    SetRunStyle(SC_BODY, 0);
}

void SideIdle(void)
{
    /* the placeholders: found again once typing pauses */
    if (g.showSide && NotesStale() && TickCount() - g.lastEditTick > 40)
        FindNotes();
    SideDraw(false);
}

/* Shows chapters or placeholders, in every book's sidebar. */
void SideShow(Boolean notes)
{
    short i, front = BookCurrent();
    g.sideNotes = notes;
    for (i = 0; i < BookCount(); i++) {
        BookUse(i);
        g.sideTop = 0;
        g.sideCur = -2;                 /* keep the current row in sight */
        SideDraw(true);
    }
    if (front >= 0)
        BookUse(front);
    SavePrefs();
}

/* ---------------------------------------------------------------- scrolling */

static void SideScrollTo(long top)
{
    long max = MaxSideTop();
    if (top > max)
        top = max;
    if (top < 0)
        top = 0;
    if (top == g.sideTop)
        return;
    g.sideTop = top;
    SideDraw(true);
}

static pascal void SideAction(ControlHandle c, short part)
{
    long rows = Rows(), d;
    (void)c;
    switch (part) {
    case kControlUpButtonPart:   d = -1; break;
    case kControlDownButtonPart: d = 1; break;
    case kControlPageUpPart:     d = -(rows > 1 ? rows - 1 : 1); break;
    case kControlPageDownPart:   d = rows > 1 ? rows - 1 : 1; break;
    default: return;
    }
    SideScrollTo(g.sideTop + d);
}

void SideScrollClick(Point pt, short part)
{
    if (!sideUPP)
        sideUPP = NewControlActionUPP(SideAction);
    if (part == kControlIndicatorPart) {
        TrackControl(g.sideBar, pt, NULL);
        g.sideTop = -1;                 /* force the redraw */
        SideScrollTo(GetControlValue(g.sideBar));
    } else {
        TrackControl(g.sideBar, pt, sideUPP);
    }
}

/* ---------------------------------------------------------------- clicking */

static void XorBar(const Rect *lr, short y)
{
    PenMode(patXor);
    PenSize(1, 2);
    MoveTo(lr->left + 2, y - 1);
    LineTo(lr->right - 4, y - 1);
    PenNormal();
}

void SideClick(Point pt)
{
    Rect lr, hr;
    long row, target = -1, b, rows;
    Point p;
    Boolean drag = false;
    short y, barY = -1;

    HeadRect(&hr);
    if (PtInRect(pt, &hr)) {
        short w1, w2, mid;
        TextFont(kFontIDGeneva);
        TextSize(10);
        w1 = StringWidth(g.script ? "\pScenes" : "\pChapters");
        w2 = StringWidth("\pPlaceholders");
        SetRunStyle(SC_BODY, 0);
        mid = hr.left + (short)((long)(hr.right - hr.left) * (w1 + 8) / (w1 + w2 + 16));
        if ((pt.h >= mid) != g.sideNotes)
            SideShow(pt.h >= mid);
        return;
    }
    ListRect(&lr);
    if (!PtInRect(pt, &lr))
        return;
    if (g.sideNotes)
        CardsCommit();
    RebuildChapters();
    if (g.sideNotes) {
        row = g.sideTop + (pt.v - lr.top - kTopPad) / kRowH;
        if (NotesStale()) {
            FindNotes();
            SideDraw(true);
        }
        if (pt.v < lr.top + kTopPad || row < 0 || row >= Count())
            return;
        if (Books()) {
            short bk;
            row = NoteRowAt(row, &bk);
            if (bk >= 0) {
                if (pt.h < lr.left + 14 && bk < 64) {   /* its arrow */
                    g.bookShut[bk >> 5] ^= 1UL << (bk & 31);
                    if (OptionDown()) {
                        Boolean shut = Shut(bk);
                        g.bookShut[0] = g.bookShut[1] = shut ? 0xFFFFFFFFUL : 0;
                    }
                    g.sideCur = -2;
                    SideDraw(true);
                } else {
                    CloseTyping();
                    OmniShowBook(bk);
                }
                return;
            }
            if (row < 0)
                return;
        }
        CardsLeave();               /* a placeholder is found on the page */
        CloseTyping();
        SetSel(g.noteList[row].pos, g.noteList[row].pos + g.noteList[row].len);
        g.anchor = g.noteList[row].pos;
        EnsureVisible(g.noteList[row].pos);
        DrawStatus(false);
        return;
    }
    row = g.sideTop + (pt.v - lr.top - kTopPad) / kRowH;
    if (pt.v < lr.top + kTopPad || row < 0 || row >= Count())
        return;
    {
        short bk;
        long c = RowChapter(row, &bk);
        if (bk >= 0 && pt.h < lr.left + 14 && bk < 64) {
            /* its arrow: hide or show its chapters; with Option, every
               book's, as this one goes */
            g.bookShut[bk >> 5] ^= 1UL << (bk & 31);
            if (OptionDown()) {
                Boolean shut = Shut(bk);
                g.bookShut[0] = g.bookShut[1] = shut ? 0xFFFFFFFFUL : 0;
            }
            g.sideCur = -2;
            SideDraw(true);
            return;
        }
        if (bk >= 0) {                  /* a book's title: to its start */
            CloseTyping();
            OmniShowBook(bk);
            return;
        }
        row = c;                        /* from here on, a chapter */
    }
    if (CardsEditing()) {
        /* the note being written goes to its own card before any move */
        row = CardsCommitChapter(row);
        SideDraw(true);
    }
    HideCaret();
    rows = Rows();
    while (StillDown()) {
        GetMouse(&p);
        if (!drag && (p.v - pt.v > 4 || pt.v - p.v > 4))
            drag = true;
        if (!drag)
            continue;
        /* near the ends: scroll the list */
        if ((p.v < lr.top + 4 && g.sideTop > 0) ||
            (p.v > lr.bottom - 4 && g.sideTop < MaxSideTop())) {
            ClipRect(&lr);
            if (barY >= 0)
                XorBar(&lr, barY);
            barY = -1;
            SideScrollTo(g.sideTop + (p.v < lr.top + 4 ? -1 : 1));
            Delay(4, NULL);
        }
        /* the gap between rows nearest the mouse */
        b = g.sideTop + (p.v - lr.top - kTopPad + kRowH / 2) / kRowH;
        if (b < g.sideTop)
            b = g.sideTop;
        if (b > g.sideTop + rows)
            b = g.sideTop + rows;
        if (b > Count())
            b = Count();
        y = lr.top + kTopPad + (short)(b - g.sideTop) * kRowH;
        if (y != barY) {
            ClipRect(&lr);
            if (barY >= 0)
                XorBar(&lr, barY);
            XorBar(&lr, y);
            barY = y;
        }
        target = b;
    }
    ClipRect(&lr);
    if (barY >= 0)
        XorBar(&lr, barY);
    ClipRect(&g.win->portRect);

    if (target >= 0 && Books()) {        /* the gap's row, as a chapter */
        short bk;
        long c = target < Count() ? RowChapter(target, &bk) : g.nChaps;
        target = target < Count() && bk >= 0 ? g.bookFirst[bk] : c;
    }
    if (!drag)
        GotoChapter(row);
    else if (target >= 0 && target != row && target != row + 1)
        MoveChapter(row, target);
}

/* ---------------------------------------------------------------- moving */

static long ChapStart(long i)
{
    return LineStart(g.chaps[i].line);
}

/* Moves chapter from, heading to the start of the next chapter, so that it
   comes before chapter to (g.nChaps: to the end). */
void MoveChapter(long from, long to)
{
    long n, len = BufLen(), a0, a1, b, rs, re, ps, pe, qs, qe, pl, ql, total, caret, pb, qb;
    long first = 0;
    unsigned char *buf;

    RebuildChapters();
    n = g.nChaps;
    if (from < 0 || from >= n || to < 0 || to > n || to == from || to == from + 1)
        return;
    if (Books()) {
        /* an omnibus: a chapter moves within its own book, whose text
           ends at the line break before the next book's title */
        short bk = BookOfLine(g.chaps[from].line), k;
        long base;
        if (bk >= 0) {
            first = g.bookFirst[bk];
            n = bk + 1 < g.nBooks ? g.bookFirst[bk + 1] : g.nChaps;
            for (k = 0; k < g.nVols; k++) {
                OmniRange(k, &base, &len);
                if (base > 0 && LineOfPos(base - 1) == g.bookLines[bk])
                    break;
            }
            if (k == g.nVols)
                len = BufLen();
        }
        if (to < first || to > n) {
            SysBeep(10);
            return;
        }
    }
    a0 = ChapStart(from);
    a1 = from + 1 < n ? ChapStart(from + 1) : len;
    b = to < n ? ChapStart(to) : len;
    if (to < from) {            /* [b, a1) becomes this chapter, then [b, a0) */
        rs = b; re = a1;
        ps = a0; pe = a1;
        qs = b;  qe = a0;
    } else {                    /* [a0, b) becomes [a1, b), then this chapter */
        rs = a0; re = b;
        ps = a1; pe = b;
        qs = a0; qe = a1;
    }
    /* each piece without its last CR; joined by one, and ending with one
       unless the range ends the book */
    pl = pe - ps;
    if (pl > 0 && BufAt(pe - 1) == CR)
        pl--;
    ql = qe - qs;
    if (ql > 0 && BufAt(qe - 1) == CR)
        ql--;
    /* a script's scene heading needs a blank line before it: a piece
       that didn't end with one (the last scene) gets one */
    pb = g.script && pl > 0 && BufAt(ps + pl - 1) != CR;
    qb = g.script && ql > 0 && BufAt(qs + ql - 1) != CR && re < len;
    total = pl + pb + 1 + ql + qb + (re < len ? 1 : 0);
    buf = (unsigned char *)malloc(total);
    if (!buf) {
        ErrorAlert(g.script ? "There isn't enough memory to move that scene."
                            : "There isn't enough memory to move that chapter.", 0);
        return;
    }
    BufCopy(ps, pl, buf);
    if (pb)
        buf[pl++] = CR;
    buf[pl] = CR;
    BufCopy(qs, ql, buf + pl + 1);
    if (qb)
        buf[pl + 1 + ql] = CR;
    if (re < len)
        buf[total - 1] = CR;
    caret = to < from ? rs : rs + pl + 1;
    NotesMoved(from, to);           /* (its notes go with it) */

    SetWatch();
    HideCaret();
    CloseTyping();
    EditReplace(rs, re - rs, buf, total, caret, false);
    CloseTyping();
    free(buf);
    GotoChapter(to < from ? to : to - 1);
    InitCursor();
}

void MoveCurrentChapter(int dir)
{
    long cur;
    RebuildChapters();
    cur = CurrentChapter();
    if (cur < 0 || (dir < 0 && cur == 0) || (dir > 0 && cur >= g.nChaps - 1)) {
        SysBeep(10);
        return;
    }
    MoveChapter(cur, dir < 0 ? cur - 1 : cur + 2);
}
