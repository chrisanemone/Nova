/*
 * print.c - File > Page Setup and File > Print: the book as Nova shows
 * it (its font and size, chapter headings, drop caps, bold and italic with
 * the Markdown marks hidden), black on white whatever the page colour,
 * with the page number at the foot of each page.
 *
 * The printer, like the screen, works in 72 dots to the inch, so the
 * screen's own layout and drawing do the work: the book in g is saved
 * whole, laid out again for the page's width with the marks hidden, drawn
 * page by page into the printer's port, and then put back exactly as it
 * was. The characters are measured again in the printer's port with
 * fractional widths on: measured on the screen, in whole pixels, the
 * LaserWriter stretched every run of text to fit them, spreading the
 * letters of italic words and evening out nothing. The screen's italic
 * nudge (room for a bitmap font's slant) is left out too.
 */
#include "nova.h"

#define kMargin     72      /* an inch, from the edge of the paper */
#define kFootGap    24      /* the page number: this far below the text */

static THPrint hPrint;      /* Page Setup's choices, for every book */
static TPrint saved;        /* the same, from Nova Preferences */
static Boolean haveSaved;

/* The print record, made (and checked against the current printer) once
   the Printing Manager is open. */
static Boolean PrintRecord(void)
{
    if (!hPrint) {
        hPrint = (THPrint)NewHandleClear(sizeof(TPrint));
        if (!hPrint)
            return false;
        if (haveSaved) {
            /* Last session's choices, fixed up if the printer changed. */
            **hPrint = saved;
            PrValidate(hPrint);
        } else {
            PrintDefault(hPrint);
        }
    } else {
        PrValidate(hPrint);
    }
    return PrError() == noErr;
}

static Boolean OpenPrinting(void)
{
    PrOpen();
    if (PrError() != noErr) {
        PrClose();
        ErrorAlert("Nova can't reach a printer. Choose one in the Chooser first.", 0);
        return false;
    }
    if (!PrintRecord()) {
        PrClose();
        ErrorAlert("Nova couldn't set up the printer.", PrError());
        return false;
    }
    return true;
}

void DoPageSetup(void)
{
    if (!OpenPrinting())
        return;
    if (PrStlDialog(hPrint)) {
        saved = **hPrint;
        haveSaved = true;
        SavePrefs();
    }
    PrClose();
}

/* Page Setup's choices for Nova Preferences: false if none were made. */
Boolean GetPrintPrefs(TPrint *p)
{
    if (haveSaved)
        *p = saved;
    return haveSaved;
}

/* The choices kept in Nova Preferences, used when printing first opens. */
void SetPrintPrefs(const TPrint *p)
{
    saved = *p;
    haveSaved = true;
}

/* Whether Page Setup's paper is A4 (or anything taller than US letter's
   11 inches): scripts set 58 lines a page on it, and RTF says A4. */
Boolean PaperA4(void)
{
    const TPrint *p;
    long h, res;
    if (hPrint)
        p = *hPrint;
    else if (haveSaved)
        p = &saved;
    else
        return false;
    res = p->prInfo.iVRes > 0 ? p->prInfo.iVRes : 72;
    h = (long)(p->rPaper.bottom - p->rPaper.top) * 72 / res;
    return h > 810;                 /* letter 792, A4 842 */
}

/* The paper and the part of it the printer can print on, in the
   printer port's coordinates. */
void PrintPaper(Rect *paper, Rect *page)
{
    *paper = (**hPrint).rPaper;
    *page = (**hPrint).prInfo.rPage;
}

/* The Print dialog, for a job about to be printed: false if there is no
   printer or it was cancelled. Otherwise the Printing Manager is left
   open, the pages asked for are in first..last, and the job is set to
   take every page (Nova skips the others itself). */
Boolean PrintJob(short *first, short *last)
{
    DrawPendingUpdates();       /* under a dialog of Nova's own, just closed */
    if (!OpenPrinting())
        return false;
    if (!PrJobDialog(hPrint)) {
        PrClose();
        return false;
    }
    *first = (**hPrint).prJob.iFstPage;
    *last = (**hPrint).prJob.iLstPage;
    if (*first < 1)
        *first = 1;
    if (*last < *first)
        *last = *first;
    (**hPrint).prJob.iFstPage = 1;
    (**hPrint).prJob.iLstPage = iPrPgMax;
    DrawPendingUpdates();
    return true;
}

