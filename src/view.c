/*
 * view.c - drawing the page: text, chapter labels, caret, selection,
 * scrolling and the status line.
 */
#include "nova.h"

#define TOPM 8          /* blank space above the first visible line */

/* Page colours (Book > Page Colour): a page and an ink colour for the text
   area, the sidebar and the status line; on a dark page the scroll bars
   are Nova's own too (BarDef), on a light one the Mac's. Night is NEO's night page. A colour window (any Mac with
   Color QuickDraw, the SE/30 too) on a screen of 4 bits or more takes
   the theme's colours if the screen can show them (ThemeShows), or else
   those of its fallback; on a 1- or 2-bit screen, or in a plain window
   (Plus, SE), a dark page is white on black and a light one black on
   white, so pale ink never disappears.
   The numbers are what the prefs save, so a new theme goes at the end;
   kMenuTheme gives the menu's order. */
#define kPlain (-1)     /* fallback: black on white, or white on black */

typedef struct {
    RGBColor    page, ink;
    Boolean     dark;
    short       fallback;   /* shown instead when the screen can't */
} PageTheme;

static const PageTheme kThemes[kNumThemes] = {
    { { 0xFFFF, 0xFFFF, 0xFFFF }, { 0x0000, 0x0000, 0x0000 }, false, kPlain },  /* 0 White */
    { { 0x2323, 0x2222, 0x2121 }, { 0xD6D6, 0xD2D2, 0xC6C6 }, true,  kPlain },  /* 1 Night */
    { { 0x0000, 0x0000, 0x0000 }, { 0xFFFF, 0xB0B0, 0x0000 }, true,  1 },       /* 2 Amber */
    { { 0x0000, 0x0000, 0x0000 }, { 0x3333, 0xFFFF, 0x3333 }, true,  1 },       /* 3 Green */
    { { 0x0000, 0x2B2B, 0x3636 }, { 0x8383, 0x9494, 0x9696 }, true,  1 },       /* 4 Solarized Dark */
    { { 0xFDFD, 0xF6F6, 0xE3E3 }, { 0x6565, 0x7B7B, 0x8383 }, false, 7 },       /* 5 Solarized Light */
    { { 0x0000, 0x0000, 0xAAAA }, { 0xFFFF, 0xFFFF, 0xFFFF }, true,  1 },       /* 6 Blue */
    { { 0xF4F4, 0xEFEF, 0xE4E4 }, { 0x2222, 0x2222, 0x2222 }, false, 0 },       /* 7 Paper */
};

/* Book > Page Colour's items, in order (MENU 137) */
static const unsigned char kMenuTheme[kNumThemes] = { 0, 7, 1, 2, 3, 4, 5, 6 };

short ThemeOfItem(short item)
{
    return item >= 1 && item <= kNumThemes ? kMenuTheme[item - 1] : 0;
}

static short ValidTheme(short t)
{
    return t >= 0 && t < kNumThemes ? t : 0;
}

static Boolean ColourPort(void)
{
    return (((CGrafPtr)g.win)->portVersion & 0xC000) == 0xC000;
}

/* whether the main screen shows colours (Color QuickDraw, 4 bits or
   more): if not, Book > Page Colour becomes Dark Page (main.c) */
Boolean ColourScreen(void)
{
    static short hasCQD = -1;
    GDHandle gd;
    long v;
    if (hasCQD < 0)
        hasCQD = Gestalt(gestaltQuickdrawVersion, &v) == noErr && v >= gestalt8BitQD;
    if (!hasCQD)
        return false;
    gd = GetMainDevice();
    return gd && (**(**gd).gdPMap).pixelSize >= 4;
}

Boolean ThemeIsDark(short theme)
{
    return kThemes[ValidTheme(theme)].dark;
}

/* the main screen's depth and colour table, which decide what it shows */
static long ScreenKey(void)
{
    GDHandle gd = GetMainDevice();
    PixMapHandle pm;
    if (!gd)
        return 0;
    pm = (**gd).gdPMap;
    return ((long)(**pm).pixelSize << 24) ^ (**(**pm).pmTable).ctSeed;
}

/* how far off (in 1/255ths per channel) a page or ink colour may be shown:
   a page carries the theme, so it must be near; ink may be a shade off
   (Amber's is a golden amber in 256 colours, Night's a neutral grey).
   Tried on a Mac IIx in Snow: in 256 colours Paper and both Solarizeds
   go grey or teal and are greyed out (Solarized Dark's page is 8 off);
   Night, Amber, Green and Blue look right. */
#define kPageSlack (4 * 257)
#define kInkSlack  (32 * 257)

/* whether c shows on the current screen within slack */
static Boolean ColourShows(const RGBColor *c, long slack)
{
    RGBColor got;
    long d;
    Index2Color(Color2Index((RGBColor *)c), &got);
    d = (long)got.red - c->red;     if (d < 0) d = -d;  if (d > slack) return false;
    d = (long)got.green - c->green; if (d < 0) d = -d;  if (d > slack) return false;
    d = (long)got.blue - c->blue;   if (d < 0) d = -d;  return d <= slack;
}

/* whether the main screen can show theme t's colours (White always can);
   worked out again when the screen changes */
Boolean ThemeShows(short t)
{
    static long key = -1;
    static Boolean shows[kNumThemes];
    long k;
    if (!ColourScreen())
        return ValidTheme(t) == 0;
    k = ScreenKey();
    if (k != key) {
        GDHandle saved = GetGDevice(), gd = GetMainDevice();
        Boolean direct = (**(**gd).gdPMap).pixelSize > 8;
        short i;
        SetGDevice(gd);
        for (i = 0; i < kNumThemes; i++)
            shows[i] = i == 0 || direct ||
                (ColourShows(&kThemes[i].page, kPageSlack) &&
                 ColourShows(&kThemes[i].ink, kInkSlack));
        SetGDevice(saved);
        key = k;
    }
    return shows[ValidTheme(t)];
}

/* true once after the main screen's depth or colours change, so the book
   windows' content colours can follow (main.c) */
Boolean ScreenChanged(void)
{
    static long key = -1;
    long k = ColourScreen() ? ScreenKey() : 0;
    Boolean changed = key != -1 && k != key;
    key = k;
    return changed;
}

/* the theme the page is drawn in: g.theme or, if the screen can't show
   it, its fallback (g.theme stays, for a screen that can); kPlain for
   black or white only */
static short ShownTheme(void)
{
    short t = ValidTheme(g.theme);
    if (!ColourPort() || !ColourScreen())
        return kPlain;
    while (t != kPlain && !ThemeShows(t))
        t = kThemes[t].fallback;
    return t;
}

/* the page's colours on, for drawing in the text area */
static void PageColors(void)
{
    short t = ShownTheme();
    if (t == 0)
        return;
    if (t != kPlain) {
        RGBForeColor(&kThemes[t].ink);
        RGBBackColor(&kThemes[t].page);
    } else if (ThemeIsDark(g.theme)) {
        ForeColor(whiteColor);
        BackColor(blackColor);
    }
}

static void PlainColors(void)
{
    ForeColor(blackColor);
    BackColor(whiteColor);
}

/* Text-area drawing happens between ClipText and ClipAll, so they switch
   the colours too. */
static void ClipText(void)
{
    if (g.outline) {
        /* the cards cover the page: its drawing goes nowhere */
        Rect none = { 0, 0, 0, 0 };
        ClipRect(&none);
        return;
    }
    ClipRect(&g.textRect);
    PageColors();
}

void ViewPageColors(void)  { PageColors(); }
void ViewPlainColors(void) { PlainColors(); }

static void ClipAll(void)
{
    ClipRect(&g.win->portRect);
    PlainColors();
}

/* The colour the Window Manager fills uncovered parts of g.win with
   before Nova redraws them: the page's, so closing a dialog over a dark
   page doesn't flash white. Colour windows only.
   Each window has a table of its own: the Window Manager disposes of a
   window's table along with the window, so a table shared between
   windows (or kept after one closed) is freed memory that the Memory
   Manager soon reuses, and writing the colour into it wrecks the heap. */
