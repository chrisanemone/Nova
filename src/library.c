/*
 * library.c - the library: every book on shelves, as NEO's bookshelf.
 *
 * The books live in one folder, "Nova Library", at the top of the
 * startup disk unless it has been moved (Nova Preferences remembers it by
 * its disk's creation date and its folder number, so a move or a rename
 * in the Finder is followed). Each folder in it is a shelf, and each book
 * on the shelf is a book folder (or a single Markdown file, or a script's
 * folder: "<title>" holding "<title>.fountain" and its companions). So the
 * Finder can tidy the library too: rename a shelf, drag a book to
 * another, and the window shows it the next time it comes to the front.
 * If its disk isn't there, the startup disk's library is used until Nova
 * is next opened.
 * A hidden file, "Nova Library Order", keeps the order of the shelves
 * and of the books on each; anything it doesn't name goes at the end.
 * Another, "Nova Pen Names", keeps the names the writer writes under, as
 * NEO's pen names: each owns some of the shelves, and the window shows
 * only the shelves of the name written as now (see "pen names" below).
 *
 * The window opens at launch. A book is a cover: a band of colour (a
 * pattern on a black-and-white screen), chosen in Get Info or else by its
 * title, the title
 * itself, and under it its words and, if it has a word goal, a bar.
 * Double-click a cover (or Return) to open the book; drag it to another
 * place or shelf; Control-click it or a shelf's name for more. Words come
 * from the book's 'FOwc' resource, which Nova writes at every save
 * (doc.c); a book Nova hasn't saved yet is counted here, in idle time.
 */
#include "nova.h"
#include "neo.h"

#define kOrderName  "\pNova Library Order"
#define kLibName    "\pNova Library"
#define kFirstShelf "\pWorks in Progress"
#define kPenFile    "\pNova Pen Names"
#define kPagesFile  "\pShared Pages.md"
#define kMaxPens    12
#define kPenH       26    /* "Writing as ..." at the top */

#define kMargin   16
#define kHeadH    28      /* a shelf's name */
#define kCoverW   76
#define kCoverH   104
#define kGap      18
#define kUnderH   30      /* words and the bar under a cover */
#define kPlankH   8
#define kRowH     (kCoverH + kUnderH + kPlankH + 6)
#define kAddH     30      /* "+ New Shelf" at the end */
#define kArtH     54      /* the height of a cover's design */
#define kColours  12      /* a cover's colours, MENU 182 after "Automatic" */
#define kInfoID   182     /* Get Info: DLOG, DITL, CNTL and MENU */

typedef struct {
    Str63   name;           /* as in the Finder */
    FSSpec  spec;           /* the book file to open */
    long    folder;         /* its folder's number, or 0 for a single file */
    short   shelf;
    long    words;          /* -1: not known yet */
    long    goal;
    short   colour;         /* 0: by its title; 1-12: one of kColours */
    long    design;         /* its cover's design (covers.c); 0: plain */
    Boolean noPages;        /* goes out without the shared pages (pages.c) */
    struct { long goal, colour, design; Boolean noPages; } was;     /* as read, or last stored */
    FileMark mark;          /* its files now */
    Boolean recount;        /* they've changed since words: count again */
    short   countAt;        /* counting it: the next file, by index */
    long    countSoFar;
    long    parent;         /* the folder it is in: a shelf's, or a series' */
    Boolean series;         /* a series: folder is its folder, spec its .omnibus file */
    short   mFirst, mN;     /* a series' books, in lib.m */
    short   owner;          /* a book in a series: its series, in lib.b */
} LBook;

typedef struct {
    Str63   name;
    long    dirID;
    short   first, n;       /* its books, in lib.b */
    long    top;            /* where it starts in the window, unscrolled */
    short   rows;
} LShelf;

static struct {
    WindowPtr   w;
    ControlHandle bar;
    short       vRef;
    long        dir;
    Boolean     found;
    LShelf     *s;  short ns;
    LBook      *b;  short nb;   /* what is on the shelves: books and series */
    LBook      *m;  short nm;   /* the books in the series */
    short       cols, x0;
    long        height, scroll;
    short       sel;            /* a book, or -1 */
    short       selShelf;       /* the shelf for New Book */
    Boolean     prefKnown;
    unsigned long prefVol;
    long        prefDir;
    unsigned long shown;        /* when the window opened, until it comes to the front */
} lib = { NULL, NULL, 0, 0, false, NULL, 0, NULL, 0, NULL, 0, 0, 0, 0, 0, -1, 0, false, 0, 0 };

/* ---------------------------------------------------------------- preferences */

Boolean GetLibraryPrefs(unsigned long *vol, long *dir)
{
    *vol = lib.prefVol;
    *dir = lib.prefDir;
    return lib.prefKnown;
}

void SetLibraryPrefs(unsigned long vol, long dir)
{
    lib.prefVol = vol;
    lib.prefDir = dir;
    lib.prefKnown = true;
}

static unsigned long VolDate(short vRef)
{
    HParamBlockRec pb;
    memset(&pb, 0, sizeof(pb));
    pb.volumeParam.ioVRefNum = vRef;
    if (PBHGetVInfoSync(&pb) != noErr)
        return 0;
    return pb.volumeParam.ioVCrDate;
}

/* The folder dir on vRef: still there, and a folder? */
static Boolean IsFolder(short vRef, long dir)
{
    CInfoPBRec pb;
    Str63 name;
    memset(&pb, 0, sizeof(pb));
    name[0] = 0;
    pb.dirInfo.ioNamePtr = name;
    pb.dirInfo.ioVRefNum = vRef;
    pb.dirInfo.ioFDirIndex = -1;
    pb.dirInfo.ioDrDirID = dir;
    return PBGetCatInfoSync(&pb) == noErr && (pb.dirInfo.ioFlAttrib & ioDirMask);
}

/* Finds the library folder, making it (with a first shelf) if need be. */
static Boolean FindLibrary(void)
{
    short vRef, i;
    long sysDir, dir;
    HParamBlockRec pb;
    Str63 vname;
    FSSpec f;
    Boolean away = false;

    if (lib.found && IsFolder(lib.vRef, lib.dir))
        return true;
    lib.found = false;
    /* where Nova Preferences says */
    if (lib.prefKnown) {
        away = true;                    /* until its disk is found */
        for (i = 1; i < 64; i++) {
            memset(&pb, 0, sizeof(pb));
            pb.volumeParam.ioNamePtr = vname;
            pb.volumeParam.ioVolIndex = i;
            if (PBHGetVInfoSync(&pb) != noErr)
                break;
            if (pb.volumeParam.ioVCrDate != lib.prefVol)
                continue;
            away = false;
            if (IsFolder(pb.volumeParam.ioVRefNum, lib.prefDir)) {
                lib.vRef = pb.volumeParam.ioVRefNum;
                lib.dir = lib.prefDir;
                lib.found = true;
                return true;
            }
        }
    }
    /* else at the top of the startup disk */
    if (FindFolder(kOnSystemDisk, kSystemFolderType, false, &vRef, &sysDir) != noErr)
        return false;
    if (FSMakeFSSpec(vRef, fsRtDirID, kLibName, &f) == noErr) {
        CInfoPBRec cp;
        memset(&cp, 0, sizeof(cp));
        cp.dirInfo.ioNamePtr = f.name;
        cp.dirInfo.ioVRefNum = vRef;
        cp.dirInfo.ioDrDirID = fsRtDirID;
        if (PBGetCatInfoSync(&cp) != noErr || !(cp.dirInfo.ioFlAttrib & ioDirMask))
            return false;
        dir = cp.dirInfo.ioDrDirID;
    } else {
        long shelf;
        if (DirCreate(vRef, fsRtDirID, kLibName, &dir) != noErr)
            return false;
        DirCreate(vRef, dir, kFirstShelf, &shelf);
    }
    lib.vRef = vRef;
    lib.dir = dir;
    lib.found = true;
    if (away) {                         /* for now: the saved place is kept */
        ErrorAlert("The disk your library is on isn't here, so Nova is using the library on "
                   "the startup disk for now. To go back to yours, quit Nova, put that disk "
                   "in and open Nova again.", 0);
        return true;
    }
    SetLibraryPrefs(VolDate(vRef), dir);
    SavePrefs();
    return true;
}

/* The library folder, found (or made) if need be: for spell.c's words. */
Boolean LibraryFolder(short *vRef, long *dir)
{
    if (!FindLibrary())
        return false;
    *vRef = lib.vRef;
    *dir = lib.dir;
    return true;
}

/* ---------------------------------------------------------------- reading the folder */

static Boolean EndsWith(ConstStr255Param s, const char *tail)
{
    short n = strlen(tail), i;
    if (s[0] < n)
        return false;
    for (i = 0; i < n; i++) {
        unsigned char a = s[s[0] - n + 1 + i], b = (unsigned char)tail[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b)
            return false;
    }
    return true;
}

/* ---- the files a book's words were counted in ---- */

/* As they are now. folder: a book folder's chapters; else the one file. */
void MarkFiles(FSSpec *book, Boolean folder, FileMark *m)
{
    CInfoPBRec pb;
    Str63 name;
    long num;
    short i;

    m->n = m->size = m->date = 0;
    for (i = folder ? 1 : 0; ; i++) {
        memset(&pb, 0, sizeof(pb));
        if (!folder)
            memcpy(name, book->name, book->name[0] + 1);
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = book->vRefNum;
        pb.hFileInfo.ioDirID = book->parID;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr) {
            if (!folder)
                m->n = -1;
            return;
        }
        if (!folder) {
            m->n = 1;
            m->size = pb.hFileInfo.ioFlLgLen;
            return;
        }
        if (!(pb.hFileInfo.ioFlAttrib & ioDirMask) && IsChapterFile(book->vRefNum, book->parID, name, &num)) {
            m->n++;
            m->size += pb.hFileInfo.ioFlLgLen;
            m->date += pb.hFileInfo.ioFlMdDat;
        }
    }
}

/* Out of, and into, the resource file that is open now, beside the words. */
void MarkGet(FileMark *m)
{
    Handle h = Get1Resource(kMarkType, 128);
    m->n = -1;
    if (h && GetHandleSize(h) >= (long)sizeof(FileMark))
        *m = *(FileMark *)*h;
}

void MarkPut(const FileMark *m)
{
    Handle h = Get1Resource(kMarkType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    if (m->n >= 0 && PtrToHand(m, &h, sizeof(FileMark)) == noErr) {
        AddResource(h, kMarkType, 128, "\p");
        WriteResource(h);
    }
}

Boolean MarkSame(const FileMark *a, const FileMark *b)
{
    return a->n >= 0 && a->n == b->n && a->size == b->size && a->date == b->date;
}

/* The book's words, as its last save left them ('FOwc'), and its settings. */
static void SetsShown(LBook *b)
{
    b->was.goal = b->goal;
    b->was.colour = b->colour;
    b->was.design = b->design;
    b->was.noPages = b->noPages;
}

static Boolean ScriptDir(LBook *b);

static void ReadCount(LBook *b)
{
    short rf;
    Handle h;
    BookSet s;
    FileMark m;

    b->words = -1;
    m.n = -1;
    memset(&s, 0, sizeof(s));
    SetResLoad(true);
    rf = OpenState(&b->spec);
    if (rf != -1) {
        h = Get1Resource(kCountType, 128);
        if (h && GetHandleSize(h) >= 2 * (long)sizeof(long))
            b->words = ((long *)*h)[0];
        SetFromCount(&s);
        MarkGet(&m);
        CloseResFile(rf);
        UseResFile(g.appResFile);
    }
    MarkFiles(&b->spec, b->folder && !ScriptDir(b), &b->mark);
    b->recount = b->words < 0 || !MarkSame(&b->mark, &m);
    SetLoad(&b->spec, b->folder != 0, false, &s);
    b->goal = s.goal;
    b->colour = (short)s.colour;
    b->design = s.design;
    b->noPages = s.noPages;
    SetsShown(b);
}

static LBook *AddTo(LBook **arr, short *n, short shelf)
{
    LBook *nb = (LBook *)realloc(*arr, (*n + 1) * sizeof(LBook));
    if (!nb)
        return NULL;
    *arr = nb;
    memset(&nb[*n], 0, sizeof(LBook));
    nb[*n].shelf = shelf;
    nb[*n].words = -1;
    nb[*n].owner = -1;
    return &nb[(*n)++];
}

/* ---- a series: a folder of books on a shelf, with a "<name>.omnibus"
   file (type 'NOVs') that lists them in order, one name a line ---- */

#define kSeriesType 'NOVs'
#define kSeriesExt  ".omnibus"

/* The series file in folder dir, if there is one. */
static Boolean FindSeriesFile(short vRef, long dir, FSSpec *f)
{
    CInfoPBRec pb;
    Str63 name;
    short i;
    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRef;
        pb.hFileInfo.ioDirID = dir;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            return false;
        if (!(pb.hFileInfo.ioFlAttrib & ioDirMask) &&
            (pb.hFileInfo.ioFlFndrInfo.fdType == kSeriesType || EndsWith(name, kSeriesExt)))
            return FSMakeFSSpec(vRef, dir, name, f) == noErr;
    }
}

/* Where series `name`'s file is, or would be. */
static void SeriesFileSpec(short vRef, long dir, ConstStr255Param name, FSSpec *f)
{
    Str63 fn;
    if (FindSeriesFile(vRef, dir, f))
        return;
    MakeName(fn, name, 31 - (sizeof(kSeriesExt) - 1), kSeriesExt);
    FSMakeFSSpec(vRef, dir, fn, f);
}

/* Is entry `name` of folder dir a book? *book: its book file (or the file). */
static Boolean BookEntry(short vRef, long dir, CInfoPBRec *pb, ConstStr255Param name,
                         FSSpec *book, long *folder)
{
    if (pb->hFileInfo.ioFlAttrib & ioDirMask) {
        *folder = pb->dirInfo.ioDrDirID;
        return FindBookIn(vRef, *folder, book) || FindScriptIn(vRef, *folder, name, book);
    }
    *folder = 0;
    /* a single-file book: Markdown, not one of its companions */
    if (!BookExt(name) || (pb->hFileInfo.ioFlFndrInfo.fdFlags & kIsInvisible) ||
        IsCompanion(vRef, dir, name))
        return false;
    return FSMakeFSSpec(vRef, dir, name, book) == noErr;
}

/* A folder that isn't a book is a series if it has a series file or a
   book in it ("Nova Backups", where single files' backups go, never is). */
static Boolean IsSeriesFolder(short vRef, long dir, ConstStr255Param name)
{
    CInfoPBRec pb;
    Str63 n;
    FSSpec f;
    long folder;
    short i;
    if (EqualString(name, "\pNova Backups", false, true))
        return false;
    if (FindSeriesFile(vRef, dir, &f))
        return true;
    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = n;
        pb.hFileInfo.ioVRefNum = vRef;
        pb.hFileInfo.ioDirID = dir;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            return false;
        if (BookEntry(vRef, dir, &pb, n, &f, &folder))
            return true;
    }
}

/* The books in folder dir, added to *arr: and on a shelf, its series. */
static void ReadBooks(short vRef, long dir, short shelf, LBook **arr, short *n, Boolean onShelf)
{
    CInfoPBRec pb;
    Str63 name;
    short i;
    FSSpec book;
    long folder;

    for (i = 1; ; i++) {
        LBook *b;
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRef;
        pb.hFileInfo.ioDirID = dir;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        if (!onShelf && EqualString(name, "\pFront Matter.md", false, true))
            continue;                   /* the omnibus' own (omnibus.c) */
        if (BookEntry(vRef, dir, &pb, name, &book, &folder)) {
            if (!(b = AddTo(arr, n, shelf)))
                break;
            memcpy(b->name, name, name[0] + 1);
            b->spec = book;
            b->folder = folder;
            b->parent = dir;
        } else if (onShelf && (pb.hFileInfo.ioFlAttrib & ioDirMask) &&
                   IsSeriesFolder(vRef, folder, name)) {
            if (!(b = AddTo(arr, n, shelf)))
                break;
            memcpy(b->name, name, name[0] + 1);
            SeriesFileSpec(vRef, folder, name, &b->spec);
            b->folder = folder;
            b->parent = dir;
            b->series = true;
        }
        /* anything else (backups, say) isn't a book */
    }
}

/* The books on shelf k, from its folder. */
static void ReadShelf(short k)
{
    LShelf *s = &lib.s[k];
    s->first = lib.nb;
    ReadBooks(lib.vRef, s->dirID, k, &lib.b, &lib.nb, true);
    s->n = lib.nb - s->first;
}

/* A series' file: its books' names, a line each, in order. */
static unsigned char *ReadList(FSSpec *f, long *len)
{
    short ref;
    long n = 0;
    unsigned char *t = NULL;
    *len = 0;
    if (FSpOpenDF(f, fsRdPerm, &ref) != noErr)
        return NULL;
    GetEOF(ref, &n);
    t = (unsigned char *)malloc(n + 1);
    if (t) {
        FSRead(ref, &n, t);
        *len = n;
    }
    FSClose(ref);
    return t;
}

/* name's line in the list, or a large number (new: at the end). */
static long LineOf(const unsigned char *t, long len, ConstStr255Param name)
{
    long i = 0, line = 0;
    while (i < len) {
        long e = i;
        while (e < len && t[e] != CR && t[e] != 10)
            e++;
        if (e - i == name[0] && memcmp(t + i, name + 1, name[0]) == 0)
            return line;
        line++;
        i = e + 1;
        if (i < len && t[i - 1] == CR && t[i] == 10)
            i++;
    }
    return 100000L + (name[0] ? name[1] : 0);
}

/* Writes a series' file: the names of its n books, in order. */
static OSErr WriteNames(FSSpec *f, LBook *books, short n)
{
    unsigned char *t, *p;
    long size = 1, len;
    short i, ref;
    OSErr err;
    FInfo fi;

    for (i = 0; i < n; i++)
        size += books[i].name[0] + 1;
    if (!(t = (unsigned char *)malloc(size)))
        return memFullErr;
    p = t;
    for (i = 0; i < n; i++) {
        memcpy(p, books[i].name + 1, books[i].name[0]);
        p += books[i].name[0];
        *p++ = CR;
    }
    len = p - t;
    if (FSpGetFInfo(f, &fi) != noErr)
        FSpCreate(f, kCreator, kSeriesType, smSystemScript);
    err = FSpOpenDF(f, fsRdWrPerm, &ref);
    if (!err) {
        SetEOF(ref, 0);
        err = FSWrite(ref, &len, t);
        FSClose(ref);
    }
    free(t);
    return err;
}

/* Writes series j's order (its books in lib.m), making its file if need be. */
static OSErr WriteSeries(short j)
{
    return WriteNames(&lib.b[j].spec, lib.m + lib.b[j].mFirst, lib.b[j].mN);
}

/* The books of series j, into lib.m in the order its file gives. */
static void ReadSeries(short j)
{
    LBook *s = &lib.b[j], x;
    unsigned char *t;
    long len, kx;
    short first = lib.nm, n, i, k;

    ReadBooks(lib.vRef, s->folder, s->shelf, &lib.m, &lib.nm, false);
    s = &lib.b[j];
    s->mFirst = first;
    s->mN = n = lib.nm - first;
    t = ReadList(&s->spec, &len);
    for (i = 1; i < n; i++) {
        x = lib.m[first + i];
        kx = LineOf(t, len, x.name);
        for (k = i - 1; k >= 0 && LineOf(t, len, lib.m[first + k].name) > kx; k--)
            lib.m[first + k + 1] = lib.m[first + k];
        lib.m[first + k + 1] = x;
    }
    for (i = 0; i < n; i++)
        lib.m[first + i].owner = j;
    /* a series made in the Finder, or with books added there, gets its
       file (and the newcomers their places) */
    {
        Boolean news = t == NULL;
        for (i = 0; i < n && !news; i++)
            news = LineOf(t, len, lib.m[first + i].name) >= 100000L;
        if (news && n > 0)
            WriteSeries(j);
    }
    if (t)
        free(t);
}

static void Title(LBook *b, Str255 t);

/* The books of the series whose file is f, in order, for its omnibus:
   *out is calloc'd (n entries). Returns n, or -1 if out of memory. */
short SeriesBooks(FSSpec *f, BookVol **out)
{
    LBook *arr = NULL, x;
    short n = 0, i, k;
    unsigned char *t;
    long len, kx;
    Str255 title;

    *out = NULL;
    ReadBooks(f->vRefNum, f->parID, 0, &arr, &n, false);
    t = ReadList(f, &len);
    for (i = 1; i < n; i++) {
        x = arr[i];
        kx = LineOf(t, len, x.name);
        for (k = i - 1; k >= 0 && LineOf(t, len, arr[k].name) > kx; k--)
            arr[k + 1] = arr[k];
        arr[k + 1] = x;
    }
    if (t)
        free(t);
    *out = (BookVol *)calloc(n ? n : 1, sizeof(BookVol));
    if (!*out) {
        if (arr) free(arr);
        return -1;
    }
    for (i = 0; i < n; i++) {
        (*out)[i].spec = arr[i].spec;
        (*out)[i].folder = arr[i].folder != 0 && !IsScriptName(arr[i].spec.name);
        Title(&arr[i], title);
        if (title[0] > 63)
            title[0] = 63;
        memcpy((*out)[i].title, title, title[0] + 1);
    }
    if (arr)
        free(arr);
    return n;
}

/* The omnibus' front matter: 0, each book's own; 1, one for the omnibus,
   "Front Matter.md" in the series' folder. Kept in the series' file. */
#define kFrontType 'FOom'

/* The series' own settings, in its file's 'FOwc' as a book's are (the
   omnibus writes it too): at 1 its word goal, at 3 no shared pages */
static long SeriesSetting(FSSpec *f, short at)
{
    BookSet s;
    SetAll(f, true, IsSeriesFile(f), &s);
    return at == 1 ? s.goal : at == 3 ? s.noPages : 0;
}

