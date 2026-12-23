/*
 * notes.c - notes pages, as NEO's: a page of notes for the whole book and
 * one for each chapter, kept in a plain Markdown file beside the chapters
 * ("Notes.md" in a book folder, "<name> Notes.md" beside a single file).
 * Never printed or exported with the book.
 *
 * The file:
 *
 *   <!-- ... -->
 *
 *   The book's own notes.
 *
 *   ## The Harbour
 *
 *   The notes for the chapter whose heading is "The Harbour" (an untitled
 *   chapter's are under "Chapter 3", a Prologue's under "Prologue").
 *
 * Sections are written in the chapters' order; one no chapter has now (its
 * chapter deleted, say) is kept after them and shown under its old name. A
 * line of notes that starts with "##" is written "\##". A page left empty
 * isn't written.
 *
 * Names follow the chapters: while the book is open NotesIdle lines up the
 * chapters before and after each change (a changed title, or untitled
 * chapters numbered again, carry their notes along) and renames the
 * sections in the file after a pause, when the book closes, and when the
 * window opens. MoveChapter tells it of a chapter moved (NotesMoved).
 *
 * Book > Notes... opens the window: the pages on the left (The Book, then
 * the chapters), the page picked on the right, with the chapter's outline
 * note and open placeholders above it. A page is saved when another is
 * picked or the window closes. Scripts have the one page.
 *
 * The same window, with Add Page and Remove, is a pen name's shared pages
 * (ShowPages, from the Library: pages.c). Then the pages are shp, not pg.
 */
#include "nova.h"
#include <Lists.h>

enum { nDone = 1, nGo, nList, nHead, nBody, nMarks, nRemove };     /* (nGo: Add Page) */

#define kBodyMax 32000

static const char kIntro[] =
    "<!-- Notes kept with this book: its own first, then a \"## \" section for "
    "each chapter, under the chapter's name. -->\r\r";

typedef struct {
    Str63           name;
    unsigned char  *t;      /* its notes, as typed (not escaped), CR line ends */
    long            n;
    Boolean         taken;  /* (Write: put out already) */
} Page;

static FSSpec nf;
static short nBook;                 /* an omnibus' book, else 0 */
static unsigned char *bookText;     /* the book's own page */
static long bookLen;
static Page *pg;
static long npg;

/* the window's rows: 0 The Book, then chapters (rowChap), then pages that
   are no chapter's now (rowPage) */
static long *rowChap, *rowPage, nRows;

/* the shared pages, when the window is theirs: rowPage is the page, or -1
   for "At the front" and "At the back" */
static SharedPage *shp;
static long nshp;

static DialogPtr dlg;
static ListHandle list;
static TEHandle te;
static ControlHandle bar;
static Boolean locked, edited;
static long cur = -1;
static unsigned char *rawBody;
static long rawLen;
static short nLH;

/* ---------------------------------------------------------------- names */

static Boolean PEq(ConstStr255Param a, ConstStr255Param b)
{
    return a[0] == b[0] && memcmp(a + 1, b + 1, a[0]) == 0;
}

/* Chapter i's name for its notes: its heading's text, else "Chapter 3". */
static void KeyOf(long i, NoteKey *k)
{
    long s, e, j;
    ParaInfo *pi;
    unsigned char *t = k->cur;
    short f;

    LineParaRange(g.chaps[i].line, &s, &e);
    k->book = g.omni ? OmniBookAt(s) : 0;
    pi = GetPara(s, e);
    t[0] = 0;
    for (j = pi->prefix; j < e - s && t[0] < 47; j++) {
        for (f = 0; f < pi->nFoot; f++)
            if (j >= pi->footA[f] && j <= pi->footB[f])
                break;
        if (f < pi->nFoot || (pi->st[j] & ST_MARK))
            continue;
        if (pi->ch[j] == ' ' && (t[0] == 0 || t[t[0]] == ' '))
            continue;
        t[++t[0]] = pi->ch[j] == '\t' ? ' ' : pi->ch[j];
    }
    while (t[0] > 0 && t[t[0]] == ' ')
        t[0]--;
    k->untitled = t[0] == 0;
    if (k->untitled) {
        Str255 num;
        if (g.chaps[i].number > 0) {
            NumToString(g.chaps[i].number, num);
            PStrFromC(t, "Chapter ");
            memcpy(t + 1 + t[0], num + 1, num[0]);
            t[0] += num[0];
        } else
            PStrFromC(t, "Untitled");
    }
}

static Boolean Same(NoteKey *a, NoteKey *b)
{
    return a->book == b->book && a->untitled == b->untitled &&
           (a->untitled || PEq(a->cur, b->cur));
}

/* The chapters as they are now, lined up with the last look: each takes
   its notes' name in the file from the chapter it was. */
static void Track(void)
{
    long n = g.nChaps, on = g.nkN, i, j, p, q, om, nm;
    NoteKey *nw = (NoteKey *)malloc((n > 0 ? n : 1) * sizeof(NoteKey)), *old = g.nk;

    if (!nw)
        return;
    for (j = 0; j < n; j++)
        KeyOf(j, &nw[j]);
    if (!g.nkReady || !old) {
        for (j = 0; j < n; j++)
            memcpy(nw[j].file, nw[j].cur, nw[j].cur[0] + 1);
    } else {
        for (p = 0; p < on && p < n && Same(&old[p], &nw[p]); p++)
            memcpy(nw[p].file, old[p].file, sizeof(nw[p].file));
        for (q = 0; q < on - p && q < n - p && Same(&old[on - 1 - q], &nw[n - 1 - q]); q++)
            memcpy(nw[n - 1 - q].file, old[on - 1 - q].file, sizeof(nw[0].file));
        om = on - p - q;
        nm = n - p - q;
        if (om == 1 && nm == 1 && old[p].book == nw[p].book)
            memcpy(nw[p].file, old[p].file, sizeof(nw[p].file));    /* renamed */
        else
            for (j = p; j < p + nm; j++) {
                nw[j].file[0] = 0;          /* new: none of its own yet */
                for (i = p; i < p + om; i++)
                    if (old[i].book == nw[j].book && !old[i].untitled && !nw[j].untitled &&
                        PEq(old[i].cur, nw[j].cur)) {
                        memcpy(nw[j].file, old[i].file, sizeof(nw[j].file));
                        old[i].book = -1;   /* (taken) */
                        break;
                    }
            }
    }
    if (old)
        free(old);
    g.nk = nw;
    g.nkN = g.nkCap = n;
    g.nkReady = true;
    g.nkVersion = g.chapMenuVersion;
    for (j = 0; j < n; j++)
        if (nw[j].file[0] && !PEq(nw[j].file, nw[j].cur))
            g.nkPending = true;
}

