/*
 * backup.c - a dated copy of each book once a day, kept two weeks (NEO
 * zips its library daily and keeps 14).
 *
 * A book folder's copy goes in its own Backups folder, one folder a day:
 * "Backups/2026-12-09" holds the book file and its Markdown files (the
 * chapters, Darlings.md) as they were on disk. A single-file book's goes in a "Nova Backups" folder beside
 * it, as "2026-12-09 <name>" (a script in its own folder: in "Backups"
 * there, named the same). The copy is made the first time a book is
 * open on a given day (when opened, or when the day changes while it is
 * open), so it holds the book as it was before that day's writing.
 *
 * It runs in the background, one file per slice, into a folder (or file)
 * with a temporary name, renamed to the date when complete: a copy cut
 * short by quitting is never mistaken for a whole one, and is thrown away
 * next time. A save while it runs (which may renumber or rename chapter
 * files) starts it again. Then copies older than 14 days are deleted.
 * Nothing is said if a copy can't be made (a locked disk, a full one):
 * the book itself is untouched, and the next day tries again.
 */
#include "nova.h"

#define kKeepDays   14
#define kBufSize    16384L

static const unsigned char kFolderBackups[] = "\pBackups";
static const unsigned char kSingleBackups[] = "\pNova Backups";
static const unsigned char kPartSuffix[] = "\p part";

/* The folder a book's copies go in: "Backups" in a book folder, or a
   script's own folder; else "Nova Backups" beside the file */
static ConstStringPtr BakFolder(const FSSpec *s, Boolean folder)
{
    return folder || InScriptFolder(s) ? kFolderBackups : kSingleBackups;
}

static struct {
    Boolean         on;
    WindowPtr       win;        /* the book being copied */
    unsigned long   day;
    unsigned long   saveTick;   /* g.lastSaveTick at the start */
    short           vRef;
    long            srcDir;     /* where the book's files are */
    long            bakDir;     /* its Backups folder */
    long            partDir;    /* today's copy so far (book folders) */
    Str63          *names;      /* the files to copy */
    long            nNames, next;
    Ptr             buf;
    FSSpec          spec;       /* the book: its file */
    Boolean         folder;     /* a book folder */
    short           vol;        /* in an omnibus, its book; or -1 */
} bk;

/* "2026-12-09" for a day number (Today()) */
static void DayName(unsigned long day, Str63 out)
{
    DateTimeRec d;
    short v[3], i, k = 0;
    SecondsToDate(day * 86400UL, &d);
    v[0] = d.year; v[1] = d.month; v[2] = d.day;
    out[0] = 10;
    for (i = 0; i < 3; i++) {
        if (i == 0) {
            out[++k] = '0' + v[0] / 1000;
            out[++k] = '0' + v[0] / 100 % 10;
        }
        out[++k] = '0' + v[i] / 10 % 10;
        out[++k] = '0' + v[i] % 10;
        if (i < 2)
            out[++k] = '-';
    }
}

/* whether s starts with a date name; then *rest is what follows it */
static Boolean StartsWithDay(ConstStr255Param s, short *rest)
{
    static const char pat[] = "9999-99-99";
    short i;
    if (s[0] < 10)
        return false;
    for (i = 0; i < 10; i++) {
        if (pat[i] == '-' ? s[i + 1] != '-' : (s[i + 1] < '0' || s[i + 1] > '9'))
            return false;
    }
    *rest = 11;
    return true;
}

static void Append(Str63 dst, ConstStr255Param src, short max)
{
    short n = src[0];
    if (dst[0] + n > max)
        n = max - dst[0];
    if (n > 0) {
        memcpy(dst + 1 + dst[0], src + 1, n);
        dst[0] += n;
    }
}

/* the single-file backup's name: "2026-12-09 <name>", a long name cut with
   a code (CutName), or just cut, as it once was (old) */
static void SingleName(unsigned long day, ConstStr255Param book, Boolean old, Str63 out)
{
    Str63 name;
    DayName(day, out);
    out[++out[0]] = ' ';
    if (old)
        MakeName(name, book, 31 - 11, "");
    else
        CutName(name, book, 31 - 11, "");
    Append(out, name, 31);
}