static void SetSeriesSetting(FSSpec *f, short at, long value)
{
    short rf;
    long v[kCountN] = { -1, 0, 0, 0, 0 };
    Handle h;
    FInfo fi, now;
    BookSet s, t;
    Boolean series = IsSeriesFile(f);
    OSErr err;
    if (FSpGetFInfo(f, &fi) != noErr)
        return;
    SetAll(f, true, series, &s);        /* the settings file, then the fork */
    t = s;
    if (at == 1)
        t.goal = value;
    else if (at == 3)
        t.noPages = value != 0;
    else if (at == 4)
        t.design = value;
    err = SetStore(f, true, series, &s, &t);
    if (err)
        SetFailed(err);
    FSpCreateResFile(f, kCreator, kSeriesType, smSystemScript);
    if (FSpGetFInfo(f, &now) == noErr && now.fdType != fi.fdType) {
        now.fdType = fi.fdType;
        FSpSetFInfo(f, &now);
    }
    rf = FSpOpenResFile(f, fsRdWrPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kCountType, 128);
    if (h) {
        long n = GetHandleSize(h) / (long)sizeof(long), i;
        for (i = 0; i < n && i < kCountN; i++)
            v[i] = ((long *)*h)[i];
        RemoveResource(h);
        DisposeHandle(h);
    }
    v[at] = value;
    if (PtrToHand(v, &h, sizeof(v)) == noErr) {
        AddResource(h, kCountType, 128, "\p");
        WriteResource(h);
    }
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

static long SeriesGoal(FSSpec *f)
{
    return SeriesSetting(f, 1);
}

static void SetSeriesGoal(FSSpec *f, long goal)
{
    SetSeriesSetting(f, 1, goal);
}

short SeriesFront(FSSpec *f)
{
    BookSet s;
    SetAll(f, true, true, &s);
    return s.oneFront;
}

static void SetSeriesFront(FSSpec *f, short v)
{
    short rf;
    Handle h;
    FInfo fi;
    BookSet s, t;
    OSErr err;
    if (FSpGetFInfo(f, &fi) != noErr)
        return;
    SetAll(f, true, true, &s);
    t = s;
    t.oneFront = v != 0;
    err = SetStore(f, true, true, &s, &t);
    if (err)
        SetFailed(err);
    FSpCreateResFile(f, kCreator, kSeriesType, smSystemScript);
    {                                   /* making the fork resets the type */
        FInfo now;
        if (FSpGetFInfo(f, &now) == noErr && now.fdType != fi.fdType) {
            now.fdType = fi.fdType;
            FSpSetFInfo(f, &now);
        }
    }
    rf = FSpOpenResFile(f, fsRdWrPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kFrontType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    if (PtrToHand(&v, &h, sizeof(v)) == noErr) {
        AddResource(h, kFrontType, 128, "\p");
        WriteResource(h);
    }
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

/* The series the open book is in, by its folder's name */
Boolean BookSeries(Str63 name)
{
    CInfoPBRec pb;
    long dir = g.spec.parID;
    short up;
    name[0] = 0;
    if (!g.hasFile || g.omni)
        return false;
    for (up = g.folderBook ? 0 : 1; up < 2; up++) {     /* (its own folder first) */
        memset(&pb, 0, sizeof(pb));
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = g.spec.vRefNum;
        pb.dirInfo.ioDrDirID = dir;
        pb.dirInfo.ioFDirIndex = -1;
        if (dir == fsRtDirID || PBGetCatInfoSync(&pb) != noErr) {
            name[0] = 0;
            return false;
        }
        if (up == 0)
            dir = pb.dirInfo.ioDrParID;
    }
    {
        FSSpec f;
        if (FindSeriesFile(g.spec.vRefNum, dir, &f))
            return true;
    }
    name[0] = 0;
    return false;
}

/* Is f a series' file ("<series>.omnibus", or type 'NOVs')? */
Boolean IsSeriesFile(FSSpec *f)
{
    FInfo fi;
    return EndsWith(f->name, kSeriesExt) ||
           (FSpGetFInfo(f, &fi) == noErr && fi.fdType == kSeriesType);
}

/* A series' words: its books' together, or -1 until all are known. */
static void SumSeries(short j)
{
    LBook *s = &lib.b[j];
    short i;
    s->words = 0;
    for (i = 0; i < s->mN; i++) {
        long w = lib.m[s->mFirst + i].words;
        if (w < 0) {
            s->words = -1;
            return;
        }
        s->words += w;
    }
}

/* ---- the order file: a shelf's name on a line, its books' under it,
   each after a tab ---- */

static short PenOf(ConstStr255Param shelf);
static void  ReadPens(void);
static void  PenShelfMade(ConstStr255Param name);
static void  PenShelfRenamed(ConstStr255Param was, ConstStr255Param now);
static void  PCopy(unsigned char *dst, const unsigned char *src, short max);
static short PenCur(void);
static unsigned char *orderText;
static long orderLen;

static void ReadOrder(void)
{
    FSSpec f;
    short ref;
    long n = 0;
    if (orderText)
        free(orderText);
    orderText = NULL;
    orderLen = 0;
    if (FSMakeFSSpec(lib.vRef, lib.dir, kOrderName, &f) != noErr ||
        FSpOpenDF(&f, fsRdPerm, &ref) != noErr)
        return;
    GetEOF(ref, &n);
    orderText = (unsigned char *)malloc(n + 1);
    if (orderText) {
        FSRead(ref, &n, orderText);
        orderLen = n;
    }
    FSClose(ref);
}

/* Where name (a shelf, or a book under shelf `under`) is in the order
   file: its line number, or a large one if it isn't there. */
static long OrderOf(ConstStr255Param name, ConstStr255Param under)
{
    long i = 0, line = 0, inShelf = under == NULL;
    while (i < orderLen) {
        long e = i;
        Boolean book;
        while (e < orderLen && orderText[e] != CR)
            e++;
        book = orderText[i] == '\t';
        if (!book && under)
            inShelf = (e - i == under[0] && memcmp(orderText + i, under + 1, under[0]) == 0);
        if (book == (under != NULL) && inShelf) {
            long s = i + (book ? 1 : 0);
            if (e - s == name[0] && memcmp(orderText + s, name + 1, name[0]) == 0)
                return line;
        }
        line++;
        i = e + 1;
    }
    return 100000L + (name[0] ? name[1] : 0);  /* new: at the end, roughly by name */
}

static void WriteOrder(void)
{
    FSSpec f;
    short ref, k, j;
    long n;
    OSErr err;
    unsigned char *t, *p;
    long size = 1;

    for (k = 0; k < lib.ns; k++)
        size += lib.s[k].name[0] + 1;
    for (j = 0; j < lib.nb; j++)
        size += lib.b[j].name[0] + 2;
    size += orderLen + 1;
    t = (unsigned char *)malloc(size);
    if (!t)
        return;
    /* the window's shelves go where the first of them was; the other pen
       names' shelves, not in the window, stay as they were */
    p = t;
    {
        long i = 0;
        Boolean keep = false, done = false;
        for (;;) {
            long e = i;
            Boolean shelf;
            if (i < orderLen) {
                while (e < orderLen && orderText[e] != CR)
                    e++;
                shelf = orderText[i] != '\t';
                if (shelf) {
                    Str63 nm;
                    long len = e - i > 63 ? 63 : e - i;
                    nm[0] = (unsigned char)len;
                    memcpy(nm + 1, orderText + i, len);
                    keep = PenOf(nm) != PenCur();
                }
            }
            if (!done && (i >= orderLen || (shelf && !keep))) {
                done = true;
                for (k = 0; k < lib.ns; k++) {
                    LShelf *s = &lib.s[k];
                    memcpy(p, s->name + 1, s->name[0]);
                    p += s->name[0];
                    *p++ = CR;
                    for (j = s->first; j < s->first + s->n; j++) {
                        *p++ = '\t';
                        memcpy(p, lib.b[j].name + 1, lib.b[j].name[0]);
                        p += lib.b[j].name[0];
                        *p++ = CR;
                    }
                }
            }
            if (i >= orderLen)
                break;
            if (keep) {
                memcpy(p, orderText + i, e - i);
                p += e - i;
                *p++ = CR;
            }
            i = e + 1;
        }
    }
    n = p - t;
    err = FSMakeFSSpec(lib.vRef, lib.dir, kOrderName, &f);
    if (err == fnfErr) {
        FInfo fi;
        FSpCreate(&f, kCreator, 'TEXT', smSystemScript);
        if (FSpGetFInfo(&f, &fi) == noErr) {
            fi.fdFlags |= kIsInvisible;
            FSpSetFInfo(&f, &fi);
        }
    }
    if (FSpOpenDF(&f, fsRdWrPerm, &ref) == noErr) {
        SetEOF(ref, 0);
        FSWrite(ref, &n, t);
        FSClose(ref);
    }
    free(t);
    ReadOrder();
}

/* Sorts shelves (books within each) by the order file. */
static void SortBooks(short first, short n, ConstStr255Param shelf)
{
    short i, j;
    for (i = 1; i < n; i++) {
        LBook x = lib.b[first + i];
        long kx = OrderOf(x.name, shelf);
        for (j = i - 1; j >= 0 && OrderOf(lib.b[first + j].name, shelf) > kx; j--)
            lib.b[first + j + 1] = lib.b[first + j];
        lib.b[first + j + 1] = x;
    }
}

/* b's words as already counted here, if they were, and in the same files. */
static void OldWords(LBook *old, short n, LBook *b)
{
    short i;
    for (i = 0; i < n; i++)
        if (old[i].spec.vRefNum == b->spec.vRefNum && old[i].spec.parID == b->spec.parID &&
            EqualString(old[i].spec.name, b->spec.name, true, true)) {
            if (!old[i].recount && old[i].words >= 0 && MarkSame(&old[i].mark, &b->mark)) {
                b->words = old[i].words;
                b->recount = false;
            }
            return;
        }
}

/* Reads the whole library again, keeping counts already made. */
static void Scan(void)
{
    CInfoPBRec pb;
    Str63 name;
    short i, k, j;
    LBook *old = lib.b, *oldM = lib.m;
    short oldN = lib.nb, oldNM = lib.nm;
    long selFolder = lib.sel >= 0 && lib.sel < lib.nb ? lib.b[lib.sel].spec.parID : 0;
    Str63 selName;

    if (lib.sel >= 0 && lib.sel < lib.nb)
        memcpy(selName, lib.b[lib.sel].spec.name, 64);
    else
        selName[0] = 0;
    lib.b = NULL;
    lib.nb = 0;
    lib.m = NULL;
    lib.nm = 0;
    if (lib.s)
        free(lib.s);
    lib.s = NULL;
    lib.ns = 0;
    if (!FindLibrary()) {
        if (old) free(old);
        if (oldM) free(oldM);
        return;
    }
    ReadOrder();
    ReadPens();
    /* the shelves: the library's folders, the pen name's */
    for (i = 1; ; i++) {
        LShelf *ns;
        memset(&pb, 0, sizeof(pb));
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = lib.vRef;
        pb.dirInfo.ioDrDirID = lib.dir;
        pb.dirInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        if (!(pb.dirInfo.ioFlAttrib & ioDirMask) || PenOf(name) != PenCur())
            continue;
        ns = (LShelf *)realloc(lib.s, (lib.ns + 1) * sizeof(LShelf));
        if (!ns)
            break;
        lib.s = ns;
        memset(&lib.s[lib.ns], 0, sizeof(LShelf));
        memcpy(lib.s[lib.ns].name, name, name[0] + 1);
        lib.s[lib.ns].dirID = pb.dirInfo.ioDrDirID;
        lib.ns++;
    }
    /* in order */
    for (i = 1; i < lib.ns; i++) {
        LShelf x = lib.s[i];
        long kx = OrderOf(x.name, NULL);
        for (j = i - 1; j >= 0 && OrderOf(lib.s[j].name, NULL) > kx; j--)
            lib.s[j + 1] = lib.s[j];
        lib.s[j + 1] = x;
    }
    for (k = 0; k < lib.ns; k++) {
        ReadShelf(k);
        SortBooks(lib.s[k].first, lib.s[k].n, lib.s[k].name);
    }
    for (j = 0; j < lib.nb; j++)
        if (lib.b[j].series)
            ReadSeries(j);
    /* anything the order file doesn't name yet joins it, at the end, so
       what comes later goes after it */
    {
        Boolean news = false;
        for (k = 0; k < lib.ns && !news; k++) {
            news = OrderOf(lib.s[k].name, NULL) >= 100000L;
            for (j = lib.s[k].first; j < lib.s[k].first + lib.s[k].n && !news; j++)
                news = OrderOf(lib.b[j].name, lib.s[k].name) >= 100000L;
        }
        if (news)
            WriteOrder();
    }
    /* words: from each book file, or the count already made here */
    for (j = 0; j < lib.nm; j++) {
        LBook *b = &lib.m[j];
        ReadCount(b);
        if (b->recount)
            OldWords(oldM, oldNM, b);
    }
    lib.sel = -1;
    for (j = 0; j < lib.nb; j++) {
        LBook *b = &lib.b[j];
        if (b->series) {
            SumSeries(j);
        } else {
            ReadCount(b);
            if (b->recount)
                OldWords(old, oldN, b);
        }
        if (selName[0] && b->spec.parID == selFolder &&
            EqualString(selName, b->spec.name, true, true))
            lib.sel = j;
    }
    if (lib.selShelf >= lib.ns)
        lib.selShelf = 0;
    if (old)
        free(old);
    if (oldM)
        free(oldM);
}

/* ---------------------------------------------------------------- layout */

static Rect ContentRect(void)
{
    Rect r = lib.w->portRect;
    r.right -= 15;
    return r;
}

static void Arrange(void)
{
    Rect r = ContentRect();
    short w = r.right - r.left, k;
    long y = kMargin + kPenH;
    lib.cols = (w - 2 * kMargin + kGap) / (kCoverW + kGap);
    if (lib.cols < 1)
        lib.cols = 1;
    lib.x0 = kMargin;
    for (k = 0; k < lib.ns; k++) {
        LShelf *s = &lib.s[k];
        s->top = y;
        s->rows = (s->n + 1 + lib.cols - 1) / lib.cols;     /* + New Book */
        y += kHeadH + s->rows * kRowH + 10;
    }
    lib.height = y + kAddH + kMargin;
}

static long MaxScroll(void)
{
    Rect r = ContentRect();
    long m = lib.height - (r.bottom - r.top);
    return m > 0 ? m : 0;
}

/* Book slot j on shelf k (j == n: the New Book tile), in the window. */
static void SlotRect(short k, short j, Rect *r)
{
    LShelf *s = &lib.s[k];
    short row = j / lib.cols, col = j % lib.cols;
    long top = s->top + kHeadH + row * kRowH - lib.scroll;
    if (top < -20000) top = -20000;
    if (top > 20000) top = 20000;
    r->left = lib.x0 + col * (kCoverW + kGap);
    r->right = r->left + kCoverW;
    r->top = (short)top;
    r->bottom = r->top + kCoverH;
}

static void HeadRect(short k, Rect *r)
{
    Rect c = ContentRect();
    long top = lib.s[k].top - lib.scroll;
    if (top < -20000) top = -20000;
    if (top > 20000) top = 20000;
    SetRect(r, c.left + kMargin, (short)top, c.right - kMargin, (short)top + kHeadH - 4);
}

static void AddShelfRect(Rect *r)
{
    long top = lib.height - kAddH - kMargin - lib.scroll;
    if (top > 20000) top = 20000;
    if (top < -20000) top = -20000;
    SetRect(r, kMargin, (short)top, kMargin + 120, (short)top + 20);
}

/* ---------------------------------------------------------------- drawing */

static void Words(Str255 s, long n)
{
    Str255 num;
    long k = 0, i;
    NumToString(n, num);
    for (i = 1; i <= num[0]; i++) {
        s[++k] = num[i];
        if ((num[0] - i) % 3 == 0 && i < num[0])
            s[++k] = ',';
    }
    s[0] = (unsigned char)k;
    PStrFromC(num, n == 1 ? " word" : " words");
    memcpy(s + 1 + s[0], num + 1, num[0]);
    s[0] += num[0];
}

static unsigned long NameHash(ConstStr255Param s)
{
    unsigned long h = 5381;
    short i;
    for (i = 1; i <= s[0]; i++)
        h = h * 33 + s[i];
    return h;
}

/* A cover's colours: twelve, muted, each with its own pattern on a
   black-and-white screen. "Automatic" (0) picks one of six by the title,
   as covers were before a colour could be chosen. */
static const unsigned short kRGB[kColours][3] = {
    { 0x6A00, 0x2A00, 0x2A00 },     /* red */
    { 0x8A00, 0x3E00, 0x1E00 },     /* rust */
    { 0x7A00, 0x5A00, 0x1E00 },     /* ochre */
    { 0x5A00, 0x5A00, 0x2200 },     /* olive */
    { 0x2E00, 0x5A00, 0x3A00 },     /* green */
    { 0x1E00, 0x5A00, 0x5A00 },     /* teal */
    { 0x2A00, 0x4A00, 0x6A00 },     /* blue */
    { 0x1E00, 0x2A00, 0x5A00 },     /* navy */
    { 0x4A00, 0x3200, 0x6000 },     /* purple */
    { 0x6A00, 0x2A00, 0x5000 },     /* plum */
    { 0x5A00, 0x3E00, 0x2A00 },     /* brown */
    { 0x3A00, 0x3A00, 0x3A00 }      /* grey */
};
static const unsigned char kPat[kColours][8] = {
    { 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD },     /* dark grey */
    { 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x81 },     /* rising lines */
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },     /* black */
    { 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00 },     /* rows */
    { 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 },     /* light grey */
    { 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC },     /* columns */
    { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 },     /* grey */
    { 0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F },     /* checks */
    { 0xC0, 0x60, 0x30, 0x18, 0x0C, 0x06, 0x03, 0x81 },     /* falling lines */
    { 0xFF, 0x80, 0x80, 0x80, 0xFF, 0x08, 0x08, 0x08 },     /* bricks */
    { 0xFF, 0x88, 0x88, 0x88, 0xFF, 0x88, 0x88, 0x88 },     /* squares */
    { 0xDD, 0xFF, 0x77, 0xFF, 0xDD, 0xFF, 0x77, 0xFF }      /* near black */
};

/* Puts the colours' swatches beside their names in menu m, Red at item
   first + 1: a colour one ('cicn', which shows its pattern on a
   black-and-white screen), or the pattern alone ('SICN') without colour
   QuickDraw. They are menu icons 200-211 (tools/mkswatches.py). */
static void SwatchIcons(MenuHandle m, short first, short icon, short n);

static void Swatches(MenuHandle m, short first)
{
    SwatchIcons(m, first, 200, kColours);
}

/* n of them, from menu icon icon on (the accents' are 212-221) */
static void SwatchIcons(MenuHandle m, short first, short icon, short n)
{
    long qdv;
    Boolean cqd = Gestalt(gestaltQuickdrawVersion, &qdv) == noErr && qdv >= gestalt8BitQD;
    short i;
    for (i = 1; i <= n; i++) {
        if (!cqd)
            SetItemCmd(m, first + i, 0x1E);
        SetItemIcon(m, first + i, icon - 1 + i);
    }
}

/* The colour a cover shows, 1-12. */
static short CoverColour(short chosen, ConstStr255Param title)
{
    static const short byTitle[6] = { 1, 7, 5, 3, 9, 12 };
    if (chosen >= 1 && chosen <= kColours)
        return chosen;
    return byTitle[NameHash(title) % 6];
}

static void Band(const Rect *r, short colour)
{
    if (ColourScreen()) {
        RGBColor c;
        c.red = kRGB[colour - 1][0];
        c.green = kRGB[colour - 1][1];
        c.blue = kRGB[colour - 1][2];
        RGBForeColor(&c);
        PaintRect(r);
        ForeColor(blackColor);
    } else
        FillRect(r, (const Pattern *)kPat[colour - 1]);
}

static void Art(const Rect *r, short colour, long design)
{
    RGBColor c;
    c.red = kRGB[colour - 1][0];
    c.green = kRGB[colour - 1][1];
    c.blue = kRGB[colour - 1][2];
    CoverArt(r, design, colour, &c, (const Pattern *)kPat[colour - 1]);
}

/* How many lines TETextBox sets t in, w wide */
static short TitleLines(ConstStr255Param t, short w)
{
    short n = 1, start = 1, brk = 0, i;
    for (i = 1; i <= t[0]; i++) {
        if (t[i] == ' ')
            brk = i;
        else if (TextWidth(t, start, i - start + 1) > w && i > start) {
            start = brk >= start ? brk + 1 : i;
            i = start;
            n++;
        }
    }
    return n;
}

/* A cover, its bands (or design) and title, in r (the size of kCoverW by
   kCoverH). */
static void PaintCover(const Rect *r, ConstStr255Param t, short colour, long design)
{
    Rect band, box;
    EraseRect(r);
    FrameRect(r);
    MoveTo(r->left + 3, r->bottom);         /* a little shadow */
    LineTo(r->right, r->bottom);
    LineTo(r->right, r->top + 3);
    if (DesignStyle(design)) {              /* the picture, and the title below */
        FontInfo f;
        short tall, room;
        TextFont(g.fontNum ? g.fontNum : kFontIDGeneva);
        TextSize(12);
        TextFace(bold);
        GetFontInfo(&f);
        box = *r;
        InsetRect(&box, 4, 1);
        tall = (f.ascent + f.descent + f.leading) * TitleLines(t, box.right - box.left - 2);
        room = box.bottom - box.top - tall - 7;     /* less for a long title */
        if (room > kArtH)
            room = kArtH;
        if (room < 20)
            room = 20;
        band = *r;
        InsetRect(&band, 1, 1);
        band.bottom = band.top + room;
        TextFace(0);
        Art(&band, colour, design);
        MoveTo(r->left, band.bottom);
        LineTo(r->right - 1, band.bottom);
        box.top = band.bottom + 1;
        if (tall < box.bottom - box.top)
            box.top += (box.bottom - box.top - tall) / 2;
        TextFace(bold);
        TETextBox(t + 1, t[0], &box, teCenter);
        TextFace(0);
        return;
    }
    band = *r;
    InsetRect(&band, 1, 1);
    band.bottom = band.top + 22;
    Band(&band, colour);
    band = *r;
    InsetRect(&band, 1, 1);
    band.top = band.bottom - 8;
    Band(&band, colour);
    box = *r;
    box.top += 30;
    box.bottom -= 12;
    InsetRect(&box, 5, 0);
    TextFont(g.fontNum ? g.fontNum : kFontIDGeneva);
    TextSize(12);
    TextFace(bold);
    TETextBox(t + 1, t[0], &box, teCenter);
    TextFace(0);
}

static void Title(LBook *b, Str255 t)
{
    memcpy(t, b->name, b->name[0] + 1);
    if (!b->folder)
        t[0] -= BookExt(t);
}

/* A screenplay's cover: white card stock held by brass brads, the title
   in Courier, as scripts are typed */
static Boolean IsScript(LBook *b)
{
    return !b->series && IsScriptName(b->spec.name);
}

/* Is what stands at j a script, or a series of scripts? A series is all
   one kind: books, or scripts (episodes, say). */
static Boolean OfScripts(short j)
{
    LBook *b = &lib.b[j];
    if (!b->series)
        return IsScript(b);
    return b->mN > 0 && IsScriptName(lib.m[b->mFirst].spec.name);
}

/* A script in a folder of its own (b->folder is that folder) */
static Boolean ScriptDir(LBook *b)
{
    return b->folder && IsScript(b);
}

static void PaintScript(const Rect *r, ConstStr255Param t)
{
    Rect box, brad;
    short i, courier;
    EraseRect(r);
    FrameRect(r);
    MoveTo(r->left + 3, r->bottom);         /* the shadow, as a book's */
    LineTo(r->right, r->bottom);
    LineTo(r->right, r->top + 3);
    box = *r;
    box.top += 30;
    box.bottom -= 12;
    InsetRect(&box, 8, 0);
    GetFNum("\pCourier", &courier);
    TextFont(courier ? courier : kFontIDMonaco);
    TextSize(courier ? 12 : 9);
    TextFace(bold);
    {   /* a word too wide for the card: smaller, rather than broken */
        short a = 1, b, size = courier ? 12 : 9;
        while (a <= t[0] && size > 9) {
            for (b = a; b <= t[0] && t[b] != ' '; b++)
                ;
            if (TextWidth(t, a, b - a) > box.right - box.left) {
                TextSize(--size);
                continue;
            }
            a = b + 1;
        }
    }
    TETextBox(t + 1, t[0], &box, teCenter);
    TextFace(0);
    for (i = 0; i < 2; i++) {               /* two brads, after the title (its box is erased) */
        short y = i == 0 ? r->top + 14 : r->bottom - 18;
        SetRect(&brad, r->left + 6, y, r->left + 11, y + 5);
        if (ColourScreen()) {
            RGBColor brass = { 0xB000, 0x8C00, 0x2800 };
            RGBForeColor(&brass);
            PaintOval(&brad);
            ForeColor(blackColor);
        } else
            PaintOval(&brad);
    }
}

/* A series: its first books' covers stacked, the first in front, and the
   series' name and words under them. */
static void DrawStack(short j, Rect r)
{
    LBook *s = &lib.b[j];
    short n = s->mN > 3 ? 3 : s->mN, i;
    Rect c;
    Str255 t;

    for (i = n - 1; i >= 0; i--) {
        LBook *b = &lib.m[s->mFirst + i];
        c = r;
        c.right -= 8;
        c.top += 8;
        OffsetRect(&c, 4 * i, -4 * i);
        if (i > 0 && IsScriptName(b->spec.name)) {  /* behind: a script's edge */
            EraseRect(&c);
            FrameRect(&c);
        } else if (i > 0) {                 /* behind: its edge and band */
            Rect band = c;
            EraseRect(&c);
            FrameRect(&c);
            InsetRect(&band, 1, 1);
            band.bottom = band.top + (DesignStyle(b->design) ? kArtH : 22);
            Band(&band, CoverColour(b->colour, b->name));
        } else {
            Title(b, t);
            if (IsScriptName(b->spec.name))
                PaintScript(&c, t);
            else
                PaintCover(&c, t, CoverColour(b->colour, b->name), b->design);
        }
    }
    if (n == 0) {                           /* an empty series */
        c = r;
        PenPat(&qd.gray);
        FrameRect(&c);
        PenNormal();
    }
    TextFont(kFontIDGeneva);
    TextSize(9);
    TextFace(bold);
    memcpy(t, s->name, s->name[0] + 1);
    TruncString(r.right - r.left + 12, t, smTruncEnd);
    MoveTo((r.left + r.right - StringWidth(t)) / 2, r.bottom + 12);
    DrawString(t);
    TextFace(0);
    if (s->words >= 0) {
        Words(t, s->words);
        MoveTo((r.left + r.right - StringWidth(t)) / 2, r.bottom + 24);
        if (ColourScreen())
            TextMode(grayishTextOr);
        DrawString(t);
        TextMode(srcOr);
    }
}

static void DrawCover(short j)
{
    LBook *b = &lib.b[j];
    LShelf *s = &lib.s[b->shelf];
    Rect r, u;
    Str255 t;
    short at = j - s->first;

    SlotRect(b->shelf, at, &r);
    SetRect(&u, r.left - 4, r.top - 4, r.right + 6, r.bottom + kUnderH);
    EraseRect(&u);
    if (b->series) {
        DrawStack(j, r);
        if (j == lib.sel) {
            Rect h = r;
            InsetRect(&h, -3, -3);
            PenSize(2, 2);
            FrameRect(&h);
            PenNormal();
        }
        return;
    }
    Title(b, t);
    if (IsScript(b))
        PaintScript(&r, t);
    else
        PaintCover(&r, t, CoverColour(b->colour, b->name), b->design);
    if (j == lib.sel) {
        Rect h = r;
        InsetRect(&h, -3, -3);
        PenSize(2, 2);
        FrameRect(&h);
        PenNormal();
    }
    /* its words, and the bar */
    TextFont(kFontIDGeneva);
    TextSize(9);
    if (b->words >= 0) {
        Words(t, b->words);
        MoveTo((r.left + r.right - StringWidth(t)) / 2, r.bottom + 13);
        if (ColourScreen())
            TextMode(grayishTextOr);
        DrawString(t);
        TextMode(srcOr);
    }
    if (b->goal > 0) {
        Rect bar, fill;
        long w = r.right - r.left - 8, done = b->words > 0 ? b->words : 0;
        SetRect(&bar, r.left + 4, r.bottom + 18, r.right - 4, r.bottom + 23);
        FrameRect(&bar);
        fill = bar;
        InsetRect(&fill, 1, 1);
        if (done < b->goal)
            fill.right = fill.left + (short)((fill.right - fill.left) * (double)done / b->goal);
        PaintRect(&fill);
        (void)w;
    }
}

static void DrawNewTile(short k)
{
    Rect r;
    SlotRect(k, lib.s[k].n, &r);
    EraseRect(&r);
    PenPat(&qd.gray);
    FrameRect(&r);
    PenNormal();
    TextFont(kFontIDGeneva);
    TextSize(9);
    MoveTo((r.left + r.right - StringWidth("\p+ New Book")) / 2, (r.top + r.bottom) / 2 + 3);
    DrawString("\p+ New Book");
}

static Rect libPart;            /* what LibDrawIn is drawing */

static void DrawShelf(short k)
{
    LShelf *s = &lib.s[k];
    Rect h, c = ContentRect();
    short row, j;

    HeadRect(k, &h);
    if (h.top > c.bottom || h.top + kHeadH + s->rows * kRowH < c.top)
        return;
    TextFont(0);
    TextSize(12);
    TextFace(k == lib.selShelf && lib.sel < 0 ? underline : 0);
    MoveTo(h.left, h.top + 16);
    DrawString(s->name);
    TextFace(0);
    for (j = 0; j <= s->n; j++) {
        Rect r;
        SlotRect(k, j, &r);             /* (none of it in view: not drawn) */
        if (r.top - 4 >= libPart.bottom || r.bottom + kUnderH <= libPart.top)
            continue;
        if (j < s->n)
            DrawCover(s->first + j);
        else
            DrawNewTile(k);
    }
    /* a plank under each row */
    for (row = 0; row < s->rows; row++) {
        Rect p;
        long top = s->top + kHeadH + row * kRowH + kCoverH + kUnderH - lib.scroll;
        if (top < -20000 || top > 20000)
            continue;
        SetRect(&p, c.left + kMargin - 6, (short)top, c.right - kMargin + 6, (short)top + kPlankH);
        FillRect(&p, &qd.gray);
        FrameRect(&p);
    }
}

static void DrawPen(void);

/* What is in part of the window, afresh */
static void LibDrawIn(const Rect *part)
{
    Rect c = *part, a, h;
    short k;
    RgnHandle old = NewRgn();
    GetClip(old);
    ClipRect(&c);
    EraseRect(&c);
    libPart = c;
    DrawPen();
    for (k = 0; k < lib.ns; k++) {
        HeadRect(k, &h);
        if (h.top <= c.bottom && h.top + kHeadH + lib.s[k].rows * kRowH >= c.top)
            DrawShelf(k);
    }
    AddShelfRect(&a);
    TextFont(kFontIDGeneva);
    TextSize(10);
    MoveTo(a.left, a.top + 14);
    DrawString("\p+ New Shelf");
    if (lib.ns == 0) {
        MoveTo(kMargin, kMargin + kPenH + 14);
        DrawString("\pThe library folder couldn't be read.");
    }
    SetClip(old);
    DisposeRgn(old);
}

static void LibDrawAll(void)
{
    Rect c = ContentRect();
    LibDrawIn(&c);
}

static void UpdateBar(void)
{
    long m = MaxScroll();
    if (!lib.bar)
        return;
    if (lib.scroll > m)
        lib.scroll = m;
    SetControlMaximum(lib.bar, (short)(m > 32000 ? 32000 : m));
    SetControlValue(lib.bar, (short)lib.scroll);
}

static void Redraw(void)
{
    GrafPtr save;
    GetPort(&save);
    SetPort(lib.w);
    Arrange();
    UpdateBar();
    LibDrawAll();
    SetPort(save);
}

/* ---------------------------------------------------------------- the window */

WindowPtr LibraryWindow(void)
{
    return lib.w;
}

Boolean LibraryFront(void)
{
    return lib.w && FrontWindow() == lib.w;
}

static pascal void LibScrollAction(ControlHandle c, short part);
static ControlActionUPP scrollUPP;

Boolean gLibSized;      /* the Library sized or moved by hand (preferences) */
Rect gLibRect;

/* the scroll bar: down the right, above the size box */
static void LibBarRect(Rect *b)
{
    *b = lib.w->portRect;
    b->left = b->right - 15;
    b->top -= 1;
    b->right += 1;
    b->bottom += FullScreen() ? 1 : -14;
}

void LibraryShow(void)
{
    Rect r, b;
    long qdv;

    if (lib.w) {
        SelectWindow(lib.w);
        return;
    }
    FullWindowRect(&r);
    if (gLibSized && !FullScreen()) {
        r = gLibRect;
        FitRect(&r);
    }
    if (Gestalt(gestaltQuickdrawVersion, &qdv) == noErr && qdv >= gestalt8BitQD)
        lib.w = (WindowPtr)NewCWindow(NULL, &r, "\pLibrary", true, zoomDocProc,
                                      (WindowPtr)-1, true, 0);
    else
        lib.w = NewWindow(NULL, &r, "\pLibrary", true, zoomDocProc, (WindowPtr)-1, true, 0);
    if (!lib.w)
        return;
    SetPort(lib.w);
    ZoomStates(lib.w);
    LibBarRect(&b);
    lib.bar = NewControl(lib.w, &b, "\p", true, 0, 0, 0, scrollBarProc, 0);
    if (!scrollUPP)
        scrollUPP = NewControlActionUPP(LibScrollAction);
    lib.scroll = 0;
    lib.sel = -1;
    SetWatch();
    Scan();
    lib.shown = TickCount();
    Arrange();
    UpdateBar();
    InitCursor();
    InvalRect(&lib.w->portRect);
}

/* The window has been moved and sized (full screen): the scroll bar to
   its new right edge, and the covers set out again. */
void LibraryResized(void)
{
    Rect b;
    GrafPtr save;
    if (!lib.w)
        return;
    GetPort(&save);
    SetPort(lib.w);
    LibBarRect(&b);
    MoveControl(lib.bar, b.left, b.top);
    SizeControl(lib.bar, b.right - b.left, b.bottom - b.top);
    Arrange();
    UpdateBar();
    InvalRect(&lib.w->portRect);
    SetPort(save);
}

void LibraryClose(void)
{
    if (!lib.w)
        return;
    LeavePort(lib.w);
    DisposeWindow(lib.w);
    lib.w = NULL;
    lib.bar = NULL;
}

void LibraryUpdate(void)
{
    GrafPtr save;
    GetPort(&save);
    SetPort(lib.w);
    BeginUpdate(lib.w);
    EraseRect(&lib.w->portRect);
    Arrange();
    LibDrawAll();
    DrawControls(lib.w);
    DrawGrow(lib.w);
    EndUpdate(lib.w);
    SetPort(save);
}

/* Coming to the front: the Finder may have changed things. */
void LibraryActivate(Boolean on)
{
    if (!lib.w)
        return;
    SetPort(lib.w);
    if (lib.bar)
        HiliteControl(lib.bar, on ? 0 : 255);
    DrawGrow(lib.w);
    if (on) {
        /* (not when it has only just opened, and read everything) */
        if (lib.shown == 0 || TickCount() - lib.shown > 120)
            Scan();
        lib.shown = 0;
        Arrange();
        UpdateBar();
        InvalRect(&lib.w->portRect);
    }
}

/* ---------------------------------------------------------------- scrolling */

static void LibScrollTo(long to)
{
    long m = MaxScroll(), d;
    Rect c = ContentRect();
    RgnHandle up;
    if (to > m) to = m;
    if (to < 0) to = 0;
    d = to - lib.scroll;
    if (!d)
        return;
    lib.scroll = to;
    UpdateBar();
    if (d > c.bottom - c.top || -d > c.bottom - c.top) {
        LibDrawAll();
        return;
    }
    up = NewRgn();
    ScrollRect(&c, 0, (short)-d, up);
    c = (**up).rgnBBox;                 /* what has come into view */
    DisposeRgn(up);
    LibDrawIn(&c);
}

static pascal void LibScrollAction(ControlHandle c, short part)
{
    Rect r = ContentRect();
    long page = r.bottom - r.top - 40;
    (void)c;
    switch (part) {
    case kControlUpButtonPart:   LibScrollTo(lib.scroll - 24); break;
    case kControlDownButtonPart: LibScrollTo(lib.scroll + 24); break;
    case kControlPageUpPart:     LibScrollTo(lib.scroll - page); break;
    case kControlPageDownPart:   LibScrollTo(lib.scroll + page); break;
    }
}

static void Show(short j)
{
    Rect r, c = ContentRect();
    LBook *b = &lib.b[j];
    SlotRect(b->shelf, j - lib.s[b->shelf].first, &r);
    if (r.top - kHeadH < c.top)
        LibScrollTo(lib.scroll - (c.top - (r.top - kHeadH)));
    else if (r.bottom + kUnderH + kPlankH > c.bottom)
        LibScrollTo(lib.scroll + (r.bottom + kUnderH + kPlankH - c.bottom));
}

/* ---------------------------------------------------------------- choosing */

static void Select(short j)
{
    short old = lib.sel;
    lib.sel = j;
    if (j >= 0)
        lib.selShelf = lib.b[j].shelf;
    if (old != j) {
        Rect c = ContentRect();
        ClipRect(&c);
        if (old >= 0 && old < lib.nb)
            DrawCover(old);
        if (j >= 0)
            DrawCover(j);
        ClipRect(&lib.w->portRect);
    }
    if (j >= 0)
        Show(j);
}

static void ShowSeries(short j);

#define kNTails 7
static const char *const tails[kNTails] = { " Darlings.md", " Cards.md", " Words.md",
                                             " Statistics.csv", " Journal.md", " Notes.md",
                                             " Settings.txt" };

static short OpenIndex(LBook *b);

/* A loose script on a shelf goes into a folder of its own the first time
   it is opened from the Library: "<title>" holding "<title>.fountain",
   its companions by their plain names ("Darlings.md", "Statistics.csv"),
   its last-save copy, and its daily copies in "Backups". If a folder or
   file of that name is there already, or the script can't be moved, it
   stays as it was. */
static void IntoOwnFolder(LBook *b)
{
    Str63 title, cn, ob;
    FSSpec at, dest, was, comp[kNTails], bak, f;
    Boolean has[kNTails], hasBak;
    long dir;
    short i;

    if (!IsScript(b) || b->folder || OpenIndex(b) >= 0 || b->parent != lib.s[b->shelf].dirID)
        return;
    memcpy(title, b->spec.name, b->spec.name[0] + 1);
    title[0] -= 9;
    if (title[0] == 0 || FSMakeFSSpec(lib.vRef, b->parent, title, &at) != fnfErr ||
        FSpDirCreate(&at, smSystemScript, &dir) != noErr)
        return;
    if (FSMakeFSSpec(lib.vRef, dir, "\p", &dest) != noErr)
        return;
    was = b->spec;
    for (i = 0; i < kNTails; i++)       /* found before the script moves */
        has[i] = Companion(&was, tails[i], &comp[i]) == noErr;
    CutName(ob, was.name, 24, " backup");
    hasBak = FSMakeFSSpec(lib.vRef, was.parID, ob, &bak) == noErr;
    if (FSpCatMove(&b->spec, &dest) != noErr) {
        FSpDelete(&at);                 /* still empty */
        return;
    }
    for (i = 0; i < kNTails; i++)
        if (has[i] && FSpCatMove(&comp[i], &dest) == noErr &&
            FSMakeFSSpec(lib.vRef, dir, comp[i].name, &f) == noErr) {
            cn[0] = strlen(tails[i]) - 1;
            memcpy(cn + 1, tails[i] + 1, cn[0]);
            FSpRename(&f, cn);
        }
    if (hasBak)
        FSpCatMove(&bak, &dest);
    BackupsFollow(&was, dir, true);
    b->spec.parID = dir;
    b->folder = dir;
    memcpy(b->name, title, title[0] + 1);
    WriteOrder();                       /* in its place, by its new name */
}

static void OpenBook(short j)
{
    FSSpec f;
    if (j < 0 || j >= lib.nb)
        return;
    if (lib.b[j].series) {
        ShowSeries(j);
        return;
    }
    IntoOwnFolder(&lib.b[j]);
    f = lib.b[j].spec;
    SetWatch();
    DocOpen(&f);
    InitCursor();
}

/* What is at pt: a book (*j), a shelf's New Book tile or name (*k, *what),
   or "+ New Shelf". */
enum { hitNone, hitBook, hitNewBook, hitShelfName, hitNewShelf, hitPen };
static void PenRect(Rect *r);
static void PenMenu(Point pt);
static void PenMoveMenu(MenuHandle m, short j);
static Boolean PenMoveChosen(short j, short item);
static Boolean PenRack(Rect *rack);
static void DrawPenRack(const Rect *rack);
static short PenRackAt(const Rect *rack, Point pt, Rect *row);
static void PenMoveTo(short j, short i);

static short HitTest(Point pt, short *k, short *j)
{
    short s, i;
    Rect r;
    for (s = 0; s < lib.ns; s++) {
        HeadRect(s, &r);
        if (PtInRect(pt, &r)) {
            *k = s;
            return hitShelfName;
        }
        for (i = 0; i <= lib.s[s].n; i++) {
            SlotRect(s, i, &r);
            if (PtInRect(pt, &r)) {
                *k = s;
                *j = lib.s[s].first + i;
                return i == lib.s[s].n ? hitNewBook : hitBook;
            }
        }
    }
    AddShelfRect(&r);
    if (PtInRect(pt, &r))
        return hitNewShelf;
    PenRect(&r);
    if (PtInRect(pt, &r))
        return hitPen;
    return hitNone;
}

/* Where a cover dragged to pt goes: shelf *k, before its book *at. */
static Boolean DropAt(Point pt, short *k, short *at, Rect *bar)
{
    short s, i, best = -1;
    long bestD = 0x7FFFFFFF;
    Rect r;
    for (s = 0; s < lib.ns; s++) {
        for (i = 0; i <= lib.s[s].n; i++) {
            long dx, dy, d;
            SlotRect(s, i, &r);
            dx = pt.h - (r.left - kGap / 2);
            dy = pt.v - (r.top + r.bottom) / 2;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            d = dx + 3 * dy;
            if (d < bestD) {
                bestD = d;
                *k = s;
                *at = i;
                best = i;
            }
        }
    }
    if (best < 0)
        return false;
    SlotRect(*k, *at, &r);
    SetRect(bar, r.left - kGap / 2 - 1, r.top - 2, r.left - kGap / 2 + 2, r.bottom + 2);
    return true;
}

/* ---------------------------------------------------------------- changing it */

static short Ask(ConstStr255Param prompt, Str255 answer)
{
    DialogPtr dlg = GetNewDialog(180, NULL, (WindowPtr)-1);
    short item, type;
    Handle ih;
    Rect box;
    if (!dlg)
        return 2;
    ParamText(prompt, "\p", "\p", "\p");
    GetDialogItem(dlg, 4, &type, &ih, &box);
    SetDialogItemText(ih, answer);
    SelectDialogItemText(dlg, 4, 0, 32767);
    SetDialogDefaultItem(dlg, 1);
    SetDialogCancelItem(dlg, 2);
    ShowWindow(dlg);
    InitCursor();
    do {
        ModalDialog(NULL, &item);
    } while (item != 1 && item != 2);
    if (item == 1)
        GetDialogItemText(ih, answer);
    LeavePort(dlg);
    DisposeDialog(dlg);
    if (lib.w)
        SetPort(lib.w);
    return item;
}

/* A name fit for the Finder: no colons, at most 31 characters (a book
   folder's book file adds ".nova", so 26). */
static Boolean CleanName(Str255 s, short max)
{
    short i, k = 0;
    for (i = 1; i <= s[0]; i++)
        if (s[i] != ':' && !(s[i] == ' ' && k == 0))
            s[++k] = s[i];
    while (k > 0 && s[k] == ' ')
        k--;
    if (k > max)
        k = max;
    s[0] = (unsigned char)k;
    return k > 0;
}

/* Is the book in spec (or its folder) open in a window? */
static short OpenIndex(LBook *b)
{
    short i;
    for (i = 0; i < BookCount(); i++) {
        Globals *x = BookPeek(i);
        if (x->hasFile && x->spec.vRefNum == b->spec.vRefNum &&
            x->spec.parID == b->spec.parID && EqualString(x->spec.name, b->spec.name, true, true))
            return i;
    }
    return -1;
}

void LibraryNewBook(void)
{
    Str255 name;
    FSSpec where, book;
    OSErr err;
    short k;

    if (!lib.w)
        LibraryShow();
    if (!lib.w || lib.ns == 0)
        return;
    k = lib.selShelf < lib.ns ? lib.selShelf : 0;
    PStrFromC(name, "");
    {
        Str255 prompt;
        PStrFromC(prompt, "A new book on the shelf \xD2");
        memcpy(prompt + 1 + prompt[0], lib.s[k].name + 1, lib.s[k].name[0]);
        prompt[0] += lib.s[k].name[0];
        prompt[++prompt[0]] = 0xD3;
        PStrFromC(name, "");
        if (Ask(prompt, name) != 1 || !CleanName(name, 26))
            return;
    }
    if (FSMakeFSSpec(lib.vRef, lib.s[k].dirID, name, &where) == noErr) {
        ErrorAlert("There's already a book of that name on that shelf.", 0);
        return;
    }
    SetWatch();
    err = BookCreate(&where, &book);
    InitCursor();
    if (err) {
        ErrorAlert("Nova couldn't make the book's folder.", err);
        return;
    }
    SetSeriesSetting(&book, 4, NewDesign(0));       /* its cover */
    Scan();
    Redraw();
    DocOpen(&book);
}

/* A shelf's New Script: "<name>:<name>.fountain", with Fountain's title page
   filled in from what Print Manuscript knows, and FADE IN: */
void LibraryNewScript(void)
{
    Str255 name, prompt;
    FSSpec f;
    unsigned char text[600];
    long n = 0;
    short k;
    OSErr err;
    DateTimeRec d;
    unsigned long now;
    static const char *const months[12] = { "January", "February", "March", "April", "May",
        "June", "July", "August", "September", "October", "November", "December" };

    if (!lib.w)
        LibraryShow();
    if (!lib.w || lib.ns == 0)
        return;
    k = lib.selShelf < lib.ns ? lib.selShelf : 0;
    PStrFromC(prompt, "A script on the shelf \xD2");
    memcpy(prompt + 1 + prompt[0], lib.s[k].name + 1, lib.s[k].name[0]);
    prompt[0] += lib.s[k].name[0];
    prompt[++prompt[0]] = 0xD3;
    PStrFromC(name, "");
    if (Ask(prompt, name) != 1 || !CleanName(name, 31 - 9))
        return;
#define ADD(p, len) (memcpy(text + n, (p), (len)), n += (len))
#define ADDC(c) ADD((c), strlen(c))
    ADDC("Title: ");
    ADD(name + 1, name[0]);
    ADDC("\nCredit: Written by\nAuthor: ");
    {
        Str255 by;
        if (!CurrentPenName(by))
            PCopy(by, g.ms.name, 63);
        ADD(by + 1, by[0]);
    }
    ADDC("\nDraft date: ");
    GetDateTime(&now);
    SecondsToDate(now, &d);
    {
        Str255 num;
        NumToString(d.day, num);
        ADD(num + 1, num[0]);
        ADDC(" ");
        ADDC(months[d.month - 1]);
        ADDC(" ");
        NumToString(d.year, num);
        ADD(num + 1, num[0]);
    }
    ADDC("\n\nFADE IN:\n\n");
#undef ADD
#undef ADDC
    {
        FSSpec at;
        Str63 file;
        long dir;
        memcpy(file, name, name[0] + 1);
        memcpy(file + 1 + file[0], ".fountain", 9);
        file[0] += 9;
        if (FSMakeFSSpec(lib.vRef, lib.s[k].dirID, name, &at) == noErr ||
            FSMakeFSSpec(lib.vRef, lib.s[k].dirID, file, &f) == noErr) {
            ErrorAlert("There's already a book of that name on that shelf.", 0);
            return;
        }
        err = FSpDirCreate(&at, smSystemScript, &dir);      /* its own folder */
        if (!err)
            err = FSMakeFSSpec(lib.vRef, dir, file, &f) == fnfErr ? noErr : dupFNErr;
        if (err) {
            ErrorAlert("Nova couldn't make the script's folder.", err);
            return;
        }
    }
    err = FSpCreate(&f, kCreator, kDocType, smSystemScript);
    if (!err)
        err = StoreFile(&f, text, n);   /* (it makes it UTF-8) */
    if (err) {
        ErrorAlert("Nova couldn't make the script's file.", err);
        return;
    }
    Scan();
    Redraw();
    if (DocOpen(&f)) {                      /* the caret after FADE IN: */
        SetSel(BufLen(), BufLen());
        g.anchor = BufLen();
        EnsureVisible(BufLen());
    }
}

/* A Final Draft file (.fdx, fdx.c), from File > Open, Add to Library or
   the Finder: made into a new script on the chosen shelf, as New Script
   makes one ("<name>:<name>.fountain", named after the file), and opened.
   The .fdx file is left as it was. */
Boolean LibraryImportFdx(FSSpec *src)
{
    Str255 name, prompt;
    FSSpec at, f;
    Str63 file;
    unsigned char *raw, *text = NULL;
    long n, m, dir;
    short k;
    OSErr err;

    if (!FindLibrary())
        return false;
    raw = ReadList(src, &n);
    if (!raw) {
        ErrorAlert("Nova couldn't read that file.", 0);
        return false;
    }
    SetWatch();
    m = FdxToFountain(raw, n, &text);
    free(raw);
    InitCursor();
    if (m < 0) {
        ErrorAlert(m == -1 ? "That file isn't a Final Draft script."
                           : "There isn't enough memory to bring in that script.", 0);
        return false;
    }
    text = FileLetters(text, &m);       /* Mac Roman, as StoreFile takes it */
    if (!text) {
        ErrorAlert("There isn't enough memory to bring in that script.", 0);
        return false;
    }
    if (!lib.w)
        LibraryShow();
    if (!lib.w || lib.ns == 0) {
        free(text);
        return false;
    }
    k = lib.selShelf < lib.ns ? lib.selShelf : 0;
    memcpy(name, src->name, src->name[0] + 1);
    name[0] -= 4;                       /* ".fdx" */
    CleanName(name, 31 - 9);
    for (;;) {
        memcpy(file, name, name[0] + 1);
        memcpy(file + 1 + file[0], ".fountain", 9);
        file[0] += 9;
        if (name[0] > 0 && FSMakeFSSpec(lib.vRef, lib.s[k].dirID, name, &at) == fnfErr &&
            FSMakeFSSpec(lib.vRef, lib.s[k].dirID, file, &f) == fnfErr)
            break;
        PStrFromC(prompt, name[0] ? "That name is taken. Another name:"
                                  : "A name for the script:");
        if (Ask(prompt, name) != 1 || !CleanName(name, 31 - 9)) {
            free(text);
            return false;
        }
    }
    err = FSpDirCreate(&at, smSystemScript, &dir);      /* its own folder */
    if (!err)
        err = FSMakeFSSpec(lib.vRef, dir, file, &f) == fnfErr ? noErr : dupFNErr;
    if (!err)
        err = FSpCreate(&f, kCreator, kDocType, smSystemScript);
    if (!err)
        err = StoreFile(&f, text, m);
    free(text);
    if (err) {
        ErrorAlert("Nova couldn't make the script's file.", err);
        return false;
    }
    Scan();
    Redraw();
    return DocOpen(&f);
}

void LibraryNewShelf(void)
{
    Str255 name;
    long dir;
    OSErr err;
    PStrFromC(name, "");
    if (!lib.w)
        LibraryShow();
    if (!lib.w || Ask("\pA name for the new shelf:", name) != 1 || !CleanName(name, 31))
        return;
    err = DirCreate(lib.vRef, lib.dir, name, &dir);
    if (err) {
        ErrorAlert(err == dupFNErr ? "There's already a shelf of that name."
                                   : "Nova couldn't make the shelf's folder.", err == dupFNErr ? 0 : err);
        return;
    }
    PenShelfMade(name);
    Scan();
    WriteOrder();
    for (lib.selShelf = 0; lib.selShelf < lib.ns && lib.s[lib.selShelf].dirID != dir; lib.selShelf++)
        ;
    Redraw();
}

static void RenameShelf(short k)
{
    Str255 name;
    FSSpec f;
    OSErr err;
    memcpy(name, lib.s[k].name, lib.s[k].name[0] + 1);
    if (Ask("\pRename the shelf:", name) != 1 || !CleanName(name, 31) ||
        EqualString(name, lib.s[k].name, true, true))
        return;
    err = FSMakeFSSpec(lib.vRef, lib.dir, lib.s[k].name, &f);
    if (!err)
        err = FSpRename(&f, name);
    if (err) {
        ErrorAlert(err == dupFNErr ? "There's already a shelf of that name."
                                   : "Nova couldn't rename the shelf.", err == dupFNErr ? 0 : err);
        return;
    }
    PenShelfRenamed(lib.s[k].name, name);
    memcpy(lib.s[k].name, name, name[0] + 1);
    WriteOrder();
    Scan();
    Redraw();
}

/* Swaps shelf k with the one above (d -1) or below, books and all. */
static void MoveShelf(short k, short d)
{
    LShelf *t, x;
    short o = k + d, i, n;
    LBook *nb;
    if (o < 0 || o >= lib.ns)
        return;
    x = lib.s[k];
    lib.s[k] = lib.s[o];
    lib.s[o] = x;
    /* the books, regrouped by the shelves' new order */
    nb = (LBook *)malloc(lib.nb * sizeof(LBook) + 1);
    if (!nb)
        return;
    for (i = 0, n = 0; i < lib.ns; i++) {
        t = &lib.s[i];
        memcpy(nb + n, lib.b + t->first, t->n * sizeof(LBook));
        t->first = n;
        n += t->n;
    }
    memcpy(lib.b, nb, lib.nb * sizeof(LBook));
    free(nb);
    lib.sel = -1;
    WriteOrder();
    Scan();
    Redraw();
}

static void DeleteShelf(short k)
{
    FSSpec f;
    OSErr err;
    if (lib.s[k].n > 0) {
        ErrorAlert("Only an empty shelf can go: move its books to another first.", 0);
        return;
    }
    err = FSMakeFSSpec(lib.vRef, lib.dir, lib.s[k].name, &f);
    if (!err)
        err = FSpDelete(&f);
    if (err) {
        ErrorAlert("Nova couldn't remove the shelf (is something else in its folder?).", err);
        return;
    }
    PenShelfRenamed(lib.s[k].name, NULL);
    Scan();
    WriteOrder();
    Redraw();
}

/* The files that go with a single-file book: its Darlings, Cards, Words
   and Statistics. */

static void Companions(LBook *b, FSSpec *out, short *n)
{
    short i;
    *n = 0;
    if (b->folder)
        return;
    for (i = 0; i < kNTails; i++)
        if (Companion(&b->spec, tails[i], &out[*n]) == noErr)
            (*n)++;
}

/* The copy a single-file book keeps from its last save */
static Boolean LastSave(FSSpec *book, FSSpec *out)
{
    Str63 nm;
    CutName(nm, book->name, 24, " backup");
    return FSMakeFSSpec(book->vRefNum, book->parID, nm, out) == noErr;
}

/* A book has gone somewhere, but not all the files beside it. */
static void LeftBehind(OSErr err)
{
    if (err)
        ErrorAlert("The book was moved, but a file that goes with it (such as its darlings, loose "
                   "cards, settings or last save) couldn't be, and is still in its old place.", err);
}

/* Moves book (or series) b from its folder into folder `to`: its folder,
   or its file, companions and backups. */
static OSErr MoveInto(LBook *b, long to)
{
    FSSpec item, dest, comp[kNTails];
    short nc, i, open;
    OSErr err, e, left = noErr;

    if (b->parent == to)
        return noErr;
    err = FSMakeFSSpec(lib.vRef, to, "\p", &dest);
    if (err)
        return err;
    if (b->folder)
        err = FSMakeFSSpec(lib.vRef, b->parent, b->name, &item);
    else
        item = b->spec;
    if (!err)
        err = FSpCatMove(&item, &dest);
    if (err)
        return err;
    if (!b->folder) {
        Companions(b, comp, &nc);
        for (i = 0; i < nc; i++)
            if ((e = FSpCatMove(&comp[i], &dest)) != noErr)
                left = e;
        if (LastSave(&b->spec, &item) && (e = FSpCatMove(&item, &dest)) != noErr)
            left = e;
        BackupsFollow(&b->spec, to, false);
        /* an open single-file book is now somewhere else */
        open = OpenIndex(b);
        if (open >= 0)
            BookPeek(open)->spec.parID = to;
        b->spec.parID = to;
    }
    b->parent = to;
    LeftBehind(left);
    return noErr;
}

/* Moves book j to shelf k. */
static OSErr MoveBook(short j, short k)
{
    if (lib.b[j].shelf == k)
        return noErr;
    return MoveInto(&lib.b[j], lib.s[k].dirID);
}

/* Puts book j on shelf k before its book `at` (a place, 0 on). */
static void PlaceBook(short j, short k, short at)
{
    LBook moving;
    short from = lib.b[j].shelf, i, n, dest;
    OSErr err;

    if (from != k) {
        err = MoveBook(j, k);
        if (err) {
            ErrorAlert(err == dupFNErr ? "There's already a book of that name on that shelf."
                                       : "Nova couldn't move the book.", err == dupFNErr ? 0 : err);
            return;
        }
    }
    moving = lib.b[j];
    moving.shelf = k;
    dest = lib.s[k].first + at;         /* before taking it out */
    for (i = j; i < lib.nb - 1; i++)
        lib.b[i] = lib.b[i + 1];
    if (dest > j)
        dest--;
    for (i = lib.nb - 1; i > dest; i--)
        lib.b[i] = lib.b[i - 1];
    lib.b[dest] = moving;
    lib.s[from].n--;
    lib.s[k].n++;
    for (i = 0, n = 0; i < lib.ns; i++) {
        lib.s[i].first = n;
        n += lib.s[i].n;
    }
    WriteOrder();
    Scan();
    for (i = 0; i < lib.nb; i++)
        if (lib.b[i].spec.parID == moving.spec.parID &&
            EqualString(lib.b[i].spec.name, moving.spec.name, true, true))
            lib.sel = i;
    Redraw();
}

static void TrashBook(short j)
{
    LBook *b = &lib.b[j];
    FSSpec item, comp[kNTails];
    short nc, i, tv;
    long tdir;
    FSSpec td;
    OSErr err, e, left = noErr;
    Str255 t;

    if (OpenIndex(b) >= 0) {
        ErrorAlert("That book is open: close it first.", 0);
        return;
    }
    Title(b, t);
    ParamText(t, ScriptDir(b) ? "\pIts folder goes, backups and all" :
                 b->folder ? "\pIts folder goes, chapters and all" : "\pIts files go with it",
              "\p", "\p");
    if (CautionAlert(181, NULL) != 1)
        return;
    if (b->folder)
        err = FSMakeFSSpec(lib.vRef, lib.s[b->shelf].dirID, b->name, &item);
    else
        item = b->spec, err = noErr;
    if (!err)
        err = FindFolder(lib.vRef, kTrashFolderType, kCreateFolder, &tv, &tdir);
    if (!err)
        err = FSMakeFSSpec(tv, tdir, "\p", &td);
    if (!err) {
        FSSpec bak;
        Companions(b, comp, &nc);
        err = FSpCatMove(&item, &td);
        for (i = 0; !err && i < nc; i++)
            if ((e = FSpCatMove(&comp[i], &td)) != noErr)
                left = e;
        if (!err && !b->folder && LastSave(&b->spec, &bak) && (e = FSpCatMove(&bak, &td)) != noErr)
            left = e;
    }
    if (err) {
        ErrorAlert(err == dupFNErr ? "There's already something of that name in the Trash: "
                                     "empty it, or rename the book first."
                                   : "Nova couldn't move the book to the Trash.",
                   err == dupFNErr ? 0 : err);
        return;
    }
    LeftBehind(left);
    lib.sel = -1;
    Scan();
    WriteOrder();
    Redraw();
}

/* Writes book j's goal and colour into its book file ('FOwc'), and into
   the open book if it is open, which saves them again with itself. */
static void SaveCountOf(LBook *b);

static void SaveCount(short j)
{
    SaveCountOf(&lib.b[j]);
}

static void SaveCountOf(LBook *b)
{
    short rf, open = OpenIndex(b);
    Handle h;
    long v[kCountN];
    FInfo fi;
    BookSet s, t;
    OSErr err;

    /* the settings file: what was shown, and what has changed since */
    SetAll(&b->spec, b->folder != 0, false, &s);
    s.goal = b->was.goal;
    s.colour = b->was.colour;
    s.design = b->was.design;
    s.noPages = b->was.noPages;
    t = s;
    t.goal = b->goal;
    t.colour = b->colour;
    t.design = b->design;
    t.noPages = b->noPages;
    err = SetStore(&b->spec, b->folder != 0, false, &s, &t);
    if (err)
        SetFailed(err);
    else
        SetsShown(b);
    if (open >= 0) {
        BookPeek(open)->bookGoal = b->goal;
        BookPeek(open)->bookColour = b->colour;
        BookPeek(open)->bookNoPages = b->noPages;
        BookPeek(open)->bookDesign = b->design;
        if (!BookPeek(open)->wordsPending)
            b->words = BookPeek(open)->words;
    }
    v[0] = b->words;
    v[1] = b->goal;
    v[2] = b->colour;
    v[3] = b->noPages;
    v[4] = b->design;
    BookFileBack(&b->spec);
    /* making the resource fork resets the file's type: keep it */
    if (FSpGetFInfo(&b->spec, &fi) != noErr)
        fi.fdType = 0;
    FSpCreateResFile(&b->spec, kCreator, b->folder && !ScriptDir(b) ? kBookType : kDocType,
                     smSystemScript);
    if (fi.fdType) {
        FInfo now;
        if (FSpGetFInfo(&b->spec, &now) == noErr && now.fdType != fi.fdType) {
            now.fdType = fi.fdType;
            FSpSetFInfo(&b->spec, &now);
        }
    }
    rf = FSpOpenResFile(&b->spec, fsRdWrPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kCountType, 128);
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
    if (PtrToHand(v, &h, sizeof(v)) == noErr) {
        AddResource(h, kCountType, 128, "\p");
        WriteResource(h);
    }
    /* an open book's words may never be saved: no files have them */
    if (open >= 0 && BookPeek(open)->dirty) {
        FileMark none = { -1, 0, 0 };
        MarkPut(&none);
    }
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

static void SetGoal(short j)
{
    LBook *b = &lib.b[j];
    Str255 s;
    long goal;

    if (b->goal > 0)
        NumToString(b->goal, s);
    else
        s[0] = 0;
    for (;;) {
        if (Ask("\pWords the finished book should have (0 for none):", s) != 1)
            return;
        if (s[0] == 0 || ReadNumber(s, &goal))
            break;
        SysBeep(10);
    }
    if (s[0] == 0)
        goal = 0;
    b->goal = goal;
    SaveCount(j);
    Redraw();
}

static void SetColour(short j, short colour)
{
    lib.b[j].colour = colour;
    SaveCount(j);
    Redraw();
}

static Boolean PickDesign(LBook *b, short *colour, long *design);

static void SetDesign(short j)
{
    LBook *b = &lib.b[j];
    long design = b->design;
    short colour = b->colour;
    if (!PickDesign(b, &colour, &design))
        return;
    b->colour = colour;
    b->design = design;
    SaveCount(j);
    Redraw();
}

/* ---- sorting a shelf, once: the books can be dragged again after ---- */

/* The newest change to book j: its file, or any file in its folder. */
static unsigned long Changed(LBook *b, unsigned long *made)
{
    CInfoPBRec pb;
    Str63 name;
    short i;
    unsigned long t = 0;

    *made = 0;
    memset(&pb, 0, sizeof(pb));
    pb.hFileInfo.ioNamePtr = b->spec.name;
    pb.hFileInfo.ioVRefNum = b->spec.vRefNum;
    pb.hFileInfo.ioDirID = b->spec.parID;
    if (PBGetCatInfoSync(&pb) == noErr) {
        t = pb.hFileInfo.ioFlMdDat;
        *made = pb.hFileInfo.ioFlCrDat;
    }
    if (!b->folder)
        return t;
    /* a book folder: made when the folder was, changed when any file was.
       A script's folder may be newer than the script (one made before
       scripts had folders moves into one): made when its file was. */
    if (ScriptDir(b))
        made = NULL;
    memset(&pb, 0, sizeof(pb));
    name[0] = 0;
    pb.dirInfo.ioNamePtr = name;
    pb.dirInfo.ioVRefNum = b->spec.vRefNum;
    pb.dirInfo.ioFDirIndex = -1;
    pb.dirInfo.ioDrDirID = b->folder;
    if (PBGetCatInfoSync(&pb) == noErr && made)
        *made = pb.dirInfo.ioDrCrDat;
    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = b->spec.vRefNum;
        pb.hFileInfo.ioDirID = b->folder;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        if (!(pb.hFileInfo.ioFlAttrib & ioDirMask) && pb.hFileInfo.ioFlMdDat > t)
            t = pb.hFileInfo.ioFlMdDat;
    }
    return t;
}

enum { kByTitle = 1, kByChanged, kByWords };

/* Does book x go before book y? */
static Boolean Before(LBook *x, unsigned long tx, LBook *y, unsigned long ty, short how)
{
    if (how == kByChanged)
        return tx > ty;                     /* the newest first */
    if (how == kByWords)
        return x->words > y->words;         /* the longest first; not known last */
    {
        Str255 a, b;
        Title(x, a);
        Title(y, b);
        return RelString(a, b, false, false) < 0;
    }
}

static void SortShelf(short k, short how)
{
    LShelf *s = &lib.s[k];
    unsigned long *t = NULL, tx, made;
    short i, j, n = s->n;
    LBook *v = lib.b + s->first, x;
    FSSpec sel;
    Boolean hadSel = lib.sel >= s->first && lib.sel < s->first + n;

    if (n < 2)
        return;
    if (how == kByChanged) {
        t = (unsigned long *)malloc(n * sizeof(unsigned long));
        if (!t)
            return;
        SetWatch();
        for (i = 0; i < n; i++)
            t[i] = Changed(&v[i], &made);
        InitCursor();
    }
    if (hadSel)
        sel = lib.b[lib.sel].spec;
    for (i = 1; i < n; i++) {               /* stable: equals keep their order */
        x = v[i];
        tx = t ? t[i] : 0;
        for (j = i - 1; j >= 0 && Before(&x, tx, &v[j], t ? t[j] : 0, how); j--) {
            v[j + 1] = v[j];
            if (t) t[j + 1] = t[j];
        }
        v[j + 1] = x;
        if (t) t[j + 1] = tx;
    }
    if (t)
        free(t);
    if (hadSel)
        for (i = 0; i < n; i++)
            if (v[i].spec.parID == sel.parID && EqualString(v[i].spec.name, sel.name, true, true))
                lib.sel = s->first + i;
    WriteOrder();
    Redraw();
}

/* ---- renaming a book ---- */

static OSErr RenameBook(short j, Str255 name)
{
    LBook *b = &lib.b[j];
    FSSpec item, x, comp;
    Str63 old, nm;
    Str255 t;
    short i;
    OSErr err;

    if (OpenIndex(b) >= 0) {
        ErrorAlert("That book is open: close it first to rename it.", 0);
        return -1;
    }
    memcpy(old, b->name, b->name[0] + 1);
    if (b->folder) {
        if (FSMakeFSSpec(lib.vRef, lib.s[b->shelf].dirID, name, &x) == noErr &&
            !EqualString(name, old, false, true))
            goto taken;
        err = FSMakeFSSpec(lib.vRef, lib.s[b->shelf].dirID, old, &item);
        if (!err)
            err = FSpRename(&item, name);
        if (err)
            return err;
        /* its book file, if it is named after the book; a script's
           always is (that is what makes the folder a script's) */
        {
            const char *ext = ScriptDir(b) ? ".fountain" : ".nova";
            short el = strlen(ext);
            Str63 ob, nb;
            FSSpec bak;
            memcpy(t, old, old[0] + 1);
            memcpy(t + 1 + t[0], ext, el);
            t[0] += el;
            if (EqualString(t, b->spec.name, false, true)) {
                memcpy(nm, name, name[0] + 1);
                memcpy(nm + 1 + nm[0], ext, el);
                nm[0] += el;
                err = FSpRename(&b->spec, nm);
                if (err == noErr || err == fnfErr) {    /* (it may have gone) */
                    if (el == 9) {          /* the copy kept from the last save */
                        CutName(ob, b->spec.name, 24, " backup");
                        CutName(nb, nm, 24, " backup");
                        if (FSMakeFSSpec(lib.vRef, b->folder, ob, &bak) == noErr)
                            FSpRename(&bak, nb);
                    }
                    memcpy(b->spec.name, nm, nm[0] + 1);
                }
            }
        }
        memcpy(b->name, name, name[0] + 1);
    } else {
        short ext = BookExt(old);           /* ".md", or a script's ".fountain" */
        memcpy(nm, name, name[0] + 1);
        if (nm[0] > 31 - ext)
            nm[0] = 31 - ext;
        memcpy(nm + 1 + nm[0], old + 1 + old[0] - ext, ext);
        nm[0] += ext;
        if (FSMakeFSSpec(lib.vRef, b->spec.parID, nm, &x) == noErr &&
            !EqualString(nm, old, false, true))
            goto taken;
        err = FSpRename(&b->spec, nm);
        if (err)
            return err;
        for (i = 0; i < kNTails; i++)       /* its companions, by their tails */
            if (Companion(&b->spec, tails[i], &comp) == noErr) {
                Str63 cn;
                CompanionName(nm, tails[i], false, cn);
                FSpRename(&comp, cn);
            }
        BackupsRename(&b->spec, nm);
        {                                   /* the copy kept from the last save */
            Str63 ob, nb;
            FSSpec bak;
            CutName(ob, old, 24, " backup");
            CutName(nb, nm, 24, " backup");
            if (FSMakeFSSpec(lib.vRef, b->spec.parID, ob, &bak) == noErr &&
                FSMakeFSSpec(lib.vRef, b->spec.parID, nb, &x) == fnfErr)
                FSpRename(&bak, nb);
        }
        memcpy(b->spec.name, nm, nm[0] + 1);
        memcpy(b->name, nm, nm[0] + 1);
    }
    WriteOrder();                           /* in its place, by its new name */
    return noErr;
taken:
    ErrorAlert("There's already a book of that name on that shelf.", 0);
    return -1;
}

/* ---- Cover Design: every design as a picture, seven across ---- */

#define kPickID   185     /* DLOG and DITL */
#define kPickW    62
#define kPickH    44
#define kPickGap  6
#define kPickX    14
#define kPickY    12

static struct {
    short colour, sel;
    long  d[kDesigns + 1];                  /* each style's; 0 is Plain */
} pk;

static void PickRect(short k, Rect *r)
{
    SetRect(r, 0, 0, kPickW, kPickH);
    OffsetRect(r, kPickX + k % 7 * (kPickW + kPickGap), kPickY + k / 7 * (kPickH + kPickGap));
}

static void PickDraw(short k)
{
    Rect r, in;
    PickRect(k, &r);
    FrameRect(&r);
    in = r;
    InsetRect(&in, 1, 1);
    if (k == 0) {
        Rect b = in;
        EraseRect(&in);
        b.bottom = b.top + 10;
        Band(&b, pk.colour);
        b = in;
        b.top = b.bottom - 4;
        Band(&b, pk.colour);
    } else
        Art(&in, pk.colour, pk.d[k]);
    InsetRect(&r, -3, -3);
    PenSize(2, 2);
    if (k != pk.sel)
        PenPat(&qd.white);
    FrameRect(&r);
    PenNormal();
}

/* The chosen one's name, and whether it has another like it */
static void PickName(DialogPtr d)
{
    short type;
    Handle h;
    Rect r;
    Str255 s;
    GetDialogItem(d, 5, &type, &h, &r);
    DesignName(pk.sel, s);
    TextFont(0);
    TextSize(0);
    TETextBox(s + 1, s[0], &r, teFlushLeft);
    GetDialogItem(d, 3, &type, &h, &r);
    HiliteControl((ControlHandle)h, pk.sel ? 0 : 255);
}

static pascal void PickDrawItem(DialogPtr d, short item)
{
    short k;
    if (item == 4)
        for (k = 0; k <= kDesigns; k++)
            PickDraw(k);
    else
        PickName(d);
}

static void PickSelect(DialogPtr d, short k)
{
    short was = pk.sel;
    if (k < 0 || k > kDesigns || k == was)
        return;
    pk.sel = k;
    SetPort(d);
    PickDraw(was);
    PickDraw(k);
    PickName(d);
}

static pascal Boolean PickFilter(DialogPtr d, EventRecord *e, short *item)
{
    static long at;
    static short last = -1;
    if (e->what == keyDown || e->what == autoKey) {
        char c = e->message & charCodeMask;
        if (c >= 0x1C && c <= 0x1F) {       /* the arrows */
            PickSelect(d, pk.sel + (c == 0x1C ? -1 : c == 0x1D ? 1 : c == 0x1E ? -7 : 7));
            return true;
        }
    } else if (e->what == mouseDown) {
        Point p = e->where;
        short k;
        Rect r;
        SetPort(d);
        GlobalToLocal(&p);
        for (k = 0; k <= kDesigns; k++) {
            PickRect(k, &r);
            if (PtInRect(p, &r)) {
                Boolean twice = k == last && e->when - at <= GetDblTime();
                PickSelect(d, k);
                last = k;
                at = e->when;
                if (twice) {
                    *item = 1;
                    return true;
                }
                break;
            }
        }
    }
    return StdFilterProc(d, e, item);
}

/* Asks for book b's cover: its colour (0: by its title), its design and the
   design's accent; false if cancelled */
static Boolean PickDesign(LBook *b, short *colour, long *design)
{
    static UserItemUPP drawUPP;
    static ModalFilterUPP filterUPP;
    DialogPtr d;
    short k, item, type;
    Handle h;
    Rect r;
    GrafPtr port;
    ControlHandle hues, accents;
    short chosen = *colour, accent = DesignAccent(*design);

    if (!drawUPP) {
        drawUPP = NewUserItemUPP(PickDrawItem);
        filterUPP = NewModalFilterUPP(PickFilter);
    }
    pk.colour = CoverColour(chosen, b->name);
    pk.sel = DesignStyle(*design);
    pk.d[0] = 0;
    for (k = 1; k <= kDesigns; k++)
        pk.d[k] = k == pk.sel ? *design : WithAccent(NewDesign(k), accent);
    GetPort(&port);
    {                                       /* the pop-ups' menus, with swatches */
        MenuHandle m = GetMenu(kPickID + 1);
        if (m)
            Swatches(m, 1);
        m = GetMenu(kPickID + 2);
        if (m)
            SwatchIcons(m, 1, 212, kAccents);
    }
    d = GetNewDialog(kPickID, NULL, (WindowPtr)-1);
    if (!d)
        return false;
    for (k = 4; k <= 5; k++) {
        GetDialogItem(d, k, &type, &h, &r);
        SetDialogItem(d, k, type, (Handle)drawUPP, &r);
    }
    GetDialogItem(d, 7, &type, &h, &r);
    hues = (ControlHandle)h;
    SetControlValue(hues, chosen + 1);
    GetDialogItem(d, 9, &type, &h, &r);
    accents = (ControlHandle)h;
    SetControlValue(accents, accent + 1);
    if (!ColourScreen())                    /* it is white there */
        HiliteControl(accents, 255);
    SetDialogDefaultItem(d, 1);
    SetDialogCancelItem(d, 2);
    ShowWindow(d);
    SetPort(d);
    do {
        ModalDialog(filterUPP, &item);
        if (item == 7 || item == 9) {       /* every picture in the new colours */
            short c = GetControlValue(hues) - 1, x = GetControlValue(accents) - 1;
            if (c != chosen || x != accent) {
                chosen = c;
                accent = x;
                pk.colour = CoverColour(chosen, b->name);
                for (k = 1; k <= kDesigns; k++)
                    pk.d[k] = WithAccent(pk.d[k], accent);
                SetPort(d);
                for (k = 0; k <= kDesigns; k++)
                    PickDraw(k);
            }
        }
        if (item == 3 && pk.sel) {          /* Another Like This */
            pk.d[pk.sel] = WithAccent(NewDesign(pk.sel), accent);
            SetPort(d);
            PickDraw(pk.sel);
        }
    } while (item != 1 && item != 2);
    if (item == 1) {
        *design = pk.d[pk.sel];
        *colour = chosen;
    }
    LeavePort(d);
    DisposeDialog(d);
    SetPort(port);
    return item == 1;
}

/* ---- Get Info ---- */

static short infoBook;
static short infoColour;
static long infoDesign;

static void Commas(Str255 s, long n)
{
    Words(s, n);                            /* "1,234 words" */
    while (s[0] && s[s[0]] != ' ')
        s[0]--;
    if (s[0])
        s[0]--;
}

static void Add(unsigned char *out, long *n, long max, const unsigned char *p, long k)
{
    if (*n + k > max)
        k = max - *n;
    memcpy(out + *n, p, k);
    *n += k;
}

static void AddC(unsigned char *out, long *n, long max, const char *c)
{
    Add(out, n, max, (const unsigned char *)c, strlen(c));
}

static void AddP(unsigned char *out, long *n, long max, ConstStr255Param p)
{
    Add(out, n, max, p + 1, p[0]);
}

/* A book's chapters: its chapter files, or the "# " lines of a single file. */
static long Chapters(LBook *b)
{
    CInfoPBRec pb;
    Str63 name;
    short i, ref;
    long n = 0, num, len, k;
    unsigned char *t;

    if (b->folder && !ScriptDir(b)) {
        for (i = 1; ; i++) {
            memset(&pb, 0, sizeof(pb));
            pb.hFileInfo.ioNamePtr = name;
            pb.hFileInfo.ioVRefNum = b->spec.vRefNum;
            pb.hFileInfo.ioDirID = b->folder;
            pb.hFileInfo.ioFDirIndex = i;
            if (PBGetCatInfoSync(&pb) != noErr)
                break;
            if (!(pb.hFileInfo.ioFlAttrib & ioDirMask) && IsChapterFile(b->spec.vRefNum, b->folder, name, &num) && num > 0)
                n++;
        }
        return n;
    }
    if (FSpOpenDF(&b->spec, fsRdPerm, &ref) != noErr)
        return -1;
    GetEOF(ref, &len);
    t = (unsigned char *)malloc(len + 1);
    if (!t) {
        FSClose(ref);
        return -1;
    }
    FSRead(ref, &len, t);
    FSClose(ref);
    if (IsScript(b))
        BlankBoneyard(t, len);          /* (a scene there is none of it) */
    for (k = 0; k + 1 < len; k++)
        if (k == 0 || t[k - 1] == CR || t[k - 1] == '\n') {
            if (IsScript(b)) {          /* its scenes */
                long le = k;
                while (le < len && t[le] != CR && t[le] != '\n')
                    le++;
                if (SceneLine(t, k, le))
                    n++;
            } else if (t[k] == '#' && t[k + 1] == ' ')
                n++;
        }
    free(t);
    return n;
}

/* The folders above the book, to its disk: "Disk:Nova Library:Shelf". */
static void Where(LBook *b, unsigned char *out, long *n, long max)
{
    long dirs[24], dir = lib.s[b->shelf].dirID;
    short k = 0;
    CInfoPBRec pb;
    Str63 name;

    while (k < 24) {
        memset(&pb, 0, sizeof(pb));
        name[0] = 0;
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = lib.vRef;
        pb.dirInfo.ioFDirIndex = -1;
        pb.dirInfo.ioDrDirID = dir;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        dirs[k++] = dir;
        if (dir == fsRtDirID)
            break;
        dir = pb.dirInfo.ioDrParID;
    }
    while (k-- > 0) {
        memset(&pb, 0, sizeof(pb));
        name[0] = 0;
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = lib.vRef;
        pb.dirInfo.ioFDirIndex = -1;
        pb.dirInfo.ioDrDirID = dirs[k];
        if (PBGetCatInfoSync(&pb) == noErr) {
            AddP(out, n, max, name);
            AddC(out, n, max, ":");
        }
    }
    AddP(out, n, max, b->name);
}

static unsigned char infoText[640];
static long infoLen;

static void When(unsigned long secs, unsigned char *out, long *n, long max)
{
    Str255 d, t;
    if (!secs) {
        AddC(out, n, max, "\xD1");
        return;
    }
    DateString(secs, abbrevDate, d, NULL);
    TimeString(secs, false, t, NULL);
    AddP(out, n, max, d);
    AddC(out, n, max, ", ");
    AddP(out, n, max, t);
}

static void InfoFacts(LBook *b)
{
    unsigned char *o = infoText;
    long *n = &infoLen, max = sizeof infoText, ch;
    unsigned long made, changed = Changed(b, &made);
    Str255 s;

    *n = 0;
    AddC(o, n, max, "Shelf: ");
    AddP(o, n, max, lib.s[b->shelf].name);
    AddC(o, n, max, IsScript(b) ? "\rScenes: " : "\rChapters: ");
    ch = Chapters(b);
    if (ch > 0) {
        NumToString(ch, s);
        AddP(o, n, max, s);
    } else
        AddC(o, n, max, ch == 0 ? "none yet" : "\xD1");
    AddC(o, n, max, "\rWords: ");
    if (b->words >= 0) {
        Commas(s, b->words);
        AddP(o, n, max, s);
        if (b->goal > 0) {
            long pc = (long)((double)b->words * 100 / b->goal);
            AddC(o, n, max, ", ");
            NumToString(pc, s);
            AddP(o, n, max, s);
            AddC(o, n, max, "% of the goal");
        }
    } else
        AddC(o, n, max, "still counting");
    AddC(o, n, max, "\rMade: ");
    When(made, o, n, max);
    AddC(o, n, max, "\rChanged: ");
    When(changed, o, n, max);
    AddC(o, n, max, "\rWhere: ");
    Where(b, o, n, max);
}

static pascal void DrawInfoItem(DialogPtr d, short item)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(d, item, &type, &h, &r);
    if (item == 7) {
        Str255 t;
        Title(&lib.b[infoBook], t);
        if (IsScript(&lib.b[infoBook]))
            PaintScript(&r, t);
        else
            PaintCover(&r, t, CoverColour(infoColour, lib.b[infoBook].name), infoDesign);
        TextFont(0);
        TextSize(0);
    } else {
        TextFont(kFontIDGeneva);
        TextSize(10);
        TETextBox(infoText, infoLen, &r, teFlushLeft);
        TextFont(0);
        TextSize(0);
    }
}

static void Progress(short j);

static void GetInfo(short j)
{
    LBook *b = &lib.b[j];
    DialogPtr dlg;
    short item, type;
    Handle ih, th, gh;
    ControlHandle pop, pages;
    Rect box;
    Str255 t, gs, nt;
    long goal;
    short was = 0;
    static UserItemUPP drawUPP;

    if (!drawUPP)
        drawUPP = NewUserItemUPP(DrawInfoItem);
    {                                   /* as they are now: another program may have changed them */
        long words = b->words, sofar = b->countSoFar;
        short at = b->countAt;
        Boolean recount = b->recount;
        FileMark m = b->mark;
        ReadCount(b);
        b->words = words;               /* (its count as it was going) */
        b->countSoFar = sofar;
        b->countAt = at;
        b->recount = recount;
        b->mark = m;
    }
    infoBook = j;
    infoColour = b->colour;
    infoDesign = b->design;
    SetWatch();
    InfoFacts(b);
    {                                       /* the pop-up's menu, with swatches */
        MenuHandle names = GetMenu(kInfoID);
        if (names)
            Swatches(names, 1);
    }
    dlg = GetNewDialog(kInfoID, NULL, (WindowPtr)-1);
    InitCursor();
    if (!dlg)
        return;
    Title(b, t);
    SetWTitle(dlg, t);
    GetDialogItem(dlg, 4, &type, &th, &box);
    SetDialogItemText(th, t);
    GetDialogItem(dlg, 9, &type, &gh, &box);
    if (b->goal > 0)
        NumToString(b->goal, gs);
    else
        gs[0] = 0;
    SetDialogItemText(gh, gs);
    GetDialogItem(dlg, 6, &type, &ih, &box);
    pop = (ControlHandle)ih;
    SetControlValue(pop, b->colour + 1);
    GetDialogItem(dlg, 12, &type, &ih, &box);
    pages = (ControlHandle)ih;
    SetControlValue(pages, !b->noPages);
    if (IsScript(b))                        /* a script goes out without them */
    {
        HideDialogItem(dlg, 12);
        HideDialogItem(dlg, 13);            /* and has a card for a cover */
    }
    GetDialogItem(dlg, 7, &type, &ih, &box);
    SetDialogItem(dlg, 7, type, (Handle)drawUPP, &box);
    GetDialogItem(dlg, 10, &type, &ih, &box);
    SetDialogItem(dlg, 10, type, (Handle)drawUPP, &box);
    SelectDialogItemText(dlg, 4, 0, 32767);
    SetDialogDefaultItem(dlg, 1);
    SetDialogCancelItem(dlg, 2);
    ShowWindow(dlg);
    for (;;) {
        ModalDialog(NULL, &item);
        if (item == 6) {                    /* a colour chosen: show it */
            infoColour = GetControlValue(pop) - 1;
            SetPort(dlg);
            GetDialogItem(dlg, 7, &type, &ih, &box);
            DrawInfoItem(dlg, 7);
            continue;
        }
        if (item == 13) {
            PickDesign(b, &infoColour, &infoDesign);
            SetControlValue(pop, infoColour + 1);
            SetPort(dlg);
            DrawInfoItem(dlg, 7);
            continue;
        }
        if (item == 12)
            SetControlValue(pages, !GetControlValue(pages));
        if (item == 2)
            break;
        if (item != 1 && item != 11)        /* OK, or Progress: OK, then it */
            continue;
        GetDialogItemText(gh, gs);
        if (gs[0] && !ReadNumber(gs, &goal)) {
            SysBeep(10);
            SelectDialogItemText(dlg, 9, 0, 32767);
            continue;
        }
        GetDialogItemText(th, nt);
        if (!CleanName(nt, ScriptDir(b) ? 31 - 9 : b->folder ? 26 : 28)) {
            SysBeep(10);
            SelectDialogItemText(dlg, 4, 0, 32767);
            continue;
        }
        if (!EqualString(nt, t, true, true)) {
            OSErr err;
            was = CoverColour(0, b->name);
            err = RenameBook(j, nt);
            if (err > 0 || err < -1)
                ErrorAlert("Nova couldn't rename the book.", err);
            if (err) {
                SelectDialogItemText(dlg, 4, 0, 32767);
                SetPort(dlg);
                continue;
            }
        }
        b = &lib.b[j];
        if (infoColour == 0 && !EqualString(nt, t, true, true))
            infoColour = was;               /* a new title keeps the cover's look */
        b->goal = gs[0] ? goal : 0;
        b->colour = infoColour;
        b->design = infoDesign;
        b->noPages = !GetControlValue(pages);
        SaveCount(j);
        break;
    }
    LeavePort(dlg);
    DisposeDialog(dlg);
    if (lib.w)
        SetPort(lib.w);
    if (item == 1 || item == 11) {
        FSSpec was = lib.b[j].spec;
        short k;
        Scan();
        Redraw();
        if (item == 11)
            for (k = 0; k < lib.nb; k++)
                if (lib.b[k].spec.vRefNum == was.vRefNum && lib.b[k].spec.parID == was.parID &&
                    EqualString(lib.b[k].spec.name, was.name, true, true)) {
                    Progress(k);
                    break;
                }
    }
}

/* Book > Progress (progress.c) for book j */
static void Progress(short j)
{
    LBook *b = &lib.b[j];
    Str255 t;
    long goal = b->goal;

    Title(b, t);
    if (ProgressOf(&b->spec, b->folder != 0, t, OpenIndex(b), b->words, &goal)) {
        b = &lib.b[j];
        b->goal = goal;
        SaveCount(j);
    }
    if (lib.w) {
        SetPort(lib.w);
        Redraw();
    }
}

void LibraryProgress(void)
{
    if (LibraryHasSelection() && !lib.b[lib.sel].series)
        Progress(lib.sel);
    else if (LibraryHasSelection())
        ShowSeries(lib.sel);
}

Boolean LibraryHasSelection(void)
{
    return lib.w && lib.sel >= 0 && lib.sel < lib.nb;
}

void LibraryGetInfo(void)
{
    if (LibraryHasSelection() && lib.b[lib.sel].series)
        ShowSeries(lib.sel);
    else if (LibraryHasSelection())
        GetInfo(lib.sel);
}

/* ---------------------------------------------------------------- series */

/* Is series j's omnibus open? Then its books stay where they are. */
static Boolean OmniBusy(short j)
{
    short i;
    for (i = 0; i < BookCount(); i++) {
        Globals *b = BookPeek(i);
        if (b->omni && b->spec.vRefNum == lib.vRef && b->spec.parID == lib.b[j].folder) {
            ErrorAlert("The series' omnibus is open: close it first.", 0);
            return true;
        }
    }
    return false;
}

/* Takes what is on the shelves at j out of lib.b. */
static void RemoveSlot(short j)
{
    short k = lib.b[j].shelf, i, n;
    for (i = j; i < lib.nb - 1; i++)
        lib.b[i] = lib.b[i + 1];
    lib.nb--;
    lib.s[k].n--;
    for (i = 0, n = 0; i < lib.ns; i++) {
        lib.s[i].first = n;
        n += lib.s[i].n;
    }
    if (lib.sel == j)
        lib.sel = -1;
    else if (lib.sel > j)
        lib.sel--;
}

/* Puts x on shelf k at lib.b[at] (at: an index in lib.b, in shelf k). */
static Boolean InsertSlot(LBook *x, short k, short at)
{
    LBook *nb = (LBook *)realloc(lib.b, (lib.nb + 1) * sizeof(LBook));
    short i, n;
    if (!nb)
        return false;
    lib.b = nb;
    for (i = lib.nb; i > at; i--)
        lib.b[i] = lib.b[i - 1];
    lib.b[at] = *x;
    lib.b[at].shelf = k;
    lib.b[at].owner = -1;
    lib.nb++;
    lib.s[k].n++;
    for (i = 0, n = 0; i < lib.ns; i++) {
        lib.s[i].first = n;
        n += lib.s[i].n;
    }
    if (lib.sel >= at)
        lib.sel++;
    return true;
}

static void SelectSpec(FSSpec *f)
{
    short i;
    for (i = 0; i < lib.nb; i++)
        if (lib.b[i].spec.parID == f->parID && EqualString(lib.b[i].spec.name, f->name, true, true))
            lib.sel = i;
}

static void MoveFailed(OSErr err)
{
    ErrorAlert(err == dupFNErr ? "There's already a book of that name there."
                               : "Nova couldn't move the book.", err == dupFNErr ? 0 : err);
}

/* Book j dropped on book t: the two become a series, where t was. */
static void MakeSeries(short j, short t)
{
    short k = lib.b[t].shelf;
    long shelfDir = lib.s[k].dirID, dir;
    Str255 name;
    FSSpec probe, f;
    LBook two[2];
    OSErr err;

    if (lib.b[j].series || lib.b[t].series)
        return;
    name[0] = 0;
    if (Ask("\pA name for the series:", name) != 1 || !CleanName(name, 31))
        return;
    if (FSMakeFSSpec(lib.vRef, shelfDir, name, &probe) == noErr) {
        ErrorAlert("There's already a book or series of that name on that shelf.", 0);
        return;
    }
    SetWatch();
    err = DirCreate(lib.vRef, shelfDir, name, &dir);
    if (err) {
        InitCursor();
        ErrorAlert("Nova couldn't make the series' folder.", err);
        return;
    }
    err = MoveInto(&lib.b[t], dir);
    if (!err) {
        err = MoveInto(&lib.b[j], dir);
        if (err)
            MoveInto(&lib.b[t], lib.s[lib.b[t].shelf].dirID);
    }
    if (err) {
        DeleteItem(lib.vRef, shelfDir, name);
        InitCursor();
        MoveFailed(err);
        Scan();
        Redraw();
        return;
    }
    two[0] = lib.b[t];
    two[1] = lib.b[j];
    SeriesFileSpec(lib.vRef, dir, name, &f);
    WriteNames(&f, two, 2);
    /* the series takes t's place on the shelf */
    memcpy(lib.b[t].name, name, name[0] + 1);
    lib.b[t].series = true;
    lib.b[t].folder = dir;
    lib.b[t].spec = f;
    RemoveSlot(j);
    WriteOrder();
    Scan();
    SelectSpec(&f);
    InitCursor();
    Redraw();
}

/* Book j dropped on series t: it joins the series, last. */
static void AddToSeries(short j, short t)
{
    FSSpec f = lib.b[t].spec;
    OSErr err;
    if (lib.b[j].series)
        return;
    SetWatch();
    err = MoveInto(&lib.b[j], lib.b[t].folder);
    InitCursor();
    if (err) {
        MoveFailed(err);
        return;
    }
    RemoveSlot(j);
    WriteOrder();
    Scan();                             /* the series' file gets it, at the end */
    SelectSpec(&f);
    Redraw();
}

/* A series with no books left: its file and folder go. */
static void DropEmpty(short j)
{
    LBook *s = &lib.b[j];
    FSSpec f;
    FSpDelete(&s->spec);
    if (FSMakeFSSpec(lib.vRef, s->parent, s->name, &f) == noErr)
        FSpDelete(&f);                  /* only if nothing else is in it */
    RemoveSlot(j);
}

/* Takes book i (in lib.m) out of series j: onto the shelf, after it. */
static OSErr TakeOut(short j, short i)
{
    LBook x = lib.m[i];
    short k = lib.b[j].shelf, a;
    OSErr err = MoveInto(&x, lib.s[k].dirID);
    if (err)
        return err;
    for (a = i; a < lib.nm - 1; a++)
        lib.m[a] = lib.m[a + 1];
    lib.nm--;
    lib.b[j].mN--;
    for (a = 0; a < lib.nb; a++)
        if (lib.b[a].series && lib.b[a].mFirst > i)
            lib.b[a].mFirst--;
    if (lib.b[j].mN > 0)
        WriteSeries(j);
    InsertSlot(&x, k, j + 1);
    if (lib.b[j].mN == 0)
        DropEmpty(j);
    WriteOrder();
    return noErr;
}

/* Every book of series j back on the shelf, in its place, in order. */
static void Unstack(short j)
{
    FSSpec f = lib.b[j].spec;
    OSErr err;
    if (OmniBusy(j))
        return;
    SetWatch();
    while (lib.b[j].mN > 0) {
        err = TakeOut(j, lib.b[j].mFirst + lib.b[j].mN - 1);   /* the last first */
        if (err) {
            InitCursor();
            MoveFailed(err);
            break;
        }
        if (lib.b[j].mN == 0)
            break;                      /* the series has gone */
    }
    (void)f;
    Scan();
    InitCursor();
    Redraw();
}

static void RenameSeries(short j)
{
    LBook *s = &lib.b[j];
    Str255 name;
    FSSpec f, probe;
    OSErr err;

    if (OmniBusy(j))
        return;
    memcpy(name, s->name, s->name[0] + 1);
    if (Ask("\pRename the series:", name) != 1 || !CleanName(name, 31) ||
        EqualString(name, s->name, true, true))
        return;
    if (!EqualString(name, s->name, false, true) &&
        FSMakeFSSpec(lib.vRef, s->parent, name, &probe) == noErr) {
        ErrorAlert("There's already a book or series of that name on that shelf.", 0);
        return;
    }
    err = FSMakeFSSpec(lib.vRef, s->parent, s->name, &f);
    if (!err)
        err = FSpRename(&f, name);
    if (err) {
        ErrorAlert("Nova couldn't rename the series.", err);
        return;
    }
    {                                   /* its file, named after it */
        FSSpec sf;
        Str63 fn;
        if (FindSeriesFile(lib.vRef, s->folder, &sf)) {
            MakeName(fn, name, 31 - (sizeof(kSeriesExt) - 1), kSeriesExt);
            FSpRename(&sf, fn);
        }
    }
    memcpy(s->name, name, name[0] + 1);
    WriteOrder();
    Scan();
    Redraw();
}

/* ---- the series window: Omnibus, then the books, in order ---- */

enum { sOpen = 1, sDone, sTakeOut, sList, sTitle, sFrontLabel, sOwn, sOne, sProgress, sPages };
#define kSeriesDlg 196
#define kRowH2     18

static struct {
    DialogPtr   d;
    ControlHandle bar;
    short       j;              /* the series, in lib.b */
    short       sel;            /* 0: the omnibus; 1 on: its books */
    short       top;            /* the first row showing */
    short       lastRow;        /* the last click, for a double-click */
    unsigned long lastWhen;
} sw;

static void SwRect(Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(sw.d, sList, &type, &h, r);
    r->right -= 15;
}

static short SwRows(void)
{
    return lib.b[sw.j].mN + 1;
}

static short SwVisible(void)
{
    Rect r;
    SwRect(&r);
    return (r.bottom - r.top) / kRowH2;
}

static void SwDrawRow(short row)
{
    Rect r, c;
    Str255 t;
    LBook *s = &lib.b[sw.j];
    short v = row - sw.top;

    SwRect(&c);
    if (v < 0 || v >= SwVisible())
        return;
    SetRect(&r, c.left, c.top + v * kRowH2, c.right, c.top + (v + 1) * kRowH2);
    EraseRect(&r);
    if (row < SwRows()) {
        TextFont(0);
        TextSize(12);
        if (row == 0) {
            TextFace(bold);
            PStrFromC(t, "Omnibus");
        } else {
            Title(&lib.m[s->mFirst + row - 1], t);
            {
                Str255 n;
                NumToString(row, n);
                n[++n[0]] = '.';
                n[++n[0]] = ' ';
                memcpy(n + 1 + n[0], t + 1, t[0]);
                n[0] += t[0];
                memcpy(t, n, n[0] + 1);
            }
        }
        TruncString(r.right - r.left - 100, t, smTruncEnd);
        MoveTo(r.left + 6, r.bottom - 5);
        DrawString(t);
        TextFace(0);
        TextFont(kFontIDGeneva);
        TextSize(9);
        if (row == 0) {
            NumToString(s->mN, t);
            {
                Str255 x;
                if (OfScripts(sw.j))
                    PStrFromC(x, s->mN == 1 ? " script" : " scripts");
                else
                    PStrFromC(x, s->mN == 1 ? " book" : " books");
                memcpy(t + 1 + t[0], x + 1, x[0]);
                t[0] += x[0];
            }
            if (s->words >= 0) {
                Str255 w;
                Words(w, s->words);
                t[++t[0]] = ',';
                t[++t[0]] = ' ';
                memcpy(t + 1 + t[0], w + 1, w[0]);
                t[0] += w[0];
            }
        } else if (lib.m[s->mFirst + row - 1].words >= 0)
            Words(t, lib.m[s->mFirst + row - 1].words);
        else
            t[0] = 0;
        MoveTo(r.right - 6 - StringWidth(t), r.bottom - 5);
        DrawString(t);
        if (row == 0) {                     /* a line under the omnibus */
            MoveTo(r.left, r.bottom - 1);
            LineTo(r.right - 1, r.bottom - 1);
        }
        if (row == sw.sel)
            InvertRect(&r);
    }
}

static void SwDrawAll(void)
{
    Rect c;
    short i;
    SwRect(&c);
    EraseRect(&c);
    for (i = sw.top; i < sw.top + SwVisible(); i++)
        SwDrawRow(i);
    InsetRect(&c, -1, -1);
    c.right += 15;
    FrameRect(&c);
}

static void SwRadio(short front)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(sw.d, sOwn, &type, &h, &r);
    SetControlValue((ControlHandle)h, front == 0);
    GetDialogItem(sw.d, sOne, &type, &h, &r);
    SetControlValue((ControlHandle)h, front != 0);
}