void PageWinColor(void)
{
    AuxWinHandle aw = NULL, def = NULL;
    WCTabHandle tab = NULL;
    Boolean fresh = false;
    short st;

    if (!g.win || !ColourPort())
        return;
    GetAuxWin(NULL, &def);                  /* the default record */
    if (GetAuxWin(g.win, &aw) && aw && *aw && (**aw).awCTable &&
        (!def || !*def || (**aw).awCTable != (**def).awCTable))
        tab = (WCTabHandle)(**aw).awCTable; /* the window's own, from before */
    if (!tab) {
        tab = (WCTabHandle)NewHandleClear(sizeof(WinCTab));
        if (!tab)
            return;
        (**tab).ctSize = 0;                 /* one entry: the content */
        (**tab).ctTable[0].value = wContentColor;
        fresh = true;
    }
    st = ShownTheme();
    if (st != kPlain) {
        (**tab).ctTable[0].rgb = kThemes[st].page;
    } else {                                /* black or white */
        unsigned short v = ThemeIsDark(g.theme) ? 0 : 0xFFFF;
        (**tab).ctTable[0].rgb.red = (**tab).ctTable[0].rgb.green =
            (**tab).ctTable[0].rgb.blue = v;
    }
    if (fresh)
        SetWinColor(g.win, tab);            /* the window owns it from now */
}

/* ---------------------------------------------------------------- dark scroll bars */

/* On a dark page the Mac's scroll bars are a white stripe beside it, and
   Mac OS 9 draws its own whatever colours are asked for. So there they
   are drawn here: BarDef is a control definition (CDEF 128, a six-byte
   jump to it, patched at launch: ViewInitBars), the Control Manager
   still does the tracking, so every click goes on as before. Vertical
   bars only, 16 wide, as Nova makes them. */
#define kBarCDEF 128
#define kArrowH  16
#define kThumbH  16

static Boolean barReady;
static Boolean barRGB;                  /* colours, or black and white */
static RGBColor barPage, barInk;

/* the colour that far from the page towards the ink, in quarters */
static void BarFore(short q)
{
    if (barRGB) {
        RGBColor c;
        c.red   = barPage.red   + (long)((long)barInk.red   - barPage.red)   * q / 4;
        c.green = barPage.green + (long)((long)barInk.green - barPage.green) * q / 4;
        c.blue  = barPage.blue  + (long)((long)barInk.blue  - barPage.blue)  * q / 4;
        RGBForeColor(&c);
    } else {
        ForeColor(q >= 2 ? whiteColor : blackColor);
    }
}

static void BarGeometry(ControlHandle c, Rect *r, Rect *up, Rect *down, Rect *thumb,
                        Boolean *live)
{
    ControlRecord *cr = *c;
    long range = (long)cr->contrlMax - cr->contrlMin, span;
    short a, b;
    *r = cr->contrlRect;
    *up = *down = *r;
    up->bottom = r->top + kArrowH;
    down->top = r->bottom - kArrowH;
    a = up->bottom - 1;
    b = down->top + 1;
    span = b - a - kThumbH;
    *live = cr->contrlHilite != 255 && range > 0 && span > 0;
    *thumb = *r;
    thumb->top = a + (*live ? (short)(((long)cr->contrlValue - cr->contrlMin) * span / range) : 0);
    thumb->bottom = thumb->top + kThumbH;
}

static void BarArrow(const Rect *box, Boolean down, Boolean pressed, Boolean live)
{
    Rect in = *box;
    short cx = (box->left + box->right) / 2, y, i;
    BarFore(2);
    FrameRect(box);
    InsetRect(&in, 1, 1);
    BarFore(pressed ? 2 : 0);
    PaintRect(&in);
    BarFore(pressed ? 0 : live ? 3 : 1);
    y = box->top + 5;
    for (i = 0; i < 5; i++) {
        short row = down ? y + 4 - i : y + i;
        MoveTo(cx - i, row);
        LineTo(cx + i, row);
    }
}

static void BarDraw(ControlHandle c)
{
    Rect r, up, down, thumb, track;
    Boolean live;
    short hl = (**c).contrlHilite;
    PenState ps;
    RGBColor fg, bg;
    long pfg = 0, pbg = 0;
    GrafPtr port = (**c).contrlOwner;

    if (!(**c).contrlVis)
        return;
    GetPenState(&ps);
    if (barRGB) {
        GetForeColor(&fg);
        GetBackColor(&bg);
    } else {
        pfg = port->fgColor;
        pbg = port->bkColor;
    }
    PenNormal();
    BarGeometry(c, &r, &up, &down, &thumb, &live);
    BarFore(2);
    FrameRect(&r);
    BarArrow(&up, false, live && hl == kControlUpButtonPart, live);
    BarArrow(&down, true, live && hl == kControlDownButtonPart, live);
    SetRect(&track, r.left + 1, up.bottom, r.right - 1, down.top);
    if (live) {
        if (barRGB) {
            BarFore(1);
            PaintRect(&track);
        } else {                            /* the classic grey, inverted */
            ForeColor(whiteColor);
            BackColor(blackColor);
            FillRect(&track, &qd.gray);
        }
        BarFore(3);
        FrameRect(&thumb);
        InsetRect(&thumb, 1, 1);
        /* in colour a mid tone; in black and white black in a white
           frame, the Mac's own thumb inverted */
        BarFore(hl == kControlIndicatorPart ? 3 : barRGB ? 2 : 0);
        PaintRect(&thumb);
    } else {
        BarFore(0);
        PaintRect(&track);
    }
    SetPenState(&ps);
    if (barRGB) {
        RGBForeColor(&fg);
        RGBBackColor(&bg);
    } else {
        ForeColor(pfg);
        BackColor(pbg);
    }
}

typedef struct {
    Rect  limitRect, slopRect;
    short axis;
} BarDrag;

static pascal long BarDef(short var, ControlHandle c, short msg, long param)
{
    Rect r, up, down, thumb;
    Boolean live;
    (void)var;
    BarGeometry(c, &r, &up, &down, &thumb, &live);
    switch (msg) {
    case 0:                                 /* drawCntl */
        BarDraw(c);
        return 0;
    case 1: {                               /* testCntl */
        Point p;
        p.v = HiWord(param);
        p.h = LoWord(param);
        if (!live || !PtInRect(p, &r))
            return 0;
        if (PtInRect(p, &up))    return kControlUpButtonPart;
        if (PtInRect(p, &down))  return kControlDownButtonPart;
        if (PtInRect(p, &thumb)) return kControlIndicatorPart;
        return p.v < thumb.top ? kControlPageUpPart : kControlPageDownPart;
    }
    case 2:                                 /* calcCRgns (24-bit) */
        if (param & 0x80000000L)
            RectRgn((RgnHandle)(param & 0x7FFFFFFFL), &thumb);
        else
            RectRgn((RgnHandle)param, &r);
        return 0;
    case 10:                                /* calcCntlRgn */
        RectRgn((RgnHandle)param, &r);
        return 0;
    case 11:                                /* calcThumbRgn */
        RectRgn((RgnHandle)param, &thumb);
        return 0;
    case 5: {                               /* posCntl: the thumb let go */
        ControlRecord *cr = *c;
        long range = (long)cr->contrlMax - cr->contrlMin;
        long span = (down.top + 1) - (up.bottom - 1) - kThumbH;
        long v;
        if (span <= 0)
            return 0;
        v = cr->contrlValue + ((long)HiWord(param) * range + (HiWord(param) < 0 ? -span : span) / 2) / span;
        if (v < cr->contrlMin) v = cr->contrlMin;
        if (v > cr->contrlMax) v = cr->contrlMax;
        (**c).contrlValue = (short)v;
        BarDraw(c);
        return 0;
    }
    case 6: {                               /* thumbCntl: where it may go */
        BarDrag *d = (BarDrag *)param;
        short pv = d->limitRect.top, off = pv - thumb.top;
        d->limitRect.left = r.left;
        d->limitRect.right = r.right;
        d->limitRect.top = up.bottom - 1 + off;
        d->limitRect.bottom = down.top + 1 - kThumbH + off + 1;
        d->slopRect = d->limitRect;
        InsetRect(&d->slopRect, -32, -32);
        d->axis = vAxisOnly;
        return 0;
    }
    default:                                /* init, dispose, drag, track */
        return 0;
    }
}