/* Starts the document, measuring with fractional widths; NULL if it
   couldn't (PrintClose still to be called). */
TPPrPort PrintOpen(void)
{
    TPPrPort port = PrOpenDoc(hPrint, NULL, NULL);
    if (PrError() != noErr)
        return port;
    SetFractEnable(true);
    return port;
}

/* Ends the document (printing it, if it was spooled) and the Printing
   Manager. err is the caller's own; returns it, or the printer's. */
OSErr PrintClose(TPPrPort port, OSErr err)
{
    TPrStatus status;
    SetFractEnable(false);
    PrCloseDoc(port);
    if (!err && PrError() == noErr && (**hPrint).prJob.bJDocLoop == bSpoolLoop)
        PrPicFile(hPrint, NULL, NULL, NULL, &status);
    if (!err)
        err = PrError();
    PrClose();
    return err;
}

/* The text column on the page: an inch in from each edge of the paper,
   kept inside the part the printer can print on. */
static void PageColumn(Rect *col)
{
    Rect page = (**hPrint).prInfo.rPage, paper = (**hPrint).rPaper;
    col->left = paper.left + kMargin;
    col->top = paper.top + kMargin;
    col->right = paper.right - kMargin;
    col->bottom = paper.bottom - kMargin;
    if (col->left < page.left) col->left = page.left;
    if (col->top < page.top) col->top = page.top;
    if (col->right > page.right) col->right = page.right;
    if (col->bottom > page.bottom - kFootGap) col->bottom = page.bottom - kFootGap;
}

/* A card's note isn't printed, nor the blank line after it. */
static Boolean Unprinted(long i)
{
    int k = g.lines[i].kind;
    return k == PK_CARD || (k == PK_EMPTY && i > 0 && g.lines[i - 1].kind == PK_CARD);
}

/* How much room line i needs at the foot of a page: a chapter heading
   brings the next line printed with it, a drop cap's first line all the lines
   beside the cap. */
static short NeedFor(long i)
{
    TLine *L = &g.lines[i];
    short need = L->height;
    long j;
    if ((L->flags & LF_FIRST) && L->kind == PK_H1) {
        for (j = i + 1; j < g.nLines && Unprinted(j); j++)
            ;
        if (j < g.nLines)
            need += g.lines[j].kind == PK_H1 ? g.lines[j].height : NeedFor(j);
    }
    if ((L->flags & LF_FIRST) && (L->flags & LF_CAP))
        for (j = i + 1; j < g.nLines && (g.lines[j].flags & LF_CAP); j++)
            need += g.lines[j].height;
    return need;
}

/* An omnibus' book title: a page of its own, a third of the way down,
   and the book from the next page. */
static Boolean TitleLine(long i)
{
    return i < g.nLines && g.lines[i].kind == PK_BOOK;
}

/* One of the shared pages starts at line i, or the book after them. */
static int PageLine(long i)
{
    return i < g.nLines && gPages.on && (g.lines[i].flags & LF_FIRST) ? PageStarts(LineStart(i)) : -1;
}

/* The page number, centred under the column. */
static void DrawFolio(const Rect *col, short n)
{
    Str255 s;
    short w;
    NumToString(n, s);
    SetRunStyle(SC_BODY, 0);
    TextSize(10);
    w = StringWidth(s);
    MoveTo(col->left + (col->right - col->left - w) / 2, col->bottom + kFootGap);
    DrawString(s);
}

/* Prints the book in g, laid out as it is (on the page set by g.lines
   and the column): pages first..last only, the others counted. Returns
   false if cancelled or failed. */