/* The Progress window for the row chosen: the whole series (the Omnibus
   row: its books' records added up), or a book */
static void SwProgress(short j)
{
    LBook *s = &lib.b[j], *b;
    Str255 t;
    long goal;

    if (sw.sel == 0) {
        FSSpec *specs = (FSSpec *)malloc(s->mN * sizeof(FSSpec) + 1);
        Boolean *folders = (Boolean *)malloc(s->mN + 1);
        short i;
        if (specs && folders) {
            for (i = 0; i < s->mN; i++) {
                specs[i] = lib.m[s->mFirst + i].spec;
                folders[i] = lib.m[s->mFirst + i].folder != 0;
            }
            goal = SeriesGoal(&s->spec);
            memcpy(t, s->name, s->name[0] + 1);
            if (SeriesProgress(specs, folders, s->mN, t, OpenIndex(s), s->words, &goal))
                SetSeriesGoal(&lib.b[j].spec, goal);
        }
        free(specs);
        free(folders);
        return;
    }
    b = &lib.m[s->mFirst + sw.sel - 1];
    goal = b->goal;
    Title(b, t);
    if (ProgressOf(&b->spec, b->folder != 0, t, OpenIndex(b), b->words, &goal)) {
        b = &lib.m[lib.b[j].mFirst + sw.sel - 1];
        b->goal = goal;
        SaveCountOf(b);
    }
}

