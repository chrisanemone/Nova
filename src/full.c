/*
 * full.c - full screen: the menu bar hidden, and every Nova window (the
 * books and the Library) filling the main screen, its title bar pushed
 * off the top. Window > Full Screen, Command-Shift-F or Command-Return as
 * in NEO; Escape leaves. Not remembered: Nova always opens in windows.
 *
 * System 7 has no call to hide the menu bar (HideMenuBar came with Mac OS
 * 8.5), so it is done as games of the time did: the menu bar's height in
 * low memory set to 0, and its strip added to the desktop's region
 * (GrayRgn) so the windows may draw there. Both are shared by every
 * program, so the bar comes back whenever Nova goes into the background
 * and before it quits. The pointer at the top of the screen shows the
 * bar for the menus (FullIdle), as Mac OS 8.5's HideMenuBar does.
 */
#include "nova.h"
#include <LowMem.h>

static Boolean on;          /* full screen chosen */
static Boolean hidden;      /* the bar hidden now */
static short barH;          /* its height when hidden */
static RgnHandle barRgn;    /* its strip, while hidden */
static Boolean peek;        /* shown for now: the pointer is at the top */

Boolean FullScreen(void) { return on; }

short MenuBarHeight(void)
{
    return hidden ? barH : LMGetMBarHeight();
}

/* the rectangle, in global coordinates, of a window's content */
void FullWindowRect(Rect *r)
{
    *r = qd.screenBits.bounds;
    if (on)
        return;
    r->top += MenuBarHeight() + 19;
    r->left += 3;
    r->right -= 3;
    r->bottom -= 3;
}

/* w moved and sized to the rectangle above */
void FullFit(WindowPtr w)
{
    Rect r;
    GrafPtr save;
    if (!w)
        return;
    FullWindowRect(&r);
    MoveWindow(w, r.left, r.top, false);
    SizeWindow(w, r.right - r.left, r.bottom - r.top, true);
    /* the drawing code leaves the clip at the old size (ClipRect to the
       portRect); the scroll bars would be cut off at it */
    GetPort(&save);
    SetPort(w);
    ClipRect(&w->portRect);
    SetPort(save);
}

void FullHideBar(void)
{
    Rect r;
    RgnHandle gray = LMGetGrayRgn();
    if (hidden || !on)
        return;
    barRgn = NewRgn();
    if (!barRgn)
        return;
    barH = LMGetMBarHeight();
    r = qd.screenBits.bounds;
    r.bottom = r.top + barH;
    RectRgn(barRgn, &r);
    peek = false;
    LMSetMBarHeight(0);
    UnionRgn(gray, barRgn, gray);
    hidden = true;
    /* the windows under the strip now see it, and draw it */
    PaintBehind(LMGetWindowList(), barRgn);
    CalcVisBehind(LMGetWindowList(), barRgn);
}

void FullShowBar(void)
{
    RgnHandle gray = LMGetGrayRgn();
    if (!hidden)
        return;
    LMSetMBarHeight(barH);
    DiffRgn(gray, barRgn, gray);
    hidden = false;
    CalcVisBehind(LMGetWindowList(), barRgn);
    DisposeRgn(barRgn);
    barRgn = NULL;
    DrawMenuBar();
}

void FullSet(Boolean want)
{
    if (want == on)
        return;
    if (want) {
        on = true;
        FullHideBar();
    } else {
        FullShowBar();
        on = false;
        peek = false;
    }
}

/* Each pass of the event loop, Nova in front: the pointer at the very
   top of the screen shows the bar (a click there is then a menu click, as
   ever); moved below it, the bar hides again. Only the top few pixels, so
   that a click just under them still reaches the window: the scroll
   bar's arrow, the sidebar's tabs. */
#define kEdge 3
void FullIdle(void)
{
    Point p;
    if (!on)
        return;
    GetMouse(&p);
    LocalToGlobal(&p);
    if (hidden && p.v < kEdge) {
        FullShowBar();
        peek = true;
    } else if (peek && !hidden && p.v >= barH) {
        FullHideBar();
    }
}

