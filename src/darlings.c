/*
 * darlings.c - passages cut from the book but kept ("kill your darlings,
 * but keep the bodies", as NEO puts it).
 *
 * Send to Darlings cuts the selection from the book and keeps it in a
 * plain Markdown file beside the chapters: "Darlings.md" in a book folder,
 * "<name> Darlings.md" beside a single file. The file is written first;
 * only then does the passage leave the book. Each darling remembers up to
 * 60 characters either side of the cut, which is how Restore finds the
 * spot again (as NEO does: nothing is left behind in the text). If the
 * spot is gone, it goes back at the end of its chapter.
 *
 * The file, newest first:
 *
 *   <!-- darling
 *   date: Tue, Dec 8, 2026 9:41 PM
 *   from: 2. Salt
 *   before: ...the text before the cut, \r for a line break...
 *   after: ...the text after it...
 *   -->
 *   The passage, exactly as cut.
 *
 * The Darlings window (Book > Darlings...) lists them; Restore puts one
 * back and saves the book before letting it go from the file; Delete
 * removes one for good.
 */
#include "nova.h"
#include <Lists.h>

#define kAnchor 60

static const char kHead[] = "<!-- darling\r";
static const char kIntro[] =
    "<!-- Passages cut from this book with Send to Darlings, newest first. "
    "Nova reads this file back: keep the note above each one. -->\r\r";

typedef struct {
    long at;            /* "<!-- darling" */
    long end;           /* where the next one starts */
    long ts, te;        /* the passage */
    long dateA, dateB, fromA, fromB, befA, befB, aftA, aftB;
} Darl;

static unsigned char *fbuf;     /* the file, as last read */
static long flen;
static Darl *dl;
static long nd;

/* ---------------------------------------------------------------- the file */

/* The book worked on: [bookA, bookB) of the text. All of it, but in an
   omnibus the book the caret is in, whose own Darlings file is used. */
static long bookA, bookB;
static short dBook = -1;

static Boolean DarlingsSpec(FSSpec *f)
{
    OSErr err;
    FSSpec *spec = &g.spec;
    Boolean folder = g.folderBook;

    if (!g.hasFile)
        return false;
    bookA = 0;
    bookB = BufLen();
    dBook = -1;
    if (g.omni) {
        dBook = OmniBookAt(g.selStart);
        if (dBook < 0 || dBook >= g.nVols)
            return false;
        OmniRange(dBook, &bookA, &bookB);
        spec = &g.vols[dBook].spec;
        folder = g.vols[dBook].folder;
    }
    if (folder)
        err = FSMakeFSSpec(spec->vRefNum, spec->parID, "\pDarlings.md", f);
    else
        err = Companion(spec, " Darlings.md", f);
    return err == noErr || err == fnfErr;
}

static void Forget(void)
{
    if (fbuf)
        free(fbuf);
    if (dl)
        free(dl);
    fbuf = NULL;
    dl = NULL;
    flen = nd = 0;
}

static Boolean At(long i, const char *s)
{
    while (*s) {
        if (i >= flen || fbuf[i] != (unsigned char)*s)
            return false;
        i++;
        s++;
    }
    return true;
}

/* the value of "key: " on the header line starting at i */
static void Field(long i, long e, const char *key, long *a, long *b)
{
    long k = strlen(key);
    if (i + k <= e && memcmp(fbuf + i, key, k) == 0) {
        *a = i + k;
        *b = e;
    }
}

static void Parse(void)
{
    long i, cap = 0, e, j;
    Darl *nl, *d;

    nd = 0;
    for (i = 0; i < flen; i++) {
        if ((i > 0 && fbuf[i - 1] != CR) || fbuf[i] != '<' || !At(i, kHead))
            continue;
        if (nd == cap) {
            nl = (Darl *)realloc(dl, (cap = cap ? cap * 2 : 16) * sizeof(Darl));
            if (!nl)
                break;
            dl = nl;
        }
        d = &dl[nd++];
        memset(d, 0, sizeof(*d));
        d->at = i;
        /* header lines up to "-->" */
        j = i + sizeof(kHead) - 1;
        while (j < flen && !At(j, "-->")) {
            e = j;
            while (e < flen && fbuf[e] != CR)
                e++;
            Field(j, e, "date: ", &d->dateA, &d->dateB);
            Field(j, e, "from: ", &d->fromA, &d->fromB);
            Field(j, e, "before: ", &d->befA, &d->befB);
            Field(j, e, "after: ", &d->aftA, &d->aftB);
            j = e + 1;
        }
        d->ts = j + 4 < flen ? j + 4 : flen;    /* after "-->\r" */
        i = d->ts - 1;
    }
    for (j = 0; j < nd; j++) {
        d = &dl[j];
        d->end = j + 1 < nd ? dl[j + 1].at : flen;
        d->te = d->end;
        if (d->te < d->ts)
            d->te = d->ts;
        /* each passage is followed by one blank line */
        if (d->te - 2 >= d->ts && fbuf[d->te - 1] == CR && fbuf[d->te - 2] == CR)
            d->te -= 2;
    }
}