static OSErr Info(short vRef, long dirID, ConstStr255Param name, short index,
                  CInfoPBRec *pb, Str63 nameBuf)
{
    memset(pb, 0, sizeof(*pb));
    if (name)
        memcpy(nameBuf, name, name[0] + 1);
    else
        nameBuf[0] = 0;
    pb->hFileInfo.ioNamePtr = nameBuf;
    pb->hFileInfo.ioVRefNum = vRef;
    pb->hFileInfo.ioDirID = dirID;
    pb->hFileInfo.ioFDirIndex = index;
    return PBGetCatInfoSync(pb);
}

/* the folder name in dirID, made if needed: its ID in *sub */
static OSErr SubFolder(short vRef, long dirID, ConstStr255Param name, Boolean make, long *sub)
{
    CInfoPBRec pb;
    Str63 nm;
    FSSpec f;
    OSErr err = Info(vRef, dirID, name, 0, &pb, nm);
    if (err == noErr) {
        if (!(pb.hFileInfo.ioFlAttrib & ioDirMask))
            return dupFNErr;
        *sub = pb.dirInfo.ioDrDirID;
        return noErr;
    }
    if (err != fnfErr || !make)
        return err;
    err = FSMakeFSSpec(vRef, dirID, name, &f);
    if (err != fnfErr)
        return err ? err : dupFNErr;
    return FSpDirCreate(&f, smSystemScript, sub);
}

/* Deletes a folder and all in it (a backup, or a book half copied), or a
   file. Stops with an error at the first thing that can't be deleted. */
OSErr DeleteItem(short vRef, long dirID, ConstStr255Param name)
{
    CInfoPBRec pb;
    Str63 nm, child;
    FSSpec f;
    long sub;
    OSErr err;

    if ((err = Info(vRef, dirID, name, 0, &pb, nm)) != noErr)
        return err;
    if (pb.hFileInfo.ioFlAttrib & ioDirMask) {
        sub = pb.dirInfo.ioDrDirID;
        /* always the first: each one deleted moves the rest up */
        while (Info(vRef, sub, NULL, 1, &pb, child) == noErr) {
            err = DeleteItem(vRef, sub, child);
            if (err)
                return err;     /* a locked file: leave the folder */
        }
    }
    err = FSMakeFSSpec(vRef, dirID, name, &f);
    return err ? err : FSpDelete(&f);
}

/* Copies one fork. */
static OSErr CopyFork(FSSpec *src, FSSpec *dst, Boolean rsrc)
{
    short in, out;
    long n;
    OSErr err, rerr;

    err = rsrc ? FSpOpenRF(src, fsRdPerm, &in) : FSpOpenDF(src, fsRdPerm, &in);
    if (err)
        return rsrc && err == fnfErr ? noErr : err;
    err = rsrc ? FSpOpenRF(dst, fsRdWrPerm, &out) : FSpOpenDF(dst, fsRdWrPerm, &out);
    if (err) {
        FSClose(in);
        return err;
    }
    do {
        n = kBufSize;
        rerr = FSRead(in, &n, bk.buf);
        if (n > 0)
            err = FSWrite(out, &n, bk.buf);
    } while (!err && rerr == noErr);
    if (!err && rerr != eofErr)
        err = rerr;
    FSClose(in);
    FSClose(out);
    return err;
}

/* Copies a file, both forks and its type, into dirID as name. */
static OSErr CopyTo(FSSpec *src, long dirID, ConstStr255Param name)
{
    FInfo fi;
    FSSpec dst;
    OSErr err = FSpGetFInfo(src, &fi);
    if (err)
        return err;
    err = FSMakeFSSpec(src->vRefNum, dirID, name, &dst);
    if (err == noErr)
        FSpDelete(&dst);
    else if (err != fnfErr)
        return err;
    err = FSpCreate(&dst, fi.fdCreator, fi.fdType, smSystemScript);
    if (err)
        return err;
    err = CopyFork(src, &dst, false);
    if (!err)
        err = CopyFork(src, &dst, true);
    if (err)
        FSpDelete(&dst);
    return err;
}

/* "....md": chapters, Darlings.md, any other Markdown kept with the book;
   and Statistics.csv */
static Boolean IsMarkdownName(ConstStr255Param s)
{
    short n = s[0];
    return (n > 3 && s[n - 2] == '.' && (s[n - 1] | 0x20) == 'm' && (s[n] | 0x20) == 'd') ||
           EqualString(s, "\pStatistics.csv", false, true);
}