/* At launch: the jump in CDEF 128 aimed at BarDef. BlockMove, not a plain
   store: on a 68020 or later it also clears the instruction cache. */
void ViewInitBars(void)
{
    Handle h = GetResource('CDEF', kBarCDEF);
    unsigned char code[6];
    long a = (long)BarDef;
    if (!h || GetHandleSize(h) < 6)
        return;
    HNoPurge(h);
    HLock(h);
    code[0] = 0x4E; code[1] = 0xF9;
    code[2] = a >> 24; code[3] = a >> 16; code[4] = a >> 8; code[5] = a;
    BlockMove(code, *h, 6);
    barReady = true;
}

/* the kind of scroll bar to make: Nova's on a dark page; the colours it
   draws in are taken here, as the theme may have changed */
short BarProc(void)
{
    short t;
    if (!barReady || !ThemeIsDark(g.theme))
        return scrollBarProc;
    t = ShownTheme();
    barRGB = t != kPlain;
    if (barRGB) {
        barPage = kThemes[t].page;
        barInk = kThemes[t].ink;
    }
    return kBarCDEF * 16;
}

/* After a change of page colour: the book in g's scroll bars made again,
   of the kind the page now wants. */
void ViewRemakeBars(void)
{
    if (!g.win)
        return;
    if (g.vbar)
        DisposeControl(g.vbar);
    if (g.sideBar)
        DisposeControl(g.sideBar);
    g.vbar = g.sideBar = NULL;
    ViewSetup();
    UpdateScrollbar();
}

void ViewSetup(void)
{
    Rect pr = g.win->portRect, sb;
    short width, margin;

    g.statusRect = pr;
    g.statusRect.top = pr.bottom - 15;
    /* in full screen the status line shows only while the pointer is at
       the foot of the screen (StatusIdle); otherwise the page goes on */
    if (FullScreen() && !g.statusOut)
        g.statusRect.top = pr.bottom;
    if (!FullScreen())
        g.statusRect.right = pr.right - 15;     /* the size box */
    SideSetup();
    g.textRect = pr;
    g.textRect.left = pr.left + SideWidth();
    g.textRect.right = pr.right - 15;
    g.textRect.bottom = g.statusRect.top;

    SetRect(&sb, pr.right - 15, pr.top - 1, pr.right + 1, g.statusRect.top + 1);
    if (g.vbar) {
        MoveControl(g.vbar, sb.left, sb.top);
        SizeControl(g.vbar, sb.right - sb.left, sb.bottom - sb.top);
    } else {
        g.vbar = NewControl(g.win, &sb, "\p", true, 0, 0, 0, BarProc(), 0);
        if (g.vbar && !g.active)
            HiliteControl(g.vbar, 255);
    }

    width = g.textRect.right - g.textRect.left;
    margin = width > 600 ? 48 : 22;
    g.colWidth = width - 2 * margin;
    if (g.script) {                     /* a script: 60 characters of Courier at most */
        short cw = g.widths[SC_SCRIPT][0]['M'];
        if (cw > 0 && g.colWidth > cw * 60)
            g.colWidth = cw * 60;
    } else if (g.colWidth > g.fontSize * 42)
        g.colWidth = g.fontSize * 42;
    g.colLeft = g.textRect.left + (width - g.colWidth) / 2;
}

short LineTopY(long li)
{
    short y = g.textRect.top + TOPM;
    long i;
    if (li < g.top)
        return -32000;
    for (i = g.top; i < li && y < g.textRect.bottom; i++)
        y += g.lines[i].height;
    return y;
}

/* ---------------------------------------------------------------- */

short XOfPos(long li, long pos)
{
    TLine *L = &g.lines[li];
    long s, e, k, off, stop;
    ParaInfo *pi;
    int sc = KindClass(L->kind);
    short x = g.colLeft + L->x;

    LineParaRange(li, &s, &e);
    pi = GetPara(s, e);
    off = LineStart(li) - s;
    stop = pos - s;
    if (stop > off + L->len)
        stop = off + L->len;
    if (stop > pi->end - pi->start)
        stop = pi->end - pi->start;
    {
        long t = 0, lend = off + L->len;
        short per = 0, rem = 0, j = 0, cw;
        Boolean jus;
        if (lend > pi->end - pi->start)
            lend = pi->end - pi->start;
        jus = LineJustify(li, pi, off, lend, &t, &per, &rem);
        for (k = off; k < stop; k++) {
            cw = CharW(sc, pi->st[k], pi->ch[k]);
            x += cw;
            if (jus && k < t && pi->ch[k] == ' ' && cw > 0 && !(pi->st[k] & ST_CODE))
                x += per + (j++ < rem);
        }
    }
    return x;
}

#define kTryW 256               /* a multiple of 16 */
#define kTryH 160

/* How far right of the middle of its own width a capital H is drawn in
   the current font and face: drawn in port's memory, and looked at. */
static short OffCentre(GrafPtr port)
{
    unsigned char *b = (unsigned char *)port->portBits.baseAddr;
    unsigned char *p = b, k;
    short x, y, lo = kTryW, hi = -1;

    memset(b, 0, (long)(kTryW / 8) * kTryH);
    MoveTo(64, 120);
    DrawChar('H');
    for (y = 0; y < kTryH; y++)
        for (x = 0; x < kTryW; x += 8)
            if (*p++)
                for (k = 0; k < 8; k++)
                    if (p[-1] & (0x80 >> k)) {
                        if (x + k < lo) lo = x + k;
                        if (x + k > hi) hi = x + k;
                    }
    if (hi < 0)
        return 0;
    return (short)((lo + hi + 1 - 128 - CharWidth('H')) / 2);
}

/* Whether italics of class sc are the plain letters, slanted by QuickDraw
   and so drawn to the right. A font with an italic of its own (Palatino's
   TrueType, say) has them where they belong. */
Boolean ItalicsSlanted(int sc)
{
    GrafPort off;
    GrafPtr save;
    BitMap bits;
    Boolean yes = true;
    Ptr mem = (Ptr)malloc((long)(kTryW / 8) * kTryH);

    if (!mem)
        return true;
    GetPort(&save);
    OpenPort(&off);                     /* (makes it the port) */
    bits.baseAddr = mem;
    bits.rowBytes = kTryW / 8;
    SetRect(&bits.bounds, 0, 0, kTryW, kTryH);
    SetPortBits(&bits);
    off.portRect = bits.bounds;
    RectRgn(off.visRgn, &bits.bounds);
    ClipRect(&bits.bounds);
    {
        short plain, it;
        SetRunStyle(sc, 0);
        plain = OffCentre(&off);
        SetRunStyle(sc, ST_ITALIC);
        it = OffCentre(&off);
        yes = 2 * (it - plain) >= g.italicShift[sc];
    }
    SetPort(save);
    ClosePort(&off);
    free(mem);
    return yes;
}

long PosAtX(long li, short x)
{
    TLine *L = &g.lines[li];
    long s, e, k, off, end, pos, maxPos;
    ParaInfo *pi;
    int sc = KindClass(L->kind);
    short cx = g.colLeft + L->x, w;

    LineParaRange(li, &s, &e);
    pi = GetPara(s, e);
    off = LineStart(li) - s;
    end = off + L->len;
    if (end > pi->end - pi->start)
        end = pi->end - pi->start;

    maxPos = LineStart(li) + L->len;
    if (!(L->flags & LF_LAST) && L->len > 0 && pi->ch[end - 1] == ' ')
        maxPos--;

    {
        long t = 0;
        short per = 0, rem = 0, j = 0;
        Boolean jus = LineJustify(li, pi, off, end, &t, &per, &rem);
        for (k = off; k < end; k++) {
            w = CharW(sc, pi->st[k], pi->ch[k]);
            if (jus && k < t && pi->ch[k] == ' ' && w > 0 && !(pi->st[k] & ST_CODE))
                w += per + (j++ < rem);
            if (pi->st[k] == ST_FNCALL && x >= cx && x < cx + w) {
                k += 2;                 /* a footnote's number: into its words, open */
                break;
            }
            if (x < cx + w / 2)
                break;
            cx += w;
        }
    }
    pos = s + k;
    if (pos > maxPos)
        pos = maxPos;
    return pos;
}

