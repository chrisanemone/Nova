/*
 * ride.c - the card's note rides along (NEO's "the note walks ahead")
 *
 * While the caret is in a section whose card has a note (the <!-- note -->
 * paragraph under its chapter heading or ***), the paragraph being written
 * gets room under its last line, and the note is drawn there: small and
 * grey (on black and white, black beside a dotted bar), with a Dismiss
 * button. It's never in the text: layout adds the room (WrapPara, for the
 * paragraph at g.rideStart) and DrawOneLine draws it. Leave the section and
 * it waits; come back and it's there, until it's dismissed. A dismissed
 * note is remembered by a hash of its words, in the book's resource fork
 * ('FOrd'), so a note rewritten on its card rides again.
 */
#include "nova.h"

#define kRideFont   3       /* Geneva */
#define kRideSize   9
#define kRideLineH  11
#define kRideMaxLines 4
#define kRidePad    4

/* ---------------------------------------------------------------- finding it */

/* The kind of paragraph [s, e). */
static int KindOf(long s, long e)
{
    short pre;
    return ParaKind(s, e, &pre);
}

/* The note of the section holding paragraph ps into t (a Pascal string,
   words only). False if it has none, or ps isn't writing. */
static Boolean NoteFor(long ps, Str255 t)
{
    long len = BufLen(), q, e, from, limit = 65536L;
    int k = KindOf(ps, ParaEnd(ps));

    if (k == PK_H1 || k == PK_BREAK || k == PK_CARD)
        return false;
    /* back to the heading or *** that opens its section */
    q = ps;
    from = 0;
    while (q > 0 && limit > 0) {
        long p = ParaStart(q - 1);
        limit -= q - p;
        k = KindOf(p, q - 1);
        if (k == PK_H1 || k == PK_BREAK) {
            from = q;       /* the paragraph after it */
            break;
        }
        q = p;
    }
    if (limit <= 0)
        return false;
    /* its note: the first paragraph after the opening that isn't empty */
    for (q = from; q < ps && q <= len; q = e + 1) {
        e = ParaEnd(q);
        k = KindOf(q, e);
        if (k == PK_EMPTY)
            continue;
        if (k != PK_CARD)
            return false;
        {
            long a = q + 4, b = e, n;
            while (b > a && BufAt(b - 1) == ' ')
                b--;
            b -= 3;                         /* the "-->" */
            while (a < b && BufAt(a) == ' ')
                a++;
            while (b > a && BufAt(b - 1) == ' ')
                b--;
            n = b - a;
            if (n <= 0)
                return false;
            if (n > 250)
                n = 250;
            BufCopy(a, n, t + 1);
            t[0] = (unsigned char)n;
            return true;
        }
    }
    return false;
}

static unsigned long Hash(ConstStr255Param t)
{
    unsigned long h = 2166136261UL;
    short i;
    for (i = 1; i <= t[0]; i++)
        h = (h ^ t[i]) * 16777619UL;
    return h ? h : 1;
}

static Boolean Dismissed(unsigned long h)
{
    short i;
    for (i = 0; i < g.nDismissed; i++)
        if (g.dismissed[i] == h)
            return true;
    return false;
}

/* ---------------------------------------------------------------- its room */

static short DismissW(void)
{
    return StringWidth("\pDismiss") + 12;
}

/* Breaks the note into lines of at most w pixels; draws them from (x, y)
   if draw. Returns how many lines (at most kRideMaxLines). */
static short WrapNote(short x, short y, short w, Boolean draw)
{
    unsigned char *t = g.rideText + 1;
    short n = g.rideText[0], at = 0, lines = 0;

    while (at < n && lines < kRideMaxLines) {
        short end = at, lastSpace = -1, width = 0;
        while (end < n) {
            width += CharWidth(t[end]);
            if (width > w)
                break;
            if (t[end] == ' ')
                lastSpace = end;
            end++;
        }
        if (end < n && lastSpace > at)
            end = lastSpace;
        if (end == at)
            end = at + 1;
        if (draw) {
            Boolean more = lines == kRideMaxLines - 1 && end < n;
            MoveTo(x, y + lines * kRideLineH);
            DrawText(t, at, end - at);
            if (more)
                DrawChar((char)0xC9);       /* ... */
        }
        lines++;
        at = end;
        while (at < n && t[at] == ' ')
            at++;
    }
    return lines;
}

static short Room(void)
{
    short lines, f = qd.thePort->txFont, sz = qd.thePort->txSize;
    Style face = qd.thePort->txFace;
    TextFont(kRideFont);
    TextSize(kRideSize);
    TextFace(0);
    lines = WrapNote(0, 0, g.colWidth - DismissW() - 8, false);
    TextFont(f);
    TextSize(sz);
    TextFace(face);
    return 2 * kRidePad + lines * kRideLineH + kRidePad;
}