static Boolean AddName(ConstStr255Param name)
{
    if ((bk.nNames & 31) == 0) {
        Str63 *nv = (Str63 *)realloc(bk.names, (bk.nNames + 32) * sizeof(Str63));
        if (!nv)
            return false;
        bk.names = nv;
    }
    memcpy(bk.names[bk.nNames++], name, name[0] + 1);
    return true;
}

static void Stop(void)
{
    if (bk.names)
        free(bk.names);
    if (bk.buf)
        DisposePtr(bk.buf);
    bk.names = NULL;
    bk.buf = NULL;
    bk.nNames = 0;
    bk.on = false;
}

/* the name today's copy has while it is being made */
static void PartName(Str63 out)
{
    if (bk.folder) {
        DayName(bk.day, out);
    } else {
        SingleName(bk.day, bk.spec.name, false, out);
        out[0] = out[0] < 26 ? out[0] : 26;
    }
    Append(out, kPartSuffix, 31);
}

/* whether a and b are the same but for their days */
static Boolean SameBook(ConstStr255Param a, ConstStr255Param b)
{
    return a[0] == b[0] && !memcmp(a + 11, b + 11, b[0] - 10);
}

/* whether the item, or anything in it, is locked */
static Boolean AnyLocked(short vRef, long dirID, ConstStr255Param name)
{
    CInfoPBRec pb;
    Str63 nm, child;
    long sub;
    short i;

    if (Info(vRef, dirID, name, 0, &pb, nm) != noErr)
        return false;
    if (!(pb.hFileInfo.ioFlAttrib & ioDirMask))
        return (pb.hFileInfo.ioFlAttrib & 1) != 0;
    sub = pb.dirInfo.ioDrDirID;
    for (i = 1; Info(vRef, sub, NULL, i, &pb, child) == noErr; i++)
        if (AnyLocked(vRef, sub, child))
            return true;
    return false;
}

/* Deletes copies older than two weeks: dated folders in a book's Backups
   folder, or this book's dated files in a Nova Backups folder. */
static void Prune(void)
{
    CInfoPBRec pb;
    Str63 name, cut, mine, was;
    short i, rest;

    if (bk.folder && BookFileGone(&bk.spec))
        return;                 /* an old copy may have it: BookFileBack */

    DayName(bk.day - (kKeepDays - 1), cut);
    if (!bk.folder) {
        SingleName(bk.day, bk.spec.name, false, mine);
        SingleName(bk.day, bk.spec.name, true, was);
    }
    for (i = 1; Info(bk.vRef, bk.bakDir, NULL, i, &pb, name) == noErr; i++) {
        if (!StartsWithDay(name, &rest))
            continue;
        if (bk.folder) {
            if (name[0] != 10 && !(name[0] == 15 && !memcmp(name + 11, kPartSuffix + 1, 5)))
                continue;
        } else if (!SameBook(name, mine) && !SameBook(name, was)) {
            continue;   /* another book's (or a partial one: taken care of) */
        }
        /* a copy with a locked file in it is being kept: leave it whole */
        if (memcmp(name + 1, cut + 1, 10) < 0 && !AnyLocked(bk.vRef, bk.bakDir, name) &&
            DeleteItem(bk.vRef, bk.bakDir, name) == noErr)
            i--;        /* the rest have moved up */
    }
    FlushVol(NULL, bk.vRef);
}