/* Reads the darlings file (none yet: empty). */
static OSErr Load(FSSpec *f)
{
    short ref;
    OSErr err;
    long n;

    Forget();
    err = FSpOpenDF(f, fsRdPerm, &ref);
    if (err == fnfErr)
        return noErr;
    if (err)
        return err;
    GetEOF(ref, &n);
    fbuf = (unsigned char *)malloc(n + 1);
    if (!fbuf) {
        FSClose(ref);
        return memFullErr;
    }
    flen = n;
    err = FSRead(ref, &n, fbuf);
    FSClose(ref);
    if (err && err != eofErr)
        return err;
    fbuf = FileLetters(fbuf, &n);       /* UTF-8 to Mac Roman, CR line ends */
    if (!fbuf) {
        flen = 0;
        return memFullErr;
    }
    flen = n;
    Parse();
    return noErr;
}

/* ---------------------------------------------------------------- sending */

static long Put(unsigned char *out, long o, const char *s)
{
    while (*s)
        out[o++] = (unsigned char)*s++;
    return o;
}

static long PutP(unsigned char *out, long o, ConstStr255Param s)
{
    memcpy(out + o, s + 1, s[0]);
    return o + s[0];
}

/* the book's text [a, b), with "\" and line breaks escaped */
static long PutAnchor(unsigned char *out, long o, long a, long b)
{
    unsigned char c;
    for (; a < b; a++) {
        c = BufAt(a);
        if (c == '\\') {
            out[o++] = '\\';
            out[o++] = '\\';
        } else if (c == CR) {
            out[o++] = '\\';
            out[o++] = 'r';
        } else
            out[o++] = c;
    }
    return o;
}