/* Dual dialogue side by side (layout.c): the pair's first line and how
   far its top is above line li's (at y) */
static long PairFirst(long li, short *y)
{
    while (li > 0 && (g.lines[li - 1].flags & LF_DUAL)) {
        li--;
        *y -= g.lines[li].height;
    }
    return li;
}

static long PairLast(long li)
{
    while (li < g.nLines - 1 && (g.lines[li + 1].flags & LF_DUAL))
        li++;
    return li;
}

/* where line li shows (its top at y): a right-hand line of a pair above
   its stored place, beside the first speech; and its column's edges */
static void LineBox(long li, short y, short *top, short *bot, short *left, short *right)
{
    TLine *L = &g.lines[li];
    int sc = KindClass(L->kind);
    short half, gap;
    *top = y;
    *bot = y + L->height;
    *left = g.colLeft;
    *right = g.colLeft + g.colWidth;
    if (L->flags & LF_DUAL) {
        ScriptDualCols(&half, &gap);
        if (L->flags & LF_RIGHT) {
            *top = y + L->base - g.ascent[sc];
            *bot = *top + g.lineH[sc];
            *left = g.colLeft + half + gap;
        } else
            *right = g.colLeft + half;
    }
}

/* The line of a dual dialogue at pt, line li's row (its top at y): one
   of the second speech's if pt is in the right-hand column */
static long DualLineAt(long li, short y, Point pt)
{
    short half, gap, t, b, l, r, yy = y;
    long f = PairFirst(li, &yy), last = PairLast(li), i, best = -1;
    ScriptDualCols(&half, &gap);
    if (pt.h < g.colLeft + half + gap / 2) {
        /* the left: below a shorter first speech, its last line */
        while (li > f && ((g.lines[li].flags & LF_RIGHT) || g.lines[li].height == 0))
            li--;
        return li;
    }
    for (i = f; i <= last; yy += g.lines[i].height, i++) {
        if (!(g.lines[i].flags & LF_RIGHT))
            continue;
        LineBox(i, yy, &t, &b, &l, &r);
        if (best < 0 || pt.v >= t)
            best = i;
    }
    return best >= 0 ? best : li;
}

long LineAtPoint(Point pt)
{
    short y = g.textRect.top + TOPM;
    long i;
    if (pt.v < y)
        return g.top;
    for (i = g.top; i < g.nLines; i++) {
        if (pt.v < y + g.lines[i].height)
            return (g.lines[i].flags & LF_DUAL) ? DualLineAt(i, y, pt) : i;
        y += g.lines[i].height;
    }
    return g.nLines - 1;
}

/* ---------------------------------------------------------------- caret */

static void XorCaret(void)
{
    long li;
    short y, x, top, bot;
    TLine *L;
    int sc;

    if (g.selStart != g.selEnd || !g.win)
        return;
    li = LineOfPos(g.selStart);
    if (li < g.top)
        return;
    y = LineTopY(li);
    if (y >= g.textRect.bottom)
        return;
    L = &g.lines[li];
    if (L->flags & LF_PEND)
        return;
    sc = KindClass(L->kind);
    x = XOfPos(li, g.selStart);
    top = y + L->base - g.ascent[sc];
    bot = y + L->base + g.descent[sc];
    ClipText();
    PenMode(patXor);
    MoveTo(x, top);
    LineTo(x, bot - 1);
    PenNormal();
    ClipAll();
}

void HideCaret(void)
{
    if (g.caretOn) {
        XorCaret();
        g.caretOn = false;
    }
}

static void ShowCaret(void)
{
    if (!g.caretOn && g.active && g.selStart == g.selEnd) {
        XorCaret();
        g.caretOn = true;
    }
}

void BlinkCaret(void)
{
    unsigned long now = TickCount();
    if (now < g.nextBlink)
        return;
    if (g.caretOn)
        HideCaret();
    else
        ShowCaret();
    g.nextBlink = now + GetCaretTime();
}

void ResetBlink(void)
{
    ShowCaret();
    g.nextBlink = TickCount() + GetCaretTime();
}

/* ---------------------------------------------------------------- selection */

static void InvertLinePart(long li, short y, long a, long b)
{
    TLine *L = &g.lines[li];
    long st = LineStart(li), en = st + L->len;
    Boolean last = (L->flags & LF_LAST) != 0;
    short lx, rx;
    Rect r;

    if (b <= st || a > en)
        return;
    if (!last && a >= en)
        return;
    if (last && a == en && b <= en)
        return;
    /* from the column's edge only if the selection came from the line
       before: one starting a centred heading starts at its text */
    {
        short top, bot, cl, cr;
        LineBox(li, y, &top, &bot, &cl, &cr);
        lx = (a < st) ? cl : XOfPos(li, a);
        if (last)
            rx = (b > en) ? cr : XOfPos(li, b);
        else
            rx = (b >= en) ? cr : XOfPos(li, b);
        if (rx <= lx || bot <= top)
            return;
        SetRect(&r, lx, top, rx, bot);
    }
    InvertRect(&r);
}

static void InvertRange(long a, long b)
{
    short y = g.textRect.top + TOPM;
    long i;
    if (a >= b)
        return;
    ClipText();
    for (i = g.top; i < g.nLines && y < g.textRect.bottom; i++) {
        InvertLinePart(i, y, a, b);
        y += g.lines[i].height;
    }
    ClipAll();
}

void SetSel(long a, long b)
{
    long oa = g.selStart, ob = g.selEnd, t;
    if (a > b) {
        t = a;
        a = b;
        b = t;
    }
    HideCaret();
    if (g.win && (b <= oa || a >= ob)) {
        /* apart: each on its own. Inverting only the stretch between them
           would start a paragraph's first line at the column's edge, as a
           selection coming from the line before does, and light its indent */
        InvertRange(oa, ob);
        InvertRange(a, b);
    } else if (g.win && (a != oa || b != ob)) {
        InvertRange(oa < a ? oa : a, oa < a ? a : oa);
        InvertRange(ob < b ? ob : b, ob < b ? b : ob);
    }
    g.selStart = a;
    g.selEnd = b;
    if (a == b)
        ResetBlink();
}

/* ---------------------------------------------------------------- drawing */

static void DrawChapterLabel(long li, short y, long paraStart)
{
    long idx = ChapterOfLine(li);
    short num, w, base;
    int topBlank;
    char buf[32];
    Str255 ps;

    if (idx < 0)
        return;
    num = g.chaps[idx].number;
    if (num <= 0)
        return;
    ParaSpaceBefore(PK_H1, paraStart, &topBlank);
    strcpy(buf, "Chapter ");
    NumToString(num, ps);
    memcpy(buf + 8, ps + 1, ps[0]);
    buf[8 + ps[0]] = 0;
    SetRunStyle(SC_BODY, 0);
    w = TextWidth(buf, 0, strlen(buf));
    base = y + topBlank + g.ascent[SC_BODY];
    MoveTo(g.colLeft + (g.colWidth - w) / 2, base);
    DrawText(buf, 0, strlen(buf));
}

/* Above a book's title in an omnibus: a rule across the column (but at
   the very top), then "Book 2" ("Script 2" in a series of scripts). */
static void DrawBookLabel(long li, short y, long paraStart)
{
    short num = 0, w, base, i;
    int topBlank;
    char buf[32];
    Str255 ps;

    RebuildChapters();
    for (i = 0; i < g.nBooks; i++)
        if (g.bookLines[i] <= li)
            num = i + 1;
    if (num <= 0)
        return;
    ParaSpaceBefore(PK_BOOK, paraStart, &topBlank);
    if (paraStart > 0) {
        short ry = y + topBlank / 2;
        MoveTo(g.colLeft, ry);
        LineTo(g.colLeft + g.colWidth - 1, ry);
        MoveTo(g.colLeft, ry + 2);
        LineTo(g.colLeft + g.colWidth - 1, ry + 2);
    }
    strcpy(buf, g.script ? "Script " : "Book ");
    NumToString(num, ps);
    w = (short)strlen(buf);
    memcpy(buf + w, ps + 1, ps[0]);
    buf[w + ps[0]] = 0;
    SetRunStyle(SC_BODY, 0);
    w = TextWidth(buf, 0, strlen(buf));
    base = y + topBlank + g.ascent[SC_BODY];
    MoveTo(g.colLeft + (g.colWidth - w) / 2, base);
    DrawText(buf, 0, strlen(buf));
}