/* Starts today's copy of the book in g, unless there is one already. */
static void Start(short vol)
{
    CInfoPBRec pb;
    Str63 name, part;
    short i;

    memset(&bk, 0, sizeof(bk));
    bk.day = Today();
    bk.win = g.win;
    bk.saveTick = g.lastSaveTick;
    bk.vol = vol;
    if (vol >= 0) {             /* a book in an omnibus */
        bk.spec = g.vols[vol].spec;
        bk.folder = g.vols[vol].folder;
        g.vols[vol].backupDay = bk.day;
    } else {
        bk.spec = g.spec;
        bk.folder = g.folderBook;
        g.backupDay = bk.day;   /* one go a day, whatever happens */
    }
    bk.vRef = bk.spec.vRefNum;
    bk.srcDir = bk.spec.parID;

    if (bk.folder) {
        if (SubFolder(bk.vRef, bk.srcDir, kFolderBackups, true, &bk.bakDir))
            return;
        DayName(bk.day, name);
    } else {
        if (SubFolder(bk.vRef, bk.srcDir, BakFolder(&bk.spec, false), true, &bk.bakDir))
            return;
        SingleName(bk.day, bk.spec.name, false, name);
    }
    if (Info(bk.vRef, bk.bakDir, name, 0, &pb, part) == noErr) {
        Prune();
        return;                 /* today's is made */
    }
    PartName(part);
    DeleteItem(bk.vRef, bk.bakDir, part);   /* one cut short */

    bk.buf = NewPtr(kBufSize);
    if (!bk.buf)
        return;
    if (bk.folder) {
        if (SubFolder(bk.vRef, bk.bakDir, part, true, &bk.partDir)) {
            Stop();
            return;
        }
        for (i = 1; Info(bk.vRef, bk.srcDir, NULL, i, &pb, name) == noErr; i++) {
            if (pb.hFileInfo.ioFlAttrib & ioDirMask)
                continue;
            if ((IsMarkdownName(name) || EqualString(name, bk.spec.name, false, true)) &&
                !AddName(name)) {
                Stop();
                return;
            }
        }
    } else if (!AddName(bk.spec.name)) {
        Stop();
        return;
    }
    bk.on = true;
}

/* Copies the next file; renames the copy to the date when all are done. */
static void Step(void)
{
    FSSpec src, f;
    Str63 part, name;
    OSErr err = noErr;

    if (g.lastSaveTick != bk.saveTick) {        /* the files have changed */
        PartName(part);
        Stop();
        DeleteItem(bk.vRef, bk.bakDir, part);
        if (bk.vol >= 0 && bk.vol < g.nVols)    /* again, next slice */
            g.vols[bk.vol].backupDay = 0;
        else
            g.backupDay = 0;
        return;
    }
    PartName(part);
    if (bk.next < bk.nNames) {
        if (FSMakeFSSpec(bk.vRef, bk.srcDir, bk.names[bk.next], &src) == noErr)
            err = bk.folder ? CopyTo(&src, bk.partDir, src.name)
                               : CopyTo(&src, bk.bakDir, part);
        bk.next++;
        if (err) {
            Stop();
            DeleteItem(bk.vRef, bk.bakDir, part);
        }
        return;
    }
    if (bk.folder)
        DayName(bk.day, name);
    else
        SingleName(bk.day, bk.spec.name, false, name);
    if (FSMakeFSSpec(bk.vRef, bk.bakDir, part, &f) == noErr && FSpRename(&f, name) == noErr) {
        FlushVol(NULL, bk.vRef);
        Prune();
    } else {
        DeleteItem(bk.vRef, bk.bakDir, part);
    }
    Stop();
}

/* Whether book b still wants today's copy, or is in the middle of it (it
   then gets idle time in the background, main.c). */
Boolean BackupDue(Globals *b)
{
    short i;
    if (bk.on && bk.win == b->win)
        return true;
    if (b->omni) {              /* each of its books */
        for (i = 0; i < b->nVols; i++)
            if (b->vols[i].backupDay != Today())
                return true;
        return false;
    }
    return b->hasFile && b->backupDay != Today();
}

/* A slice of backup work for the book in g, from DocIdle. */
void BackupIdle(void)
{
    if (bk.on) {
        if (bk.win == g.win)
            Step();
    } else if (g.omni) {               /* an omnibus: each book, in turn */
        short i;
        for (i = 0; i < g.nVols; i++)
            if (g.vols[i].backupDay != Today()) {
                Start(i);
                break;
            }
    } else if (g.hasFile && g.backupDay != Today()) {
        Start(-1);
    }
}

/* The book in g is closing: its copy, if under way, is abandoned. */
void BackupForget(WindowPtr w)
{
    Str63 part;
    if (bk.on && bk.win == w) {
        PartName(part);
        Stop();
        DeleteItem(bk.vRef, bk.bakDir, part);
    }
}

/* ---------------------------------------------------------------- for history.c */

/* the day a date name ("2026-12-09...") is, or 0 */
static unsigned long NameDay(ConstStr255Param s)
{
    DateTimeRec d;
    unsigned long secs;
    short rest;
    if (!StartsWithDay(s, &rest))
        return 0;
    memset(&d, 0, sizeof(d));
    d.year = (s[1] - '0') * 1000 + (s[2] - '0') * 100 + (s[3] - '0') * 10 + (s[4] - '0');
    d.month = (s[6] - '0') * 10 + (s[7] - '0');
    d.day = (s[9] - '0') * 10 + (s[10] - '0');
    d.hour = 12;
    if (d.month < 1 || d.month > 12 || d.day < 1 || d.day > 31)
        return 0;
    DateToSeconds(&d, &secs);
    return secs / 86400UL;
}

