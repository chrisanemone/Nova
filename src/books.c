/*
 * books.c - several books open at once.
 *
 * g holds the per-book fields (everything before fontNum, kBookBytes) of
 * one book, normally the one whose window is in front. Each other open
 * book is kept in a block of its own and swapped in with BookUse when its
 * window comes to the front, or briefly for background work (laying out,
 * counting words, autosaving) and for drawing its window.
 */
#include "nova.h"

static Ptr   saved[kMaxBooks];      /* one block per open book */
static short nBooks;
static short cur = -1;              /* the book now in g */

short BookCount(void)   { return nBooks; }
short BookCurrent(void) { return cur; }

Globals *BookPeek(short i)
{
    if (i == cur)
        return &g;
    return (Globals *)saved[i];     /* only fields before fontNum are valid */
}

WindowPtr BookWindow(short i)
{
    return BookPeek(i)->win;
}

short BookOfWindow(WindowPtr w)
{
    short i;
    if (!w)
        return -1;
    for (i = 0; i < nBooks; i++)
        if (BookWindow(i) == w)
            return i;
    return -1;
}

void BookUse(short i)
{
    if (i == cur || i < 0 || i >= nBooks)
        return;
    if (cur >= 0)
        BlockMove(&g, saved[cur], kBookBytes);
    BlockMove(saved[i], &g, kBookBytes);
    cur = i;
    ParaCacheFlush();
    if (g.win)
        SetPort(g.win);
}

Boolean BookAdd(void)
{
    Ptr p;
    if (nBooks >= kMaxBooks) {
        ErrorAlert("Nova can only have nine books open at once. "
                   "Close one first.", 0);
        return false;
    }
    p = NewPtrClear(kBookBytes);
    if (!p) {
        ErrorAlert("There isn't enough memory to open another book. "
                   "Close a book, or give Nova more memory in its Get Info window.", 0);
        return false;
    }
    if (cur >= 0)
        BlockMove(&g, saved[cur], kBookBytes);
    saved[nBooks] = p;
    cur = nBooks++;
    memset(&g, 0, kBookBytes);
    g.revealStart = -1;
    g.dotPara = -1;
    g.fnOpen = -1;
    g.rideStart = g.ridePara = -1;
    ParaCacheFlush();
    return true;
}

void BookRemove(void)
{
    short i;
    if (cur < 0)
        return;
    DisposePtr(saved[cur]);
    for (i = cur; i < nBooks - 1; i++)
        saved[i] = saved[i + 1];
    nBooks--;
    cur = -1;
    memset(&g, 0, kBookBytes);
    g.revealStart = -1;
    g.dotPara = -1;
    g.fnOpen = -1;
    g.rideStart = g.ridePara = -1;
    ParaCacheFlush();
}

/* Makes the book in the front window the one in g. Leaves g alone when
   a desk accessory or dialog is in front. */
void BookUseFront(void)
{
    WindowPtr w = FrontWindow();
    short i = BookOfWindow(w);
    if (i >= 0)
        BookUse(i);
    else if (!w && cur < 0 && nBooks > 0)
        BookUse(0);
}