/* The drop cap, on a line beside it (r): each such line draws the part of
   it that falls on that line, so any one of them can be redrawn alone. */
static void DrawCap(long li, short y, ParaInfo *pi, const Rect *r)
{
    long f = li;
    short y0 = y, i;
    RgnHandle old = NewRgn(), clip = NewRgn();

    while (f > 0 && !(g.lines[f].flags & LF_FIRST)) {
        f--;
        y0 -= g.lines[f].height;
    }
    GetClip(old);
    RectRgn(clip, r);
    SectRgn(clip, old, clip);
    SetClip(clip);
    SetRunStyle(SC_BODY, 0);
    TextSize(g.capSize);
    MoveTo(g.colLeft + g.lines[f].x - CapWidth(pi),
           y0 + g.lines[f].base + (kCapLines - 1) * g.lineH[SC_BODY]);
    for (i = 0; i < pi->capN; i++)
        DrawChar((char)pi->ch[pi->capAt[i]]);
    SetClip(old);
    DisposeRgn(old);
    DisposeRgn(clip);
}

/* How many rows of pixels the letter c of the body font has at this size,
   above its baseline or below it: drawn once in a bitmap of its own, as
   fonts only say how far their tallest and deepest letters go */
short LetterRows(unsigned char c, short size, Boolean below)
{
    static unsigned char bits[128 * 32];
    GrafPtr old;
    GrafPort port;
    BitMap bm;
    short row, k;

    GetPort(&old);
    OpenPort(&port);
    memset(bits, 0, sizeof(bits));
    bm.baseAddr = (Ptr)bits;
    bm.rowBytes = 32;
    SetRect(&bm.bounds, 0, 0, 256, 128);
    SetPortBits(&bm);
    port.portRect = bm.bounds;
    RectRgn(port.visRgn, &bm.bounds);
    ClipRect(&bm.bounds);
    TextFont(g.fontNum);
    TextSize(size);
    MoveTo(64, below ? 0 : 128);        /* (the baseline at an edge) */
    DrawChar((char)c);
    ClosePort(&port);
    SetPort(old);
    for (row = 128; row > 0; row--) {   /* the furthest row with any of it */
        const unsigned char *p = bits + (below ? row - 1 : 128 - row) * 32;
        for (k = 0; k < 32 && !p[k]; k++)
            ;
        if (k < 32)
            break;
    }
    return row;
}

/* How far below its baseline the drop cap c goes, in pixels */
static short CapDepth(unsigned char c)
{
    if (!g.capDepth[c])
        g.capDepth[c] = (unsigned char)(LetterRows(c, g.capSize, true) + 1);
    return g.capDepth[c] - 1;
}

/* Does the drop cap whose last line is li, its top at y, hang below that
   line (a J's tail, in some fonts)? Then the next line draws the rest. */
static Boolean CapHangs(long li)
{
    long s, e, f = li;
    short room, i;
    ParaInfo *pi;

    if (li < 0 || li >= g.nLines || !(g.lines[li].flags & LF_CAP) ||
        (li + 1 < g.nLines && (g.lines[li + 1].flags & LF_CAP)))
        return false;
    room = g.lines[li].height;
    while (f > 0 && !(g.lines[f].flags & LF_FIRST))
        room += g.lines[--f].height;
    room -= g.lines[f].base + (kCapLines - 1) * g.lineH[SC_BODY];
    LineParaRange(li, &s, &e);
    pi = GetPara(s, e);
    for (i = 0; i < pi->capN; i++)
        if (CapDepth(pi->ch[pi->capAt[i]]) >= room)
            return true;                /* (or just fits: smoothing may add a row) */
    return false;
}

/* What hangs below line li, a drop cap's last, whose top is at y */
void DrawCapTail(long li, short y)
{
    long s, e;
    Rect r;
    if (!CapHangs(li))
        return;
    y += g.lines[li].height;
    SetRect(&r, g.textRect.left, y, g.textRect.right, y + g.lineH[SC_BODY]);
    LineParaRange(li, &s, &e);
    DrawCap(li, y - g.lines[li].height, GetPara(s, e), &r);
}

static Boolean tailShown;               /* one was drawn since DrawAll */
static Boolean printing;                /* print.c draws them itself */

/* [[notes]] on line li: a dotted box around each one's text */
static void DrawNotes(long li, short y, ParaInfo *pi, long s, long off, long end)
{
    TLine *L = &g.lines[li];
    short k, x1, x2, pad, top, bot, l, r;
    long a, b, na, nb;
    Rect box;

    LineBox(li, y, &top, &bot, &l, &r); /* (a dual dialogue's right: height 0) */

    for (k = 0; k < pi->nNotes; k++) {
        unsigned char cut = pi->noteCut[k];
        Boolean shows;
        na = pi->noteA[k];
        nb = pi->noteB[k];
        pad = 3;
        /* (a note over lines: a piece on each; brackets only at its ends) */
        shows = !(cut & 1) ? !(pi->st[na - 1] & ST_HIDE) :
                !(cut & 2) ? !(pi->st[nb] & ST_HIDE) : false;
        if (shows) {
            if (!(cut & 1))
                na -= 2;        /* brackets showing: box them in too */
            if (!(cut & 2))
                nb += 2;
            pad = 1;
        }
        a = na > off ? na : off;
        b = nb < end ? nb : end;
        if (a > b || (a == b && na != nb))
            continue;
        x1 = XOfPos(li, s + a);
        x2 = XOfPos(li, s + b);
        SetRect(&box, x1 - pad, y + L->base - g.ascent[SC_BODY] - 1,
                x2 + pad, y + L->base + g.descent[SC_BODY] + 1);
        if (box.top < top)
            box.top = top;
        if (box.bottom > bot)
            box.bottom = bot;
        PenPat(&qd.gray);
        FrameRect(&box);
        PenNormal();
    }
}

/* ------------------------------------------------- a suggested name */

/* The rest of a speaker's name, offered after the caret while it's typed
   (ScriptGhost): drawn grey, or on a black-and-white screen, where grey
   letters break up, plain with a dotted line under it. Not in the text
   until taken (Return, Tab or Right Arrow); good only while the caret and
   the text stay as they were. */
static long ghostPos = -1, ghostEdit;
static Str255 ghostTxt;

static Boolean GhostShows(void)
{
    return ghostPos >= 0 && g.script && g.selStart == g.selEnd &&
           g.selStart == ghostPos && g.editCount == ghostEdit;
}

Boolean ViewGhost(long *pos, Str255 rest)
{
    if (!GhostShows())
        return false;
    *pos = ghostPos;
    memcpy(rest, ghostTxt, ghostTxt[0] + 1);
    return true;
}

static void GhostRedraw(long pos)
{
    long li;
    if (!g.win || pos > BufLen())
        return;
    li = LineOfPos(pos);
    if (g.batch) {                      /* EndBatch draws it */
        if (!g.pendAny || li < g.pendFrom)
            g.pendFrom = li;
        if (!g.pendAny || li > g.pendTo)
            g.pendTo = li;
        if (!g.pendAny)
            g.pendExposeY = 32767;
        g.pendAny = true;
        return;
    }
    {
        GrafPtr save;
        GetPort(&save);
        SetPort(g.win);
        DrawLineRange(li, li);
        SetPort(save);
    }
}

void ViewSetGhost(long pos, const unsigned char *rest)
{
    ghostPos = pos;
    ghostEdit = g.editCount;
    memcpy(ghostTxt, rest, rest[0] + 1);
    GhostRedraw(pos);
}

void ViewDropGhost(void)                /* the line is redrawn anyway */
{
    ghostPos = -1;
}

void ViewClearGhost(void)
{
    long p = ghostPos;
    if (p < 0)
        return;
    ghostPos = -1;
    GhostRedraw(p);
}

