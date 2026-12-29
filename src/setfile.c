/*
 * setfile.c - finds, reads, and stores a book's settings: "Settings.txt"
 * (settings.c), over what the resource fork has, which is where they were
 * kept before Nova had the file.
 */
#include "nova.h"

#define kFrontType 'FOom'       /* a series': one front matter for the omnibus */

/* Where book's settings file is, or would be. plain: in its own folder (a
   book folder's, a series'); if not, beside the file. */
static OSErr SetSpec(FSSpec *book, Boolean plain, FSSpec *f)
{
    if (plain)
        return FSMakeFSSpec(book->vRefNum, book->parID, "\pSettings.txt", f);
    return Companion(book, " Settings.txt", f);
}

/* The whole file, for the caller to free: NULL and noErr if there is none. */
static OSErr SetBytes(FSSpec *book, Boolean plain, unsigned char **t, long *n, FSSpec *f)
{
    short ref;
    OSErr err = SetSpec(book, plain, f);

    *t = NULL;
    *n = 0;
    if (err)
        return err == fnfErr ? noErr : err;
    err = FSpOpenDF(f, fsRdPerm, &ref);
    if (err)
        return err;
    err = GetEOF(ref, n);
    if (!err && (*t = (unsigned char *)malloc(*n + 1)) == NULL)
        err = memFullErr;
    if (!err && *n > 0)
        err = FSRead(ref, n, *t);
    FSClose(ref);
    if (err && *t) {
        free(*t);
        *t = NULL;
    }
    return err;
}

/* The settings in the resource file that is open now: those the Library
   shows, which are beside the words (it reads every book's at once). */
void SetFromCount(BookSet *s)
{
    Handle h;
    long n;

    memset(s, 0, sizeof(*s));
    h = Get1Resource(kCountType, 128);
    if (h) {
        n = GetHandleSize(h) / (long)sizeof(long);
        if (n > 1) s->goal = ((long *)*h)[1];
        if (n > 2) s->colour = ((long *)*h)[2];
        if (n > 3) s->noPages = ((long *)*h)[3] != 0;
        if (n > 4) s->design = ((long *)*h)[4];
        if (s->goal < 0)
            s->goal = 0;
        if (s->design < 0)
            s->design = 0;
        if (s->colour < 0 || s->colour > 12)
            s->colour = 0;
    }
}

/* and all of them */
void SetFromFork(BookSet *s)
{
    Handle h;
    long n;

    SetFromCount(s);
    h = Get1Resource(kMsType, 128);
    if (h && GetHandleSize(h) >= (long)sizeof(MsBook)) {
        MsBook *m = (MsBook *)*h;
        memcpy(s->byline, m->byline, 64);
        memcpy(s->headName, m->headName, 64);
        memcpy(s->headTitle, m->headTitle, 64);
        if (s->byline[0] > 63)          /* a damaged file */
            s->byline[0] = 0;
        if (s->headName[0] > 63)
            s->headName[0] = 0;
        if (s->headTitle[0] > 63)
            s->headTitle[0] = 0;
    }
    h = Get1Resource(kFrontType, 128);
    if (h && GetHandleSize(h) >= (long)sizeof(short))
        s->oneFront = *(short *)*h != 0;
    h = Get1Resource(kRideType, 128);
    if (h) {
        n = GetHandleSize(h) / (long)sizeof(unsigned long);
        if (n > kSetNotes)
            n = kSetNotes;
        memcpy(s->notes, *h, n * sizeof(unsigned long));
        s->nNotes = (short)n;
    }
}

/* The file's settings over s, which has the resource fork's. A file that
   can't be read leaves s as it is. */
void SetLoad(FSSpec *book, Boolean plain, Boolean series, BookSet *s)
{
    unsigned char *t;
    long n;
    FSSpec f;
    BookSet was = *s;

    if (SetBytes(book, plain, &t, &n, &f) != noErr || !t)
        return;
    if (!SetRead(t, n, series, s))
        *s = was;
    free(t);
}

/* Both: everything book's settings are now. */
void SetAll(FSSpec *book, Boolean plain, Boolean series, BookSet *s)
{
    short rf;

    memset(s, 0, sizeof(*s));
    SetResLoad(true);
    rf = FSpOpenResFile(book, fsRdPerm);
    if (rf != -1) {
        SetFromFork(s);
        CloseResFile(rf);
        UseResFile(g.appResFile);
    }
    SetLoad(book, plain, series, s);
}

/* The settings that were `was` are `now`: writes what has changed into the
   file. One that can't be read is left alone. */
OSErr SetStore(FSSpec *book, Boolean plain, Boolean series, const BookSet *was, const BookSet *now)
{
    unsigned char *t, *o;
    long n, m;
    int bad;
    FSSpec f;
    FInfo fi;
    OSErr err = SetBytes(book, plain, &t, &n, &f);

    if (err)
        return err;
    o = SetWrite(t, n, series, was, now, &m, &bad);
    if (t)
        free(t);
    if (!o)
        return bad ? memFullErr : noErr;
    err = StoreBytes(&f, o, m);
    free(o);
    if (!err && FSpGetFInfo(&f, &fi) == noErr) {    /* a text file, not a book */
        fi.fdCreator = 'ttxt';
        fi.fdType = 'TEXT';
        FSpSetFInfo(&f, &fi);
    }
    return err;
}

/* A setting chosen for a book couldn't be kept. */
void SetFailed(OSErr err)
{
    ErrorAlert("Nova couldn't save the book's settings.", err);
}

/* ---- the open book's ---- */

/* It has been read: s, from its resource fork, and its file. */
void SetOpened(FSSpec *book, BookSet *s)
{
    SetLoad(book, g.folderBook || g.omni, g.omni, s);
    g.bookGoal = s->goal;
    g.bookColour = s->colour;
    g.bookDesign = s->design;
    g.bookNoPages = s->noPages;
    memcpy(g.msBook.byline, s->byline, 64);
    memcpy(g.msBook.headName, s->headName, 64);
    memcpy(g.msBook.headTitle, s->headTitle, 64);
    memcpy(g.dismissed, s->notes, sizeof(g.dismissed));
    g.nDismissed = s->nNotes;
    g.setWas = *s;
    g.setKept = g.setWarned = false;
}

/* It is being saved. The book is saved whatever happens here; settings that
   couldn't be are tried again the next time, and that is said once. */
void SetKeep(void)
{
    BookSet now;
    OSErr err;
    Boolean changed;

    if (!g.hasFile)
        return;
    now = g.setWas;                     /* (a series' front matter: library.c) */
    now.goal = g.bookGoal;
    now.colour = g.bookColour;
    now.design = g.bookDesign;
    now.noPages = g.bookNoPages != 0;
    memcpy(now.byline, g.msBook.byline, 64);
    memcpy(now.headName, g.msBook.headName, 64);
    memcpy(now.headTitle, g.msBook.headTitle, 64);
    memset(now.notes, 0, sizeof(now.notes));
    memcpy(now.notes, g.dismissed, g.nDismissed * sizeof(now.notes[0]));
    now.nNotes = g.nDismissed;
    changed = !SetSame(&now, &g.setWas);
    if (g.setKept && !changed)
        return;
    err = SetStore(&g.spec, g.folderBook || g.omni, g.omni, &g.setWas, &now);
    if (!err) {
        g.setWas = now;
        g.setKept = true;
        g.setWarned = false;
    } else if (changed && !g.setWarned) {   /* (a locked disk, nothing changed: no matter) */
        g.setWarned = true;
        SetFailed(err);
    }
}