static void SwButtons(void)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(sw.d, sTakeOut, &type, &h, &r);
    HiliteControl((ControlHandle)h, sw.sel >= 1 ? 0 : 255);
    GetDialogItem(sw.d, sOpen, &type, &h, &r);
    HiliteControl((ControlHandle)h, sw.sel >= 0 ? 0 : 255);
    GetDialogItem(sw.d, sProgress, &type, &h, &r);
    HiliteControl((ControlHandle)h, sw.sel >= 0 ? 0 : 255);
}

static void SwScrollTo(short t)
{
    short max = SwRows() - SwVisible();
    if (max < 0) max = 0;
    if (t > max) t = max;
    if (t < 0) t = 0;
    if (t == sw.top)
        return;
    sw.top = t;
    SetControlValue(sw.bar, t);
    SwDrawAll();
}

static void SwSetBar(void)
{
    short max = SwRows() - SwVisible();
    SetControlMaximum(sw.bar, max > 0 ? max : 0);
    SetControlValue(sw.bar, sw.top);
}

static void SwChoose(short row)
{
    short old = sw.sel;
    if (row == old)
        return;
    sw.sel = row;
    SwDrawRow(old);
    SwDrawRow(row);
    if (row >= 0 && row < sw.top)
        SwScrollTo(row);
    else if (row >= sw.top + SwVisible())
        SwScrollTo(row - SwVisible() + 1);
    SwButtons();
}