/* A chapter moved from `from` to go before `to` (MoveChapter): the names
   move with it, so untitled chapters numbered again keep their notes. */
void NotesMoved(long from, long to)
{
    NoteKey k;
    long i;
    if (g.script)
        return;
    RebuildChapters();
    if (!g.nkReady || g.nkVersion != g.chapMenuVersion)
        Track();                        /* (what changed before it) */
    if (!g.nkReady || g.nkN != g.nChaps || from < 0 || from >= g.nkN)
        return;
    if (to > from)
        to--;
    if (to < 0 || to >= g.nkN || to == from)
        return;
    k = g.nk[from];
    if (to > from)
        for (i = from; i < to; i++)
            g.nk[i] = g.nk[i + 1];
    else
        for (i = from; i > to; i--)
            g.nk[i] = g.nk[i - 1];
    g.nk[to] = k;
}

/* ---------------------------------------------------------------- the file */

static Boolean NotesSpec(short b, FSSpec *f)
{
    OSErr err;
    FSSpec *spec = &g.spec;
    Boolean folder = g.folderBook;

    if (!g.hasFile)
        return false;
    if (g.omni) {
        if (b < 0 || b >= g.nVols)
            return false;
        spec = &g.vols[b].spec;
        folder = g.vols[b].folder;
    }
    if (folder)
        err = FSMakeFSSpec(spec->vRefNum, spec->parID, "\pNotes.md", f);
    else
        err = Companion(spec, " Notes.md", f);
    return err == noErr || err == fnfErr;
}

static void Forget(void)
{
    long i;
    for (i = 0; i < npg; i++)
        if (pg[i].t)
            free(pg[i].t);
    if (pg)
        free(pg);
    if (bookText)
        free(bookText);
    pg = NULL;
    npg = 0;
    bookText = NULL;
    bookLen = 0;
}

static long LineEnd(const unsigned char *b, long n, long i)
{
    while (i < n && b[i] != CR)
        i++;
    return i;
}

static Boolean HeadAt(const unsigned char *b, long n, long i)
{
    return n - i >= 3 && b[i] == '#' && b[i + 1] == '#' && b[i + 2] == ' ';
}

/* [a, b) of the file as typed ("\##" back to "##"), blank lines at its
   ends left out, into a new block */
static unsigned char *Take(const unsigned char *f, long a, long b, long *n)
{
    unsigned char *t;
    long o = 0, j;
    Boolean start = true;

    while (a < b && f[a] == CR)
        a++;
    while (b > a && (f[b - 1] == CR || f[b - 1] == ' '))
        b--;
    t = (unsigned char *)malloc(b - a + 1);
    if (!t) {
        *n = 0;
        return NULL;
    }
    for (; a < b; a++) {
        if (start && f[a] == '\\') {
            for (j = a; j < b && f[j] == '\\'; j++)
                ;
            if (j + 1 < b && f[j] == '#' && f[j + 1] == '#')
                a++;
        }
        t[o++] = f[a];
        start = f[a] == CR;
    }
    *n = o;
    return t;
}

static Boolean AddPage(ConstStr255Param name, unsigned char *t, long n)
{
    Page *np = (Page *)realloc(pg, (npg + 1) * sizeof(Page));
    if (!np)
        return false;
    pg = np;
    memset(&pg[npg], 0, sizeof(Page));
    memcpy(pg[npg].name, name, (name[0] < 63 ? name[0] : 63) + 1);
    if (name[0] > 63)
        pg[npg].name[0] = 63;
    pg[npg].t = t;
    pg[npg].n = n;
    npg++;
    return true;
}

static OSErr Load(void)
{
    short ref;
    OSErr err;
    long n, i, a, e, k;
    unsigned char *f;
    Str255 name;

    Forget();
    err = FSpOpenDF(&nf, fsRdPerm, &ref);
    if (err == fnfErr)
        return noErr;
    if (err)
        return err;
    GetEOF(ref, &n);
    f = (unsigned char *)malloc(n + 1);
    if (!f) {
        FSClose(ref);
        return memFullErr;
    }
    err = FSRead(ref, &n, f);
    FSClose(ref);
    if (err && err != eofErr) {
        free(f);
        return err;
    }
    f = FileLetters(f, &n);             /* UTF-8 to Mac Roman, CR line ends */
    if (!f)
        return memFullErr;
    i = 0;
    while (i < n && (f[i] == ' ' || f[i] == CR))
        i++;
    if (n - i >= 4 && memcmp(f + i, "<!--", 4) == 0) {     /* the note at the top */
        for (k = i + 4; k + 2 < n && memcmp(f + k, "-->", 3) != 0; k++)
            ;
        if (k + 2 < n)
            i = k + 3;
    }
    for (a = i; i < n && !(HeadAt(f, n, i) && (i == 0 || f[i - 1] == CR)); i = LineEnd(f, n, i) + 1)
        ;
    if (i > n)
        i = n;
    bookText = Take(f, a, i, &bookLen);
    while (i < n) {                     /* i: a "## " line */
        e = LineEnd(f, n, i);
        name[0] = 0;
        for (k = i + 3; k < e && name[0] < 255; k++)
            name[++name[0]] = f[k];
        while (name[0] > 0 && name[name[0]] == ' ')
            name[0]--;
        a = e + 1;
        for (i = a; i < n && !HeadAt(f, n, i); i = LineEnd(f, n, i) + 1)
            ;
        if (a > n)
            a = n;
        if (i > n)
            i = n;
        {
            long tn;
            unsigned char *t = Take(f, a, i, &tn);
            if (!AddPage(name, t, tn) && t)
                free(t);
        }
    }
    free(f);
    return noErr;
}

/* the page named name (one not taken yet, if avail), one with notes first */
static long FindPage(ConstStr255Param name, Boolean avail)
{
    long i;
    for (i = 0; i < npg; i++)
        if ((!avail || !pg[i].taken) && pg[i].n > 0 && EqualString(pg[i].name, name, false, true))
            return i;
    for (i = 0; i < npg; i++)
        if ((!avail || !pg[i].taken) && EqualString(pg[i].name, name, false, true))
            return i;
    return -1;
}

static long Put(unsigned char *out, long o, const char *s)
{
    while (*s)
        out[o++] = (unsigned char)*s++;
    return o;
}

static long Escape(const unsigned char *t, long n, unsigned char *out, long o)
{
    long i, j;
    Boolean start = true;
    for (i = 0; i < n; i++) {
        if (start) {
            for (j = i; j < n && t[j] == '\\'; j++)
                ;
            if (j + 1 < n && t[j] == '#' && t[j + 1] == '#')
                out[o++] = '\\';
        }
        out[o++] = t[i];
        start = t[i] == CR;
    }
    return o;
}