void SendToDarlings(void)
{
    long a = g.selStart, b = g.selEnd, len = BufLen(), ca, cb, chap, o, ba, ae;
    long first;
    FSSpec f;
    OSErr err;
    unsigned char *out;
    Str255 from, date, time;
    unsigned long now;

    if (a == b) {
        ErrorAlert("Select the passage first, then choose Send to Darlings.", 0);
        return;
    }
    if (!DarlingsSpec(&f)) {
        ErrorAlert(g.omni ? "Put the cursor in one of the books first: each keeps its own darlings."
                          : "Save the book first: its darlings are kept in a file beside it.", 0);
        return;
    }
    if (g.omni && OmniProtected(a, b - a)) {
        ErrorAlert("In the omnibus, a passage sent to Darlings must be within one book, "
                   "and not its title.", 0);
        return;
    }
    /* whole paragraphs take their line break with them, so no empty
       paragraph is left behind (in an omnibus, not the one before the
       next book's title) */
    ca = a;
    cb = b;
    while (cb > ca && BufAt(cb - 1) == CR)
        cb--;
    if ((ca == bookA || BufAt(ca - 1) == CR) && (cb >= bookB || BufAt(cb) == CR)) {
        if (cb < bookB)
            cb++;
        else if (ca > bookA)
            ca--;
    } else
        cb = b;
    if (cb <= ca)
        return;

    SetWatch();
    err = Load(&f);
    if (err) {
        InitCursor();
        ErrorAlert("Nova couldn't read the Darlings file.", err);
        return;
    }
    chap = ChapterOfLine(LineOfPos(ca));
    if (chap >= 0)
        ChapterLabel(chap, from);
    else
        PStrFromC(from, "the beginning");
    GetDateTime(&now);
    IUDateString(now, abbrevDate, date);
    IUTimeString(now, false, time);
    ba = ca - kAnchor > bookA ? ca - kAnchor : bookA;
    ae = cb + kAnchor < bookB ? cb + kAnchor : bookB;
    (void)len;

    out = (unsigned char *)malloc(flen + (cb - ca) + 4 * kAnchor + 2 * 255 + 400);
    if (!out) {
        InitCursor();
        ErrorAlert("There isn't enough memory to keep that passage.", 0);
        return;
    }
    /* before the newest darling: the note at the top (or whatever the
       file holds, if it has no darlings) */
    first = nd > 0 ? dl[0].at : flen;
    if (flen == 0) {
        o = Put(out, 0, kIntro);
    } else {
        memcpy(out, fbuf, first);
        o = first;
        if (nd == 0 && fbuf[flen - 1] != CR)
            out[o++] = CR;
    }
    o = Put(out, o, kHead);
    o = Put(out, o, "date: ");
    o = PutP(out, o, date);
    o = Put(out, o, " ");
    o = PutP(out, o, time);
    o = Put(out, o, "\rfrom: ");
    o = PutP(out, o, from);
    o = Put(out, o, "\rbefore: ");
    o = PutAnchor(out, o, ba, ca);
    o = Put(out, o, "\rafter: ");
    o = PutAnchor(out, o, cb, ae);
    o = Put(out, o, "\r-->\r");
    BufCopy(ca, cb - ca, out + o);
    o += cb - ca;
    o = Put(out, o, "\r\r");
    memcpy(out + o, fbuf + first, flen - first);
    o += flen - first;
    err = StoreFile(&f, out, o);
    free(out);
    Forget();
    InitCursor();
    if (err) {
        ErrorAlert("Nova couldn't save to the Darlings file, so the passage stays where it was.", err);
        return;
    }
    /* safe in the file: now it leaves the book */
    CloseTyping();
    EditReplace(ca, cb - ca, NULL, 0, ca, false);
    CloseTyping();
    EnsureVisible(ca);
    DrawStatus(false);
}

/* ---------------------------------------------------------------- restoring */

/* the anchor [a, b) of the file, unescaped into out (at most 2 * kAnchor) */
static long Unescape(long a, long b, unsigned char *out)
{
    long n = 0;
    for (; a < b && n < 2 * kAnchor; a++) {
        if (fbuf[a] == '\\' && a + 1 < b) {
            a++;
            out[n++] = fbuf[a] == 'r' ? CR : fbuf[a];
        } else
            out[n++] = fbuf[a];
    }
    return n;
}

/* the first place in [from, to) of the book that holds s[0, n), or -1 */
static long Search(const unsigned char *s, long n, long from, long to)
{
    long i, k;
    if (n <= 0)
        return -1;
    for (i = from; i + n <= to; i++) {
        if (BufAt(i) != s[0])
            continue;
        for (k = 1; k < n && BufAt(i + k) == s[k]; k++)
            ;
        if (k == n)
            return i;
    }
    return -1;
}

/* the title in a label: "3. The Harbour" -> "The Harbour" */
static void Title(const unsigned char *p, long n, const unsigned char **t, long *tn)
{
    long i = 0;
    while (i < n && p[i] >= '0' && p[i] <= '9')
        i++;
    if (i > 0 && i + 1 < n && p[i] == '.' && p[i + 1] == ' ')
        i += 2;
    else
        i = 0;
    *t = p + i;
    *tn = n - i;
}

/* The chapter d came from, found by its title (its number may have
   changed since): its text [*cs, *ce), and its label. False if gone. */
static Boolean HomeChapter(Darl *d, long *cs, long *ce, Str255 label)
{
    long i, n, hn;
    const unsigned char *t, *h;
    Str255 lab;

    Title(fbuf + d->fromA, d->fromB - d->fromA, &h, &hn);
    RebuildChapters();
    for (i = 0; i < g.nChaps; i++) {
        long at = LineStart(g.chaps[i].line);
        if (at < bookA || at >= bookB)
            continue;                   /* another book's, in an omnibus */
        ChapterLabel(i, lab);
        Title(lab + 1, lab[0], &t, &n);
        if (n == hn && memcmp(t, h, n) == 0) {
            *cs = at;
            *ce = i + 1 < g.nChaps ? LineStart(g.chaps[i + 1].line) : BufLen();
            if (*ce > bookB)
                *ce = bookB;
            memcpy(label, lab, lab[0] + 1);
            return true;
        }
    }
    return false;
}