/* ---------------------------------------------------------------- following the caret */

/* Moves the room to paragraph to (-1: none), its note in t. */
static void SetRide(long to, ConstStr255Param t)
{
    long old = g.rideStart;
    Boolean same = to == old && to >= 0 && t && EqualString(t, g.rideText, true, true);

    if (same || (to < 0 && old < 0))
        return;
    if (to >= 0)
        memcpy(g.rideText, t, t[0] + 1);
    else
        g.rideText[0] = 0;
    g.rideStart = to;
    if (to >= 0)
        g.rideH = Room();
    HideCaret();
    if (old >= 0 && old <= BufLen() && old != to)
        RelayoutPara(ParaStart(old));
    if (to >= 0)
        RelayoutPara(to);
    UpdateScrollbar();
    EnsureVisible(g.selStart);
}

/* Called from the event loop; cheap when the caret's paragraph hasn't
   changed. */
void UpdateRide(void)
{
    long ps;
    Str255 t;

    if (!g.win || g.outline || g.nLines == 0)
        return;
    ps = g.selStart == g.selEnd ? ParaStart(g.selStart) : -1;
    if (ps == g.ridePara)
        return;
    g.ridePara = ps;
    if (ps >= 0 && NoteFor(ps, t) && !Dismissed(Hash(t)))
        SetRide(ps, t);
    else
        SetRide(-1, NULL);
}

/* The notes may have changed (the outline was shown): look again. */
void RideAgain(void)
{
    g.ridePara = -2;
}

/* ---------------------------------------------------------------- drawing it */

/* The Dismiss button of the note under line li (its top at y). */
static void ButtonRect(long li, short y, Rect *r)
{
    TLine *L = &g.lines[li];
    short top = y + L->height - g.rideH + kRidePad;
    short right = g.colLeft + g.colWidth;
    SetRect(r, right - DismissW(), top, right, top + kRideLineH + 4);
}

void DrawRide(long li, short y)
{
    TLine *L = &g.lines[li];
    short top = y + L->height - g.rideH + kRidePad;
    Rect b;
    Boolean colour = ColourScreen();

    TextFont(kRideFont);
    TextSize(kRideSize);
    TextFace(0);
    if (colour)
        TextMode(grayishTextOr);
    WrapNote(g.colLeft, top + 9, g.colWidth - DismissW() - 8, true);
    if (!colour) {
        Rect bar;
        SetRect(&bar, g.colLeft - g.em, top, g.colLeft - g.em + 2, y + L->height - kRidePad);
        FillRect(&bar, &qd.gray);
    }
    ButtonRect(li, y, &b);
    MoveTo(b.left + 6, b.top + 10);
    DrawString("\pDismiss");
    TextMode(srcOr);
    if (colour)
        PenPat(&qd.gray);
    FrameRoundRect(&b, 8, 8);
    PenNormal();
    SetRunStyle(SC_BODY, 0);
}

/* ---------------------------------------------------------------- dismissing it */

/* A click at pt on the page: true if it was the note's Dismiss button. */
Boolean RideClick(Point pt)
{
    long li;
    short y;
    Rect b;
    Boolean in = true, was;

    if (g.rideStart < 0 || g.outline)
        return false;
    li = LineOfPos(ParaEnd(g.rideStart));
    if (li < g.top || li >= g.nLines || !(g.lines[li].flags & LF_LAST))
        return false;
    y = LineTopY(li);
    TextFont(kRideFont);
    TextSize(kRideSize);
    ButtonRect(li, y, &b);
    SetRunStyle(SC_BODY, 0);
    if (!PtInRect(pt, &b))
        return false;
    /* a button: dark while the mouse is down inside it */
    InsetRect(&b, 1, 1);
    ClipRect(&g.textRect);
    InvertRoundRect(&b, 8, 8);
    while (StillDown()) {
        Point now;
        GetMouse(&now);
        was = in;
        in = PtInRect(now, &b);
        if (in != was)
            InvertRoundRect(&b, 8, 8);
    }
    if (in)
        InvertRoundRect(&b, 8, 8);
    ClipRect(&g.win->portRect);
    if (!in)
        return true;

    if (g.nDismissed == kMaxDismissed) {
        memmove(g.dismissed, g.dismissed + 1, (kMaxDismissed - 1) * sizeof(unsigned long));
        g.nDismissed--;
    }
    g.dismissed[g.nDismissed++] = Hash(g.rideText);
    SetRide(-1, NULL);
    if (g.hasFile)
        WriteState(&g.spec);
    return true;
}