static long PutPage(unsigned char *out, long o, Page *p)
{
    p->taken = true;
    if (p->n == 0)
        return o;
    o = Put(out, o, "## ");
    memcpy(out + o, p->name + 1, p->name[0]);
    o += p->name[0];
    o = Put(out, o, "\r\r");
    o = Escape(p->t, p->n, out, o);
    return Put(out, o, "\r\r");
}

/* The pages back into the file: the book's, the chapters' in their order,
   then the rest. Nothing in any: the file goes. */
static OSErr Write(void)
{
    long cap = sizeof(kIntro) + 2 * bookLen + 16, o, i;
    unsigned char *out;
    OSErr err;
    Boolean any = bookLen > 0;

    for (i = 0; i < npg; i++) {
        cap += 2 * pg[i].n + pg[i].name[0] + 16;
        pg[i].taken = false;
        if (pg[i].n > 0)
            any = true;
    }
    if (!any) {
        err = FSpDelete(&nf);
        return err == fnfErr ? noErr : err;
    }
    out = (unsigned char *)malloc(cap);
    if (!out)
        return memFullErr;
    o = Put(out, 0, kIntro);
    if (bookLen > 0) {
        o = Escape(bookText, bookLen, out, o);
        o = Put(out, o, "\r\r");
    }
    for (i = 0; i < g.nkN; i++) {
        long k;
        if (g.nk[i].book != nBook)
            continue;
        k = FindPage(g.nk[i].cur, true);
        if (k >= 0)
            o = PutPage(out, o, &pg[k]);
    }
    for (i = 0; i < npg; i++)
        if (!pg[i].taken)
            o = PutPage(out, o, &pg[i]);
    while (o > 0 && out[o - 1] == CR)
        o--;
    out[o++] = CR;
    err = StoreFile(&nf, out, o);
    free(out);
    return err;
}

/* Book b's sections renamed as its chapters are now. Quietly: what can't
   be done waits for the window, which shows it under its old name. */
static void ApplyBook(short b)
{
    long i, k, t;
    Boolean any = false;
    long *src;

    for (i = 0; i < g.nkN; i++)
        if (g.nk[i].book == b && g.nk[i].file[0] && !PEq(g.nk[i].file, g.nk[i].cur))
            any = true;
    if (!any)
        return;
    nBook = b;
    if (!g.readOnly && NotesSpec(b, &nf) && Load() == noErr && npg > 0) {
        /* every rename found first, then made: "Chapter 5" to 6 and 6 to 7 */
        src = (long *)malloc(g.nkN * sizeof(long));
        if (src) {
            for (i = 0; i < npg; i++)
                pg[i].taken = false;
            for (i = 0; i < g.nkN; i++) {
                src[i] = -1;
                if (g.nk[i].book == b && g.nk[i].file[0] && !PEq(g.nk[i].file, g.nk[i].cur)) {
                    k = FindPage(g.nk[i].file, true);
                    if (k >= 0) {
                        src[i] = k;
                        pg[k].taken = true;
                    }
                }
            }
            for (i = 0; i < g.nkN; i++) {
                if (src[i] < 0)
                    continue;
                k = src[i];
                t = FindPage(g.nk[i].cur, true);  /* one there by that name: the two as one */
                if (t >= 0 && t != k && pg[k].n > 0) {
                    unsigned char *m = (unsigned char *)malloc(pg[t].n + pg[k].n + 2);
                    if (m) {
                        memcpy(m, pg[t].t, pg[t].n);
                        if (pg[t].n > 0) {
                            m[pg[t].n] = CR;
                            m[pg[t].n + 1] = CR;
                        }
                        memcpy(m + pg[t].n + (pg[t].n > 0 ? 2 : 0), pg[k].t, pg[k].n);
                        if (pg[t].t)
                            free(pg[t].t);
                        pg[t].t = m;
                        pg[t].n += pg[k].n + (pg[t].n > 0 ? 2 : 0);
                        pg[k].n = 0;
                    }
                } else
                    memcpy(pg[k].name, g.nk[i].cur, g.nk[i].cur[0] + 1);
            }
            free(src);
            Write();
        }
    }
    Forget();
    for (i = 0; i < g.nkN; i++)
        if (g.nk[i].book == b)
            memcpy(g.nk[i].file, g.nk[i].cur, g.nk[i].cur[0] + 1);
}

static void ApplyAll(void)
{
    short b, nb = g.omni ? g.nVols : 1;
    for (b = 0; b < nb; b++)
        ApplyBook(b);
    g.nkPending = false;
}

/* From the event loop: the chapters looked at after each change, the
   file's names put right after a pause. */
void NotesIdle(void)
{
    if (!g.win || g.script || g.outline)
        return;
    if (TickCount() - g.lastEditTick < 60)
        return;                         /* (while typing, not at every key) */
    RebuildChapters();
    if (!g.nkReady || g.nkVersion != g.chapMenuVersion)
        Track();
    if (g.nkPending && TickCount() - g.lastEditTick > 180)
        ApplyAll();
}

/* The book in g is closing. */
/* The file's names as the chapters have them now: before it is read by
   someone else (export.c) */
void NotesNow(void)
{
    if (!g.win || g.script)
        return;
    RebuildChapters();
    if (!g.nkReady || g.nkVersion != g.chapMenuVersion)
        Track();
    if (g.nkPending)
        ApplyAll();
}

void NotesForget(void)
{
    if (g.nkReady && !g.script) {
        RebuildChapters();
        Track();
        if (g.nkPending)
            ApplyAll();
    }
    if (g.nk)
        free(g.nk);
    g.nk = NULL;
    g.nkN = g.nkCap = 0;
    g.nkReady = g.nkPending = false;
}

/* ---------------------------------------------------------------- the window */

static void ItemRect(short item, Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(dlg, item, &type, &h, r);
}

static void ListFont(Boolean on)
{
    TextFont(on ? kFontIDGeneva : 0);
    TextSize(on ? 10 : 0);
}

static long Words(const unsigned char *t, long n)
{
    long w = 0, i;
    Boolean in = false;
    for (i = 0; i < n; i++) {
        Boolean c = t[i] != ' ' && t[i] != CR && t[i] != '\t';
        if (c && !in)
            w++;
        in = c;
    }
    return w;
}

/* row's page in the model, or -1 (none yet; the book's: -2) */
static long RowPage(long row)
{
    if (shp)
        return row >= 0 && row < nRows ? rowPage[row] : -1;
    if (row == 0)
        return -2;
    if (rowChap[row] >= 0)
        return FindPage(g.nk[rowChap[row]].cur, false);
    return rowPage[row];
}