/* ---------------------------------------------------------------- sized windows

   Out of full screen, the books and the Library can be sized (the size
   box) and zoomed. The zoom box goes between the screen (FullWindowRect)
   and the size chosen. */

#define kMinW 320
#define kMinH 200

/* w's content in global coordinates */
void WindowRectOf(WindowPtr w, Rect *r)
{
    GrafPtr save;
    GetPort(&save);
    SetPort(w);
    *r = w->portRect;
    LocalToGlobal((Point *)&r->top);
    LocalToGlobal((Point *)&r->bottom);
    SetPort(save);
}

/* r kept on the screen and no bigger than it (a size chosen on a bigger
   screen), and no smaller than a window can be */
void FitRect(Rect *r)
{
    Rect f;
    short w = r->right - r->left, h = r->bottom - r->top;
    FullWindowRect(&f);
    if (w > f.right - f.left)
        w = f.right - f.left;
    if (h > f.bottom - f.top)
        h = f.bottom - f.top;
    if (w < kMinW)
        w = kMinW;
    if (h < kMinH)
        h = kMinH;
    if (r->left > f.right - w)
        r->left = f.right - w;
    if (r->left < f.left)
        r->left = f.left;
    if (r->top > f.bottom - h)
        r->top = f.bottom - h;
    if (r->top < f.top)
        r->top = f.top;
    r->right = r->left + w;
    r->bottom = r->top + h;
}

/* the zoom box's two sizes: the screen, and the window as it is */
void ZoomStates(WindowPtr w)
{
    WStateDataHandle h = (WStateDataHandle)((WindowPeek)w)->dataHandle;
    Rect f;
    if (!h)
        return;
    FullWindowRect(&f);
    (**h).stdState = f;
    WindowRectOf(w, &(**h).userState);
}

/* w moved and sized to r (global) */
void WindowTo(WindowPtr w, const Rect *r)
{
    GrafPtr save;
    MoveWindow(w, r->left, r->top, false);
    SizeWindow(w, r->right - r->left, r->bottom - r->top, true);
    GetPort(&save);
    SetPort(w);
    ClipRect(&w->portRect);
    SetPort(save);
    ZoomStates(w);
}

/* The size box dragged: true if w changed size. */
Boolean WindowGrow(WindowPtr w, Point where)
{
    Rect lim;
    long sz;
    FullWindowRect(&lim);
    SetRect(&lim, kMinW, kMinH, lim.right - lim.left + 1, lim.bottom - lim.top + 1);
    sz = GrowWindow(w, where, &lim);
    if (!sz)
        return false;
    SizeWindow(w, LoWord(sz), HiWord(sz), true);
    {
        GrafPtr save;
        GetPort(&save);
        SetPort(w);
        ClipRect(&w->portRect);
        InvalRect(&w->portRect);
        SetPort(save);
    }
    ZoomStates(w);
    return true;
}

/* The zoom box clicked: true if w changed size. */
Boolean WindowZoom(WindowPtr w, Point where, short part)
{
    GrafPtr save;
    WStateDataHandle h = (WStateDataHandle)((WindowPeek)w)->dataHandle;
    if (!TrackBox(w, where, part))
        return false;
    if (h) {                            /* the screen may have changed */
        Rect f;
        FullWindowRect(&f);
        (**h).stdState = f;
    }
    GetPort(&save);
    SetPort(w);
    EraseRect(&w->portRect);
    ZoomWindow(w, part, false);
    ClipRect(&w->portRect);
    InvalRect(&w->portRect);
    SetPort(save);
    return true;
}

/* the size box in w's corner (not in full screen, where nothing sizes) */
void DrawGrow(WindowPtr w)
{
    Rect r;
    RgnHandle clip;
    GrafPtr save;
    if (on || !w)
        return;
    GetPort(&save);
    SetPort(w);
    clip = NewRgn();
    if (clip) {
        GetClip(clip);
        r = w->portRect;
        r.left = r.right - 15;
        r.top = r.bottom - 15;
        ClipRect(&r);
        DrawGrowIcon(w);
        SetClip(clip);
        DisposeRgn(clip);
    }
    SetPort(save);
}