/* Where darling d goes back: its old spot, or -1. Within its own chapter
   the text either side will do, as in NEO; elsewhere in the book only
   both sides together (a phrase can easily come up twice in a book). */
static long FindSpot(Darl *d)
{
    unsigned char both[4 * kAnchor];
    long bl, al, i, cs, ce;
    Str255 label;

    bl = Unescape(d->befA, d->befB, both);
    al = Unescape(d->aftA, d->aftB, both + bl);
    if (bl + al == 0)
        return -1;
    if (HomeChapter(d, &cs, &ce, label)) {
        if ((i = Search(both, bl + al, cs, ce)) >= 0)
            return i + bl;
        if (bl > 0 && (i = Search(both, bl, cs, ce)) >= 0)
            return i + bl;
        if (al > 0 && (i = Search(both + bl, al, cs, ce)) >= 0)
            return i;
    }
    if (bl > 0 && al > 0 && (i = Search(both, bl + al, bookA, bookB)) >= 0)
        return i + bl;
    return -1;
}

/* The end of d's chapter, else of the book; where: its name for the alert,
   a chapter's in quotation marks. */
static long FallbackSpot(Darl *d, Str255 where)
{
    long cs, ce;
    if (HomeChapter(d, &cs, &ce, where)) {
        if (where[0] > 253)
            where[0] = 253;
        memmove(where + 2, where + 1, where[0]);
        where[1] = 0xD2;
        where[0] += 2;
        where[where[0]] = 0xD3;
        return ce;
    }
    PStrFromC(where, "the book");
    return bookB;
}

/* Removes darling k from the file. */
static OSErr Drop(FSSpec *f, long k)
{
    Darl *d = &dl[k];
    unsigned char *out = (unsigned char *)malloc(flen + 1);
    long o;
    OSErr err;

    if (!out)
        return memFullErr;
    memcpy(out, fbuf, d->at);
    o = d->at;
    memcpy(out + o, fbuf + d->end, flen - d->end);
    o += flen - d->end;
    err = StoreFile(f, out, o);
    free(out);
    return err;
}

static void Restore(FSSpec *f, long k)
{
    Darl *d = &dl[k];
    long pos, n = d->te - d->ts, len;
    unsigned char *t;
    Boolean moved = false;
    Str255 where;
    OSErr err;

    SetWatch();
    pos = FindSpot(d);
    len = BufLen();
    t = (unsigned char *)malloc(n + 2);
    if (!t) {
        InitCursor();
        ErrorAlert("There isn't enough memory to restore that passage.", 0);
        return;
    }
    memcpy(t, fbuf + d->ts, n);
    if (pos < 0) {
        /* its spot is gone: as paragraphs at the end of its chapter */
        moved = true;
        pos = FallbackSpot(d, where);
        while (n > 0 && t[n - 1] == CR)
            n--;
        while (n > 0 && t[0] == CR) {
            memmove(t, t + 1, n - 1);
            n--;
        }
        if (pos >= len || (g.omni && pos == bookB)) {
            /* the end of the book: after its last paragraph */
            if (pos > 0 && BufAt(pos - 1) != CR) {
                memmove(t + 1, t, n);
                t[0] = CR;
                n++;
            }
        } else if (pos < len) {
            t[n++] = CR;
        }
    }
    CloseTyping();
    if (!EditReplace(pos, 0, t, n, pos + n, false)) {
        free(t);                /* not in the book: it stays in the file */
        InitCursor();
        return;
    }
    CloseTyping();
    free(t);
    SetSel(pos, pos + n);
    g.anchor = pos;
    EnsureVisible(pos);
    DrawStatus(false);
    InitCursor();

    /* the book holds it again: save that before the file lets it go */
    if (!DocSave())
        return;
    err = Drop(f, k);
    if (err) {
        ErrorAlert("The passage is back in the book, but Nova couldn't remove it from the Darlings file.", err);
        return;
    }
    /* Undo would now take it out of the book with no copy left anywhere:
       the restore is final (Send to Darlings sends it back, and it is
       still selected for that) */
    UndoClear();
    if (moved) {
        ParamText(where, "\p", "\p", "\p");
        NoteAlert(151, NULL);
    }
}