static pascal void SwDrawItem(DialogPtr d, short item)
{
    (void)d;
    (void)item;
    SwDrawAll();
}

static pascal void SwBarAction(ControlHandle c, short part)
{
    short page = SwVisible() - 1;
    (void)c;
    switch (part) {
    case kControlUpButtonPart:   SwScrollTo(sw.top - 1); break;
    case kControlDownButtonPart: SwScrollTo(sw.top + 1); break;
    case kControlPageUpPart:     SwScrollTo(sw.top - page); break;
    case kControlPageDownPart:   SwScrollTo(sw.top + page); break;
    }
}

/* Drags book row `row` to another place in the series; true if it moved. */
static Boolean SwDrag(short row, Point start)
{
    Rect c, line;
    Point p;
    short to = row, was = -1, n = SwRows(), i;
    Boolean moved = false;
    LBook x, *m = lib.m + lib.b[sw.j].mFirst;

    SwRect(&c);
    while (StillDown()) {
        GetMouse(&p);
        if (!moved && (p.v - start.v) * (p.v - start.v) < 16)
            continue;
        moved = true;
        if (p.v < c.top && sw.top > 0)
            SwScrollTo(sw.top - 1);
        else if (p.v > c.bottom)
            SwScrollTo(sw.top + 1);
        /* the gap before row `to` (1..n) */
        to = sw.top + (p.v - c.top + kRowH2 / 2) / kRowH2;
        if (to < 1) to = 1;
        if (to > n) to = n;
        if (to != was) {
            if (was >= 0)
                InvertRect(&line);
            SetRect(&line, c.left, c.top + (to - sw.top) * kRowH2 - 2,
                    c.right, c.top + (to - sw.top) * kRowH2 + 1);
            if (line.top < c.top) OffsetRect(&line, 0, c.top - line.top);
            if (line.bottom > c.bottom) OffsetRect(&line, 0, c.bottom - line.bottom);
            InvertRect(&line);
            was = to;
        }
    }
    if (was >= 0)
        InvertRect(&line);
    if (!moved || to == row || to == row + 1)
        return false;
    x = m[row - 1];
    if (to > row) {
        for (i = row - 1; i < to - 2; i++)
            m[i] = m[i + 1];
        m[to - 2] = x;
        sw.sel = to - 1;
    } else {
        for (i = row - 1; i > to - 1; i--)
            m[i] = m[i - 1];
        m[to - 1] = x;
        sw.sel = to;
    }
    WriteSeries(sw.j);
    SwDrawAll();
    SwButtons();
    return true;
}

