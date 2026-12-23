/*
 * scriptprint.c - File > Print for a script: its options, and its pages
 * (set by script.c) drawn in Courier 12 on US letter: 1.5 inches in from
 * the left, an inch down, a line every 12 points.
 */
#include "nova.h"

/* A key or a click waiting: the page count gives way (script.c) */
Boolean ScriptUserWaiting(void)
{
    EventRecord ev;
    return EventAvail(keyDownMask | autoKeyMask | mDownMask, &ev);
}

/* ---------------------------------------------------------------- File > Print */

enum { soPrint = 1, soCancel, soTitle, soContd };

/* Print Script (or Export Script): the title page, and (CONT'D) for a
   speaker who speaks again after action. False if cancelled. */
Boolean ScriptAsk(Boolean forExport)
{
    DialogPtr d = GetNewDialog(198, NULL, (WindowPtr)-1);
    short item, t;
    Handle h;
    Rect r;
    Boolean title = !gScriptNoTitle, contd = gScriptContd;

    if (!d)
        return false;
    if (forExport) {
        SetWTitle(d, "\pExport Script");
        GetDialogItem(d, soPrint, &t, &h, &r);
        SetControlTitle((ControlHandle)h, "\pExport\xC9");
    }
    SetDialogDefaultItem(d, soPrint);
    SetDialogCancelItem(d, soCancel);
    for (;;) {
        GetDialogItem(d, soTitle, &t, &h, &r);
        SetControlValue((ControlHandle)h, title);
        GetDialogItem(d, soContd, &t, &h, &r);
        SetControlValue((ControlHandle)h, contd);
        ShowWindow(d);
        ModalDialog(NULL, &item);
        if (item == soTitle)
            title = !title;
        else if (item == soContd)
            contd = !contd;
        else
            break;
    }
    LeavePort(d);
    DisposeDialog(d);
    if (g.win)
        SetPort(g.win);
    if (item != soPrint)
        return false;
    gScriptNoTitle = !title;
    gScriptContd = contd;
    SavePrefs();
    return true;
}

static struct {
    TPPrPort port;
    Rect paper;
    short first, last, font;
    long sheet;
    Boolean open, draw;
} P;

static void PEnd(void)
{
    if (P.open && P.draw)
        PrClosePage(P.port);
    P.open = false;
}

static Boolean PPage(long n)
{
    (void)n;
    PEnd();
    if (PrError() != noErr)
        return false;
    if (++P.sheet > P.last)
        return false;
    P.open = true;
    P.draw = P.sheet >= P.first;
    if (P.draw) {
        PrOpenPage(P.port, NULL);
        if (PrError() != noErr) {
            P.open = false;
            return false;
        }
        SetPort(&P.port->gPort);
        ForeColor(blackColor);
        BackColor(whiteColor);
        PenNormal();
        ClipRect(&P.port->gPort.portRect);
        TextFont(P.font);
        TextSize(12);
    }
    return true;
}

/* Courier 12 is 7.2 points a character: a column is 72/10 */
static void PLineOut(short row, short col, const unsigned char *c, const unsigned char *st, long n)
{
    long i = 0, j;
    short base = P.paper.top + 72 + row * 12 + 9;
    if (!P.draw || n <= 0)
        return;
    while (i < n) {
        short x0 = P.paper.left + 108 + (short)((col + i) * 72L / 10), x1;
        for (j = i; j < n && (st[j] & 15) == (st[i] & 15); j++)
            ;
        TextFace((st[i] & 1 ? bold : 0) | (st[i] & 2 ? italic : 0));
        MoveTo(x0, base);
        DrawText((Ptr)(c + i), 0, (short)(j - i));
        x1 = P.paper.left + 108 + (short)((col + j) * 72L / 10);
        if (st[i] & S_UNDER) {
            MoveTo(x0, base + 2);
            LineTo(x1 - 1, base + 2);
        }
        if (st[i] & S_STRIKE) {
            MoveTo(x0, base - 4);
            LineTo(x1 - 1, base - 4);
        }
        i = j;
    }
}

static const ScriptSink kPrintSink = { PPage, PLineOut };

void ScriptPrint(void)
{
    GrafPtr oldPort;
    Rect page;
    OSErr err;
    short fnum;
    Boolean marks;
    long reveal;

    if (!g.win)
        return;
    if (BufLen() == 0) {
        ErrorAlert("There's no script to print yet.", 0);
        return;
    }
    if (!ScriptAsk(false) || !PrintJob(&P.first, &P.last))
        return;
    GetPort(&oldPort);
    SetWatch();
    HideCaret();
    P.sheet = 0;
    P.open = false;
    PrintPaper(&P.paper, &page);
    GetFNum("\pCourier", &fnum);
    P.font = fnum ? fnum : kFontIDMonaco;
    marks = g.showMarks;
    reveal = g.revealStart;
    g.showMarks = false;
    g.revealStart = -1;
    ParaCacheFlush();
    P.port = PrintOpen();
    if (PrError() == noErr) {
        ScriptSetPages(&kPrintSink);
        PEnd();
    }
    err = PrintClose(P.port, noErr);
    g.showMarks = marks;
    g.revealStart = reveal;
    ParaCacheFlush();
    SetPort(oldPort);
    InitCursor();
    if (g.win) {
        SetPort(g.win);
        InvalRect(&g.win->portRect);
    }
    if (err != noErr && err != iPrAbort)
        ErrorAlert("Nova couldn't print the script.", err);
}