/* ---------------------------------------------------------------- the window */

enum { dRestore = 1, dDone, dDelete, dList, dPreview };

static ListHandle list;
static DialogPtr dlg;

/* (a [[placeholder]]'s aren't counted, as in the book) */
static long WordsIn(long a, long b)
{
    long n = 0;
    Boolean in = false;
    unsigned char c;
    for (; a < b; a++) {
        c = fbuf[a];
        if (c == '[' && a + 1 < b && fbuf[a + 1] == '[') {
            long k = a + 2;
            while (k + 1 < b && fbuf[k] != CR && fbuf[k] != '\n' &&
                   !(fbuf[k] == ']' && fbuf[k + 1] == ']'))
                k++;
            if (k + 1 < b && fbuf[k] == ']') {
                a = k + 1;
                continue;
            }
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            (c >= 0x80 && c < 0xC0) || c == '\'' || c == 0xD5) {
            if (!in)
                n++;
            in = true;
        } else
            in = false;
    }
    return n;
}

static long Selected(void)
{
    Cell c;
    SetPt(&c, 0, 0);
    return LGetSelect(true, &c, list) ? c.v : -1;
}

static void ItemRect(short item, Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(dlg, item, &type, &h, r);
}

static void DrawPreview(void)
{
    Rect r, in;
    long k = Selected(), a, b;

    ItemRect(dPreview, &r);
    EraseRect(&r);
    FrameRect(&r);
    in = r;
    InsetRect(&in, 4, 3);
    TextFont(kFontIDGeneva);
    TextSize(10);
    if (nd == 0) {
        static const char msg[] =
            "No darlings yet. When a passage you love is in the way, select it and "
            "choose Book > Send to Darlings (Command-D). It leaves the book but is "
            "kept here, and Restore puts it back where it was.";
        TETextBox(msg, sizeof(msg) - 1, &in, teFlushLeft);
    } else if (k >= 0) {
        a = dl[k].ts;
        b = dl[k].te;
        while (a < b && fbuf[a] == CR)
            a++;
        if (b - a > 3000)
            b = a + 3000;
        TETextBox(fbuf + a, b - a, &in, teFlushLeft);
    }
}

static pascal void DrawItem(DialogPtr d, short item)
{
    Rect r;
    (void)d;
    if (item == dList) {
        ItemRect(dList, &r);
        LUpdate(((GrafPtr)dlg)->visRgn, list);
        InsetRect(&r, -1, -1);
        FrameRect(&r);
    } else
        DrawPreview();
}

static void ShowButtons(void)
{
    short type;
    Handle h;
    Rect r;
    Boolean on = Selected() >= 0;
    GetDialogItem(dlg, dRestore, &type, &h, &r);
    HiliteControl((ControlHandle)h, on ? 0 : 255);
    GetDialogItem(dlg, dDelete, &type, &h, &r);
    HiliteControl((ControlHandle)h, on ? 0 : 255);
}