static Boolean PrintPages(TPPrPort port, const Rect *col, short first, short last)
{
    long i = 0, cap;                    /* cap: a drop cap's last line, its */
    short page = 0, y, capY = 0;        /* tail (view.c) still to draw */

    while (i < g.nLines && Unprinted(i))
        i++;
    while (i < g.nLines && PrError() == noErr) {
        Boolean draw;
        page++;
        draw = page >= first && page <= last;
        if (page > last)
            break;
        if (draw) {
            PrOpenPage(port, NULL);
            if (PrError() != noErr)
                break;
            SetPort(&port->gPort);
            ForeColor(blackColor);
            BackColor(whiteColor);
            PenNormal();
            ClipRect(&port->gPort.portRect);
        }
        y = col->top;
        if (TitleLine(i)) {
            short h = 0;
            long j;
            for (j = i; TitleLine(j); j++)
                h += g.lines[j].height;
            y = col->top + (col->bottom - col->top) / 3 - h / 2;
            if (y < col->top)
                y = col->top;
        } else if (PageLine(i) >= 0 && gPages.p[PageLine(i)].centre)
            y = col->top + (col->bottom - col->top) / 3;    /* a dedication */
        cap = -1;
        /* a page always takes at least one line */
        do {
            Boolean title = TitleLine(i);
            if (draw) {
                DrawOneLineAt(i, y);
                if (cap >= 0)           /* (after the line it hangs into) */
                    DrawCapTail(cap, capY);
                cap = (g.lines[i].flags & LF_CAP) ? i : -1;
                capY = y;
            }
            y += g.lines[i].height;
            i++;
            while (i < g.nLines && Unprinted(i))
                i++;
            if (title != TitleLine(i))
                break;                  /* a title page begins or ends */
            if (PageLine(i) >= 0)
                break;                  /* a shared page, or the book itself */
        } while (i < g.nLines && y + NeedFor(i) <= col->bottom);
        if (draw) {
            if (cap >= 0)               /* at the foot of the page */
                DrawCapTail(cap, capY);
            DrawFolio(col, page);
            PrClosePage(port);
        }
    }
    return PrError() == noErr;
}

/* For print, a copy of the book's text with each chapter's footnotes
   listed at its end, under "Notes" ("12. " and the note's words): the copy
   becomes g's text until the pages are done (g, saved, keeps the book's
   own). False, keeping the book's text, if there are none or no room. */
static Boolean NotesCopy(void)
{
    long len = BufLen(), s = 0, e, k, nPend = 0, cap, outLen = 0;
    long *pa = NULL, *pb = NULL, *pn = NULL, pcap = 0;
    unsigned char *out;
    Boolean ok = true;
    PageMap moved = gPages;
    int at;

    if (g.script || g.fnN == 0)         /* (DoPrint has made fnPos) */
        return false;
    /* each note's words come again in its list: room for the book twice
       at most, and the numbers and headings */
    cap = 2 * len + g.fnN * 16 + 64;
    out = (unsigned char *)malloc(cap);
    if (!out)
        return false;

    while (s <= len && ok) {
        ParaInfo *pi;
        int kind;
        e = ParaEnd(s);
        pi = GetPara(s, e);
        kind = pi->kind;
        at = PageStarts(s);
        if ((kind == PK_H1 || kind == PK_BOOK || at >= 0 || s >= len) && nPend > 0) {
            static const char head[] = "### Notes\r";
            memcpy(out + outLen, head, sizeof(head) - 1);
            outLen += sizeof(head) - 1;
            for (k = 0; k < nPend; k++) {
                Str255 t;
                NumToString(pn[k], t);
                memcpy(out + outLen, t + 1, t[0]);
                outLen += t[0];
                out[outLen++] = '.';
                out[outLen++] = ' ';
                BufCopy(pa[k], pb[k] - pa[k], out + outLen);
                outLen += pb[k] - pa[k];
                out[outLen++] = CR;
            }
            nPend = 0;
        }
        if (at >= 0)                    /* the shared pages, as they are now */
            moved.p[at].at = outLen;
        if (s == gPages.back)
            moved.back = outLen;
        if (s == gPages.front)
            moved.front = outLen;
        for (k = 0; k < pi->nFoot; k++) {
            if (nPend >= pcap) {
                long nc = pcap + 64;
                long *a = (long *)realloc(pa, nc * sizeof(long));
                long *b = a ? (long *)realloc(pb, nc * sizeof(long)) : NULL;
                long *c = b ? (long *)realloc(pn, nc * sizeof(long)) : NULL;
                if (a) pa = a;
                if (b) pb = b;
                if (c) pn = c;
                if (!c) {
                    ok = false;
                    break;
                }
                pcap = nc;
            }
            pa[nPend] = s + pi->footA[k] + 2;
            pb[nPend] = s + pi->footB[k];
            pn[nPend++] = pi->footNum[k];
        }
        if (outLen + (e - s) + 1 > cap)
            ok = false;
        else {
            BufCopy(s, e - s, out + outLen);
            outLen += e - s;
            if (e < len)
                out[outLen++] = CR;
        }
        if (e >= len && nPend > 0 && ok) {
            s = len;                    /* once more, for the last notes */
            if (outLen > 0 && out[outLen - 1] != CR)
                out[outLen++] = CR;
            continue;
        }
        s = e + 1;
    }
    free(pa);
    free(pb);
    free(pn);
    if (ok) {
        unsigned char *buf = g.buf;     /* the book's own, kept in saved */
        Handle temp = g.bufTemp;
        long size = g.bufSize, gs = g.gapStart, ge = g.gapEnd, *fp = g.fnPos;
        long fn = g.fnN, fc = g.fnCap;
        g.buf = NULL;
        g.bufTemp = NULL;
        g.fnPos = NULL;
        g.fnN = g.fnCap = 0;
        g.fnReady = false;
        ok = BufInit(outLen + 1024) && BufReplace(0, 0, out, outLen);
        if (!ok) {
            BufFree();                  /* (the copy's) */
            g.buf = buf;
            g.bufTemp = temp;
            g.bufSize = size;
            g.gapStart = gs;
            g.gapEnd = ge;
            g.fnPos = fp;
            g.fnN = fn;
            g.fnCap = fc;
            g.fnReady = true;
        }
    }
    free(out);
    if (ok)
        gPages = moved;
    return ok;
}