static void RowLabel(long row, Str255 t)
{
    long k = RowPage(row), n = 0;
    Str255 num;
    if (shp) {
        if (k < 0) {
            PStrFromC(t, rowChap[row] ? "AT THE BACK" : "AT THE FRONT");
            return;
        }
        t[0] = 0;
        t[++t[0]] = ' ';
        t[++t[0]] = ' ';
        memcpy(t + t[0] + 1, shp[k].name + 1, shp[k].name[0]);
        t[0] += shp[k].name[0];
        if (shp[k].n > 0) {
            NumToString(Words(shp[k].t, shp[k].n), num);
            t[++t[0]] = ' ';
            t[++t[0]] = '(';
            memcpy(t + t[0] + 1, num + 1, num[0]);
            t[0] += num[0];
            t[++t[0]] = ')';
        }
        return;
    }
    if (row == 0) {
        PStrFromC(t, g.script ? "The Script" : "The Book");
        n = bookLen;
    } else if (rowChap[row] >= 0)
        ChapterLabel(rowChap[row], t);
    else {
        memcpy(t, pg[k].name, pg[k].name[0] + 1);
        if (t[0] < 200) {
            memcpy(t + t[0] + 1, " (gone)", 7);
            t[0] += 7;
        }
    }
    if (k >= 0)
        n = pg[k].n;
    if (n > 0 && t[0] < 240) {
        NumToString(row == 0 ? Words(bookText, bookLen) : Words(pg[k].t, pg[k].n), num);
        t[++t[0]] = ' ';                /* "3. Salt (118)": its words */
        t[++t[0]] = '(';
        memcpy(t + t[0] + 1, num + 1, num[0]);
        t[0] += num[0];
        t[++t[0]] = ')';
    }
}

/* the rows for book nBook: The Book, its chapters, the rest */
static Boolean MakeRows(void)
{
    long i, r = 1;
    if (rowChap)
        free(rowChap);
    if (rowPage)
        free(rowPage);
    if (shp) {
        rowChap = (long *)malloc((nshp + 2) * sizeof(long));
        rowPage = (long *)malloc((nshp + 2) * sizeof(long));
        if (!rowChap || !rowPage)
            return false;
        for (r = i = 0; i < nshp; i++) {
            if (i == 0 || shp[i].back != shp[i - 1].back) {
                rowChap[r] = shp[i].back;
                rowPage[r++] = -1;
            }
            rowChap[r] = shp[i].back;
            rowPage[r++] = i;
        }
        nRows = r;
        return true;
    }
    rowChap = (long *)malloc((1 + g.nkN + npg) * sizeof(long));
    rowPage = (long *)malloc((1 + g.nkN + npg) * sizeof(long));
    if (!rowChap || !rowPage)
        return false;
    rowChap[0] = rowPage[0] = -1;
    for (i = 0; i < npg; i++)
        pg[i].taken = false;
    if (!g.script)
        for (i = 0; i < g.nkN; i++) {
            long k;
            if (g.nk[i].book != nBook)
                continue;
            rowChap[r] = i;
            rowPage[r++] = -1;
            k = FindPage(g.nk[i].cur, true);
            if (k >= 0)
                pg[k].taken = true;
        }
    for (i = 0; i < npg; i++)
        if (!pg[i].taken && pg[i].n > 0) {
            rowChap[r] = -1;
            rowPage[r++] = i;
        }
    nRows = r;
    return true;
}

static void FillList(long sel)
{
    long i;
    Cell c;
    Str255 t;

    ListFont(true);
    LSetDrawingMode(false, list);
    LDelRow(0, 0, list);
    LAddRow((short)nRows, 0, list);
    for (i = 0; i < nRows; i++) {
        RowLabel(i, t);
        SetPt(&c, 0, (short)i);
        LSetCell(t + 1, t[0], c, list);
    }
    if (sel >= nRows)
        sel = nRows - 1;
    if (sel >= 0) {
        SetPt(&c, 0, (short)sel);
        LSetSelect(true, c, list);
        LAutoScroll(list);
    }
    LSetDrawingMode(true, list);
    {
        Rect r = (**list).rView;
        EraseRect(&r);
        LUpdate(((GrafPtr)dlg)->visRgn, list);
    }
    ListFont(false);
}

static long Selected(void)
{
    Cell c;
    SetPt(&c, 0, 0);
    return LGetSelect(true, &c, list) ? c.v : -1;
}

static void SelectRow(long row)
{
    Cell c;
    long s = Selected();
    ListFont(true);
    if (s >= 0 && s != row) {
        SetPt(&c, 0, (short)s);
        LSetSelect(false, c, list);
    }
    SetPt(&c, 0, (short)row);
    LSetSelect(true, c, list);
    LAutoScroll(list);
    ListFont(false);
}

static void BodyRects(Rect *frame, Rect *view, Rect *sb)
{
    ItemRect(nBody, frame);
    *sb = *frame;
    sb->left = sb->right - 16;
    *view = *frame;
    view->right = sb->left;
    InsetRect(view, 4, 3);
}

static short BodyVisible(void)
{
    Rect v = (**te).viewRect;
    short n = (v.bottom - v.top) / nLH;
    return n > 1 ? n : 1;
}

static short Lines(void)
{
    short n = (**te).nLines;
    long len = (**te).teLength;
    if (len > 0 && (*(**te).hText)[len - 1] == CR)
        n++;
    return n;
}

static short Top(void)
{
    return ((**te).viewRect.top - (**te).destRect.top) / nLH;
}

static void Sync(void)
{
    short max = Lines() - BodyVisible();
    if (max < Top())
        max = Top();
    if (max < 0)
        max = 0;
    SetControlMaximum(bar, max);
    SetControlValue(bar, Top());
}

static void BodyScrollTo(short v)
{
    TEScroll(0, (Top() - v) * nLH, te);
    Sync();
}

static pascal void Track1(ControlHandle c, short part)
{
    short v = GetControlValue(c), page = BodyVisible() - 1;
    if (page < 1)
        page = 1;
    switch (part) {
    case kControlUpButtonPart:   v -= 1; break;
    case kControlDownButtonPart: v += 1; break;
    case kControlPageUpPart:     v -= page; break;
    case kControlPageDownPart:   v += page; break;
    default: return;
    }
    SetControlValue(c, v);
    BodyScrollTo(GetControlValue(c));
}

/* a chapter's outline note (its card's), and the placeholders open in it,
   or in the whole book */