static pascal Boolean Filter(DialogPtr d, EventRecord *ev, short *item)
{
    ModalFilterUPP std;
    Rect r;
    Point p;
    long before;

    if (ev->what == mouseDown && FrontWindow() == d) {
        p = ev->where;
        SetPort(d);
        GlobalToLocal(&p);
        ItemRect(dList, &r);
        if (PtInRect(p, &r)) {
            before = Selected();
            if (LClick(p, ev->modifiers, list) && Selected() >= 0) {
                *item = dRestore;       /* a double click */
                return true;
            }
            if (Selected() != before) {
                DrawPreview();
                ShowButtons();
            }
            *item = dList;
            return true;
        }
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

static void FillList(long sel)
{
    long i;
    Cell c;
    Str255 t, num;
    Darl *d;
    long n;

    LDelRow(0, 0, list);
    LSetDrawingMode(false, list);
    if (nd > 0)
        LAddRow((short)nd, 0, list);
    for (i = 0; i < nd; i++) {
        d = &dl[i];
        t[0] = 0;
        n = d->fromB - d->fromA;
        if (n > 40)
            n = 40;
        memcpy(t + 1, fbuf + d->fromA, n);
        t[0] = (unsigned char)n;
        memcpy(t + 1 + t[0], " \xA5 ", 3);         /* " • " */
        t[0] += 3;
        n = d->dateB - d->dateA;
        if (n > 60)
            n = 60;
        memcpy(t + 1 + t[0], fbuf + d->dateA, n);
        t[0] += (unsigned char)n;
        memcpy(t + 1 + t[0], " \xA5 ", 3);
        t[0] += 3;
        NumToString(WordsIn(d->ts, d->te), num);
        memcpy(t + 1 + t[0], num + 1, num[0]);
        t[0] += num[0];
        memcpy(t + 1 + t[0], WordsIn(d->ts, d->te) == 1 ? " word" : " words", 6);
        t[0] += WordsIn(d->ts, d->te) == 1 ? 5 : 6;
        SetPt(&c, 0, (short)i);
        LSetCell(t + 1, t[0], c, list);
    }
    if (sel >= nd)
        sel = nd - 1;
    if (sel >= 0) {
        SetPt(&c, 0, (short)sel);
        LSetSelect(true, c, list);
        LAutoScroll(list);
    }
    LSetDrawingMode(true, list);
}

void ShowDarlings(void)
{
    FSSpec f;
    OSErr err;
    short item, type;
    Handle h;
    Rect r, view, bounds;
    Point cell;
    UserItemUPP drawUPP;
    ModalFilterUPP filterUPP;
    long k, restore = -1;

    if (!DarlingsSpec(&f)) {
        ErrorAlert(g.omni ? "Put the cursor in one of the books first: each keeps its own darlings."
                          : "Save the book first: its darlings are kept in a file beside it.", 0);
        return;
    }
    err = Load(&f);
    if (err) {
        ErrorAlert("Nova couldn't read the Darlings file.", err);
        return;
    }
    dlg = GetNewDialog(150, NULL, (WindowPtr)-1);
    if (!dlg) {
        Forget();
        return;
    }
    if (dBook >= 0) {                   /* "Darlings: Tide Two" */
        Str255 t;
        PStrFromC(t, "Darlings: ");
        memcpy(t + 1 + t[0], g.vols[dBook].title + 1, g.vols[dBook].title[0]);
        t[0] += g.vols[dBook].title[0];
        SetWTitle(dlg, t);
    }
    SetPort(dlg);
    drawUPP = NewUserItemUPP(DrawItem);
    filterUPP = NewModalFilterUPP(Filter);
    GetDialogItem(dlg, dList, &type, &h, &r);
    SetDialogItem(dlg, dList, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, dPreview, &type, &h, &r);
    SetDialogItem(dlg, dPreview, type, (Handle)drawUPP, &r);

    ItemRect(dList, &view);
    view.right -= 15;
    SetRect(&bounds, 0, 0, 1, 0);
    SetPt(&cell, view.right - view.left, 16);
    TextFont(kFontIDGeneva);
    TextSize(10);
    list = LNew(&view, &bounds, cell, 0, dlg, true, false, false, true);
    if (!list) {
        LeavePort(dlg);
        DisposeDialog(dlg);
        Forget();
        return;
    }
    (**list).selFlags = lOnlyOne;
    FillList(0);
    SetDialogDefaultItem(dlg, dRestore);
    SetDialogCancelItem(dlg, dDone);
    ShowButtons();
    ShowWindow(dlg);
    InitCursor();

    for (;;) {
        ModalDialog(filterUPP, &item);
        k = Selected();
        if (item == dDone)
            break;
        if (item == dRestore && k >= 0) {
            restore = k;
            break;
        }
        if (item == dDelete && k >= 0) {
            if (CautionAlert(152, NULL) != 2)
                continue;
            SetPort(dlg);
            err = Drop(&f, k);
            if (err)
                ErrorAlert("Nova couldn't change the Darlings file.", err);
            if (Load(&f) == noErr) {
                FillList(k);
                ItemRect(dList, &r);
                InsetRect(&r, -1, -1);
                InvalRect(&r);
                DrawPreview();
                ShowButtons();
            }
        }
    }
    LDispose(list);
    LeavePort(dlg);
    DisposeDialog(dlg);
    dlg = NULL;
    DisposeUserItemUPP(drawUPP);
    DisposeModalFilterUPP(filterUPP);
    if (g.win)
        SetPort(g.win);
    if (restore >= 0)
        Restore(&f, restore);
    Forget();
}