static pascal Boolean SwFilter(DialogPtr d, EventRecord *ev, short *item)
{
    static ControlActionUPP actionUPP;
    ModalFilterUPP std;
    ControlHandle c;
    Rect r;
    Point p;
    short part, row;

    if (!actionUPP)
        actionUPP = NewControlActionUPP(SwBarAction);
    if (ev->what == mouseDown && FrontWindow() == d) {
        p = ev->where;
        SetPort(d);
        GlobalToLocal(&p);
        SwRect(&r);
        if (PtInRect(p, &r)) {
            row = sw.top + (p.v - r.top) / kRowH2;
            if (row >= SwRows())
                row = -1;
            SwChoose(row);
            if (row >= 0 && row == sw.lastRow && ev->when - sw.lastWhen <= GetDblTime()) {
                sw.lastRow = -1;
                *item = sOpen;              /* a double-click opens it */
                return true;
            }
            sw.lastRow = row;
            sw.lastWhen = ev->when;
            if (row >= 1 && SwDrag(row, p))
                sw.lastRow = -1;
            *item = sList;
            return true;
        }
        part = FindControl(p, d, &c);
        if (c == sw.bar && part) {
            if (part == kControlIndicatorPart) {
                TrackControl(c, p, NULL);
                row = GetControlValue(c);
                sw.top = -1;
                SwScrollTo(row);
            } else
                TrackControl(c, p, actionUPP);
            *item = sList;
            return true;
        }
    }
    if (ev->what == keyDown && FrontWindow() == d) {
        unsigned char k = ev->message & charCodeMask;
        if (k == kUpArrowCharCode || k == kDownArrowCharCode) {
            row = sw.sel + (k == kUpArrowCharCode ? -1 : 1);
            if (sw.sel < 0)
                row = 0;
            if (row >= 0 && row < SwRows())
                SwChoose(row);
            *item = sList;
            return true;
        }
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

/* The series window for series j: open its omnibus or one of its books,
   put them in order, take one out. */
static void ShowSeries(short j)
{
    static UserItemUPP drawUPP;
    static ModalFilterUPP filterUPP;
    short item, type;
    Handle h;
    Rect r;
    FSSpec open, series = lib.b[j].spec;
    Boolean omnibus = false, any = false, changed = false;
    FInfo fi;

    if (!drawUPP) {
        drawUPP = NewUserItemUPP(SwDrawItem);
        filterUPP = NewModalFilterUPP(SwFilter);
    }
    sw.d = GetNewDialog(kSeriesDlg, NULL, (WindowPtr)-1);
    if (!sw.d)
        return;
    sw.j = j;
    sw.sel = 0;
    sw.top = 0;
    sw.lastRow = -1;
    SetPort(sw.d);
    SetWTitle(sw.d, lib.b[j].name);
    GetDialogItem(sw.d, sList, &type, &h, &r);
    SetDialogItem(sw.d, sList, type, (Handle)drawUPP, &r);
    r.left = r.right - 15;
    sw.bar = NewControl(sw.d, &r, "\p", true, 0, 0, 0, scrollBarProc, 0);
    SwSetBar();
    SwButtons();
    if (FSpGetFInfo(&lib.b[j].spec, &fi) != noErr)
        WriteSeries(j);                 /* a series made in the Finder: its file */
    SwRadio(SeriesFront(&lib.b[j].spec));
    if (OfScripts(j)) {                 /* no front matter for scripts */
        GetDialogItem(sw.d, sTitle, &type, &h, &r);
        SetDialogItemText(h, "\pDrag the scripts into order.");
        HideDialogItem(sw.d, sFrontLabel);
        HideDialogItem(sw.d, sOwn);
        HideDialogItem(sw.d, sOne);
        HideDialogItem(sw.d, sPages);
    }
    GetDialogItem(sw.d, sPages, &type, &h, &r);
    SetControlValue((ControlHandle)h, !SeriesSetting(&lib.b[j].spec, 3));
    SetDialogDefaultItem(sw.d, sOpen);
    SetDialogCancelItem(sw.d, sDone);
    ShowWindow(sw.d);
    InitCursor();
    for (;;) {
        ModalDialog(filterUPP, &item);
        if (item == sDone)
            break;
        if (item == sOpen && sw.sel >= 0) {
            if (sw.sel == 0)
                omnibus = true;
            else
                open = lib.m[lib.b[j].mFirst + sw.sel - 1].spec;
            any = true;
            break;
        }
        if (item == sPages) {               /* (its omnibus open: there too) */
            short open = OpenIndex(&lib.b[j]);
            GetDialogItem(sw.d, sPages, &type, &h, &r);
            SetControlValue((ControlHandle)h, !GetControlValue((ControlHandle)h));
            SetSeriesSetting(&lib.b[j].spec, 3, !GetControlValue((ControlHandle)h));
            if (open >= 0)
                BookPeek(open)->bookNoPages = !GetControlValue((ControlHandle)h);
            SetPort(sw.d);
            continue;
        }
        if (item == sOwn || item == sOne) {
            /* the next time the omnibus opens */
            if (OmniBusy(j)) {
                SetPort(sw.d);
                continue;
            }
            SetSeriesFront(&lib.b[j].spec, item == sOne);
            SetPort(sw.d);
            SwRadio(item == sOne);
            continue;
        }
        if (item == sProgress && sw.sel >= 0) {
            SwProgress(j);
            SetPort(sw.d);
            continue;
        }
        if (item == sTakeOut && sw.sel >= 1) {
            OSErr err;
            if (OmniBusy(j)) {
                SetPort(sw.d);
                continue;
            }
            err = TakeOut(j, lib.b[j].mFirst + sw.sel - 1);
            changed = true;
            if (err) {
                MoveFailed(err);
                SetPort(sw.d);
                continue;
            }
            if (lib.b[j].series == false || !EqualString(lib.b[j].spec.name, series.name, true, true) ||
                lib.b[j].mN == 0)
                break;                      /* the series has gone */
            SumSeries(j);
            if (sw.sel > lib.b[j].mN)
                sw.sel = lib.b[j].mN;
            SetPort(sw.d);
            SwSetBar();
            SwDrawAll();
            SwButtons();
        }
    }
    LeavePort(sw.d);
    DisposeDialog(sw.d);
    sw.d = NULL;
    if (lib.w)
        SetPort(lib.w);
    Scan();
    SelectSpec(&series);
    Redraw();
    (void)changed;
    if (any) {
        SetWatch();
        if (omnibus)
            OmnibusOpen(&series);
        else
            DocOpen(&open);
        InitCursor();
    }
}

/* Control-click: a book's menu, or a shelf's. */
static void Menu(short what, short k, short j, Point pt)
{
    MenuHandle m = NewMenu(251, "\p"), cm = NULL;
    long r;
    short item, i;
    if (!m)
        return;
    if (what == hitBook && lib.b[j].series) {
        AppendMenu(m, "\pOpen\xC9;Open Omnibus;(-;Rename Series\xC9;Unstack");
        PenMoveMenu(m, j);
    } else if (what == hitBook) {
        MenuHandle names = GetMenu(kInfoID);
        AppendMenu(m, "\pOpen;Get Info\xC9;Word Goal\xC9;Cover Colour;Cover Design\xC9;(-;Move to Trash\xC9");
        if (IsScript(&lib.b[j]))
            DisableItem(m, 5);
        PenMoveMenu(m, j);
        cm = NewMenu(kInfoID + 1, "\p");
        if (cm && names) {
            for (i = 1; i <= CountMenuItems(names); i++) {
                Str255 s;
                GetMenuItemText(names, i, s);
                AppendMenu(cm, "\px");
                SetMenuItemText(cm, i, s);
            }
            CheckItem(cm, lib.b[j].colour + 1, true);
            Swatches(cm, 1);
            InsertMenu(cm, -1);
            SetItemCmd(m, 4, hMenuCmd);
            SetItemMark(m, 4, kInfoID + 1);
        } else
            DisableItem(m, 4);
    } else
    {
        AppendMenu(m, "\pNew Book\xC9;New Script\xC9;Rename Shelf\xC9;Move Shelf Up;Move Shelf Down;(-;"
                      "Sort by Title;Sort by Last Changed;Sort by Words;(-;Remove Shelf");
        if (k == 0)
            DisableItem(m, 4);
        if (k == lib.ns - 1)
            DisableItem(m, 5);
        if (lib.s[k].n < 2)
            for (i = 7; i <= 9; i++)
                DisableItem(m, i);
    }
    InsertMenu(m, -1);
    LocalToGlobal(&pt);
    InitCursor();
    r = PopUpMenuSelect(m, pt.v, pt.h, 0);
    DeleteMenu(251);
    DisposeMenu(m);
    if (cm) {
        DeleteMenu(kInfoID + 1);
        DisposeMenu(cm);
    }
    if (!HiWord(r))
        return;
    item = LoWord(r);
    if (HiWord(r) == kInfoID + 1) {
        SetColour(j, item - 1);
        return;
    }
    if (what == hitBook && lib.b[j].series) {
        if (item == 1) ShowSeries(j);
        else if (item == 2) {
            FSSpec f = lib.b[j].spec;
            SetWatch();
            OmnibusOpen(&f);
            InitCursor();
        } else if (item == 4) RenameSeries(j);
        else if (item == 5) Unstack(j);
        else PenMoveChosen(j, item);
    } else if (what == hitBook) {
        if (item == 1) OpenBook(j);
        else if (item == 2) GetInfo(j);
        else if (item == 3) SetGoal(j);
        else if (item == 5) SetDesign(j);
        else if (item == 7) TrashBook(j);
        else PenMoveChosen(j, item);
    } else {
        if (item == 1) { lib.selShelf = k; LibraryNewBook(); }
        else if (item == 2) { lib.selShelf = k; LibraryNewScript(); }
        else if (item == 3) RenameShelf(k);
        else if (item == 4 || item == 5) MoveShelf(k, item == 4 ? -1 : 1);
        else if (item >= 7 && item <= 9) SortShelf(k, item - 6);
        else if (item == 11) DeleteShelf(k);
    }
}

/* The cover (or stack) a cover dragged to pt would go into, or -1: pt is
   well inside it. A series can't go into anything, and books and scripts
   don't stack together. */
static short DropInto(short j, Point pt, Rect *r)
{
    short k, t;
    if (lib.b[j].series || HitTest(pt, &k, &t) != hitBook || t == j ||
        OfScripts(j) != OfScripts(t))
        return -1;
    SlotRect(k, t - lib.s[k].first, r);
    if (pt.h < r->left + 14 || pt.h > r->right - 14)
        return -1;
    InsetRect(r, -4, -4);
    return t;
}

/* A cover (or a series) dragged: to another place, onto a cover, or up to
   the name at the top, where the other pen names unfold (the rack) to drop
   it on. */
static void Drag(short j, Point pt)
{
    Rect r, ghost, bar, oldBar, intoR;
    Point now, last = pt;
    Boolean moved = false, barOn = false;
    short k = -1, at = -1, into = -1, t, onto = -1;
    Rect c = ContentRect(), name, rackR, penR;
    Boolean rack = false, near;

    SlotRect(lib.b[j].shelf, j - lib.s[lib.b[j].shelf].first, &r);
    ghost = r;
    ClipRect(&c);
    PenMode(patXor);
    PenPat(&qd.gray);
    while (StillDown()) {
        GetMouse(&now);
        if (!moved) {
            if ((now.h - pt.h) * (now.h - pt.h) + (now.v - pt.v) * (now.v - pt.v) < 25)
                continue;
            moved = true;
            FrameRect(&ghost);
        }
        if (now.v < c.top + 8 || now.v > c.bottom - 8) {
            FrameRect(&ghost);
            PenPat(&qd.black);
            if (barOn)
                PaintRect(&oldBar);
            if (into >= 0) {
                PenSize(3, 3);
                FrameRect(&intoR);
                PenSize(1, 1);
            }
            barOn = false;
            into = -1;
            PenNormal();
            if (rack) {
                LibDrawIn(&rackR);
                rack = false;
                onto = -1;
            }
            ClipRect(&lib.w->portRect);     /* (the scroll bar moves too) */
            LibScrollTo(lib.scroll + (now.v < c.top + 8 ? -16 : 16));
            ClipRect(&c);
            PenMode(patXor);
            PenPat(&qd.gray);
            FrameRect(&ghost);
        }
        if (now.h == last.h && now.v == last.v && (barOn || into >= 0 || rack))
            continue;
        FrameRect(&ghost);
        OffsetRect(&ghost, now.h - last.h, now.v - last.v);
        last = now;
        PenPat(&qd.black);
        PenRect(&name);
        near = PtInRect(now, &name);
        if (rack && !near) {
            r = rackR;
            InsetRect(&r, -6, -6);
            near = PtInRect(now, &r);
        }
        if (near != rack && (rack || PenRack(&rackR))) {
            if (barOn)
                PaintRect(&oldBar);
            if (into >= 0) {
                PenSize(3, 3);
                FrameRect(&intoR);
            }
            barOn = false;
            into = onto = -1;
            PenNormal();
            rack = near;
            if (rack)
                DrawPenRack(&rackR);
            else
                LibDrawIn(&rackR);
            ClipRect(&c);
            PenMode(patXor);
        }
        if (rack) {
            t = PenRackAt(&rackR, now, &r);
            if (t != onto) {
                if (onto >= 0)
                    InvertRect(&penR);
                onto = t;
                penR = r;
                if (onto >= 0)
                    InvertRect(&penR);
            }
            PenPat(&qd.gray);
            FrameRect(&ghost);
            continue;
        }
        t = DropInto(j, now, &r);
        if (t != into) {                    /* onto a cover: it's outlined */
            PenSize(3, 3);
            if (into >= 0)
                FrameRect(&intoR);
            into = t;
            intoR = r;
            if (into >= 0)
                FrameRect(&intoR);
            PenSize(1, 1);
        }
        if (into >= 0) {
            if (barOn)
                PaintRect(&oldBar);
            barOn = false;
        } else if (DropAt(now, &k, &at, &bar)) {
            if (barOn && !EqualRect(&bar, &oldBar)) {
                PaintRect(&oldBar);
                barOn = false;
            }
            if (!barOn) {
                PaintRect(&bar);
                oldBar = bar;
                barOn = true;
            }
        }
        PenPat(&qd.gray);
        FrameRect(&ghost);
    }
    if (moved) {
        FrameRect(&ghost);
        PenPat(&qd.black);
        if (barOn)
            PaintRect(&oldBar);
        if (into >= 0) {
            PenSize(3, 3);
            FrameRect(&intoR);
        }
    }
    PenNormal();
    if (rack)
        LibDrawIn(&rackR);
    ClipRect(&lib.w->portRect);
    if (!moved)
        return;
    if (rack) {
        if (onto >= 0)
            PenMoveTo(j, onto);
        return;
    }
    if (into >= 0) {
        if (lib.b[into].series)
            AddToSeries(j, into);
        else
            MakeSeries(j, into);
        return;
    }
    if (k < 0)
        return;
    {
        short here = j - lib.s[lib.b[j].shelf].first;
        if (k == lib.b[j].shelf && (at == here || at == here + 1))
            return;
    }
    SetWatch();
    PlaceBook(j, k, at);
    InitCursor();
}

void LibraryClick(EventRecord *ev)
{
    static unsigned long lastWhen;
    static short lastHit = -1;
    Point pt = ev->where;
    ControlHandle ctl;
    short part, what, k = -1, j = -1;
    Boolean dbl;

    SetPort(lib.w);
    GlobalToLocal(&pt);
    part = FindControl(pt, lib.w, &ctl);
    if (part && ctl == lib.bar) {
        if (part == kControlIndicatorPart) {
            TrackControl(ctl, pt, NULL);
            LibScrollTo(GetControlValue(ctl));
        } else
            TrackControl(ctl, pt, scrollUPP);
        return;
    }
    what = HitTest(pt, &k, &j);
    dbl = what == hitBook && j == lastHit && ev->when - lastWhen <= GetDblTime();
    lastWhen = ev->when;
    lastHit = what == hitBook ? j : -1;
    if ((ev->modifiers & controlKey) && (what == hitBook || what == hitShelfName)) {
        if (what == hitBook)
            Select(j);
        Menu(what, k, j, pt);
        return;
    }
    switch (what) {
    case hitBook:
        if (dbl) {
            OpenBook(j);
            return;
        }
        Select(j);
        Drag(j, pt);
        break;
    case hitNewBook:
        lib.selShelf = k;
        LibraryNewBook();
        break;
    case hitShelfName:              /* the shelf New Book uses */
        Select(-1);
        lib.selShelf = k;
        Redraw();
        break;
    case hitNewShelf:
        LibraryNewShelf();
        break;
    case hitPen:
        Select(-1);
        PenMenu(pt);
        break;
    default:
        Select(-1);
    }
}

void LibraryKey(unsigned char c)
{
    SetPort(lib.w);
    if (lib.nb == 0)
        return;
    switch (c) {
    case 0x1C:                          /* left, up */
    case 0x1E:
        {
            short n = lib.sel < 0 ? 0 : lib.sel - (c == 0x1E ? lib.cols : 1);
            Select(n < 0 ? 0 : n);
        }
        break;
    case 0x1D:                          /* right, down */
    case 0x1F:
        {
            short n = lib.sel < 0 ? 0 : lib.sel + (c == 0x1F ? lib.cols : 1);
            Select(n >= lib.nb ? lib.nb - 1 : n);
        }
        break;
    case CR:
    case 3:
        OpenBook(lib.sel);
        break;
    default:
        SysBeep(5);
    }
}

/* ---------------------------------------------------------------- Add to Library */

/* Copies one file, both forks and its Finder information, into dir. */
static OSErr CopyFork(short from, short to)
{
    static char buf[4096];
    long n;
    OSErr err = noErr, rd;
    do {
        n = sizeof(buf);
        rd = FSRead(from, &n, buf);
        if (n > 0)
            err = FSWrite(to, &n, buf);
    } while (!err && rd == noErr);
    return err ? err : (rd == eofErr ? noErr : rd);
}

/* Copies file f into dir as name. */
OSErr CopyFile(FSSpec *f, short vRef, long dir, ConstStr255Param name)
{
    FSSpec t;
    FInfo fi;
    short a, b;
    OSErr err = FSpGetFInfo(f, &fi);
    if (err)
        return err;
    FSMakeFSSpec(vRef, dir, name, &t);
    err = FSpCreate(&t, fi.fdCreator, fi.fdType, smSystemScript);
    if (err)
        return err;
    if ((err = FSpOpenDF(f, fsRdPerm, &a)) == noErr) {
        if ((err = FSpOpenDF(&t, fsRdWrPerm, &b)) == noErr) {
            err = CopyFork(a, b);
            FSClose(b);
        }
        FSClose(a);
    }
    if (!err) {
        err = FSpOpenRF(f, fsRdPerm, &a);
        if (err == fnfErr || err == eofErr)
            err = noErr;                /* it has none */
        else if (!err) {
            if ((err = FSpOpenRF(&t, fsRdWrPerm, &b)) == noErr) {
                err = CopyFork(a, b);
                FSClose(b);
            }
            FSClose(a);
        }
    }
    if (!err) {
        fi.fdFlags &= ~kHasBeenInited;
        FSpSetFInfo(&t, &fi);
    } else
        FSpDelete(&t);
    return err;
}

/* Copies folder f, and what's in it, into dir. If it can't copy all of
   it, the part it did is deleted. */
static OSErr CopyFolder(FSSpec *f, short vRef, long dir)
{
    CInfoPBRec pb;
    Str63 name;
    long src, made;
    short i;
    OSErr err;

    memset(&pb, 0, sizeof(pb));
    pb.dirInfo.ioNamePtr = f->name;
    pb.dirInfo.ioVRefNum = f->vRefNum;
    pb.dirInfo.ioDrDirID = f->parID;
    if ((err = PBGetCatInfoSync(&pb)) != noErr)
        return err;
    src = pb.dirInfo.ioDrDirID;
    if ((err = DirCreate(vRef, dir, f->name, &made)) != noErr)
        return err;
    for (i = 1; !err; i++) {
        FSSpec x;
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = f->vRefNum;
        pb.hFileInfo.ioDirID = src;
        pb.hFileInfo.ioFDirIndex = i;
        if ((err = PBGetCatInfoSync(&pb)) != noErr) {
            if (err == fnfErr)
                err = noErr;            /* that's all of them */
            break;
        }
        FSMakeFSSpec(f->vRefNum, src, name, &x);
        err = (pb.hFileInfo.ioFlAttrib & ioDirMask) ? CopyFolder(&x, vRef, made)
                                                    : CopyFile(&x, vRef, made, x.name);
    }
    if (err)
        DeleteItem(vRef, dir, f->name);
    return err;
}

/* File > Add to Library...: a book from elsewhere moves onto the shelf
   last chosen; one on another disk is copied, the original left. */
/* The files that go with the single-file book, to shelf k, where it is now
   called name: copied (all or none), or moved. */
static OSErr AddCompanions(FSSpec *book, ConstStr255Param name, short k, Boolean copy)
{
    FSSpec f, to;
    Str63 nm, made[kNTails];
    short i, n = 0;
    OSErr err, worst = noErr;

    for (i = 0; i < kNTails; i++) {
        if (Companion(book, tails[i], &f) != noErr)
            continue;
        CompanionName(name, tails[i], false, nm);
        if (copy) {
            err = CopyFile(&f, lib.vRef, lib.s[k].dirID, nm);
            if (err) {
                while (n > 0)
                    DeleteItem(lib.vRef, lib.s[k].dirID, made[--n]);
                return err;
            }
            memcpy(made[n++], nm, 64);
            continue;
        }
        err = noErr;
        if (!EqualString(f.name, nm, true, true)) {
            err = FSpRename(&f, nm);
            memcpy(f.name, nm, nm[0] + 1);
        }
        if (!err && f.parID != lib.s[k].dirID) {
            FSMakeFSSpec(lib.vRef, lib.s[k].dirID, "\p", &to);
            err = FSpCatMove(&f, &to);
        }
        if (err)
            worst = err;
    }
    return worst;
}

void LibraryAdd(void)
{
    FSSpec book, item, to;
    Str63 as;               /* its name on the shelf */
    short k, open;
    OSErr err;
    Boolean folder, named, there;
    CInfoPBRec pb;

    if (!FindLibrary())
        return;
    if (!ChooseBook(&book))
        return;
    if (IsFdxName(book.name)) {         /* a Final Draft script: made into one of Nova's */
        LibraryImportFdx(&book);
        return;
    }
    if (ResolveBook(&book) < 0) {
        ErrorAlert("That folder isn't a Nova book: there is no book file in it.", 0);
        return;
    }
    folder = IsBookFile(&book);
    if (!lib.w)
        LibraryShow();
    if (!lib.w || lib.ns == 0)
        return;
    k = lib.selShelf < lib.ns ? lib.selShelf : 0;
    if (folder) {
        /* the folder the book file is in */
        Str63 name;
        memset(&pb, 0, sizeof(pb));
        name[0] = 0;
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = book.vRefNum;
        pb.dirInfo.ioFDirIndex = -1;
        pb.dirInfo.ioDrDirID = book.parID;
        err = PBGetCatInfoSync(&pb);
        if (!err)
            err = FSMakeFSSpec(book.vRefNum, pb.dirInfo.ioDrParID, name, &item);
        if (err) {
            ErrorAlert("Nova couldn't find the book's folder.", err);
            return;
        }
        if (pb.dirInfo.ioDrParID == lib.s[k].dirID)
            return;                     /* there already */
    } else
        item = book;
    /* the shelf shows single files by their ".md" (ReadShelf) */
    memcpy(as, item.name, item.name[0] + 1);
    if (!folder && !BookExt(as))
        MakeName(as, item.name, 28, ".md");
    named = EqualString(as, item.name, true, true);
    there = !folder && item.vRefNum == lib.vRef && item.parID == lib.s[k].dirID;
    if (there && named)
        return;
    err = FSMakeFSSpec(lib.vRef, lib.s[k].dirID, "\p", &to);
    if (!err && item.vRefNum != lib.vRef) {
        /* from another disk: a copy, the book left where it was */
        FSSpec same;
        if (FSMakeFSSpec(lib.vRef, lib.s[k].dirID, as, &same) == noErr)
            err = dupFNErr;
        else {
            SetWatch();
            err = folder ? CopyFolder(&item, lib.vRef, lib.s[k].dirID)
                         : CopyFile(&item, lib.vRef, lib.s[k].dirID, as);
            if (!err && !folder && (err = AddCompanions(&book, as, k, true)) != noErr)
                DeleteItem(lib.vRef, lib.s[k].dirID, as);   /* all of it or none */
            InitCursor();
        }
        if (err) {
            ErrorAlert(err == dupFNErr ? "There's already a book of that name on that shelf, "
                                         "or files that went with one."
                                       : "Nova couldn't copy the book into the library.",
                       err == dupFNErr ? 0 : err);
            return;
        }
        Scan();
        WriteOrder();
        SelectWindow(lib.w);
        Redraw();
        return;
    }
    if (!err && !named) {
        FSSpec same;
        if (FSMakeFSSpec(lib.vRef, lib.s[k].dirID, as, &same) == noErr)
            err = dupFNErr;
        else if ((err = FSpRename(&item, as)) == noErr)
            memcpy(item.name, as, as[0] + 1);
    }
    if (!err && !there) {
        err = FSpCatMove(&item, &to);
        if (err && !named)
            FSpRename(&item, book.name);
    }
    if (err) {
        ErrorAlert(err == dupFNErr ? "There's already a book of that name on that shelf."
                                   : "Nova couldn't move the book into the library.",
                   err == dupFNErr ? 0 : err);
        return;
    }
    if (!folder) {
        err = AddCompanions(&book, as, k, false);
        {                               /* its backups too */
            FSSpec bak, now = book;
            Boolean hasBak = LastSave(&book, &bak);
            if (!named) {
                Str63 nb;
                CutName(nb, as, 24, " backup");
                if (hasBak && FSpRename(&bak, nb) == noErr)
                    memcpy(bak.name, nb, nb[0] + 1);
                BackupsRename(&book, as);
                memcpy(now.name, as, as[0] + 1);
            }
            if (!there) {
                if (hasBak)
                    FSpCatMove(&bak, &to);
                BackupsFollow(&now, lib.s[k].dirID, false);
            }
        }
        for (open = 0; open < BookCount(); open++) {
            Globals *x = BookPeek(open);
            if (x->hasFile && x->spec.vRefNum == book.vRefNum && x->spec.parID == book.parID &&
                EqualString(x->spec.name, book.name, true, true)) {
                x->spec.parID = lib.s[k].dirID;
                memcpy(x->spec.name, as, as[0] + 1);
                if (!named)
                    SetWTitle(x->win, as);
            }
        }
        if (err)
            ErrorAlert("The book is in the library, but a file that goes with it (its darlings, "
                       "loose cards or learned words) couldn't be moved from its old place.", err);
    }
    Scan();
    WriteOrder();
    SelectWindow(lib.w);
    Redraw();
}

/* ---------------------------------------------------------------- counting */

/* Words in a book's file, by the same rule as the open book's */
static long CountFile(short vRef, long dir, ConstStr255Param name)
{
    FSSpec f;
    short ref;
    long n = 0, w = 0;
    unsigned char *t;
    if (FSMakeFSSpec(vRef, dir, name, &f) != noErr || FSpOpenDF(&f, fsRdPerm, &ref) != noErr)
        return 0;
    GetEOF(ref, &n);
    t = (unsigned char *)malloc(n + 1);
    if (t) {
        FSRead(ref, &n, t);
        t = FileLetters(t, &n);         /* curly quotes and dashes as Nova sees them */
    }
    if (t) {
        w = CountLetters(t, n, IsScriptName(name));
        free(t);
    }
    FSClose(ref);
    return w;
}

/* Book b has just been counted: kept in its file, or it would be counted
   again each time. (On a locked disk, until Nova quits.) */
static void Counted(LBook *b)
{
    short rf;
    long v[kCountN] = { 0, 0, 0, 0, 0 };
    Handle h;
    FInfo fi, now;

    b->recount = false;
    if (FSpGetFInfo(&b->spec, &fi) != noErr)
        return;
    FSpCreateResFile(&b->spec, fi.fdCreator, fi.fdType, smSystemScript);
    if (FSpGetFInfo(&b->spec, &now) == noErr &&
        (now.fdType != fi.fdType || now.fdCreator != fi.fdCreator))
        FSpSetFInfo(&b->spec, &fi);     /* (making the fork may reset it) */
    rf = FSpOpenResFile(&b->spec, fsRdWrPerm);
    if (rf == -1)
        return;
    h = Get1Resource(kCountType, 128);
    if (h) {                            /* the rest stays as it is */
        long n = GetHandleSize(h);
        memcpy(v, *h, n < (long)sizeof(v) ? n : (long)sizeof(v));
        RemoveResource(h);
        DisposeHandle(h);
    }
    v[0] = b->words;
    if (PtrToHand(v, &h, sizeof(v)) == noErr) {
        AddResource(h, kCountType, 128, "\p");
        WriteResource(h);
    }
    MarkPut(&b->mark);
    CloseResFile(rf);
    UseResFile(g.appResFile);
}

/* One step of counting book b: a chapter file, or a single file. True
   when it has its count. */
static Boolean CountStep(LBook *b)
{
    CInfoPBRec pb;
    Str63 name;
    long num;
    if (!b->folder || ScriptDir(b)) {
        b->words = CountFile(b->spec.vRefNum, b->spec.parID, b->spec.name);
        Counted(b);
        return true;
    }
    memset(&pb, 0, sizeof(pb));
    pb.hFileInfo.ioNamePtr = name;
    pb.hFileInfo.ioVRefNum = b->spec.vRefNum;
    pb.hFileInfo.ioDirID = b->folder;
    pb.hFileInfo.ioFDirIndex = ++b->countAt;
    if (PBGetCatInfoSync(&pb) != noErr) {
        b->words = b->countSoFar;       /* done */
        Counted(b);
        return true;
    }
    if (!(pb.hFileInfo.ioFlAttrib & ioDirMask) &&
        IsChapterFile(b->spec.vRefNum, b->folder, name, &num))
        b->countSoFar += CountFile(b->spec.vRefNum, b->folder, name);
    return false;
}

static void DrawOne(short j)
{
    GrafPtr save;
    Rect c;
    GetPort(&save);
    SetPort(lib.w);
    c = ContentRect();
    ClipRect(&c);
    DrawCover(j);
    ClipRect(&lib.w->portRect);
    SetPort(save);
}

/* One step of counting a book whose words aren't known, or whose files
   have changed since they were: one chapter file. */
void LibraryIdle(void)
{
    short j;
    if (!lib.w || sw.d)
        return;
    for (j = 0; j < lib.nb; j++) {
        LBook *b = &lib.b[j];
        if (!b->recount || b->series)
            continue;
        if (CountStep(b))
            DrawOne(j);
        return;
    }
    for (j = 0; j < lib.nm; j++) {
        LBook *b = &lib.m[j];
        if (!b->recount)
            continue;
        if (CountStep(b) && b->owner >= 0 && b->owner < lib.nb) {
            SumSeries(b->owner);
            DrawOne(b->owner);
        }
        return;
    }
}

Boolean LibraryBusy(void)
{
    short j;
    if (!lib.w)
        return false;
    for (j = 0; j < lib.nb; j++)
        if (lib.b[j].recount && !lib.b[j].series)
            return true;
    for (j = 0; j < lib.nm; j++)
        if (lib.m[j].recount)
            return true;
    return false;
}

/* ---------------------------------------------------------------- pen names

   "Nova Pen Names", hidden in the library: a name on a line, and after it,
   each on a line after a tab, the shelves that are that name's. The first
   name has every shelf no other name lists. "* " before a name: the one
   written as now. No file: one name, the byline Print Manuscript last
   used (or the writer's), shelves and all. A pen name never moves a file:
   it only says which shelves the window shows, and the byline a book on
   them goes out under (Byline, manuscript.c) unless it has its own. */

static void PCopy(unsigned char *dst, const unsigned char *src, short max)
{
    short n = src[0] > max ? max : src[0];
    memcpy(dst + 1, src + 1, n);
    dst[0] = (unsigned char)n;
}

static struct {
    Boolean file;               /* there is one */
    short   n, cur;
    Str63   name[kMaxPens];
    short   ns;                 /* the shelves listed */
    Str63  *shelf;
    short  *owner;
} pen;

static void PenDefault(unsigned char *out)
{
    PCopy(out, g.ms.byline[0] ? g.ms.byline : g.ms.name, 63);
}

static short PenCur(void)
{
    return pen.cur;
}

/* The name that owns shelf: 0 (the first) unless another lists it. */
static short PenOf(ConstStr255Param shelf)
{
    short i;
    for (i = 0; i < pen.ns; i++)
        if (EqualString(pen.shelf[i], shelf, false, true))
            return pen.owner[i];
    return 0;
}

static void PenAddShelf(ConstStr255Param shelf, short owner)
{
    Str63 *s = (Str63 *)realloc(pen.shelf, (pen.ns + 1) * sizeof(Str63));
    short *o;
    if (!s)
        return;
    pen.shelf = s;
    o = (short *)realloc(pen.owner, (pen.ns + 1) * sizeof(short));
    if (!o)
        return;
    pen.owner = o;
    PCopy(pen.shelf[pen.ns], shelf, 63);
    pen.owner[pen.ns++] = owner;
}

static void PenDropShelf(short i)
{
    pen.ns--;
    memmove(pen.shelf + i, pen.shelf + i + 1, (pen.ns - i) * sizeof(Str63));
    memmove(pen.owner + i, pen.owner + i + 1, (pen.ns - i) * sizeof(short));
}

static void ReadPens(void)
{
    FSSpec f;
    short ref;
    long n = 0, i = 0;
    unsigned char *t;

    pen.file = false;
    pen.n = 1;
    pen.cur = 0;
    pen.ns = 0;
    PenDefault(pen.name[0]);
    if (FSMakeFSSpec(lib.vRef, lib.dir, kPenFile, &f) != noErr ||
        FSpOpenDF(&f, fsRdPerm, &ref) != noErr)
        return;
    GetEOF(ref, &n);
    t = (unsigned char *)malloc(n + 1);
    if (t) {
        FSRead(ref, &n, t);
        t = FileLetters(t, &n);
    }
    FSClose(ref);
    if (!t)
        return;
    pen.n = 0;
    while (i < n) {
        long e = i, len;
        Str63 s;
        Boolean tab = t[i] == '\t', star = false;
        while (e < n && t[e] != CR)
            e++;
        if (tab)
            i++;
        else if (e - i >= 2 && t[i] == '*' && t[i + 1] == ' ')
            i += 2, star = true;
        len = e - i > 63 ? 63 : e - i < 0 ? 0 : e - i;
        s[0] = (unsigned char)len;
        memcpy(s + 1, t + i, len);
        if (tab) {
            if (pen.n > 1 && len > 0)
                PenAddShelf(s, pen.n - 1);
        } else if (pen.n < kMaxPens) {   /* (a name may be empty: no byline) */
            if (star)
                pen.cur = pen.n;
            PCopy(pen.name[pen.n++], s, 63);
        }
        i = e + 1;
    }
    free(t);
    if (pen.n == 0) {
        pen.n = 1;
        PenDefault(pen.name[0]);
    } else
        pen.file = true;
}

static void WritePens(void)
{
    FSSpec f;
    FInfo fi;
    short i, k;
    long size = 1, n = 0;
    unsigned char *t;

    for (i = 0; i < pen.n; i++)
        size += pen.name[i][0] + 3;
    for (k = 0; k < pen.ns; k++)
        size += pen.shelf[k][0] + 2;
    if (FSMakeFSSpec(lib.vRef, lib.dir, kPenFile, &f) == noErr && pen.n == 1) {
        Str255 d;                   /* back to one name, the usual one: no file */
        PenDefault(d);
        if (EqualString(d, pen.name[0], true, true)) {
            FSpDelete(&f);
            pen.file = false;
            return;
        }
    }
    t = (unsigned char *)malloc(size);
    if (!t)
        return;
    for (i = 0; i < pen.n; i++) {
        if (i == pen.cur)
            t[n++] = '*', t[n++] = ' ';
        memcpy(t + n, pen.name[i] + 1, pen.name[i][0]);
        n += pen.name[i][0];
        t[n++] = CR;
        for (k = 0; i > 0 && k < pen.ns; k++)
            if (pen.owner[k] == i) {
                t[n++] = '\t';
                memcpy(t + n, pen.shelf[k] + 1, pen.shelf[k][0]);
                n += pen.shelf[k][0];
                t[n++] = CR;
            }
    }
    if (FSMakeFSSpec(lib.vRef, lib.dir, kPenFile, &f) == fnfErr)
        FSpCreate(&f, kCreator, 'TEXT', smSystemScript);
    if (StoreFile(&f, t, n) == noErr && FSpGetFInfo(&f, &fi) == noErr) {
        fi.fdFlags |= kIsInvisible;
        FSpSetFInfo(&f, &fi);
    }
    free(t);
    pen.file = true;
}

/* A shelf renamed (now NULL: removed): the pen names follow. */
static void PenShelfRenamed(ConstStr255Param was, ConstStr255Param now)
{
    short i;
    for (i = 0; i < pen.ns; i++)
        if (EqualString(pen.shelf[i], was, false, true)) {
            if (now)
                PCopy(pen.shelf[i], now, 63);
            else
                PenDropShelf(i);
            WritePens();
            return;
        }
}

/* A new shelf is the name's written as now. */
static void PenShelfMade(ConstStr255Param name)
{
    if (pen.cur > 0) {
        PenAddShelf(name, pen.cur);
        WritePens();
    }
}

/* The name written as now, if there are pen names. */
Boolean CurrentPenName(Str255 out)
{
    if (!lib.found)
        return false;
    ReadPens();
    if (!pen.file || pen.name[pen.cur][0] == 0)
        return false;
    PCopy(out, pen.name[pen.cur], 63);
    return true;
}

/* The pen name of the book at f: of the shelf it is on, however deep (in
   a series, in its own folder); -1 if it isn't in the library. */
static short BookPen(const FSSpec *f)
{
    short v;
    long d, dir = f->parID;
    short depth;
    if (!LibraryFolder(&v, &d) || f->vRefNum != v)
        return -1;
    for (depth = 0; depth < 6 && dir != fsRtParID && dir != fsRtDirID; depth++) {
        CInfoPBRec pb;
        Str63 name;
        memset(&pb, 0, sizeof(pb));
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = v;
        pb.dirInfo.ioDrDirID = dir;
        pb.dirInfo.ioFDirIndex = -1;
        if (PBGetCatInfoSync(&pb) != noErr)
            return -1;
        if (pb.dirInfo.ioDrParID == d) {
            ReadPens();
            return PenOf(name);
        }
        dir = pb.dirInfo.ioDrParID;
    }
    return -1;
}

/* ...the name itself: false if there is none, or there are no pen names. */
Boolean BookPenName(const FSSpec *f, Str255 out)
{
    short i = BookPen(f);
    if (i < 0 || !pen.file || pen.name[i][0] == 0)
        return false;
    PCopy(out, pen.name[i], 63);
    return true;
}

/* Name i as the window gives it. */
static void PenShown(short i, Str255 out)
{
    PCopy(out, pen.name[i], 63);
    if (out[0] == 0)
        PStrFromC(out, "Anonymous");
}

/* ---- the shared pages (pages.c): "Shared Pages.md" in the library */

/* the whole file as Nova sees it: NULL and *n 0 if there is none */
static OSErr PagesFile(unsigned char **t, long *n)
{
    FSSpec f;
    short ref;
    OSErr err = FSMakeFSSpec(lib.vRef, lib.dir, kPagesFile, &f);
    *t = NULL;
    *n = 0;
    if (!err)
        err = FSpOpenDF(&f, fsRdPerm, &ref);
    if (err == fnfErr)
        return noErr;
    if (err)
        return err;
    err = GetEOF(ref, n);
    *t = (unsigned char *)malloc(*n + 1);
    if (!*t)
        err = memFullErr;
    if (!err)
        err = FSRead(ref, n, *t);
    FSClose(ref);
    if (!err) {
        *t = FileLetters(*t, n);
        return *t ? noErr : memFullErr;
    }
    free(*t);
    *t = NULL;
    *n = 0;
    return err;
}

/* t into the file (n 0: nothing left, the file goes) and freed */
static OSErr PagesFileWrite(unsigned char *t, long n)
{
    FSSpec f;
    OSErr err = FSMakeFSSpec(lib.vRef, lib.dir, kPagesFile, &f);
    if (n < 0)
        return memFullErr;
    if (n == 0)
        err = err == noErr ? FSpDelete(&f) : err == fnfErr ? noErr : err;
    else {
        if (err == fnfErr)
            err = FSpCreate(&f, kCreator, 'TEXT', smSystemScript);
        if (!err)
            err = StoreFile(&f, t, n);
        free(t);
    }
    return err;
}

/* The pages of the name written as now, for the window (notes.c). */
OSErr PagesLoad(SharedPage *pg, long *npg)
{
    unsigned char *t;
    long n;
    Str255 nm;
    OSErr err = PagesFile(&t, &n);
    *npg = 0;
    if (err)
        return err;
    PenShown(pen.cur, nm);
    *npg = PagesRead(t, n, nm, !pen.file, pg);
    free(t);
    if (*npg < 0) {
        *npg = 0;
        return memFullErr;
    }
    return noErr;
}

OSErr PagesStore(const SharedPage *pg, long npg)
{
    unsigned char *t, *o;
    long n;
    Str255 nm;
    OSErr err = PagesFile(&t, &n);
    if (err)
        return err;
    PenShown(pen.cur, nm);
    n = PagesWrite(t, n, nm, !pen.file, pg, npg, &o);
    free(t);
    return PagesFileWrite(o, n);
}

/* A pen name changed (now), or removed (NULL): its pages follow, or wait
   at the file's end for the name to come back. */
static void PagesPen(ConstStr255Param was, ConstStr255Param now, Boolean first)
{
    unsigned char *t, *o;
    long n;
    if (PagesFile(&t, &n) != noErr || !t)
        return;
    n = now ? PagesRename(t, n, was, first, now, &o) : PagesLast(t, n, was, &o);
    free(t);
    if (n > 0 && PagesFileWrite(o, n) != noErr)
        ErrorAlert("Nova couldn't change the name in the Shared Pages file.", 0);
}

/* The book in g about to be printed or exported: its pen name's pages go
   into its text, before it and after it, until PagesOut. Nothing may be
   drawn, saved or edited in between. 0: none for this book; 1: in; -1: no
   memory (or the file can't be read), the text as it was. */
static struct {
    long    front, back, len;       /* put in before, after; the book's own */
    Boolean chgAny;                 /* what is to be saved, as it was */
    long    chgLo, chgHi;
} in;

int PagesIn(ConstStr255Param title, ConstStr255Param by)
{
    SharedPage *pg;
    unsigned char *t, *front, *back;
    long n, npg, nf, nb, i, len = BufLen();
    short who, prefix;
    int k, got = -1;
    unsigned long secs;
    DateTimeRec d;
    Str255 nm;

    memset(&in, 0, sizeof(in));
    if (g.script || !g.hasFile || g.bookNoPages || len == 0 || (who = BookPen(&g.spec)) < 0)
        return 0;
    if (PagesFile(&t, &n) != noErr)
        return -1;
    if (!t)
        return 0;
    pg = (SharedPage *)malloc(kPagesMax * sizeof(SharedPage));
    if (!pg) {
        free(t);
        return -1;
    }
    PenShown(who, nm);
    npg = PagesRead(t, n, nm, !pen.file, pg);
    free(t);
    if (npg >= 0) {
        for (i = 0; i < len && BufAt(i) == CR; i++)
            ;
        k = ParaKind(i, ParaEnd(i), &prefix);
        GetDateTime(&secs);
        SecondsToDate(secs, &d);
        got = PagesMake(pg, npg, title, by, d.year, len, k == PK_H1 || k == PK_BOOK,
                        &front, &nf, &back, &nb, &gPages);
        PagesFree(pg, npg);
    }
    free(pg);
    if (got <= 0)
        return got;
    in.len = len;
    in.chgAny = g.chgAny;
    in.chgLo = g.chgLo;
    in.chgHi = g.chgHi;
    if (BufReserve(nf + nb)) {          /* (so neither can fail) */
        if (nb > 0 && BufReplace(len, 0, back, nb))
            in.back = nb;
        if (nf > 0 && BufReplace(0, 0, front, nf))
            in.front = nf;
    } else {
        got = -1;
        gPages.on = 0;
    }
    free(front);
    free(back);
    return got;
}

/* The book's text as it was. */
void PagesOut(void)
{
    if (in.front > 0)
        BufReplace(0, in.front, NULL, 0);
    if (in.back > 0)
        BufReplace(in.len, in.back, NULL, 0);
    if (in.front > 0 || in.back > 0) {
        g.chgAny = in.chgAny;
        g.chgLo = in.chgLo;
        g.chgHi = in.chgHi;
    }
    in.front = in.back = 0;
    gPages.on = 0;
}

static void PenRect(Rect *r)
{
    long top = kMargin - 4 - lib.scroll;
    if (top < -20000) top = -20000;
    SetRect(r, kMargin, (short)top, kMargin + 260, (short)top + 20);
}

static void DrawPen(void)
{
    Rect r;
    PolyHandle tri;
    short x;
    Str255 nm;
    PenRect(&r);
    TextFont(0);
    TextSize(12);
    MoveTo(r.left, r.top + 15);
    DrawString("\pWriting as ");
    PenShown(pen.cur, nm);
    TextFace(bold);
    DrawString(nm);
    TextFace(0);
    {
        Point p;
        GetPen(&p);
        x = p.h + 6;
    }
    tri = OpenPoly();               /* a small arrow: it's a menu */
    MoveTo(x, r.top + 8);
    LineTo(x + 8, r.top + 8);
    LineTo(x + 4, r.top + 12);
    LineTo(x, r.top + 8);
    ClosePoly();
    PaintPoly(tri);
    KillPoly(tri);
}

/* The first shelf of name i, in the order file's order: its folder
   number, or 0 (none). */
static long PenFirstShelf(short i)
{
    CInfoPBRec pb;
    Str63 name;
    long bestAt = 0x7FFFFFFF, bestDir = 0;
    short k;
    for (k = 1; ; k++) {
        memset(&pb, 0, sizeof(pb));
        pb.dirInfo.ioNamePtr = name;
        pb.dirInfo.ioVRefNum = lib.vRef;
        pb.dirInfo.ioDrDirID = lib.dir;
        pb.dirInfo.ioFDirIndex = k;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        if ((pb.dirInfo.ioFlAttrib & ioDirMask) && PenOf(name) == i) {
            long at = OrderOf(name, NULL);
            if (at < bestAt) {
                bestAt = at;
                bestDir = pb.dirInfo.ioDrDirID;
            }
        }
    }
    return bestDir;
}

/* A shelf for name i, named after it: its folder number, or 0. */
static long PenNewShelf(short i)
{
    Str255 name;
    long dir = 0;
    short tries;
    OSErr err = dupFNErr;
    for (tries = 1; tries < 10 && err == dupFNErr; tries++) {
        PCopy(name, pen.name[i], 63);
        if (!CleanName(name, tries > 1 ? 29 : 31))
            PStrFromC(name, "Works in Progress");
        if (tries > 1) {
            name[++name[0]] = ' ';
            name[++name[0]] = '0' + tries;
        }
        err = DirCreate(lib.vRef, lib.dir, name, &dir);
    }
    if (err) {
        ErrorAlert("Nova couldn't make a shelf for the name.", err);
        return 0;
    }
    if (i > 0)
        PenAddShelf(name, i);
    return dir;
}

static void PenSwitch(short i)
{
    pen.cur = i;
    if (!PenFirstShelf(i))
        PenNewShelf(i);
    WritePens();
    lib.sel = -1;
    lib.selShelf = 0;
    lib.scroll = 0;
    Scan();
    WriteOrder();
    UpdateBar();
    Redraw();
}

static void PenRemove(void)
{
    short gone = pen.cur, to = gone == 0 ? 1 : 0, k;
    Str255 a, b;
    PenShown(gone, a);
    PenShown(to, b);
    ParamText(a, b, "\p", "\p");
    if (CautionAlert(183, NULL) != 1)
        return;
    if (gone == 0) {
        /* the next is the first now: its shelves needn't be listed */
        for (k = pen.ns - 1; k >= 0; k--)
            if (pen.owner[k] == 1)
                PenDropShelf(k);
    } else {
        for (k = pen.ns - 1; k >= 0; k--)
            if (pen.owner[k] == gone)
                PenDropShelf(k);
    }
    for (k = 0; k < pen.ns; k++)
        if (pen.owner[k] > gone)
            pen.owner[k]--;
    PagesPen(a, NULL, false);
    memmove(pen.name + gone, pen.name + gone + 1, (pen.n - gone - 1) * sizeof(Str63));
    pen.n--;
    PenSwitch(gone == 0 ? 0 : to);
}

static void PenMenu(Point pt)
{
    MenuHandle m = NewMenu(251, "\p");
    short i, item, others = 0, rename;
    long r;
    Str255 s, nm;
    if (!m)
        return;
    for (i = 0; i < pen.n; i++)
        if (i != pen.cur) {
            PStrFromC(s, "Write as ");
            AppendMenu(m, "\px");
            PenShown(i, nm);
            memcpy(s + 1 + s[0], nm + 1, nm[0]);
            s[0] += nm[0];
            SetMenuItemText(m, ++others, s);
        }
    if (others)
        AppendMenu(m, "\p(-");
    rename = CountMenuItems(m) + 1;
    AppendMenu(m, "\pRename\xC9;Add a Pen Name\xC9;Remove\xC9;(-;Shared Pages\xC9");
    PenShown(pen.cur, nm);
    PStrFromC(s, "Rename \xD2");
    memcpy(s + 1 + s[0], nm + 1, nm[0]);
    s[0] += nm[0];
    s[++s[0]] = 0xD3;
    s[++s[0]] = 0xC9;
    SetMenuItemText(m, rename, s);
    PStrFromC(s, "Remove \xD2");
    memcpy(s + 1 + s[0], nm + 1, nm[0]);
    s[0] += nm[0];
    s[++s[0]] = 0xD3;
    s[++s[0]] = 0xC9;
    SetMenuItemText(m, rename + 2, s);
    if (pen.n < 2)
        DisableItem(m, rename + 2);
    if (pen.n >= kMaxPens)
        DisableItem(m, rename + 1);
    InsertMenu(m, -1);
    LocalToGlobal(&pt);
    InitCursor();
    r = PopUpMenuSelect(m, pt.v, pt.h, 0);
    DeleteMenu(251);
    DisposeMenu(m);
    if (!HiWord(r))
        return;
    item = LoWord(r);
    if (item <= others) {
        for (i = 0; i < pen.n; i++)
            if (i != pen.cur && --item == 0)
                break;
        PenSwitch(i);
    } else if (item == rename) {
        PCopy(s, pen.name[pen.cur], 63);
        if (Ask("\pThe name, as your title pages give it:", s) != 1 || s[0] == 0)
            return;
        PagesPen(nm, s, !pen.file);
        PCopy(pen.name[pen.cur], s, 63);
        WritePens();
        Redraw();
    } else if (item == rename + 1) {
        s[0] = 0;
        if (Ask("\pA new pen name, with shelves of its own:", s) != 1 || s[0] == 0)
            return;
        if (!pen.file) {            /* the name used till now stays the first */
            PenDefault(pen.name[0]);
            PenShown(0, nm);
            PagesPen(nm, nm, true);     /* (its pages' too) */
        }
        PCopy(pen.name[pen.n++], s, 63);
        PenSwitch(pen.n - 1);
    } else if (item == rename + 2) {
        PenRemove();
    } else if (item == rename + 4) {
        PenShown(pen.cur, nm);
        ShowPages(nm);
        if (lib.w)
            SetPort(lib.w);
    }
}

/* A book's or a series' menu: "Move to <name>" for each other pen name. */
static void PenMoveMenu(MenuHandle m, short j)
{
    short i, first = 1;
    Str255 s, nm;
    (void)j;
    for (i = 0; i < pen.n; i++)
        if (i != pen.cur) {
            if (first)
                AppendMenu(m, "\p(-");
            first = 0;
            AppendMenu(m, "\px");
            PStrFromC(s, "Move to ");
            PenShown(i, nm);
            memcpy(s + 1 + s[0], nm + 1, nm[0]);
            s[0] += nm[0];
            SetMenuItemText(m, CountMenuItems(m), s);
        }
}

/* Book or series j goes to name i's first shelf, at the end. */
static void PenMoveTo(short j, short i)
{
    LBook *b = &lib.b[j];
    long to;
    short k;
    OSErr err;
    if (b->series) {
        if (OmniBusy(j))
            return;
        for (k = 0; k < b->mN; k++)
            if (OpenIndex(&lib.m[b->mFirst + k]) >= 0) {
                ErrorAlert("A book of that series is open: close it first.", 0);
                return;
            }
    } else if (OpenIndex(b) >= 0) {
        ErrorAlert("That book is open: close it first.", 0);
        return;
    }
    to = PenFirstShelf(i);
    if (!to)
        to = PenNewShelf(i);
    if (!to)
        return;
    SetWatch();
    err = MoveInto(b, to);
    InitCursor();
    if (err) {
        ErrorAlert(err == dupFNErr ? "That name's shelf already has a book or series of that name."
                   : b->series ? "Nova couldn't move the series."
                               : "Nova couldn't move the book.", err == dupFNErr ? 0 : err);
        return;
    }
    lib.sel = -1;
    Scan();
    WriteOrder();
    Redraw();
}

/* item of a book's or a series' menu chosen: is it a "Move to"? */
static Boolean PenMoveChosen(short j, short item)
{
    short i, k = lib.b[j].series ? 7 : 9;   /* after Unstack, or Move to Trash, and a line */
    for (i = 0; i < pen.n; i++)
        if (i != pen.cur && k++ == item) {
            PenMoveTo(j, i);
            return true;
        }
    return false;
}

/* ---- the rack: the other names, below the one at the top, while a cover
   is dragged there */

#define kRackRow 20

/* Where it goes; false if there is only the one name. */
static Boolean PenRack(Rect *rack)
{
    short i, w = 0, n = 0;
    Str255 nm;
    TextFont(0);
    TextSize(12);
    TextFace(0);
    for (i = 0; i < pen.n; i++)
        if (i != pen.cur) {
            PenShown(i, nm);
            if (StringWidth(nm) > w)
                w = StringWidth(nm);
            n++;
        }
    if (n == 0)
        return false;
    PenRect(rack);
    rack->top = rack->bottom;
    rack->bottom = rack->top + n * kRackRow + 3;    /* (3: its frame and shadow) */
    rack->left += 24;
    rack->right = rack->left + (w < 100 ? 100 : w) + 27;
    return true;
}

static void DrawPenRack(const Rect *rack)
{
    Rect r = *rack;
    short i, y;
    Str255 nm;
    EraseRect(&r);
    r.right--;
    r.bottom--;
    FrameRect(&r);
    MoveTo(r.left + 3, r.bottom);
    LineTo(r.right, r.bottom);
    LineTo(r.right, r.top + 3);
    TextFont(0);
    TextSize(12);
    TextFace(0);
    for (i = 0, y = r.top + 1; i < pen.n; i++)
        if (i != pen.cur) {
            PenShown(i, nm);
            MoveTo(r.left + 12, y + 14);
            DrawString(nm);
            y += kRackRow;
        }
}

/* The name at pt, and its row; -1: none. */
static short PenRackAt(const Rect *rack, Point pt, Rect *row)
{
    short i;
    SetRect(row, rack->left + 1, rack->top + 1, rack->right - 2, rack->top + 1 + kRackRow);
    for (i = 0; i < pen.n; i++)
        if (i != pen.cur) {
            if (PtInRect(pt, row))
                return i;
            OffsetRect(row, 0, kRackRow);
        }
    return -1;
}

/* ---------------------------------------------------------------- bringing in a manuscript

   File > Bring In Manuscript...: a text, Markdown or RTF file (or a .docx,
   by way of RTF: word.c), or a NEO book's book.json (neo.c), made into a
   new book on the shelf last chosen, its chapters found (import.c). File >
   Import Chapters...: a file's chapters put into the book in front, after
   the chapter the cursor is in, as one change Undo takes back. */

static Boolean NameEnds(ConstStr255Param n, const char *ext)
{
    short m = (short)strlen(ext), i;
    if (n[0] <= m)
        return false;
    for (i = 0; i < m; i++) {
        unsigned char c = n[1 + n[0] - m + i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != (unsigned char)ext[i])
            return false;
    }
    return true;
}

static Boolean IsNeo(ConstStr255Param n)
{
    return EqualString(n, "\pbook.json", false, true);
}

static pascal Boolean MsFilter(CInfoPBPtr pb)
{
    OSType t;
    ConstStr255Param n = pb->hFileInfo.ioNamePtr;
    if (pb->hFileInfo.ioFlAttrib & ioDirMask)
        return false;
    t = pb->hFileInfo.ioFlFndrInfo.fdType;
    if (IsNeo(n))
        return false;
    if (NameEnds(n, ".json") || NameEnds(n, ".html") || NameEnds(n, ".fountain") || NameEnds(n, ".fdx") || NameEnds(n, ".csv"))
        return true;                    /* NEO's other files, scripts, statistics */
    if (t == 'TEXT' || t == 'RTF ' || t == 'WXBN')
        return false;
    return !(NameEnds(n, ".docx") || NameEnds(n, ".txt") || NameEnds(n, ".text") || NameEnds(n, ".md") ||
             NameEnds(n, ".markdown") || NameEnds(n, ".rtf"));
}

static Boolean ChooseManuscript(FSSpec *f)
{
    static FileFilterUPP up;
    StandardFileReply r;
    if (!up)
        up = NewFileFilterUPP(MsFilter);
    StandardGetFile(up, -1, NULL, &r);
    if (r.sfGood)
        *f = r.sfFile;
    return r.sfGood;
}

/* A file of the NEO book in neoDir, for neo.c; neoErr: why one that is
   there couldn't be read */
static FSSpec neoDir;
static OSErr neoErr;

static unsigned char *NeoGet(const char *name, long *n)
{
    Str255 p;
    FSSpec f;
    short ref, i;
    unsigned char *raw = NULL;
    OSErr err;

    p[0] = 0;
    if (strchr(name, '/'))              /* "chapters/x.html" as ":chapters:x.html" */
        p[++p[0]] = ':';
    for (i = 0; name[i] && p[0] < 250; i++)
        p[++p[0]] = name[i] == '/' ? ':' : name[i];
    err = FSMakeFSSpec(neoDir.vRefNum, neoDir.parID, p, &f);
    if (!err && !(err = FSpOpenDF(&f, fsRdPerm, &ref))) {
        err = GetEOF(ref, n);
        if (!err && !(raw = (unsigned char *)BigRoom(NULL, *n + 1)))
            err = memFullErr;
        if (!err && (err = FSRead(ref, n, raw)) == eofErr)
            err = noErr;
        FSClose(ref);
        if (err && raw) {
            BigRoom(raw, 0);
            raw = NULL;
        }
    }
    if (err && err != fnfErr && err != dirNFErr && !neoErr)
        neoErr = err;
    return raw;
}

/* Minutes east of Greenwich, as set in the Map or Date & Time control
   panel; 0 if it never was */
short ZoneMinutes(void)
{
    MachineLocation loc;
    long d;
    memset(&loc, 0, sizeof(loc));
    ReadLocation(&loc);
    d = loc.u.gmtDelta & 0x00FFFFFF;    /* 24 bits, with a sign */
    if (d & 0x00800000)
        d |= 0xFF000000;
    return (short)(d / 60);
}

/* The NEO book whose book.json is f: its Markdown, as ReadManuscript, and
   in *neo the rest. */
static unsigned char *ReadNeo(FSSpec *f, long *n, MsFound *found, NeoBook *neo)
{
    unsigned char *raw, *md;
    long len;
    short why;

    neoDir = *f;
    neoErr = noErr;
    SetWatch();
    raw = NeoGet("book.json", &len);
    why = raw ? NeoRead(raw, len, NeoGet, ZoneMinutes(), neo) : kNeoRoom;      /* (raw goes) */
    InitCursor();
    if (why == 0 && neoErr)             /* its notes, say, couldn't be read */
        NeoFree(neo);
    if (why || neoErr) {
        if (neoErr && neoErr != memFullErr)
            ErrorAlert("Nova couldn't read one of that NEO book's files.", neoErr);
        else if (why == kNeoNot)
            ErrorAlert("That file isn't a NEO book.", 0);
        else if (why == kNeoScript)
            ErrorAlert("That NEO book is a screenplay. In NEO, export it as Fountain, and open that file in Nova.", 0);
        else if (why == kNeoMissing) {
            char s[200];
            strcpy(s, "A chapter of that NEO book is missing: \"");
            strcat(s, neo->missing);
            strcat(s, "\" isn't in its \"chapters\" folder. Copy the book's whole folder again.");
            ErrorAlert(s, 0);
        } else
            ErrorAlert("There isn't enough memory to bring that in.", 0);
        return NULL;
    }
    BlockMoveData(neo->title, found->title, sizeof(Str255));
    BlockMoveData(neo->author, found->author, sizeof(Str255));
    found->chapters = neo->chapters;
    md = neo->md;                       /* the caller's now */
    *n = neo->mdN;
    neo->md = NULL;
    return md;
}

/* Puts text t in file name of the new book's folder. */
static OSErr Beside(FSSpec *book, ConstStr255Param name, unsigned char *t, long n)
{
    FSSpec f;
    OSErr err;
    if (!t)
        return noErr;
    err = FSMakeFSSpec(book->vRefNum, book->parID, name, &f);
    return err && err != fnfErr ? err : StoreFile(&f, t, n);
}

/* The manuscript in f as a book's Markdown (*n long; *found what its
   title page gave), or NULL, having said why. *neo is what else a NEO
   book had, for NeoFree. */
static unsigned char *ReadManuscript(FSSpec *f, long *n, MsFound *found, NeoBook *neo)
{
    short ref;
    long len = 0;
    unsigned char *raw, *md, head[4];
    OSErr err;
    memset(neo, 0, sizeof(*neo));
    if (IsNeo(f->name))
        return ReadNeo(f, n, found, neo);
    err = FSpOpenDF(f, fsRdPerm, &ref);
    if (!err) {
        long four = 4;
        /* a .docx (whatever it's called: it's a zip), or a file called one:
           word.c makes RTF of it */
        if (NameEnds(f->name, ".docx") ||
            (FSRead(ref, &four, head) == noErr && memcmp(head, "PK\003\004", 4) == 0)) {
            raw = WordRead(ref, &len);
            FSClose(ref);
            if (!raw)
                return NULL;
            goto letters;
        }
        SetFPos(ref, fsFromStart, 0);
        GetEOF(ref, &len);
        raw = (unsigned char *)BigRoom(NULL, len + 1);
        if (!raw)
            err = memFullErr;
        else if ((err = FSRead(ref, &len, raw)) == eofErr)
            err = noErr;
        FSClose(ref);
    }
    if (err) {
        ErrorAlert(err == memFullErr ? "There isn't enough memory to read that file."
                                     : "Nova couldn't read that file.", err == memFullErr ? 0 : err);
        return NULL;
    }
letters:
    SetWatch();
    *n = ManuscriptIn(raw, len, f->name, &md, found);   /* (raw goes) */
    InitCursor();
    if (*n < 0) {
        ErrorAlert("There isn't enough memory to bring that in.", 0);
        return NULL;
    }
    return md;
}

/* Markdown md (n long, md[n] a sentinel) in the book's own form, one
   paragraph a line: a new block, *m long, or NULL. */
static unsigned char *AsBook(unsigned char *md, long n, long *m)
{
    long max = n + n / 8 + 1024;
    unsigned char *t = (unsigned char *)BigRoom(NULL, max);
    if (!t) {
        ErrorAlert("There isn't enough memory to bring that in.", 0);
        return NULL;
    }
    *m = ImportMarkdown(md, n, t, max);
    return t;
}

/* "THE LONG WAY" as "The Long Way" */
static void TitleCase(Str255 s)
{
    short i, caps = 0, lower = 0;
    for (i = 1; i <= s[0]; i++) {
        if (s[i] >= 'A' && s[i] <= 'Z') caps++;
        if (s[i] >= 'a' && s[i] <= 'z') lower++;
    }
    if (lower > 0 || caps < 2)
        return;
    for (i = 2; i <= s[0]; i++)
        if (s[i] >= 'A' && s[i] <= 'Z' && s[i - 1] != ' ' && s[i - 1] != '-')
            s[i] += 32;
}

void LibraryBringIn(void)
{
    FSSpec src, where, book;
    unsigned char *md, *t;
    long n, m;
    MsFound fd;
    NeoBook neo;
    Boolean isNeo;
    Str255 name, prompt, num;
    short k;
    OSErr err;

    if (!FindLibrary() || !ChooseManuscript(&src))
        return;
    if (lib.w)
        Redraw();                       /* where the dialog was */
    isNeo = IsNeo(src.name);
    md = ReadManuscript(&src, &n, &fd, &neo);
    if (!md)
        return;
    if (!lib.w)
        LibraryShow();
    if (!lib.w || lib.ns == 0) {
        BigRoom(md, 0);
        NeoFree(&neo);
        return;
    }
    k = lib.selShelf < lib.ns ? lib.selShelf : 0;
    if (fd.title[0]) {
        PCopy(name, fd.title, 63);
        if (!isNeo)
            TitleCase(name);
    } else if (isNeo)
        PStrFromC(name, "Untitled");
    else {
        short e = src.name[0];
        PCopy(name, src.name, 63);
        while (e > 1 && name[e] != '.')
            e--;
        if (e > 1 && name[0] - e <= 9)
            name[0] = (unsigned char)(e - 1);   /* without .txt */
    }
    PStrFromC(prompt, "A book of ");
    NumToString(fd.chapters, num);
    memcpy(prompt + 1 + prompt[0], num + 1, num[0]);
    prompt[0] += num[0];
    {
        const char *rest = fd.chapters == 1 ? " chapter. Its name:" : " chapters. Its name:";
        memcpy(prompt + 1 + prompt[0], rest, strlen(rest));
        prompt[0] += strlen(rest);
    }
    if (Ask(prompt, name) != 1 || !CleanName(name, 26)) {
        BigRoom(md, 0);
        NeoFree(&neo);
        return;
    }
    if (FSMakeFSSpec(lib.vRef, lib.s[k].dirID, name, &where) == noErr) {
        BigRoom(md, 0);
        NeoFree(&neo);
        ErrorAlert("There's already a book of that name on that shelf.", 0);
        return;
    }
    t = AsBook(md, n, &m);
    BigRoom(md, 0);
    if (!t) {
        NeoFree(&neo);
        return;
    }
    SetWatch();
    err = BookCreate(&where, &book);
    InitCursor();
    if (err) {
        BigRoom(t, 0);
        NeoFree(&neo);
        ErrorAlert("Nova couldn't make the book's folder.", err);
        return;
    }
    SetSeriesSetting(&book, 4, NewDesign(0));       /* its cover */
    /* a NEO book's notes and so on, before the book opens and reads them */
    err = Beside(&book, "\pNotes.md", neo.notes, neo.notesN);
    if (!err)
        err = Beside(&book, "\pDarlings.md", neo.darl, neo.darlN);
    if (!err)
        err = Beside(&book, "\pCards.md", neo.cards, neo.cardsN);
    if (!err)
        err = Beside(&book, "\pStatistics.csv", neo.stats, neo.statsN);
    NeoFree(&neo);
    if (err)
        ErrorAlert("Nova couldn't save all of the NEO book's notes, darlings, cards and statistics. "
                   "The book itself comes in now; its NEO folder is as it was.", err);
    Scan();
    Redraw();
    if (!DocOpen(&book)) {
        BigRoom(t, 0);
        return;
    }
    SetWatch();
    if (EditFill(t, m)) {
        if (fd.author[0]) {             /* the byline from its title page */
            Str255 by;
            Byline(by);
            if (!EqualString(by, fd.author, true, true))
                PCopy(g.msBook.byline, fd.author, 63);
        }
        WordsBroughtIn();
        if (neo.goal > 0)
            g.bookGoal = neo.goal;
        DocSave();
        if ((fd.author[0] || neo.goal > 0) && g.hasFile)
            WriteState(&g.spec);
    }
    InitCursor();
    BigRoom(t, 0);
}

void ImportChapters(void)
{
    FSSpec src;
    unsigned char *md, *t, *ins;
    long n, m, pos, ch;
    MsFound fd;
    NeoBook neo;
    Boolean end;

    if (!g.win || g.script || g.readOnly || g.omni || !ChooseManuscript(&src))
        return;
    md = ReadManuscript(&src, &n, &fd, &neo);
    NeoFree(&neo);                      /* only its chapters are wanted */
    if (!md)
        return;
    t = AsBook(md, n, &m);
    BigRoom(md, 0);
    if (!t)
        return;
    /* after the chapter the cursor is in (before the CR that ends it); in
       the front matter, before the first chapter */
    ch = CurrentChapter();
    if (ch + 1 < g.nChaps)
        pos = LineStart(g.chaps[ch + 1].line) - 1;
    else
        pos = BufLen();
    end = false;
    if (pos < 0) {                      /* the first chapter starts the book */
        pos = 0;
        end = true;
    }
    ins = (unsigned char *)malloc(m + 2);
    if (!ins) {
        BigRoom(t, 0);
        ErrorAlert("There isn't enough memory to bring that in.", 0);
        return;
    }
    if (BufLen() == 0) {
        memcpy(ins, t, m);              /* an empty book: the chapters are all */
    } else if (end) {
        memcpy(ins, t, m);              /* at the start: a CR after it */
        ins[m++] = CR;
    } else {
        ins[0] = CR;
        memcpy(ins + 1, t, m);
        m++;
    }
    BigRoom(t, 0);
    SetWatch();
    if (EditReplace(pos, 0, ins, m, pos + (ins[0] == CR ? 1 : 0), false))
        EnsureVisible(g.selStart);
    InitCursor();
    free(ins);
}