static void DrawGhost(long li, short y, int sc)
{
    short x = XOfPos(li, ghostPos), base = y + g.lines[li].base;
    Point pen;
    SetRunStyle(sc, 0);
    MoveTo(x, base);
    if (ColourScreen()) {
        TextMode(grayishTextOr);
        DrawText(ghostTxt + 1, 0, ghostTxt[0]);
        TextMode(srcOr);
    } else {
        DrawText(ghostTxt + 1, 0, ghostTxt[0]);
        GetPen(&pen);
        PenPat(&qd.gray);
        MoveTo(x, base + 1);            /* (where underlining goes) */
        LineTo(pen.h - 1, base + 1);
        PenNormal();
    }
    SetRunStyle(SC_BODY, 0);
}

static void DrawLine(long li, short y, Boolean erase);

/* Line li with its top at y; a line of a dual dialogue side by side
   brings its whole pair, whose columns share their rows */
static void DrawOneLine(long li, short y)
{
    short yy = y;
    long f, last, i;
    Rect r;
    if (!(g.lines[li].flags & LF_DUAL)) {
        DrawLine(li, y, true);
        return;
    }
    f = PairFirst(li, &yy);
    last = PairLast(li);
    y = yy;
    for (i = f; i <= last; i++)
        yy += g.lines[i].height;
    SetRect(&r, g.textRect.left, y, g.textRect.right, yy);
    EraseRect(&r);
    for (i = f; i <= last; y += g.lines[i].height, i++)
        DrawLine(i, y, false);
}

static void DrawLine(long li, short y, Boolean erase)
{
    TLine *L = &g.lines[li];
    Rect r;
    long s, e, k, m, end, off, plen, mk;
    ParaInfo *pi;
    int sc = KindClass(L->kind);
    unsigned char sty, mask = ST_BOLD | ST_ITALIC | ST_CODE | ST_MARK | ST_STRIKE | ST_HIDE | ST_ITPAD |
                            ST_UNDER;
    Point pen;
    long jt = 0;
    short jper = 0, jrem = 0, jj = 0;
    Boolean jus;

    SetRect(&r, g.textRect.left, y, g.textRect.right, y + L->height);
    if (erase)
        EraseRect(&r);
    if (L->flags & LF_PEND)
        return;     /* not wrapped yet: the callers prevent this */
    if (!printing && li > 0 && (g.lines[li - 1].flags & LF_CAP) && !(L->flags & LF_CAP) &&
        CapHangs(li - 1)) {             /* before GetPara, as below */
        DrawCapTail(li - 1, y - g.lines[li - 1].height);
        tailShown = true;
    }
    if (L->flags & LF_PAIR) {
        /* a dual dialogue stacked for want of room: a bar beside it */
        Rect bar;
        SetRect(&bar, g.colLeft - g.em, y, g.colLeft - g.em + 2, y + L->height);
        FillRect(&bar, &qd.gray);
    }

    LineParaRange(li, &s, &e);
    if (L->kind == PK_H1 && (L->flags & LF_FIRST))
        DrawChapterLabel(li, y, s);    /* before GetPara: it may reuse the cache */
    if (L->kind == PK_BOOK && (L->flags & LF_FIRST))
        DrawBookLabel(li, y, s);

    if ((L->kind == PK_CARD || L->kind == PK_BONE) && !ColourScreen()) {
        /* a card's note (or a script's boneyard), where grey letters would
           break up: a dotted bar in the margin beside it */
        Rect bar;
        SetRect(&bar, g.colLeft - g.em, y + 2, g.colLeft - g.em + 2, y + L->height - 2);
        FillRect(&bar, &qd.gray);
    }
    if (L->kind == PK_QUOTE) {
        Rect bar;
        SetRect(&bar, g.colLeft + g.em / 2, y, g.colLeft + g.em / 2 + 2, y + L->height);
        FillRect(&bar, &qd.gray);
    }

    pi = GetPara(s, e);
    plen = pi->end - pi->start;
    off = LineStart(li) - s;
    end = off + L->len;
    if (end > plen)
        end = plen;
    if ((L->flags & LF_CAP) && pi->capN > 0)
        DrawCap(li, y, pi, &r);

    jus = LineJustify(li, pi, off, end, &jt, &jper, &jrem);
    MoveTo(g.colLeft + L->x, y + L->base);
    k = off;
    mk = L->kind == PK_LIST ? pi->prefix - 2 : -1;      /* its marker */
    if (mk >= 0 && pi->ch[mk] != '-' && pi->ch[mk] != '*' && pi->ch[mk] != '+')
        mk = -1;
    while (k < end) {
        sty = pi->st[k] & mask;
        if (k == mk) {
            /* show list markers as bullets, in the marker's own width */
            SetRunStyle(sc, sty);
            GetPen(&pen);
            DrawChar((char)0xA5);
            MoveTo(pen.h + CharW(sc, pi->st[k], pi->ch[k]), pen.v);
            k++;
            continue;
        }
        m = k + 1;
        while (m < end && m != mk && (pi->st[m] & mask) == sty &&
               !(jus && pi->ch[m - 1] == ' ' && m - 1 < jt))
            m++;                        /* (justified: a run ends at a space) */
        if (sty == ST_FNCALL) {         /* a shut footnote: its number, raised */
            long num = 0;
            short q;
            Str255 ns;
            for (q = 0; q < pi->nFoot; q++)
                if (pi->footA[q] == k)
                    num = pi->footNum[q];
            GetPen(&pen);
            SetRunStyle(sc, 0);
            TextSize(g.fnSize[sc]);
            NumToString(num, ns);
            MoveTo(pen.h + 1, pen.v - g.ascent[sc] / 3);
            DrawString(ns);
            MoveTo(pen.h + g.fnW[sc], pen.v);
            k = m;
            continue;
        }
        if (sty & ST_HIDE) {            /* hidden markup takes no room */
            k = m;
            continue;
        }
        SetRunStyle(sc, sty);
        if ((L->kind == PK_CARD || L->kind == PK_SECTION || L->kind == PK_SYNOPSIS ||
             (g.script && (sty & ST_BONE))) && ColourScreen())
            TextMode(grayishTextOr);    /* a card's note: grey, like NEO's ghosts
                                           (and a script's notes to the writer) */
        GetPen(&pen);
        if ((sty & ST_ITALIC) && !(sty & ST_MARK)) {
            Move(-g.italicShift[sc], 0);
            DrawText(pi->ch + k, 0, (short)(m - k));
            Move(g.italicShift[sc], 0);
        } else
            DrawText(pi->ch + k, 0, (short)(m - k));
        if ((sty & (ST_STRIKE | ST_UNDER)) && !(sty & ST_MARK)) {
            /* the Mac has no strikethrough face, so draw the line, and
               the underline too (QuickDraw's breaks under descenders);
               trailing spaces are left without */
            Point end2;
            long t = m;
            short w = 0, ly;
            GetPen(&end2);
            while (t > k && pi->ch[t - 1] == ' ')
                w += CharW(sc, pi->st[--t], ' ');
            if (end2.h - w > pen.h) {
                if (sty & ST_STRIKE) {
                    ly = pen.v - g.ascent[sc] / 3;
                    MoveTo(pen.h, ly);
                    LineTo(end2.h - w - 1, ly);
                }
                if (sty & ST_UNDER) {
                    ly = pen.v + 1;
                    MoveTo(pen.h, ly);
                    LineTo(end2.h - w - 1, ly);
                }
            }
            MoveTo(end2.h, end2.v);
        }
        if (sty & ST_ITPAD)
            Move(g.italicPad[sc], 0);
        if (jus && m - 1 < jt && pi->ch[m - 1] == ' ' && !(sty & ST_CODE) &&
            CharW(sc, pi->st[m - 1], ' ') > 0)
            Move(jper + (jj++ < jrem), 0);
        k = m;
    }
    SetRunStyle(SC_BODY, 0);
    TextMode(srcOr);
    if (pi->nNotes > 0)
        DrawNotes(li, y, pi, s, off, end);
    if ((L->flags & LF_LAST) && s == g.rideStart)
        DrawRide(li, y);

    if (GhostShows() && LineOfPos(ghostPos) == li)
        DrawGhost(li, y, sc);
    if (g.selStart != g.selEnd)
        InvertLinePart(li, y, g.selStart, g.selEnd);
    else if (g.caretOn && LineOfPos(g.selStart) == li) {
        g.caretOn = false;          /* the erase removed it; draw it again */
        ClipAll();
        XorCaret();
        g.caretOn = true;
        ClipText();
    }
}