static void Info(long row, Str255 s)
{
    long a = 0, b = BufLen(), i, open = 0, ci = row > 0 ? rowChap[row] : -1;
    Str255 num;

    s[0] = 0;
    if (shp) {
        SharedPage *p = &shp[RowPage(row)];
        if (!p->fixed)
            PStrFromC(s, p->back ? "After the book, under this heading" :
                                   "Before the book, under this heading");
        else if (EqualString(p->name, "\pCopyright", false, true))
            PStrFromC(s, "[[title]], [[author]], [[year]] are filled in");
        else if (EqualString(p->name, "\pDedication", false, true))
            PStrFromC(s, "Centred, on a page of its own");
        else if (EqualString(p->name, "\pAlso By", false, true))
            PStrFromC(s, "Your other books, one on a line");
        else
            PStrFromC(s, "After the book, under this heading");
        return;
    }
    if (g.omni) {
        long base, end;
        OmniRange(nBook, &base, &end);
        a = base;
        b = end;
    }
    if (row > 0 && ci < 0) {
        PStrFromC(s, "No chapter has this name now: these notes are kept for it.");
        return;
    }
    if (ci >= 0) {
        long hs, he, ps, pe;
        ParaInfo *pi;
        LineParaRange(g.chaps[ci].line, &hs, &he);
        a = hs;
        if (ci + 1 < g.nChaps && LineStart(g.chaps[ci + 1].line) < b)
            b = LineStart(g.chaps[ci + 1].line);
        ps = he + 1;
        if (ps < b) {
            pe = ParaEnd(ps);
            pi = GetPara(ps, pe);
            if (pi->kind == PK_CARD) {
                long k = 4, e = pe - ps;
                while (e > 0 && pi->ch[e - 1] == ' ')
                    e--;
                if (e >= 3 && pi->ch[e - 1] == '>')
                    e -= 3;
                while (k < e && pi->ch[k] == ' ')
                    k++;
                while (e > k && pi->ch[e - 1] == ' ')
                    e--;
                PStrFromC(s, "Outline: ");
                for (; k < e && s[0] < 200; k++)
                    s[++s[0]] = pi->ch[k];
            }
        }
        if (s[0] == 0)
            PStrFromC(s, "No outline note");
    } else
        PStrFromC(s, g.script ? "For the whole script" : "For the whole book");
    for (i = a; i + 1 < b; i++)
        if (BufAt(i) == '[' && BufAt(i + 1) == '[') {
            long j;
            for (j = i + 2; j + 1 < b && BufAt(j) != CR; j++)
                if (BufAt(j) == ']' && BufAt(j + 1) == ']')
                    break;
            if (j + 1 < b && BufAt(j) == ']') {
                open++;
                i = j + 1;
            }
        }
    if (open > 0) {
        NumToString(open, num);
        if (s[0] < 220) {
            memcpy(s + s[0] + 1, ", ", 2);  /* (System 7's Geneva has no middle dot) */
            s[0] += 2;
            memcpy(s + s[0] + 1, num + 1, num[0]);
            s[0] += num[0];
            if (open == 1) {
                memcpy(s + s[0] + 1, " placeholder", 12);
                s[0] += 12;
            } else {
                memcpy(s + s[0] + 1, " placeholders", 13);
                s[0] += 13;
            }
        }
    }
}

static void DrawHead(void)
{
    Rect r;
    Str255 s;
    ItemRect(nHead, &r);
    EraseRect(&r);
    TextFont(0);
    TextSize(0);
    MoveTo(r.left, r.top + 12);
    if (shp)
        memcpy(s, shp[RowPage(cur)].name, shp[RowPage(cur)].name[0] + 1);
    else if (cur == 0)
        PStrFromC(s, g.script ? "The Script" : "The Book");
    else if (cur > 0 && rowChap[cur] >= 0)
        ChapterLabel(rowChap[cur], s);
    else if (cur > 0)
        memcpy(s, pg[rowPage[cur]].name, pg[rowPage[cur]].name[0] + 1);
    else
        s[0] = 0;
    TruncString(r.right - r.left, s, smTruncEnd);
    DrawString(s);
    ListFont(true);
    MoveTo(r.left, r.top + 28);
    Info(cur, s);
    TruncString(r.right - r.left, s, smTruncEnd);
    DrawString(s);
    ListFont(false);
}

static void DrawBody(void)
{
    Rect frame, view, sb;
    BodyRects(&frame, &view, &sb);
    EraseRect(&view);
    TEUpdate(&view, te);
    FrameRect(&frame);
    Draw1Control(bar);
}

static pascal void DrawItem(DialogPtr d, short item)
{
    Rect r;
    (void)d;
    if (item == nList) {
        ItemRect(nList, &r);
        ListFont(true);
        LUpdate(((GrafPtr)dlg)->visRgn, list);
        ListFont(false);
        InsetRect(&r, -1, -1);
        FrameRect(&r);
    } else if (item == nHead)
        DrawHead();
    else
        DrawBody();
}

/* Markdown m into the page: as typed, or styled */
static void SetBody(const unsigned char *m, long n)
{
    unsigned char *t = NULL, *face = NULL;
    long tn = n, i, j;
    TextStyle ts;

    if (n > kBodyMax)
        n = tn = kBodyMax;
    if (!gJournalMarks && n > 0) {
        t = (unsigned char *)malloc(n + 1);
        face = (unsigned char *)malloc(n + 1);
        if (t && face)
            tn = JInline(m, n, t, face);
        else {
            if (t)
                free(t);
            t = NULL;
        }
    }
    /* an empty record types in the style of the text last in it: a space
       given the style and deleted, or it would be the system font */
    TESetText(tn > 0 ? (t ? (Ptr)t : (Ptr)m) : (Ptr)" ", tn > 0 ? tn : 1, te);
    memset(&ts, 0, sizeof(ts));
    ts.tsFont = kFontIDGeneva;
    ts.tsSize = 10;
    TESetSelect(0, 32767, te);
    TESetStyle(doFont | doSize | doFace, &ts, false, te);
    if (tn == 0)
        TEDelete(te);
    if (t) {
        for (i = 0; i < tn; i = j) {
            for (j = i + 1; j < tn && face[j] == face[i]; j++)
                ;
            if (face[i]) {
                ts.tsFace = face[i];
                TESetSelect(i, j, te);
                TESetStyle(doFace, &ts, false, te);
            }
        }
        free(t);
    }
    if (face)
        free(face);
    TESetSelect(0, 0, te);
    TECalText(te);
}

