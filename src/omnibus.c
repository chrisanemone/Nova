/*
 * omnibus.c - every book of a series open as one, live.
 *
 * A series (library.c) is a folder of books with "<series>.omnibus",
 * which lists them in order. Its omnibus reads every book into one text,
 * each after a paragraph of its own that holds kBookMark and the book's
 * title (drawn as a title page: a rule, "Book 2", the title). Saving
 * writes each book's part of the text back to that book's own files, as
 * the book would save itself (chapters.c), and its words to its cover.
 *
 * The title paragraphs are what tell the books apart, so no edit may
 * touch one, or the line break before it (OmniProtected, checked by
 * EditReplace). A change can't reach from one book into the next.
 * g.spec is the series' file, which keeps the omnibus' own caret.
 *
 * A book is open either on its own or in its omnibus, never both.
 */
#include "nova.h"

/* ---------------------------------------------------------------- the books' parts */

/* Book i's part of the text: [*base, *end), after its title's paragraph
   and up to the line break before the next one. -1: the omnibus' own
   front matter, before the first book. */
void OmniRange(short i, long *base, long *end)
{
    long len = BufLen(), p = 0, gap = g.gapEnd - g.gapStart;
    short k = -1;
    const unsigned char *q;

    *base = *end = len;
    if (i < 0) {
        *base = 0;                      /* up to book 0's title, less the CR */
        while (p < len && BufAt(p) != kBookMark)
            p = ParaEnd(p) + 1;
        *end = p > 0 ? p - 1 : 0;
        return;
    }
    /* a title's mark starts its paragraph, and appears nowhere else: look
       for the marks themselves, on each side of the gap */
    while (p < len) {
        long n, at;
        if (p < g.gapStart) {
            n = g.gapStart - p;
            q = (const unsigned char *)memchr(g.buf + p, kBookMark, n);
            at = q ? q - g.buf : -1;
        } else {
            n = len - p;
            q = (const unsigned char *)memchr(g.buf + p + gap, kBookMark, n);
            at = q ? q - g.buf - gap : -1;
        }
        if (at < 0) {
            p += n;
            continue;
        }
        if (k == i) {                   /* the next book's title */
            *end = at > 0 ? at - 1 : 0;
            return;
        }
        if (++k == i)
            *base = ParaEnd(at) + 1 > len ? len : ParaEnd(at) + 1;
        p = at + 1;
    }
}

/* The book that holds position pos (its title's paragraph included), or
   -1 (before the first). */
short OmniBookAt(long pos)
{
    short i;
    long base, end;
    for (i = g.nVols - 1; i >= 0; i--) {
        OmniRange(i, &base, &end);
        if (base > 0 && pos >= ParaStart(base - 1))
            return i;
    }
    return -1;
}

/* Would a change to [pos, pos + delLen) touch a book's title, or the
   line break before one? */
Boolean OmniProtected(long pos, long delLen)
{
    long len = BufLen(), ps = ParaStart(pos), i;

    if (ps < len && BufAt(ps) == kBookMark)
        return true;                    /* in a title, or at its end */
    for (i = pos; i < pos + delLen && i < len; i++) {
        unsigned char c = BufAt(i);
        if (c == kBookMark)
            return true;
        if (c == CR && i + 1 < len && BufAt(i + 1) == kBookMark)
            return true;
    }
    return false;
}

/* ---------------------------------------------------------------- after a book is saved */

/* Book i has been saved with words words: its cover shows them. Its
   goal and colour stay as they are. */
/* Book i's words as last saved, from its 'FOwc', and its goal */
void OmniReadCount(short i)
{
    BookVol *v = &g.vols[i];
    short rf;
    Handle h;
    BookSet s;
    FileMark m, now;
    v->words = -1;
    m.n = -1;
    memset(&s, 0, sizeof(s));
    SetResLoad(true);
    rf = OpenState(&v->spec);
    if (rf != -1) {
        h = Get1Resource(kCountType, 128);
        if (h && GetHandleSize(h) >= 2 * (long)sizeof(long))
            v->words = ((long *)*h)[0];
        SetFromCount(&s);
        MarkGet(&m);
        CloseResFile(rf);
        UseResFile(g.appResFile);
    }
    MarkFiles(&v->spec, v->folder, &now);
    if (!MarkSame(&now, &m))
        v->words = -1;                  /* changed elsewhere: counted again */
    SetLoad(&v->spec, v->folder, false, &s);
    v->goal = s.goal;
}

/* Its 'FOwc': words (-1: as it is) and goal (-1: as it is), keeping the
   cover's colour */