/* Line li with its top at y, in the current port (print.c) */
void DrawOneLineAt(long li, short y)
{
    printing = true;
    DrawOneLine(li, y);
    printing = false;
}

/* Wraps any placeholders on screen (see "lazy layout" in layout.c). Only
   lines below the top line can change, so line numbers held by callers
   for lines on screen stay valid. */
static void LayoutScreen(void)
{
    if (g.nPend)
        LayoutFwd(g.top, g.textRect.bottom - g.textRect.top);
}

/* Draws every line that touches the band [y0, y1) of the text area. */
void DrawBand(short y0, short y1)
{
    short y = g.textRect.top + TOPM;
    long i;
    Rect r;

    LayoutScreen();
    ClipText();
    if (y0 < y) {
        SetRect(&r, g.textRect.left, g.textRect.top, g.textRect.right, y);
        EraseRect(&r);
    }
    for (i = g.top; i < g.nLines && y < g.textRect.bottom; i++) {
        short h = g.lines[i].height;
        if (y + h > y0 && y < y1) {
            DrawOneLine(i, y);
            while ((g.lines[i].flags & LF_DUAL) && i + 1 < g.nLines &&
                   (g.lines[i + 1].flags & LF_DUAL)) {
                y += h;                 /* the pair drew all its lines */
                h = g.lines[++i].height;
            }
        }
        y += h;
    }
    if (y < g.textRect.bottom && y < y1) {
        SetRect(&r, g.textRect.left, y > y0 ? y : y0, g.textRect.right, g.textRect.bottom);
        EraseRect(&r);
    }
    ClipAll();
}

void DrawAll(void)
{
    if (!g.win)
        return;
    if (g.outline)
        CardsDraw();
    else {
        tailShown = false;
        DrawBand(g.textRect.top, g.textRect.bottom);
    }
    SideDraw(true);
    DrawStatus(true);
}

/* Must line i be drawn again after the one before it: is a drop cap's tail
   on it, or was there one that may have gone? */
static Boolean TailMoved(long i)
{
    if (i < 1 || i >= g.nLines || g.script)
        return false;
    if (tailShown && ((g.lines[i - 1].flags & LF_FIRST) ||
                      (i > 1 && (g.lines[i - 2].flags & LF_FIRST))))
        return true;
    return CapHangs(i - 1);
}

void DrawLineRange(long a, long b)
{
    short y = g.textRect.top + TOPM;
    long i;
    Boolean tail = false;               /* the line after b too */
    if (b < g.top)
        return;
    LayoutScreen();
    ClipText();
    for (i = g.top; i < g.nLines && y < g.textRect.bottom; i++) {
        if (i == b && TailMoved(b + 1))
            tail = true;
        if (i >= a && (i <= b || tail)) {
            DrawOneLine(i, y);
            while ((g.lines[i].flags & LF_DUAL) && i + 1 < g.nLines &&
                   (g.lines[i + 1].flags & LF_DUAL)) {
                y += g.lines[i].height; /* the pair drew all its lines */
                i++;
            }
        }
        if (i > b || (i == b && !tail))
            break;
        y += g.lines[i].height;
    }
    ClipAll();
}

void DrawLinesFrom(long a)
{
    short y;
    if (a < g.top)
        a = g.top;
    y = LineTopY(a);
    if (y < g.textRect.bottom)
        DrawBand(y, g.textRect.bottom);
}

/* Slide the text below y0 by dy pixels: used when a paragraph gains or
   loses lines, so the unchanged text after it moves instead of redrawing.
   Returns the top of the strip uncovered at the bottom (or textRect.bottom). */
short ShiftBelow(short y0, short dy)
{
    Rect r = g.textRect;
    RgnHandle rgn;

    if (y0 < r.top)
        y0 = r.top;
    if (dy == 0)
        return r.bottom;
    if (y0 >= r.bottom) {
        /* nothing on screen to slide; if the text above got shorter, what
           comes after it now shows from y0 + dy down */
        if (dy < 0 && y0 + dy < r.bottom)
            return y0 + dy > r.top ? y0 + dy : r.top;
        return r.bottom;
    }
    /* ScrollRect loses what it moves out of r: sliding up, r has to reach
       up to where the text goes */
    r.top = dy < 0 ? y0 + dy : y0;
    if (r.top < g.textRect.top)
        r.top = g.textRect.top;
    rgn = NewRgn();
    ClipText();
    ScrollRect(&r, 0, dy, rgn);
    ClipAll();
    DisposeRgn(rgn);
    return dy < 0 ? r.bottom + dy : r.bottom;
}

/* ---------------------------------------------------------------- status */

static void AppendC(Str255 s, const char *c)
{
    while (*c && s[0] < 255)
        s[++s[0]] = (unsigned char)*c++;
}

static void AppendNum(Str255 s, long n)
{
    char tmp[16];
    int len = 0, i, digits = 0;
    if (n < 0)
        n = 0;
    do {
        if (digits && digits % 3 == 0)
            tmp[len++] = ',';
        tmp[len++] = (char)('0' + n % 10);
        n /= 10;
        digits++;
    } while (n > 0);
    for (i = len - 1; i >= 0 && s[0] < 255; i--)
        s[++s[0]] = (unsigned char)tmp[i];
}

void DrawStatus(Boolean force)
{
    Str255 left, right;
    long idx, numbered = 0, i, sprintDone, sprintOf;
    Boolean sprinting;
    const unsigned char *note;
    short w;
    Rect r;
    GrafPtr old;

    if (!g.win || g.statusRect.bottom - g.statusRect.top < 15)
        return;                         /* hidden, in full screen */
    left[0] = 0;
    right[0] = 0;

    RebuildChapters();
    idx = ChapterOfLine(LineOfPos(g.selStart));
    {
        long from = 0, to = g.nChaps;
        if (g.omni && g.nBooks > 0) {
            /* an omnibus: the book's title first, its chapters counted
               alone; on the title itself, the title alone */
            long li = LineOfPos(g.selStart), s, e;
            short b = -1;
            ParaInfo *pi;
            for (i = 0; i < g.nBooks; i++)
                if (g.bookLines[i] <= li)
                    b = (short)i;
            if (b >= 0) {
                LineParaRange(g.bookLines[b], &s, &e);
                pi = GetPara(s, e);
                for (i = pi->prefix; i < e - s && left[0] < 28; i++)
                    left[++left[0]] = pi->ch[i];
                from = g.bookFirst[b];
                to = b + 1 < g.nBooks ? g.bookFirst[b + 1] : g.nChaps;
                if (idx < from)
                    idx = -1;
                if (BufAt(ParaStart(g.selStart)) == kBookMark)
                    idx = -2;
                else
                    AppendC(left, "  \xA5  ");
            }
        }
        for (i = from; i < to; i++)
            if (g.chaps[i].number > numbered)
                numbered = g.chaps[i].number;
    }
    if (g.script) {                     /* "Scene 3 of 40  *  Page 12 of 110" */
        if (idx == -2)
            ;                           /* a script's title, in an omnibus */
        else if (idx < 0)
            AppendC(left, g.nChaps ? "Opening" : "No scenes yet");
        else {
            AppendC(left, "Scene ");
            AppendNum(left, g.chaps[idx].number);
            AppendC(left, " of ");
            AppendNum(left, numbered);
        }
        if (ScriptPages() > 0) {
            long of, pg = ScriptPageAt(g.selStart, &of);
            AppendC(left, "   \xA5   Page ");
            AppendNum(left, pg);
            AppendC(left, " of ");
            AppendNum(left, of);
        }
    } else if (idx == -2) {
        ;
    } else if (idx < 0) {
        AppendC(left, g.nChaps ? "Opening" : "No chapters yet");
    } else if (g.chaps[idx].number == 0) {
        long s, e;
        ParaInfo *pi;
        LineParaRange(g.chaps[idx].line, &s, &e);
        pi = GetPara(s, e);
        for (i = pi->prefix; i < e - s && left[0] < 40; i++)
            left[++left[0]] = pi->ch[i];
    } else {
        AppendC(left, "Chapter ");
        AppendNum(left, g.chaps[idx].number);
        AppendC(left, " of ");
        AppendNum(left, numbered);
    }

    sprinting = SprintHere(&sprintDone, &sprintOf);   /* may end it, with a note */
    note = SprintNote();
    if (note) {
        memcpy(right, note, note[0] + 1);   /* a sprint's passing message */
    } else if (g.wordsPending) {
        AppendC(right, "Counting words\xC9");     /* just after opening */
    } else {
        if (g.script) {                 /* a script: its running time */
            Str255 t;
            if (ScriptPages() > 0) {
                ScriptTime(t);
                memcpy(right + 1 + right[0], t + 1, t[0]);
                right[0] += t[0];
                AppendC(right, "   \xA5   ");
            }
        } else {
        AppendNum(right, g.words);
        AppendC(right, g.words == 1 ? " word   \xA5   " : " words   \xA5   ");
        }
        if (sprinting) {
            AppendC(right, "Sprint ");
            AppendNum(right, sprintDone);
            AppendC(right, " of ");
            AppendNum(right, sprintOf);
        } else {
            AppendC(right, "Today ");
            AppendNum(right, TodayWords());
            if (g.goal > 0) {
                AppendC(right, " of ");
                AppendNum(right, g.goal);
                if (TodayWords() >= g.goal)
                    AppendC(right, "  \xC3");
            }
        }
    }

    if (!force && g.statusCache[0] == left[0] + right[0] + 1 &&
        memcmp(g.statusCache + 1, left + 1, left[0]) == 0 &&
        memcmp(g.statusCache + 2 + left[0], right + 1, right[0]) == 0)
        return;
    memcpy(g.statusCache + 1, left + 1, left[0]);
    g.statusCache[1 + left[0]] = '|';
    memcpy(g.statusCache + 2 + left[0], right + 1, right[0]);
    g.statusCache[0] = left[0] + right[0] + 1;

    GetPort(&old);                      /* the Library may be in front */
    SetPort(g.win);
    ClipAll();
    PageColors();
    r = g.statusRect;
    EraseRect(&r);
    MoveTo(r.left, r.top);
    LineTo(r.right, r.top);
    TextFont(kFontIDGeneva);
    TextSize(9);
    TextFace(0);
    MoveTo(r.left + 8, r.bottom - 4);
    DrawString(left);
    w = StringWidth(right);
    MoveTo(r.right - 8 - w, r.bottom - 4);
    DrawString(right);
    PlainColors();
    SetRunStyle(SC_BODY, 0);
    SetPort(old);
}