/* The book history.c asks about: g's, or (in an omnibus) one of its books,
   set by BackupUseBook */
static FSSpec *useSpec;
static Boolean useFolder;

void BackupUseBook(FSSpec *spec, Boolean folder)
{
    useSpec = spec;
    useFolder = folder;
}

#define HSPEC (useSpec ? *useSpec : g.spec)
#define HFOLDER (useSpec ? useFolder : g.folderBook)

/* The daily copies of the book in g, whole ones only, in no order: up to
   max into out. A book folder's are folders (dir set), a single file's
   files (file set). */
short BackupDays(BackupRef *out, short max)
{
    CInfoPBRec pb;
    Str63 name, mine, was;
    long bakDir;
    short vRef = HSPEC.vRefNum, i, n = 0;
    unsigned long day;
    FSSpec hs = HSPEC;

    if (!g.hasFile ||
        SubFolder(vRef, HSPEC.parID, BakFolder(&hs, HFOLDER), false, &bakDir) != noErr)
        return 0;
    for (i = 1; n < max && Info(vRef, bakDir, NULL, i, &pb, name) == noErr; i++) {
        if (!(day = NameDay(name)))
            continue;
        if (HFOLDER) {
            if (name[0] != 10 || !(pb.hFileInfo.ioFlAttrib & ioDirMask))
                continue;               /* a copy cut short, or not one */
            out[n].dir = pb.dirInfo.ioDrDirID;
        } else {
            SingleName(day, HSPEC.name, false, mine);
            SingleName(day, HSPEC.name, true, was);
            if ((pb.hFileInfo.ioFlAttrib & ioDirMask) ||
                !(EqualString(name, mine, false, true) || EqualString(name, was, false, true)))
                continue;               /* another book's */
            out[n].dir = 0;
            FSMakeFSSpec(vRef, bakDir, name, &out[n].file);
        }
        out[n].day = day;
        out[n].vRef = vRef;
        n++;
    }
    return n;
}

/* "<name> Kept", for the single-file book of that name (".md" left out) */
static void KeptName(ConstStr255Param book, Str63 out)
{
    Str255 base;
    memcpy(base, book, book[0] + 1);
    if (base[0] > 3 && base[base[0] - 2] == '.' && (base[base[0] - 1] | 0x20) == 'm' &&
        (base[base[0]] | 0x20) == 'd')
        base[0] -= 3;
    CutName(out, base, 31 - 5, " Kept");
}

/* The folder of the versions kept of the book in g's chapters (Chapter >
   Keep This Version): "Backups:Kept" in a book folder, "Nova Backups:<name>
   Kept" for a single file; made if make. The daily pruning leaves it be:
   its name isn't a date. */
OSErr BackupKeptDir(Boolean make, short *vRef, long *dir)
{
    long bakDir;
    Str63 name;
    OSErr err;
    FSSpec hs = HSPEC;
    Boolean own = HFOLDER || InScriptFolder(&hs);

    if (!g.hasFile)
        return fnfErr;
    *vRef = HSPEC.vRefNum;
    err = SubFolder(*vRef, HSPEC.parID, own ? kFolderBackups : kSingleBackups, make, &bakDir);
    if (err)
        return err;
    if (own)
        memcpy(name, "\pKept", 5);
    else
        KeptName(HSPEC.name, name);
    return SubFolder(*vRef, bakDir, name, make, dir);
}

/* A single-file book moved from where book says into toDir (library.c):
   its daily copies and its Kept folder follow it, from the Nova Backups
   folder beside it to the one in toDir; or if toDir is a script's own
   folder, to its "Backups" ("<name> Kept" becoming "Kept"). */