void DoPrint(void)
{
    Globals *saved;
    Boolean copied;
    TPPrPort port;
    Rect col;
    short first, last;
    GrafPtr oldPort;
    OSErr err = noErr;

    if (!g.win || !PrintJob(&first, &last))
        return;

    saved = (Globals *)malloc(sizeof(Globals));
    if (!saved) {
        PrClose();
        ErrorAlert("There isn't enough memory to print.", 0);
        return;
    }
    GetPort(&oldPort);
    SetWatch();
    HideCaret();
    {
        Str255 title, by;               /* the shared pages, till PagesOut */
        BookTitle(title);
        Byline(by);
        if (PagesIn(title, by) < 0) {
            free(saved);
            PrClose();
            InitCursor();
            ErrorAlert("There isn't enough memory to print this book.", 0);
            return;
        }
    }
    if (!g.script)
        FootNumber(0);                  /* the footnotes found, before g is kept */
    memcpy(saved, &g, sizeof(Globals));
    copied = NotesCopy();               /* footnotes listed at each chapter's end */

    /* the book laid out for the page, marks hidden, nothing selected */
    PageColumn(&col);
    g.lines = NULL;
    g.nLines = g.linesCap = 0;
    g.chaps = NULL;
    g.nChaps = g.chapCap = 0;
    g.chapDirty = true;
    g.showMarks = false;
    g.revealStart = -1;
    g.fnOpen = -1;
    g.rideStart = -1;           /* no card notes on paper */
    g.selEnd = g.selStart;
    g.caretOn = false;
    g.outline = false;          /* drawn as the page, even from the cards */
    g.colLeft = col.left;
    g.colWidth = col.right - col.left;
    g.textRect = col;

    port = PrintOpen();
    if (PrError() == noErr) {
        short sc;
        MeasureFontsIn(&port->gPort);
        for (sc = 0; sc < NCLASS; sc++)
            g.italicShift[sc] = g.italicPad[sc] = 0;
        ParaCacheFlush();
        if (LayoutAll())
            PrintPages(port, &col, first, last);
        else
            err = memFullErr;
    }
    err = PrintClose(port, err);

    /* the book as it was */
    if (copied)
        BufFree();              /* the copy with its notes */
    if (g.lines)
        free(g.lines);
    if (g.chaps)
        free(g.chaps);
    memcpy(&g, saved, sizeof(Globals));
    free(saved);
    PagesOut();
    ParaCacheFlush();
    SetPort(oldPort);
    InitCursor();
    if (g.win) {
        SetPort(g.win);
        InvalRect(&g.win->portRect);
    }
    if (err == memFullErr)
        ErrorAlert("There isn't enough memory to print this book.", 0);
    else if (err != noErr && err != iPrAbort)
        ErrorAlert("Nova couldn't print the book.", err);
}