static void WriteCount(short i, long words, long goal)
{
    BookVol *v = &g.vols[i];
    short rf;
    Handle h;
    long c[kCountN];
    FInfo fi;

    c[0] = words;
    c[1] = goal;
    c[2] = c[3] = c[4] = 0;
    BookFileBack(&v->spec);
    /* making the resource fork resets the file's type: keep it */
    if (FSpGetFInfo(&v->spec, &fi) != noErr)
        fi.fdType = 0;
    FSpCreateResFile(&v->spec, kCreator, v->folder ? kBookType : kDocType, smSystemScript);
    if (fi.fdType) {
        FInfo now;
        if (FSpGetFInfo(&v->spec, &now) == noErr && now.fdType != fi.fdType) {
            now.fdType = fi.fdType;
            FSpSetFInfo(&v->spec, &now);
        }
    }
    rf = FSpOpenResFile(&v->spec, fsRdWrPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kCountType, 128);
    if (h) {
        long n = GetHandleSize(h) / (long)sizeof(long);
        if (n >= 1 && words < 0)
            c[0] = ((long *)*h)[0];
        if (n >= 2 && goal < 0)
            c[1] = ((long *)*h)[1];
        if (n >= 3)
            c[2] = ((long *)*h)[2];
        if (n >= 4)
            c[3] = ((long *)*h)[3];     /* no shared pages */
        if (n >= kCountN)
            c[4] = ((long *)*h)[4];     /* the cover's design */
        RemoveResource(h);
        DisposeHandle(h);
    }
    if (c[1] < 0)
        c[1] = 0;                       /* no goal */
    if (PtrToHand(c, &h, sizeof(c)) == noErr) {
        AddResource(h, kCountType, 128, "\p");
        WriteResource(h);
    }
    if (words >= 0) {                   /* it has just been saved */
        FileMark m;
        MarkFiles(&v->spec, v->folder, &m);
        MarkPut(&m);
    }
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

void OmniCounted(short i, long words)
{
    BookVol *v = &g.vols[i];
    BookSet s;

    v->words = words;
    /* its settings go into their file, as when it's saved on its own (one
       that can't be written is no matter: nothing has changed) */
    SetAll(&v->spec, v->folder, false, &s);
    SetStore(&v->spec, v->folder, false, &s, &s);
    WriteCount(i, words, -1);
}

void OmniSetGoal(short i, long goal)
{
    BookVol *v = &g.vols[i];
    BookSet s, t;
    OSErr err;

    SetAll(&v->spec, v->folder, false, &s);
    t = s;
    t.goal = goal;
    err = SetStore(&v->spec, v->folder, false, &s, &t);
    if (err)
        SetFailed(err);
    v->goal = goal;
    WriteCount(i, -1, goal);
}

void OmniForget(void)
{
    short i;
    if (g.vols) {
        for (i = 0; i < g.nVols; i++) {
            if (g.vols[i].segs)
                free(g.vols[i].segs);
            if (g.vols[i].history)
                DisposeHandle(g.vols[i].history);
        }
        free(g.vols);
    }
    if (g.lead.segs)
        free(g.lead.segs);
    memset(&g.lead, 0, sizeof(g.lead));
    g.hasLead = false;
    g.vols = NULL;
    g.nVols = 0;
    g.omni = false;
    if (g.bookLines) free(g.bookLines);
    if (g.bookFirst) free(g.bookFirst);
    g.bookLines = g.bookFirst = NULL;
    g.nBooks = g.bookCap = 0;
}

/* ---------------------------------------------------------------- opening */

static Boolean SameFile(const FSSpec *a, const FSSpec *b)
{
    return a->vRefNum == b->vRefNum && a->parID == b->parID &&
           EqualString(a->name, b->name, false, true);
}

/* The open omnibus that holds book f, and which of its books it is. */
short OmniHolding(const FSSpec *f, short *which)
{
    short i, k;
    for (i = 0; i < BookCount(); i++) {
        Globals *b = BookPeek(i);
        if (!b->omni)
            continue;
        for (k = 0; k < b->nVols; k++)
            if (SameFile(&b->vols[k].spec, f)) {
                if (which)
                    *which = k;
                return i;
            }
    }
    return -1;
}

/* Is book f open in a window of its own? Which one. */
static short OpenAlone(const FSSpec *f)
{
    short i;
    for (i = 0; i < BookCount(); i++) {
        Globals *b = BookPeek(i);
        if (!b->omni && b->hasFile && SameFile(&b->spec, f))
            return i;
    }
    return -1;
}

/* Puts the caret at the start of book k of the omnibus in front. */
void OmniShowBook(short k)
{
    long base, end;
    if (!g.omni || k < 0 || k >= g.nVols)
        return;
    OmniRange(k, &base, &end);
    SetSel(base, base);
    g.anchor = base;
    EnsureVisible(base);
    DrawStatus(false);
}

Boolean OmnibusOpen(FSSpec *series)
{
    BookVol *v, lead;
    short n, i, w;
    Str255 t;

    /* already open: to the front */
    for (i = 0; i < BookCount(); i++) {
        Globals *b = BookPeek(i);
        if (b->omni && SameFile(&b->spec, series)) {
            SelectWindow(b->win);
            return true;
        }
    }
    n = SeriesBooks(series, &v);
    if (n < 0) {
        ErrorAlert("There isn't enough memory to open the omnibus.", 0);
        return false;
    }
    if (n == 0) {
        free(v);
        ErrorAlert("There are no books in that series.", 0);
        return false;
    }
    /* a book open on its own is saved and closed first, with leave */
    for (i = 0; i < n; i++) {
        if ((w = OpenAlone(&v[i].spec)) < 0)
            continue;
        memcpy(t, v[i].title, v[i].title[0] + 1);
        ParamText(t, "\p", "\p", "\p");
        InitCursor();
        if (CautionAlert(197, NULL) != 1) {
            free(v);
            return false;
        }
        BookUse(w);
        if ((g.dirty && !DocSave()) || !DocClose()) {
            BookUseFront();
            free(v);
            return false;
        }
        BookUseFront();
    }
    /* one front matter for the whole omnibus: its own file, and the
       books' own left out (a single-file book's can't be: it keeps it) */
    memset(&lead, 0, sizeof(lead));
    if (SeriesFront(series) && !IsScriptName(v[0].spec.name)) {   /* (not scripts) */
        FSMakeFSSpec(series->vRefNum, series->parID, "\pFront Matter.md", &lead.spec);
        memcpy(lead.title, "\pFront Matter", 13);
        for (i = 0; i < n; i++)
            v[i].skipFront = v[i].folder;
    }
    SetWatch();
    if (!DocOpenOmnibus(series, v, n, lead.spec.name[0] ? &lead : NULL)) {
        for (i = 0; i < n; i++)
            if (v[i].segs)
                free(v[i].segs);
        free(v);
        InitCursor();
        return false;
    }
    InitCursor();
    return true;
}