void BackupsFollow(FSSpec *book, long toDir, Boolean own)
{
    CInfoPBRec pb;
    Str63 name, mine, was, kept;
    long from, to = 0;
    short i, rest;
    FSSpec f, d;
    Boolean isKept;

    if (SubFolder(book->vRefNum, book->parID, kSingleBackups, false, &from) != noErr)
        return;
    SingleName(Today(), book->name, false, mine);
    SingleName(Today(), book->name, true, was);
    KeptName(book->name, kept);
    for (i = 1; Info(book->vRefNum, from, NULL, i, &pb, name) == noErr; i++) {
        isKept = EqualString(name, kept, false, true);
        if (!isKept && (!StartsWithDay(name, &rest) ||
                        (!SameBook(name, mine) && !SameBook(name, was))))
            continue;                   /* another book's */
        if (!to && SubFolder(book->vRefNum, toDir, own ? kFolderBackups : kSingleBackups, true, &to) != noErr)
            return;
        if (FSMakeFSSpec(book->vRefNum, from, name, &f) != noErr ||
            FSMakeFSSpec(book->vRefNum, to, "\p", &d) != noErr || FSpCatMove(&f, &d) != noErr)
            continue;
        i--;                            /* the rest have moved up */
        if (isKept && own && FSMakeFSSpec(book->vRefNum, to, name, &f) == noErr)
            FSpRename(&f, "\pKept");
    }
    /* the Nova Backups folder, if nothing else is left in it (deleting a
       folder fails unless it's empty) */
    if (FSMakeFSSpec(book->vRefNum, book->parID, kSingleBackups, &f) == noErr)
        FSpDelete(&f);
}

/* A single-file book renamed in the Library, from book's name to now: its
   daily copies and its Kept folder take the new name, or History and the
   clearing out of old copies would know them no longer. */
void BackupsRename(FSSpec *book, ConstStr255Param now)
{
    CInfoPBRec pb;
    Str63 name, mine, was, kept, to;
    long from;
    short i, rest;
    FSSpec f;

    if (SubFolder(book->vRefNum, book->parID, kSingleBackups, false, &from) != noErr)
        return;
    SingleName(Today(), book->name, false, mine);
    SingleName(Today(), book->name, true, was);
    KeptName(book->name, kept);
    for (i = 1; Info(book->vRefNum, from, NULL, i, &pb, name) == noErr; i++) {
        if (EqualString(name, kept, false, true))
            KeptName(now, to);
        else if (StartsWithDay(name, &rest) && (SameBook(name, mine) || SameBook(name, was))) {
            SingleName(Today(), now, false, to);
            memcpy(to + 1, name + 1, 10);       /* the day it was made */
        } else
            continue;                   /* another book's */
        if (EqualString(name, to, true, true) ||
            FSMakeFSSpec(book->vRefNum, from, name, &f) != noErr || FSpRename(&f, to) != noErr)
            continue;
        i--;                            /* the rest may have moved up */
    }
}

/* ---------------------------------------------------------------- changed elsewhere

   Another program, or another Mac on a shared disk, may change a book's
   file while the book is open here. Nova's text takes its place at the next
   save, so the file is copied first, to "Changed elsewhere" in the book's
   Backups folder, as "2026-12-28 02 The Harbour.md". */

OSErr keepErr;

/* When a file was last changed; 0 if it isn't there */
unsigned long FileDate(FSSpec *f)
{
    CInfoPBRec pb;
    Str63 nm;
    return Info(f->vRefNum, f->parID, f->name, 0, &pb, nm) == noErr ? pb.hFileInfo.ioFlMdDat : 0;
}

/* What f holds now: its size and sum */
static OSErr SumFile(FSSpec *f, FileKnown *k)
{
    unsigned char few[512], *buf = (unsigned char *)malloc(kBufSize);
    long n, room = buf ? kBufSize : (long)sizeof(few);
    short ref;
    OSErr rerr, err = FSpOpenDF(f, fsRdPerm, &ref);

    k->size = 0;
    k->sum = 0;
    if (!err) {
        do {
            n = room;
            rerr = FSRead(ref, &n, buf ? buf : few);
            k->sum = SumBytes(k->sum, buf ? buf : few, n);
            k->size += n;
        } while (rerr == noErr && n > 0);
        if (rerr != noErr && rerr != eofErr)
            err = rerr;
        FSClose(ref);
    }
    if (buf)
        free(buf);
    return err;
}

/* An unused name for f's copy in dir: a long name is cut, and if there is one
   of that name, a number goes after the day */