/* ---------------------------------------------------------------- scrolling */

long MaxTop(void)
{
    short viewH = g.textRect.bottom - g.textRect.top - TOPM, h = 0;
    long i;
    if (g.typewriter)
        return g.nLines > 0 ? g.nLines - 1 : 0;
    if (g.nPend)
        LayoutBack(g.nLines, viewH + 1);    /* the last screen must be real */
    for (i = g.nLines - 1; i >= 0; i--) {
        h += g.lines[i].height;
        if (h > viewH)
            return i + 1;
    }
    return 0;
}

long PageLines(void)
{
    short viewH = g.textRect.bottom - g.textRect.top - TOPM, h = 0;
    long i, n = 0;
    for (i = g.top; i < g.nLines; i++) {
        h += g.lines[i].height;
        if (h > viewH)
            break;
        n++;
    }
    return n > 1 ? n - 1 : 1;
}

void UpdateScrollbar(void)
{
    long mt = MaxTop();
    short max, val;
    if (!g.vbar)
        return;
    if (g.outline) {
        CardsScrollbar();
        return;
    }
    if (mt > 32000) {
        max = 32000;
        val = (short)((g.top * 32000.0) / mt);
    } else {
        max = (short)mt;
        val = (short)g.top;
    }
    if (GetControlMaximum(g.vbar) != max)
        SetControlMaximum(g.vbar, max);
    if (GetControlValue(g.vbar) != val)
        SetControlValue(g.vbar, val);
}

void ScrollTo(long newTop)
{
    long mt = MaxTop(), i;
    short viewH = g.textRect.bottom - g.textRect.top;
    long d = 0;
    RgnHandle rgn;
    Rect r;

    if (newTop > mt)
        newTop = mt;
    if (newTop < 0)
        newTop = 0;
    if (g.nPend) {
        /* wrap the screen to come; any lines between it and the current
           top shift g.top along with them, which keeps d below right */
        while (newTop > 0 && (g.lines[newTop].flags & (LF_PEND | LF_FIRST)) == LF_PEND)
            newTop--;
        LayoutFwd(newTop, viewH);
    }
    if (newTop == g.top) {
        UpdateScrollbar();
        return;
    }
    HideCaret();
    if (newTop > g.top) {
        for (i = g.top; i < newTop && d < viewH; i++)
            d += g.lines[i].height;
    } else {
        for (i = newTop; i < g.top && d < viewH; i++)
            d += g.lines[i].height;
        d = -d;
    }
    g.top = newTop;

    if (d > -(viewH - TOPM) && d < viewH - TOPM) {
        r = g.textRect;
        rgn = NewRgn();
        ClipText();                 /* and the page's colour to fill with */
        ScrollRect(&r, 0, (short)-d, rgn);
        ClipAll();
        DisposeRgn(rgn);
        if (d > 0) {
            /* the top margin received pixels scrolled up from below */
            DrawBand(g.textRect.top, g.textRect.top + TOPM);
            DrawBand(g.textRect.bottom - (short)d, g.textRect.bottom);
        } else
            DrawBand(g.textRect.top, g.textRect.top + TOPM + (short)(-d));
    } else {
        DrawBand(g.textRect.top, g.textRect.bottom);
    }
    UpdateScrollbar();
    DrawStatus(false);
}

/* Scrolls by n lines. Wraps placeholders above first, so that scrolling
   up moves by real lines. */
void ScrollBy(long n)
{
    if (n < 0 && g.nPend)
        LayoutBack(g.top, (g.textRect.bottom - g.textRect.top) + (-n) * (long)g.lineH[SC_H1]);
    ScrollTo(g.top + n);
}

/* Scrolls so the line holding pos is about px pixels down the page. */
void ShowNear(long pos, short px)
{
    long li, i;
    short viewH = g.textRect.bottom - g.textRect.top - TOPM, h = 0;

    if (g.nPend)
        LayoutAround(pos, viewH);
    li = LineOfPos(pos);
    for (i = li; i >= 0; i--) {
        h += g.lines[i].height;
        if (h > px)
            break;
    }
    ScrollTo(i < 0 ? 0 : i + 1 > li ? li : i + 1);
}

void EnsureVisible(long pos)
{
    long li, i;
    short viewH = g.textRect.bottom - g.textRect.top - TOPM, h = 0;

    if (g.nPend)
        LayoutAround(pos, viewH);
    li = LineOfPos(pos);

    if (g.typewriter) {
        for (i = li; i >= 0; i--) {
            h += g.lines[i].height;
            if (h > viewH / 2)
                break;
        }
        ScrollTo(i < 0 ? 0 : i + 1 > li ? li : i + 1);
        return;
    }
    if (li < g.top) {
        ScrollTo(li);
        return;
    }
    if (li - g.top < 400) {
        for (i = g.top; i <= li; i++)
            h += g.lines[i].height;
        if (h <= viewH)
            return;
    }
    h = 0;
    for (i = li; i >= 0; i--) {
        if (h + g.lines[i].height > viewH)
            break;
        h += g.lines[i].height;
    }
    ScrollTo(i + 1);
}

pascal void ScrollAction(ControlHandle c, short part)
{
    long page;
    (void)c;
    if (g.outline) {
        CardsScrollPart(part);
        return;
    }
    page = PageLines();
    switch (part) {
    case kControlUpButtonPart:   ScrollBy(-1);    break;
    case kControlDownButtonPart: ScrollBy(1);     break;
    case kControlPageUpPart:     ScrollBy(-page); break;
    case kControlPageDownPart:   ScrollBy(page);  break;
    }
}