/* the page as Markdown, in a new block */
static unsigned char *GetBody(long *n)
{
    long tn = (**te).teLength, r, k, b;
    unsigned char *t, *face, *out;
    TEStyleHandle sh;
    Handle h = (**te).hText;

    if (!edited) {
        out = (unsigned char *)malloc(rawLen + 1);
        if (out)
            memcpy(out, rawBody ? rawBody : (unsigned char *)"", rawLen);
        *n = rawLen;
        return out;
    }
    if (gJournalMarks) {
        out = (unsigned char *)malloc(tn + 1);
        if (out) {
            memcpy(out, *h, tn);
            *n = tn;
        }
        return out;
    }
    face = (unsigned char *)malloc(tn + 1);
    t = (unsigned char *)malloc(tn + 1);
    out = (unsigned char *)malloc(4 * tn + 8);
    if (!face || !t || !out) {
        if (face)
            free(face);
        if (t)
            free(t);
        if (out)
            free(out);
        return NULL;
    }
    memcpy(t, *h, tn);
    memset(face, 0, tn);
    sh = TEGetStyleHandle(te);
    if (sh) {
        HLock((Handle)sh);
        for (r = 0; r < (**sh).nRuns; r++) {
            b = (**sh).runs[r + 1].startChar;
            if (b > tn)
                b = tn;
            for (k = (**sh).runs[r].startChar; k < b; k++)
                face[k] = (*(**sh).styleTab)[(**sh).runs[r].styleIndex].stFace;
        }
        HUnlock((Handle)sh);
    }
    *n = JMarked(t, tn, face, out);
    free(t);
    free(face);
    return out;
}

static void ShowRow(long row)
{
    long k = RowPage(row);
    unsigned char *src = NULL, *body = NULL;
    long n = 0;
    Rect frame, view, sb;

    cur = row;
    if (shp) {
        src = shp[k].t;
        n = shp[k].n;
    } else if (k == -2) {
        src = bookText;
        n = bookLen;
    } else if (k >= 0) {
        src = pg[k].t;
        n = pg[k].n;
    }
    locked = n > kBodyMax;
    if (n > 0) {
        body = (unsigned char *)malloc(n + 1);
        if (body)
            memcpy(body, src, n);
        else {
            n = 0;
            locked = true;              /* (saved, it would be emptied) */
        }
    }
    if (rawBody)
        free(rawBody);
    rawBody = body;
    rawLen = n;
    edited = false;
    BodyRects(&frame, &view, &sb);
    (**te).destRect = (**te).viewRect;
    SetBody(body ? body : (unsigned char *)"", rawLen);
    Sync();
    InvalRect(&frame);
    ItemRect(nHead, &frame);
    InvalRect(&frame);
    {
        short type;
        Handle h;
        Rect r;
        GetDialogItem(dlg, nGo, &type, &h, &r);
        if (shp) {
            HiliteControl((ControlHandle)h, nshp < kPagesMax ? 0 : 255);
            GetDialogItem(dlg, nRemove, &type, &h, &r);
            HiliteControl((ControlHandle)h, shp[k].fixed ? 255 : 0);
        } else
            HiliteControl((ControlHandle)h, row > 0 && rowChap[row] >= 0 ? 0 : 255);
    }
    if (locked && !body)
        ErrorAlert("There isn't enough memory to show this page. It is safe in its file.", 0);
    else if (locked)
        ErrorAlert(shp ? "This page is too long to change here. All of it is safe in the "
                         "Shared Pages.md file, but only its start is shown."
                       : "This page is too long to change here. All of it is safe in the "
                         "Notes.md file, but only its start is shown.", 0);
}

/* The page shown back into the file, if it changed: false if that failed. */
static Boolean SaveRow(void)
{
    long n, k;
    unsigned char *body;
    OSErr err;

    if (cur < 0 || !edited || locked)
        return true;
    body = GetBody(&n);
    if (!body) {
        ErrorAlert(shp ? "There isn't enough memory to save the page."
                       : "There isn't enough memory to save the notes.", 0);
        return false;
    }
    while (n > 0 && (body[n - 1] == CR || body[n - 1] == ' '))
        n--;
    k = RowPage(cur);
    if (shp) {
        if (shp[k].t)
            free(shp[k].t);
        shp[k].t = body;
        shp[k].n = n;
    } else if (k == -2) {
        if (bookText)
            free(bookText);
        bookText = body;
        bookLen = n;
    } else if (k >= 0) {
        if (pg[k].t)
            free(pg[k].t);
        pg[k].t = body;
        pg[k].n = n;
    } else if (n > 0) {                 /* a chapter's first notes */
        if (!AddPage(g.nk[rowChap[cur]].cur, body, n)) {
            free(body);
            ErrorAlert("There isn't enough memory to save the notes.", 0);
            return false;
        }
    } else
        free(body);
    err = shp ? PagesStore(shp, nshp) : Write();
    if (err && shp) {
        ErrorAlert(err == fLckdErr || err == wPrErr || err == vLckdErr ?
                   "Nova couldn't save the pages: the disk or the file is locked." :
                   "Nova couldn't save the pages.", err);
        return false;
    }
    if (err) {
        ErrorAlert(err == fLckdErr || err == wPrErr || err == vLckdErr ?
                   "Nova couldn't save the notes: the disk or the file is locked." :
                   "Nova couldn't save the notes.", err);
        return false;
    }
    edited = false;
    if (rawBody)
        free(rawBody);
    rawBody = NULL;
    rawLen = 0;
    k = RowPage(cur);
    if (k == -2 || k >= 0) {
        unsigned char *t = shp ? shp[k].t : k == -2 ? bookText : pg[k].t;
        long tn = shp ? shp[k].n : k == -2 ? bookLen : pg[k].n;
        rawBody = (unsigned char *)malloc(tn + 1);
        if (rawBody) {
            memcpy(rawBody, t, tn);
            rawLen = tn;
        }
    }
    return true;
}

static void SwitchTo(long row)
{
    if (row == cur)
        return;
    if (!SaveRow()) {
        SelectRow(cur);
        return;
    }
    FillList(row);                      /* (its word counts) */
    ShowRow(row);
}

static void Emphasis(unsigned char b)
{
    TextStyle ts;
    long a = (**te).selStart, e = (**te).selEnd, k;
    const char *m = JMark(b);

    if (gJournalMarks) {
        k = strlen(m);
        if ((**te).teLength + 2 * k > kBodyMax) {
            SysBeep(10);
            return;
        }
        TESetSelect(e, e, te);
        TEInsert(m, k, te);
        TESetSelect(a, a, te);
        TEInsert(m, k, te);
        TESetSelect(a + k, e + k, te);
        {
            Rect v = (**te).viewRect;
            InvalRect(&v);
        }
    } else {
        memset(&ts, 0, sizeof(ts));
        ts.tsFace = b;
        TESetStyle(doFace | doToggle, &ts, true, te);
    }
    edited = true;
    Sync();
}