static OSErr OutsideName(FSSpec *f, long dir, Str63 out)
{
    Str63 base, ext, num;
    FSSpec x;
    short i, e = BookExt(f->name);
    OSErr err;

    memcpy(base, f->name, f->name[0] + 1);
    base[0] -= e;
    ext[0] = e;
    memcpy(ext + 1, f->name + 1 + base[0], e);
    for (i = 1; i < 1000; i++) {
        DayName(Today(), out);
        if (i > 1) {
            NumToString(i, num);
            Append(out, "\p-", 31);
            Append(out, num, 31);
        }
        Append(out, "\p ", 31);
        Append(out, base, 31 - e);
        Append(out, ext, 31);
        err = FSMakeFSSpec(f->vRefNum, dir, out, &x);
        if (err)
            return err == fnfErr ? noErr : err;
    }
    return dupFNErr;
}

/* Copies f, a book's file (of a book folder, or a single file), if it isn't
   as Nova last read or wrote it, k. Then k is what it holds now: a save that
   fails and is tried again makes no second copy. kOutsideErr if it couldn't
   be read or copied: f must stay as it is. */
OSErr KeepOutside(FSSpec *f, Boolean folder, FileKnown *k)
{
    CInfoPBRec pb;
    Str63 nm;
    FileKnown now;
    long bak, dir;
    OSErr err = Info(f->vRefNum, f->parID, f->name, 0, &pb, nm);

    if (err == fnfErr)
        return noErr;                   /* nothing to lose */
    if (!err) {
        if (pb.hFileInfo.ioFlLgLen == k->size && pb.hFileInfo.ioFlMdDat == k->date)
            return noErr;
        now.date = pb.hFileInfo.ioFlMdDat;
        err = SumFile(f, &now);
    }
    if (!err && (now.size != k->size || now.sum != k->sum)) {
        err = SubFolder(f->vRefNum, f->parID, BakFolder(f, folder), true, &bak);
        if (!err)
            err = SubFolder(f->vRefNum, bak, "\pChanged elsewhere", true, &dir);
        if (!err)
            err = OutsideName(f, dir, nm);
        if (!err)
            err = CopyFile(f, f->vRefNum, dir, nm);
    }
    if (err) {
        keepErr = err;
        return kOutsideErr;
    }
    *k = now;
    return noErr;
}

/* ---------------------------------------------------------------- a book file that has gone

   A book folder's ".nova" file may be lost (left behind when the folder was
   copied, say). LostBook still knows the book. What the file held is read
   from the newest daily copy that has it, and the first save puts it back. */

/* The newest copy of the lost file book */
static Boolean OldBookFile(FSSpec *book, FSSpec *out)
{
    CInfoPBRec pb, in;
    Str63 name, nm;
    long bakDir;
    short i, k;
    unsigned long day, best = 0;

    if (SubFolder(book->vRefNum, book->parID, kFolderBackups, false, &bakDir) != noErr)
        return false;
    for (i = 1; Info(book->vRefNum, bakDir, NULL, i, &pb, name) == noErr; i++) {
        if (name[0] != 10 || !(pb.hFileInfo.ioFlAttrib & ioDirMask) ||
            !(day = NameDay(name)) || day <= best)
            continue;
        for (k = 1; Info(book->vRefNum, pb.dirInfo.ioDrDirID, NULL, k, &in, nm) == noErr; k++)
            if (!(in.hFileInfo.ioFlAttrib & ioDirMask) &&
                (in.hFileInfo.ioFlFndrInfo.fdType == kBookType ||
                 (nm[0] > 5 && !memcmp(nm + nm[0] - 4, ".nova", 5))) &&
                FSMakeFSSpec(book->vRefNum, pb.dirInfo.ioDrDirID, nm, out) == noErr) {
                best = day;
                break;
            }
    }
    return best != 0;
}

/* Opens the resource file of book's file to read it, or if the file has
   gone, that of its newest copy: -1 if there's neither. */
short OpenState(FSSpec *book)
{
    FSSpec old;
    short rf = FSpOpenResFile(book, fsRdPerm);
    if (rf == -1 && BookFileGone(book) && OldBookFile(book, &old))
        rf = FSpOpenResFile(&old, fsRdPerm);
    return rf;
}

/* Puts a book folder's file back if it has gone: its newest copy, or else a
   new one. */
void BookFileBack(FSSpec *book)
{
    FSSpec old;
    if (BookFileGone(book) &&
        !(OldBookFile(book, &old) && CopyFile(&old, book->vRefNum, book->parID, book->name) == noErr))
        NewBookFile(book);
}