static void ToggleMarks(void)
{
    long n;
    unsigned char *m = GetBody(&n);
    short type;
    Handle h;
    Rect r;

    if (!m) {
        SysBeep(10);
        return;
    }
    if (edited) {
        if (rawBody)
            free(rawBody);
        rawBody = m;
        rawLen = n;
        edited = false;
    } else
        free(m);
    gJournalMarks = !gJournalMarks;
    GetDialogItem(dlg, nMarks, &type, &h, &r);
    SetControlValue((ControlHandle)h, gJournalMarks);
    (**te).destRect = (**te).viewRect;
    SetBody(rawBody ? rawBody : (unsigned char *)"", rawLen);
    Sync();
    ItemRect(nBody, &r);
    InvalRect(&r);
    SavePrefs();
}

static pascal Boolean Filter(DialogPtr d, EventRecord *ev, short *item)
{
    ModalFilterUPP std;
    Rect r, fr, view, sb;
    Point p;
    long before;
    short part;
    ControlHandle c;
    static ControlActionUPP trackUPP;
    unsigned char ch;

    SetPort(d);
    switch (ev->what) {
    case nullEvent:
        if (!(**te).active)
            TEActivate(te);
        TEIdle(te);
        if (FrontWindow() == d) {
            CursHandle ib;
            GetMouse(&p);
            BodyRects(&fr, &view, &sb);
            if (PtInRect(p, &view) && (ib = GetCursor(iBeamCursor)) != NULL)
                SetCursor(*ib);
            else
                InitCursor();
        }
        break;
    case mouseDown:
        if (FrontWindow() != d)
            break;
        p = ev->where;
        GlobalToLocal(&p);
        ItemRect(nList, &r);
        if (PtInRect(p, &r)) {
            before = Selected();
            ListFont(true);
            LClick(p, ev->modifiers, list);
            ListFont(false);
            if (Selected() < 0 || (shp && RowPage(Selected()) < 0))
                SelectRow(before >= 0 ? before : cur);
            else if (Selected() != cur)
                SwitchTo(Selected());
            *item = nList;
            return true;
        }
        part = FindControl(p, d, &c);
        if (c == bar && part) {
            if (part == kControlIndicatorPart) {
                TrackControl(c, p, NULL);
                BodyScrollTo(GetControlValue(c));
            } else {
                if (!trackUPP)
                    trackUPP = NewControlActionUPP(Track1);
                TrackControl(c, p, trackUPP);
            }
            *item = nBody;
            return true;
        }
        ItemRect(nBody, &r);
        if (PtInRect(p, &r)) {
            TEClick(p, (ev->modifiers & shiftKey) != 0, te);
            Sync();
            *item = nBody;
            return true;
        }
        break;
    case keyDown:
    case autoKey:
        ch = ev->message & charCodeMask;
        if (ev->modifiers & cmdKey) {
            switch (ch | 0x20) {
            case 'x': case 'c': case 'v': case 'a':
                if ((ch | 0x20) == 'c' || (!locked && (ch | 0x20) == 'x')) {
                    if ((ch | 0x20) == 'x') {
                        TECut(te);
                        edited = true;
                    } else
                        TECopy(te);
                    ZeroScrap();
                    TEToScrap();
                } else if ((ch | 0x20) == 'v' && !locked) {
                    TEFromScrap();
                    if ((**te).teLength + TEGetScrapLength() - ((**te).selEnd - (**te).selStart)
                        > kBodyMax)
                        SysBeep(10);
                    else {
                        TEPaste(te);
                        edited = true;
                    }
                } else if ((ch | 0x20) == 'a')
                    TESetSelect(0, 32767, te);
                else
                    SysBeep(10);
                Sync();
                *item = nBody;
                return true;
            case 'b': case 'i': case 'u':
                if (!locked)
                    Emphasis((ch | 0x20) == 'b' ? bold : (ch | 0x20) == 'i' ? italic : underline);
                else
                    SysBeep(10);
                *item = nBody;
                return true;
            }
            break;
        }
        if (ch == 3) {                  /* Enter */
            *item = nDone;
            return true;
        }
        if (ch == 27)                   /* Esc: Done too (nothing is lost) */
            break;
        if (locked || ((**te).teLength >= kBodyMax && (ch >= ' ' || ch == CR || ch == '\t')))
            SysBeep(10);
        else {
            TEKey(ch, te);
            if (ch < 28 || ch > 31)     /* not an arrow key */
                edited = true;
        }
        Sync();
        *item = nBody;
        return true;
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

/* The pages have changed: saved, and the list made again on page at. */
static void Rearranged(long at)
{
    long i;
    OSErr err = PagesStore(shp, nshp);
    if (err)
        ErrorAlert("Nova couldn't save the pages.", err);
    if (!MakeRows())
        return;
    for (i = 0; i < nRows - 1 && rowPage[i] != at; i++)
        ;
    FillList(i);
    ShowRow(i);
}

/* Add Page: its title, and which end of the book. */
static void AddShared(void)
{
    DialogPtr d;
    short item, type;
    Handle h, th;
    Rect r;
    Str255 t;
    long i, at;
    Boolean back = cur >= 0 && shp[RowPage(cur)].back;

    if (!SaveRow() || nshp >= kPagesMax)
        return;
    d = GetNewDialog(161, NULL, (WindowPtr)-1);
    if (!d)
        return;
    GetDialogItem(d, 4, &type, &th, &r);
    SetDialogDefaultItem(d, 1);
    SetDialogCancelItem(d, 2);
    ShowWindow(d);
    InitCursor();
    for (;;) {
        GetDialogItem(d, 5, &type, &h, &r);
        SetControlValue((ControlHandle)h, !back);
        GetDialogItem(d, 6, &type, &h, &r);
        SetControlValue((ControlHandle)h, back);
        ModalDialog(NULL, &item);
        if (item == 5 || item == 6)
            back = item == 6;
        if (item == 2)
            break;
        if (item == 1) {
            GetDialogItemText(th, t);
            while (t[0] > 0 && t[t[0]] == ' ')
                t[0]--;
            while (t[0] > 0 && (t[1] == ' ' || t[1] == '#'))
                memmove(t + 1, t + 2, --t[0]);
            for (i = 0; i < nshp; i++)
                if (shp[i].back == back && EqualString(shp[i].name, t, false, true))
                    break;
            if (t[0] > 0 && t[0] <= 60 && i == nshp)
                break;
            SysBeep(10);                /* no title, or there already */
            SelectDialogItemText(d, 4, 0, 32767);
        }
    }
    DisposeDialog(d);
    SetPort(dlg);
    if (item == 2)
        return;
    for (at = 0; at < nshp && shp[at].back <= back; at++)
        ;
    memmove(shp + at + 1, shp + at, (nshp - at) * sizeof(SharedPage));
    memset(&shp[at], 0, sizeof(SharedPage));
    memcpy(shp[at].name, t, t[0] + 1);
    shp[at].back = back;
    nshp++;
    Rearranged(at);
}

static void RemoveShared(void)
{
    long k = RowPage(cur);
    if (shp[k].fixed)
        return;
    ParamText(shp[k].name, "\p", "\p", "\p");
    if ((shp[k].n > 0 || edited) && CautionAlert(184, NULL) != 1) {
        SetPort(dlg);
        return;
    }
    SetPort(dlg);
    if (shp[k].t)
        free(shp[k].t);
    memmove(shp + k, shp + k + 1, (nshp - k - 1) * sizeof(SharedPage));
    nshp--;
    edited = false;
    Rearranged(k < nshp && k > 0 && shp[k].back != shp[k - 1].back ? k - 1 : k < nshp ? k : nshp - 1);
}

/* The window, on row: for the notes, or the shared pages of who. The
   chapter to go to, or -1. */
static long Window(long row, ConstStr255Param who)
{
    short item, type;
    Handle h;
    Rect r, view, bounds, frame, sb;
    Point cell;
    UserItemUPP drawUPP;
    ModalFilterUPP filterUPP;
    long goTo = -1;
    Boolean failed = false;

    dlg = GetNewDialog(shp ? 159 : 158, NULL, (WindowPtr)-1);
    if (!dlg)
        return -1;
    if (shp) {
        Str255 t;
        PStrFromC(t, "Shared Pages: ");
        memcpy(t + t[0] + 1, who + 1, who[0]);
        t[0] += who[0];
        SetWTitle(dlg, t);
    } else if (g.omni) {
        Str255 t;
        PStrFromC(t, "Notes: ");
        memcpy(t + t[0] + 1, g.vols[nBook].title + 1, g.vols[nBook].title[0]);
        t[0] += g.vols[nBook].title[0];
        SetWTitle(dlg, t);
    }
    SetPort(dlg);
    drawUPP = NewUserItemUPP(DrawItem);
    filterUPP = NewModalFilterUPP(Filter);
    GetDialogItem(dlg, nList, &type, &h, &r);
    SetDialogItem(dlg, nList, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, nHead, &type, &h, &r);
    SetDialogItem(dlg, nHead, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, nBody, &type, &h, &r);
    SetDialogItem(dlg, nBody, type, (Handle)drawUPP, &r);

    ItemRect(nList, &view);
    view.right -= 15;
    SetRect(&bounds, 0, 0, 1, 0);
    SetPt(&cell, view.right - view.left, 14);
    ListFont(true);
    list = LNew(&view, &bounds, cell, 0, dlg, true, false, false, true);
    BodyRects(&frame, &view, &sb);
    te = TEStyleNew(&view, &view);
    {
        FontInfo fi;
        GetFontInfo(&fi);
        nLH = fi.ascent + fi.descent + fi.leading;
    }
    ListFont(false);
    bar = NewControl(dlg, &sb, "\p", true, 0, 0, 0, scrollBarProc, 0);
    if (!list || !te || !bar) {
        if (list)
            LDispose(list);
        if (te)
            TEDispose(te);
        LeavePort(dlg);
        DisposeDialog(dlg);
        DisposeUserItemUPP(drawUPP);
        DisposeModalFilterUPP(filterUPP);
        dlg = NULL;
        return -1;
    }
    TEAutoView(true, te);
    GetDialogItem(dlg, nMarks, &type, &h, &r);
    SetControlValue((ControlHandle)h, gJournalMarks);
    (**list).selFlags = lOnlyOne;
    cur = -1;
    FillList(row);
    ShowRow(row);
    SetDialogDefaultItem(dlg, nDone);
    SetDialogCancelItem(dlg, nDone);
    ShowWindow(dlg);
    InitCursor();
    TEActivate(te);
    TESetSelect(32767, 32767, te);      /* carry on at the page's end */
    Sync();

    for (;;) {
        ModalDialog(filterUPP, &item);
        if (shp && item == nGo)
            AddShared();
        else if (shp && item == nRemove)
            RemoveShared();
        else if (item == nDone || item == nGo) {
            if (SaveRow() || failed) {
                if (item == nGo && cur > 0 && rowChap[cur] >= 0)
                    goTo = rowChap[cur];
                break;
            }
            failed = true;
        } else if (item == nMarks)
            ToggleMarks();
    }
    if (rawBody)
        free(rawBody);
    rawBody = NULL;
    rawLen = 0;
    TEDispose(te);
    te = NULL;
    LDispose(list);
    LeavePort(dlg);
    DisposeDialog(dlg);
    dlg = NULL;
    bar = NULL;
    DisposeUserItemUPP(drawUPP);
    DisposeModalFilterUPP(filterUPP);
    return goTo;
}

void ShowNotes(void)
{
    OSErr err;
    long row = 0, i, ch, goTo;

    CardsCommit();
    nBook = g.omni ? OmniBookAt(g.selStart) : 0;
    if (!NotesSpec(nBook, &nf)) {
        ErrorAlert(g.omni ? "Put the cursor in one of the books first: each keeps its own notes."
                          : "Save the book first: its notes are kept in a file beside it.", 0);
        return;
    }
    if (!g.script) {                    /* the names in the file as the chapters are */
        RebuildChapters();
        Track();
        ApplyAll();
    }
    err = Load();
    if (err) {
        ErrorAlert("Nova couldn't read the notes file.", err);
        return;
    }
    if (!MakeRows()) {
        Forget();
        ErrorAlert("There isn't enough memory to show the notes.", 0);
        return;
    }
    ch = g.script ? -1 : CurrentChapter();      /* open on the chapter being written */
    for (i = 1; i < nRows; i++)
        if (rowChap[i] >= 0 && rowChap[i] == ch)
            row = i;

    goTo = Window(row, NULL);
    if (rowChap)
        free(rowChap);
    if (rowPage)
        free(rowPage);
    rowChap = rowPage = NULL;
    Forget();
    if (g.win)
        SetPort(g.win);
    if (goTo >= 0)
        GotoChapter(goTo);
}

/* The shared pages of pen, the name written as now. */
void ShowPages(ConstStr255Param pen)
{
    OSErr err;

    shp = (SharedPage *)malloc(kPagesMax * sizeof(SharedPage));
    err = shp ? PagesLoad(shp, &nshp) : memFullErr;
    if (!err && !MakeRows())
        err = memFullErr;
    if (err)
        ErrorAlert(err == memFullErr ? "There isn't enough memory to show the pages." :
                                       "Nova couldn't read the Shared Pages file.",
                   err == memFullErr ? 0 : err);
    else
        Window(1, pen);
    if (shp) {
        PagesFree(shp, nshp);
        free(shp);
    }
    shp = NULL;
    nshp = 0;
    if (rowChap)
        free(rowChap);
    if (rowPage)
        free(rowPage);
    rowChap = rowPage = NULL;
}
