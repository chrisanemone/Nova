/*
 * chapters.c - books kept as a folder of chapter files.
 *
 * A book folder holds a book file (type 'NOVb', "<folder name>.nova"),
 * which keeps the caret and today's word count, and one Markdown file per
 * chapter: "01 The Harbour.md", "02 Low Tide.md"... Text before the first
 * chapter heading is "00 Front Matter.md". The number at the start of a
 * name gives the order, so a chapter can be moved in the Finder by
 * renaming it; the book file lists nothing.
 *
 * In memory the book is one text, as a single-file book is. Saving splits
 * it at the "# " headings and writes only the chapters inside the range
 * edited since the last save (g.chgLo..g.chgHi), each to a temporary file
 * first. Then, quickly, the new files replace the old ones: a changed
 * chapter's file is swapped with its temporary file, renumbered and
 * renamed chapters are renamed (through "NN~ Title.md", which still sorts
 * into place, so two chapters swapping numbers can't collide), and the
 * file of a chapter whose text is gone goes to the Trash. Nothing is
 * deleted before its replacement exists.
 */
#include "nova.h"

#define kMaxTitle 24        /* 31 - "NN~ " - ".md" */

/* The part of the text the book's files hold: all of it, or one book's in
   an omnibus (omnibus.c), whose files are then saved as this one's are.
   Chapters' positions (SegRec) are counted from rBase. */
static long rBase = 0, rEnd = -1;   /* rEnd < 0: to the end of the text */
static FSSpec *rSpec;               /* the book file; NULL: g.spec */
static Boolean rSingle;             /* a single Markdown file: one piece */
static Boolean rNoFront;            /* its front matter isn't in the text */

static long REnd(void)
{
    return rEnd < 0 ? BufLen() : rEnd;
}

static FSSpec *RSpec(void)
{
    return rSpec ? rSpec : &g.spec;
}

static void RangeAll(void)
{
    rBase = 0;
    rEnd = -1;
    rSpec = NULL;
    rSingle = false;
    rNoFront = false;
}

static Boolean IsH1(long s, long e);

/* Does the text start with front matter ("00 Front Matter.md")? Not if
   the book's own was left out: text before its first chapter then goes
   with that chapter, and its front matter file stays as it is. */
static Boolean HasFront(void)
{
    return !rNoFront && !IsH1(rBase, ParaEnd(rBase));
}

/* ---------------------------------------------------------------- names */

/* "12 Title.md" or "12~ Title.md": *num = 12 */
Boolean IsChapterName(ConstStr255Param s, long *num)
{
    short i = 1, n = s[0];
    long v = 0;

    if (n < 5 || s[1] < '0' || s[1] > '9')
        return false;
    while (i <= n && s[i] >= '0' && s[i] <= '9' && i <= 4)
        v = v * 10 + (s[i++] - '0');
    if (i > n || (s[i] != ' ' && s[i] != '~'))
        return false;
    if (s[n - 2] != '.' || (s[n - 1] | 0x20) != 'm' || (s[n] | 0x20) != 'd')
        return false;
    *num = v;
    return true;
}

static void Append(Str31 d, const unsigned char *p, short n)
{
    while (n-- > 0 && d[0] < 31)
        d[++d[0]] = *p++;
}

static void AppendC(Str31 d, const char *p)
{
    Append(d, (const unsigned char *)p, strlen(p));
}

static Boolean IsH1(long s, long e)
{
    short pre;
    return s < BufLen() && BufAt(s) == '#' && ParaKind(s, e, &pre) == PK_H1;
}

/* The file name of chapter idx of count, whose text starts at s.
   tilde: the name it passes through while being renamed. */
static void SegName(long idx, long count, Boolean front, long s, Boolean tilde, Str31 out)
{
    long num = idx + (front ? 0 : 1), last = count - 1 + (front ? 0 : 1);
    short digits = last > 99 ? 3 : 2, k;
    unsigned char t[64];
    short tn = 0;
    Boolean space = false;
    Str255 numStr;

    out[0] = 0;
    NumToString(num, numStr);
    for (k = numStr[0]; k < digits; k++)
        AppendC(out, "0");
    Append(out, numStr + 1, numStr[0]);
    if (tilde)
        AppendC(out, "~");
    AppendC(out, " ");

    if (idx == 0 && front) {
        AppendC(out, "Front Matter");
    } else {
        long e = ParaEnd(s), i;
        short pre;
        ParaKind(s, e, &pre);
        for (i = s + pre; i < e && tn < kMaxTitle; i++) {
            unsigned char c = BufAt(i);
            if (c == '*' || c == '_' || c == '`' || c == '~' || c == '\\')
                continue;
            if (c == '&') {         /* "&#x142;": a letter a classic name can't hold */
                unsigned char en[12];
                unsigned long u;
                short n = (short)(e - i < 12 ? e - i : 12), j;
                for (j = 0; j < n; j++)
                    en[j] = BufAt(i + j);
                if ((j = EntityAt(en, n, &u)) != 0) {
                    i += j - 1;
                    continue;
                }
            }
            if (c == ':')
                c = '-';
            if (c == ' ' || c < 0x20) {
                space = tn > 0;
                continue;
            }
            if (space && tn < kMaxTitle - 1)
                t[tn++] = ' ';
            space = false;
            t[tn++] = c;
        }
        if (tn == 0)
            AppendC(out, "Chapter");
        else
            Append(out, t, tn);
    }
    AppendC(out, ".md");
}

/* The title part of the file name a chapter whose heading starts at s
   gets ("Salt" of "03 Salt.md"); "Front Matter" for s < 0. */
void ChapterNameTitle(long s, Str63 out)
{
    Str31 n;
    if (s < 0)
        SegName(0, 2, true, 0, false, n);
    else
        SegName(1, 2, false, s, false, n);
    out[0] = n[0] - 6;                  /* less "01 " and ".md" */
    memcpy(out + 1, n + 4, out[0]);
}

/* ---------------------------------------------------------------- splitting */

/* The text split at chapter headings, each with its file name. *out is
   malloc'd; returns the count (at least 1), or -1 if out of memory. */
static long Split(SegRec **out)
{
    long len = REnd(), s = rBase, e, begin = rBase, n = 0, cap = 32, i;
    SegRec *v = (SegRec *)malloc(cap * sizeof(SegRec)), *nv;
    Boolean front;

    if (!v)
        return -1;
    if (rSingle) {                      /* one file: the whole text */
        v[0].start = 0;
        v[0].end = len - rBase;
        memcpy(v[0].name, RSpec()->name, RSpec()->name[0] + 1);
        *out = v;
        return 1;
    }
    for (;;) {
        e = ParaEnd(s);
        if (s > begin && IsH1(s, e)) {
            if (n == cap) {
                nv = (SegRec *)realloc(v, (cap *= 2) * sizeof(SegRec));
                if (!nv) {
                    free(v);
                    return -1;
                }
                v = nv;
            }
            v[n].start = begin - rBase;
            v[n++].end = s - rBase;
            begin = s;
        }
        if (e >= len)
            break;
        s = e + 1;
    }
    if (n == cap) {
        nv = (SegRec *)realloc(v, (cap + 1) * sizeof(SegRec));
        if (!nv) {
            free(v);
            return -1;
        }
        v = nv;
    }
    v[n].start = begin - rBase;
    v[n++].end = len - rBase;

    front = HasFront();
    for (i = 0; i < n; i++)
        SegName(i, n, front, rBase + v[i].start, false, v[i].name);
    *out = v;
    return n;
}

/* the end of a chapter's text, without the CR before the next chapter */
static long TextEnd(const SegRec *r)
{
    return r->end > r->start && r->end < REnd() - rBase ? r->end - 1 : r->end;
}

/* ---------------------------------------------------------------- the folder */

typedef struct {
    Str31   name;
    long    num, size;
} FileEnt;

static OSErr GetInfo(short vRef, long dirID, ConstStr255Param name, short index,
                     CInfoPBRec *pb, Str63 nameBuf)
{
    memset(pb, 0, sizeof(*pb));
    if (name)
        memcpy(nameBuf, name, name[0] + 1);
    pb->hFileInfo.ioNamePtr = nameBuf;
    pb->hFileInfo.ioVRefNum = vRef;
    pb->hFileInfo.ioDirID = dirID;
    pb->hFileInfo.ioFDirIndex = index;
    return PBGetCatInfoSync(pb);
}

static Boolean HasBookFile(short vRef, long dirID, FSSpec *book);

/* "... .nova": a book file even if its type was lost on the way (copied
   through a modern Mac or a PC) */
static Boolean HasNovaExt(ConstStr255Param n)
{
    static const char ext[] = ".nova";
    short i;
    if (n[0] < 6)
        return false;
    for (i = 0; i < 5; i++)
        if ((n[n[0] - 4 + i] | 0x20) != ext[i] && n[n[0] - 4 + i] != ext[i])
            return false;
    return true;
}

Boolean IsBookFile(FSSpec *spec)
{
    FInfo fi;
    return HasNovaExt(spec->name) ||
           (FSpGetFInfo(spec, &fi) == noErr && fi.fdType == kBookType);
}

/* The book's name: its folder's (a book file's name may be cut short). */
void BookName(FSSpec *book, Str255 out)
{
    CInfoPBRec pb;
    Str63 name;

    memset(&pb, 0, sizeof(pb));
    pb.dirInfo.ioNamePtr = name;
    pb.dirInfo.ioVRefNum = book->vRefNum;
    pb.dirInfo.ioDrDirID = book->parID;
    pb.dirInfo.ioFDirIndex = -1;
    if (PBGetCatInfoSync(&pb) == noErr && name[0] > 0) {
        memcpy(out, name, name[0] + 1);
        return;
    }
    memcpy(out, book->name, book->name[0] + 1);
    if (HasNovaExt(out))
        out[0] -= 5;
}

/* "<name>.nova", the name cut to fit 31 characters */
static void BookFileName(ConstStr255Param name, Str63 out)
{
    MakeName(out, name, 26, ".nova");
}

/* As IsChapterName, for a file in folder dir: not "01 The Harbour Notes.md"
   beside "01 The Harbour.md", which was once opened as a book of its own */
Boolean IsChapterFile(short vRef, long dir, ConstStr255Param s, long *num)
{
    return IsChapterName(s, num) && !IsCompanion(vRef, dir, s);
}

/* Is folder dirID a book whose ".nova" file has gone? It has numbered
   chapters, no other book, and what only a book's own folder has: a Backups
   folder or a Statistics.csv. *book is then where the file would be;
   BookFileBack puts it there at the next save. A series of single files has
   "<name> Statistics.csv" and "Nova Backups". Its ".omnibus" file is no sign:
   the Library writes one in any folder that it takes for a series. */
static Boolean LostBook(short vRef, long dirID, FSSpec *book)
{
    static const unsigned char *const own[] = { "\pDarlings.md", "\pCards.md", "\pWords.md",
                                                "\pJournal.md", "\pNotes.md" };
    CInfoPBRec pb;
    Str63 name, file;
    FSSpec x;
    OSErr err;
    short i, k;
    long num;
    Boolean chapters = false, sign = false, folders = false;

    for (i = 1; GetInfo(vRef, dirID, NULL, i, &pb, name) == noErr; i++) {
        if (pb.hFileInfo.ioFlAttrib & ioDirMask) {
            if (EqualString(name, "\pBackups", false, true))
                sign = true;
            else
                folders = true;
        } else if (EqualString(name, "\pStatistics.csv", false, true)) {
            sign = true;
        } else if (IsChapterName(name, &num)) {
            chapters = true;
        } else if (BookExt(name) && !(name[0] > 6 && !memcmp(name + 1, ".Nova ", 6))) {
            for (k = 0; k < 5 && !EqualString(name, own[k], false, true); k++)
                ;
            if (k == 5)
                return false;           /* a book, or not a file of Nova's */
        }
    }
    if (!chapters || !sign)
        return false;
    for (i = 1; folders && GetInfo(vRef, dirID, NULL, i, &pb, name) == noErr; i++)
        if ((pb.hFileInfo.ioFlAttrib & ioDirMask) &&
            (FindBookIn(vRef, pb.dirInfo.ioDrDirID, &x) ||
             FindScriptIn(vRef, pb.dirInfo.ioDrDirID, name, &x)))
            return false;
    if (GetInfo(vRef, dirID, NULL, -1, &pb, name) != noErr)
        return false;
    BookFileName(name, file);
    err = FSMakeFSSpec(vRef, dirID, file, book);
    return err == noErr || err == fnfErr;
}

/* The book in folder dirID: its ".nova" file, there or not (LostBook) */
Boolean FindBookIn(short vRef, long dirID, FSSpec *book)
{
    return HasBookFile(vRef, dirID, book) || LostBook(vRef, dirID, book);
}

static Boolean HasBookFile(short vRef, long dirID, FSSpec *book)
{
    CInfoPBRec pb;
    Str63 name;
    short i;

    for (i = 1; GetInfo(vRef, dirID, NULL, i, &pb, name) == noErr; i++) {
        if (!(pb.hFileInfo.ioFlAttrib & ioDirMask) &&
            (pb.hFileInfo.ioFlFndrInfo.fdType == kBookType || HasNovaExt(name)))
            return FSMakeFSSpec(vRef, dirID, name, book) == noErr;
    }
    return false;
}

/* A script folder's script: "<folder>.fountain" in it */
Boolean FindScriptIn(short vRef, long dirID, ConstStr255Param folder, FSSpec *script)
{
    Str63 name;
    FInfo fi;
    if (folder[0] == 0 || folder[0] > 31 - 9)
        return false;
    memcpy(name, folder, folder[0] + 1);
    memcpy(name + 1 + name[0], ".fountain", 9);
    name[0] += 9;
    return FSMakeFSSpec(vRef, dirID, name, script) == noErr &&
           FSpGetFInfo(script, &fi) == noErr;      /* a file, not a folder */
}

/* 1: spec is (now) a book file; 0: a single-file book (a script folder
   gives its script); -1: a folder that holds no book. A chapter file
   stands for its whole book. */
short ResolveBook(FSSpec *spec)
{
    CInfoPBRec pb;
    Str63 name;
    long num;

    if (GetInfo(spec->vRefNum, spec->parID, spec->name, 0, &pb, name) != noErr)
        return 0;
    if (pb.hFileInfo.ioFlAttrib & ioDirMask) {
        long dir = pb.dirInfo.ioDrDirID;
        if (FindBookIn(spec->vRefNum, dir, spec))
            return 1;
        return FindScriptIn(spec->vRefNum, dir, name, spec) ? 0 : -1;
    }
    if (pb.hFileInfo.ioFlFndrInfo.fdType == kBookType || HasNovaExt(spec->name))
        return 1;
    if (IsChapterName(spec->name, &num) && FindBookIn(spec->vRefNum, spec->parID, spec))
        return 1;
    return 0;
}

static long ListChapters(short vRef, long dirID, FileEnt **out, long *total, Boolean noFront)
{
    CInfoPBRec pb;
    Str63 name;
    short i;
    long n = 0, cap = 0, num, j;
    FileEnt *v = NULL, *nv, t;

    *total = 0;
    for (i = 1; GetInfo(vRef, dirID, NULL, i, &pb, name) == noErr; i++) {
        if ((pb.hFileInfo.ioFlAttrib & ioDirMask) || !IsChapterFile(vRef, dirID, name, &num) ||
            (noFront && num == 0))
            continue;
        if (n == cap) {
            nv = (FileEnt *)realloc(v, (cap = cap ? cap * 2 : 32) * sizeof(FileEnt));
            if (!nv) {
                free(v);
                return -1;
            }
            v = nv;
        }
        memcpy(v[n].name, name, name[0] + 1);
        v[n].num = num;
        v[n].size = pb.hFileInfo.ioFlLgLen;
        *total += v[n].size;
        /* insertion sort: by number, then by name */
        for (j = n++; j > 0 && (v[j - 1].num > v[j].num ||
                                (v[j - 1].num == v[j].num &&
                                 RelString(v[j - 1].name, v[j].name, false, true) > 0)); j--) {
            t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
    }
    *out = v;
    return n;
}

void BookForget(void)
{
    if (g.segs)
        free(g.segs);
    g.segs = NULL;
    g.nSegs = 0;
}

static void NoMemory(void)
{
    ErrorAlert("There isn't enough memory to open that book. "
               "Try giving Nova more memory in its Get Info window.", 0);
}

/* Reads every chapter file of the book into the text buffer. */
Boolean BookRead(FSSpec *book)
{
    FileEnt *f = NULL;
    long n, total, i, m = 0, len, left;
    short ref;
    OSErr err;
    FSSpec fs;
    unsigned char *raw;
    SegRec *segs, *now;
    FInfo fi;

    /* a ".nova" file that lost its type on the way gets it back */
    if (FSpGetFInfo(book, &fi) == noErr && fi.fdType != kBookType) {
        fi.fdType = kBookType;
        fi.fdCreator = kCreator;
        FSpSetFInfo(book, &fi);
    }
    n = ListChapters(book->vRefNum, book->parID, &f, &total, false);
    if (n < 0) {
        NoMemory();
        return false;
    }
    segs = (SegRec *)malloc((n ? n : 1) * sizeof(SegRec));
    if (!segs || !BufInit(total + n + 32768)) {
        if (segs) free(segs);
        if (f) free(f);
        NoMemory();
        BufInit(16384);
        return false;
    }
    left = total + n;                   /* what the files still to come need */
    for (i = 0; i < n; i++) {
        len = f[i].size;
        raw = (unsigned char *)malloc(len + 1);
        if (!raw) {
            err = memFullErr;
            goto fail;
        }
        FSMakeFSSpec(book->vRefNum, book->parID, f[i].name, &fs);
        segs[i].known.date = FileDate(&fs);
        err = FSpOpenDF(&fs, fsRdPerm, &ref);
        if (!err) {
            err = FSRead(ref, &len, raw);
            if (!err || err == eofErr)
                err = len == f[i].size ? noErr : ioErr;     /* (only part of it) */
            FSClose(ref);
        }
        if (err) {
            free(raw);
            goto fail;
        }
        segs[i].known.size = len;
        segs[i].known.sum = SumBytes(0, raw, len);
        raw = FileLetters(raw, &len);   /* UTF-8 to Mac Roman */
        if (!raw) {
            err = memFullErr;
            goto fail;
        }
        raw[len] = CR;                  /* sentinel for ImportMarkdown */
        segs[i].start = m;
        left -= f[i].size + 1;
        /* a character Mac Roman lacks grows into "&#x142;": more room */
        if (g.bufSize - 16 - m - left < len) {
            g.gapStart = m;
            if (!BufReserve(left + len + 16)) {
                free(raw);
                err = memFullErr;
                goto fail;
            }
        }
        m += ImportMarkdown(raw, len, g.buf + m, g.bufSize - 16 - m - left);
        free(raw);
        if (i < n - 1)
            g.buf[m++] = CR;
        segs[i].end = m;
        memcpy(segs[i].name, f[i].name, f[i].name[0] + 1);
    }
    free(f);
    g.gapStart = m;
    g.editCount++;
    g.folderBook = true;
    BookForget();
    g.segs = segs;
    g.nSegs = n;
    g.savedLen = m;
    g.chgAny = false;

    /* Files that don't split where the text does (one doesn't start with
       a chapter heading, or is empty) are all written again on the next
       save. */
    g.rewriteAll = n == 0;
    if (n > 0) {
        long k = Split(&now);
        if (k != n)
            g.rewriteAll = true;
        else
            for (i = 0; i < n; i++)
                if (now[i].start != segs[i].start || now[i].end != segs[i].end)
                    g.rewriteAll = true;
        if (k > 0)
            free(now);
    }
    return true;

fail:
    free(f);
    free(segs);
    BufInit(16384);
    ErrorAlert("Nova couldn't read a chapter of that book.", err);
    return false;
}

OSErr NewBookFile(FSSpec *book)
{
    static const char note[] =
        "This is a Nova book. Its chapters are the numbered Markdown files "
        "in this folder, in the order of their numbers.\r";
    long n = sizeof(note) - 1;
    short ref;
    OSErr err = FSpCreate(book, kCreator, kBookType, smSystemScript);
    if (!err && FSpOpenDF(book, fsRdWrPerm, &ref) == noErr) {
        FSWrite(ref, &n, note);
        FSClose(ref);
    }
    return err;
}

/* Is book a book folder's file that isn't there (LostBook)? */
Boolean BookFileGone(FSSpec *book)
{
    FInfo fi;
    return HasNovaExt(book->name) && FSpGetFInfo(book, &fi) == fnfErr;
}

/* Makes a book folder named like where, in where's folder, with its book
   file: *book. If it can't, nothing is left there. */
OSErr BookCreate(FSSpec *where, FSSpec *book)
{
    long dirID;
    OSErr err;
    Str63 fname;

    err = DirCreate(where->vRefNum, where->parID, where->name, &dirID);
    if (err)
        return err;
    BookFileName(where->name, fname);
    FSMakeFSSpec(where->vRefNum, dirID, fname, book);
    err = NewBookFile(book);
    if (err)
        DeleteItem(where->vRefNum, where->parID, where->name);
    return err;
}

/* ---------------------------------------------------------------- saving */

static struct {
    Boolean on;
    SegRec  *nw;        /* the chapters now, with their file names */
    long    n;
    long    k, t;       /* the first k and last t are unchanged */
    long    *pair;      /* changed chapter i: the old file it replaces, or -1 */
    FSSpec  *tmp;       /* changed chapter i: its new text */
    long    cur;        /* the changed chapter being written */
    Boolean open;
    short   ref;
    OSErr   err;
} bs;

static void FreeSave(void)
{
    if (bs.nw) free(bs.nw);
    if (bs.pair) free(bs.pair);
    if (bs.tmp) free(bs.tmp);
    bs.nw = NULL;
    bs.pair = NULL;
    bs.tmp = NULL;
    bs.on = false;
}

static void VolSaveCancel(void)
{
    long i;
    if (!bs.on)
        return;
    if (bs.open)
        FSClose(bs.ref);
    bs.open = false;
    for (i = bs.k; i < bs.n - bs.t; i++)
        if (bs.tmp[i].name[0])
            FSpDelete(&bs.tmp[i]);
    FreeSave();
}

/* Works out what has changed since the last save. */
static OSErr VolSaveBegin(void)
{
    SegRec *o = g.segs, *nw;
    long len = REnd() - rBase;
    long m = g.nSegs, n, k = 0, t = 0, d = len - g.savedLen, i, j;
    long lo = g.chgLo - rBase, hi = g.chgHi - rBase;
    Boolean *used, any = g.chgAny && hi >= 0 && lo <= len;
    FSSpec probe, *sp = RSpec();

    VolSaveCancel();
    n = Split(&nw);
    if (n < 0)
        return memFullErr;
    if (!g.rewriteAll) {
        while (k < m && k < n && o[k].start == nw[k].start && o[k].end == nw[k].end &&
               (!any || nw[k].end <= lo))
            k++;
        while (t < m - k && t < n - k &&
               o[m - 1 - t].start + d == nw[n - 1 - t].start &&
               o[m - 1 - t].end + d == nw[n - 1 - t].end &&
               (!any || nw[n - 1 - t].start >= hi))
            t++;
    }
    /* an unchanged chapter whose file has gone (renamed or thrown away
       in the Finder while the book was open) is written again */
    for (i = 0; i < k; i++)
        if (FSMakeFSSpec(sp->vRefNum, sp->parID, o[i].name, &probe) != noErr) {
            k = i;
            break;
        }
    for (i = 0; i < t; i++)
        if (FSMakeFSSpec(sp->vRefNum, sp->parID, o[m - 1 - i].name, &probe) != noErr) {
            t = i;
            break;
        }
    for (i = 0; i < k; i++)
        nw[i].known = o[i].known;
    for (i = 0; i < t; i++)
        nw[n - 1 - i].known = o[m - 1 - i].known;
    bs.nw = nw;
    bs.n = n;
    bs.k = k;
    bs.t = t;
    bs.cur = k;
    bs.open = false;
    bs.err = noErr;
    bs.pair = (long *)malloc(n * sizeof(long));
    bs.tmp = (FSSpec *)calloc(n, sizeof(FSSpec));
    used = (Boolean *)calloc(m + 1, 1);
    if (!bs.pair || !bs.tmp || !used) {
        if (used) free(used);
        FreeSave();
        return memFullErr;
    }
    bs.on = true;

    /* each changed chapter replaces the old file of the same name, or
       else the next unused old file between the unchanged ones */
    for (i = k; i < n - t; i++) {
        bs.pair[i] = -1;
        for (j = k; j < m - t; j++)
            if (!used[j] && EqualString(o[j].name, nw[i].name, false, true)) {
                bs.pair[i] = j;
                used[j] = true;
                break;
            }
    }
    j = k;
    for (i = k; i < n - t; i++) {
        if (bs.pair[i] >= 0)
            continue;
        while (j < m - t && used[j])
            j++;
        if (j < m - t) {
            bs.pair[i] = j;
            used[j++] = true;
        }
    }
    free(used);
    return noErr;
}

/* Writes changed chapters to temporary files until done (true) or
   TickCount() reaches until (0: no limit). */
static Boolean VolSaveStep(unsigned long until)
{
    while (bs.on && !bs.err && bs.cur < bs.n - bs.t) {
        SegRec *r = &bs.nw[bs.cur];
        if (!bs.open) {
            bs.err = MakeTemp(RSpec(), &bs.tmp[bs.cur]);
            if (!bs.err)
                bs.err = FSpOpenDF(&bs.tmp[bs.cur], fsRdWrPerm, &bs.ref);
            if (bs.err)
                break;
            bs.open = true;
            bs.err = WrBegin(bs.ref, rBase + r->start, rBase + TextEnd(r));
            if (bs.err)
                break;
        }
        if (!WrSome(until))
            return false;
        bs.err = WrErr();
        WrKnown(&r->known);
        FSClose(bs.ref);
        bs.open = false;
        if (bs.err)
            break;
        bs.cur++;
        if (until && TickCount() >= until)
            break;
    }
    return !bs.on || bs.err || bs.cur >= bs.n - bs.t;
}

/* Whether a chapter's file is there and locked: it can't be renamed or
   thrown away (its text can be swapped). */
static Boolean Locked(const SegRec *o)
{
    CInfoPBRec pb;
    Str63 nm;
    memset(&pb, 0, sizeof(pb));
    memcpy(nm, o->name, o->name[0] + 1);
    pb.hFileInfo.ioNamePtr = nm;
    pb.hFileInfo.ioVRefNum = RSpec()->vRefNum;
    pb.hFileInfo.ioDirID = RSpec()->parID;
    return PBGetCatInfoSync(&pb) == noErr && (pb.hFileInfo.ioFlAttrib & 1);
}

/* Renames f to name; if that is taken, to an unused "Nova move N". f is
   then where the file is. */
static OSErr RenameTo(FSSpec *f, ConstStr255Param name)
{
    FSSpec x;
    Str63 alt;
    short i;
    Str255 num;
    OSErr err;

    if (EqualString(f->name, name, true, true))
        return noErr;
    if ((err = FSpRename(f, name)) == noErr) {
        FSMakeFSSpec(f->vRefNum, f->parID, name, f);
        return noErr;
    }
    for (i = 1; i < 1000; i++) {
        NumToString(i, num);
        MakeName(alt, "\pNova move ", 10, "");
        memcpy(alt + 1 + alt[0], num + 1, num[0]);
        alt[0] += num[0];
        if (FSMakeFSSpec(f->vRefNum, f->parID, alt, &x) == fnfErr)
            break;
    }
    if (FSpRename(f, alt) == noErr)
        FSMakeFSSpec(f->vRefNum, f->parID, alt, f);
    return err;
}

/* Moves a chapter file whose text has gone to the Trash. */
void ToTrash(FSSpec *f)
{
    short tv, i;
    long tdir;
    FSSpec td;
    Str63 alt;
    Str255 num;
    OSErr err = -1;

    if (FindFolder(f->vRefNum, kTrashFolderType, kCreateFolder, &tv, &tdir) == noErr &&
        FSMakeFSSpec(tv, tdir, "\p", &td) == noErr) {
        err = FSpCatMove(f, &td);
        for (i = 2; err == dupFNErr && i < 100; i++) {
            NumToString(i, num);
            MakeName(alt, f->name, 26, " ");
            memcpy(alt + 1 + alt[0], num + 1, num[0]);
            alt[0] += num[0];
            if (FSpRename(f, alt) == noErr) {
                FSMakeFSSpec(f->vRefNum, f->parID, alt, f);
                err = FSpCatMove(f, &td);
            }
        }
    }
    if (err)
        RenameTo(f, "\pRemoved chapter");     /* kept, but not as a chapter */
}

/* Puts the new chapter files in place of the old ones. */
static OSErr VolSaveEnd(void)
{
    SegRec *o = g.segs, *nw = bs.nw;
    long m = g.nSegs, n = bs.n, k = bs.k, t = bs.t, i, j;
    short vRef = RSpec()->vRefNum;
    long dir = RSpec()->parID;
    FSSpec *fin, f;
    Boolean *kept, front;
    Str31 tn;
    OSErr err = bs.err;

    if (bs.open) {
        FSClose(bs.ref);
        bs.open = false;
    }
    if (!bs.on)
        return noErr;
    if (err) {
        VolSaveCancel();
        return err;
    }
    fin = (FSSpec *)calloc(n, sizeof(FSSpec));     /* chapter i's file now */
    kept = (Boolean *)calloc(m + 1, 1);
    if (!fin || !kept) {
        if (fin) free(fin);
        if (kept) free(kept);
        VolSaveCancel();
        return memFullErr;
    }

    /* A locked file that would have to be renamed or thrown away: nothing
       is touched, rather than leave the book half saved. */
    for (j = 0; j < m; j++) {
        if (j < k)
            i = j;
        else if (j >= m - t)
            i = n - (m - j);
        else
            for (i = n - t - 1; i >= k && bs.pair[i] != j; i--)
                ;
        if (i < k && j >= k && j < m - t)
            i = -1;                     /* its chapter has gone */
        if ((i < 0 || !EqualString(o[j].name, nw[i].name, true, true)) && Locked(&o[j])) {
            free(fin);
            free(kept);
            VolSaveCancel();
            return fLckdErr;
        }
    }

    /* An old file that another program has changed is copied before it goes;
       if it can't be, nothing is touched */
    for (j = k; j < m - t && !err; j++)
        if (FSMakeFSSpec(vRef, dir, o[j].name, &f) == noErr)
            err = KeepOutside(&f, !rSingle, &o[j].known);
    if (err) {
        free(fin);
        free(kept);
        VolSaveCancel();
        return err;
    }

    /* the changed chapters: swap each new text into its old file, or keep
       the temporary file if it replaces none */
    for (i = k; i < n - t; i++) {
        fin[i] = bs.tmp[i];
        j = bs.pair[i];
        if (j >= 0 && FSMakeFSSpec(vRef, dir, o[j].name, &f) == noErr) {
            if (FSpExchangeFiles(&bs.tmp[i], &f) == noErr) {
                FSpDelete(&bs.tmp[i]);          /* now the old text */
                fin[i] = f;
            } else {
                ToTrash(&f);                    /* can't swap here */
            }
            kept[j] = true;
        }
    }
    /* the unchanged ones keep their files */
    for (i = 0; i < k; i++) {
        FSMakeFSSpec(vRef, dir, o[i].name, &fin[i]);
        kept[i] = true;
    }
    for (i = 0; i < t; i++) {
        FSMakeFSSpec(vRef, dir, o[m - 1 - i].name, &fin[n - 1 - i]);
        kept[m - 1 - i] = true;
    }
    /* every file that changes name steps aside first: "NN~ Title.md" */
    front = HasFront();
    for (i = 0; i < n; i++)
        if (!EqualString(fin[i].name, nw[i].name, true, true)) {
            SegName(i, n, front, rBase + nw[i].start, true, tn);
            RenameTo(&fin[i], tn);
        }
    /* chapters whose text has gone */
    for (j = 0; j < m; j++)
        if (!kept[j] && FSMakeFSSpec(vRef, dir, o[j].name, &f) == noErr)
            ToTrash(&f);
    /* and the final names; a file that couldn't get its own is known by the
       one it has, so the next save finds it and tries again */
    for (i = 0; i < n; i++) {
        OSErr rerr = RenameTo(&fin[i], nw[i].name);
        if (rerr) {
            err = rerr;
            memcpy(nw[i].name, fin[i].name, fin[i].name[0] + 1);
        }
        if (i >= k && i < n - t)
            nw[i].known.date = FileDate(&fin[i]);
    }

    free(fin);
    free(kept);
    /* a book file from before ".nova" gets it now */
    if (!rSingle && !HasNovaExt(RSpec()->name)) {
        Str255 bn;
        Str63 fname;
        BookName(RSpec(), bn);
        BookFileName(bn, fname);
        if (FSpRename(RSpec(), fname) == noErr)
            FSMakeFSSpec(vRef, dir, fname, RSpec());
    }
    if (!rSingle)
        BookFileBack(RSpec());          /* if it has gone */
    if (!rSpec) {                       /* an omnibus' books: omnibus.c */
        MarkFiles(&g.spec, true, &g.mark);
        WriteState(&g.spec);
    }
    FlushVol(NULL, vRef);

    BookForget();
    g.segs = nw;
    g.nSegs = n;
    bs.nw = NULL;
    g.savedLen = REnd() - rBase;
    g.chgAny = false;
    g.rewriteAll = false;
    FreeSave();
    return err;
}

/* ---------------------------------------------------------------- saving a book, or an omnibus

   A book saves its chapters as above. An omnibus saves each of its books
   in turn, the same way: the book's part of the text, its files as last
   saved and its book file are swapped into the variables above and into
   g, and out again when it is done. The change range covers every book,
   so it is put back for each and cleared only when all are saved. */

static struct {
    Boolean on;             /* an omnibus is being saved */
    short   cur;            /* the book being saved; -1: the front matter */
    Boolean in;             /* its state is in g (VolIn) */
    Boolean any;            /* g's change range, for every book */
    long    lo, hi;
    OSErr   err;
} os;

/* Book i of the omnibus; -1: its own front matter */
static BookVol *Vol(short i)
{
    return i < 0 ? &g.lead : &g.vols[i];
}

static void VolIn(short i)
{
    BookVol *v = Vol(i);
    long base, end;
    OmniRange(i, &base, &end);
    rBase = base;
    rEnd = end;
    rSpec = &v->spec;
    rSingle = !v->folder;
    rNoFront = v->skipFront;
    g.segs = v->segs;
    g.nSegs = v->nSegs;
    g.savedLen = v->savedLen;
    g.rewriteAll = v->rewriteAll;
    g.chgAny = os.any;
    g.chgLo = os.lo;
    g.chgHi = os.hi;
    os.in = true;
}

static void VolOut(short i)
{
    BookVol *v = Vol(i);
    if (!os.in)
        return;
    os.in = false;
    v->segs = g.segs;
    v->nSegs = g.nSegs;
    v->savedLen = g.savedLen;
    v->rewriteAll = g.rewriteAll;
    g.segs = NULL;
    g.nSegs = 0;
    g.chgAny = os.any;
    g.chgLo = os.lo;
    g.chgHi = os.hi;
    RangeAll();
}

/* Starts saving book os.cur, or the next one that has anything to save. */
static void OmniNext(void)
{
    while (os.cur < g.nVols && !os.err) {
        if (os.cur < 0 && g.lead.nSegs == 0) {
            long base, end;             /* no front matter file, none written */
            OmniRange(-1, &base, &end);
            if (end <= base) {
                os.cur++;
                continue;
            }
        }
        VolIn(os.cur);
        os.err = VolSaveBegin();
        if (os.err || bs.n - bs.t > bs.k || bs.n != g.nSegs) /* something to write or rename */
            return;
        if (bs.n == bs.k + bs.t) {
            long j;                     /* nothing changed in it */
            for (j = 0; j < bs.n && EqualString(bs.nw[j].name, g.segs[j].name, true, true); j++)
                ;
            if (j < bs.n)
                return;
        }
        VolSaveCancel();
        VolOut(os.cur);
        os.cur++;
    }
}

/* Book os.cur's files are written: put them in place, count it. */
static void OmniDone(void)
{
    long base = rBase, end = REnd();
    OSErr err = VolSaveEnd();
    if (!os.err)
        os.err = err;
    if (!err && os.cur >= 0)
        OmniCounted(os.cur, CountRange(base, end));
    VolOut(os.cur);
    os.cur++;
    OmniNext();
}

OSErr BookSaveBegin(void)
{
    BookSaveCancel();
    RangeAll();
    if (!g.omni)
        return VolSaveBegin();
    os.any = g.chgAny;
    os.lo = g.chgLo;
    os.hi = g.chgHi;
    os.err = noErr;
    os.on = true;
    os.cur = g.hasLead ? -1 : 0;
    OmniNext();
    {
        OSErr err = os.err;
        if (err)
            BookSaveCancel();           /* (puts g back as it was) */
        return err;
    }
}

/* Writes changed chapters to temporary files until done (true) or
   TickCount() reaches until (0: no limit). */
Boolean BookSaveStep(unsigned long until)
{
    if (!g.omni || !os.on)
        return VolSaveStep(until);
    while (os.cur < g.nVols && !os.err) {
        if (!VolSaveStep(until))
            return false;
        if (bs.err) {
            os.err = bs.err;
            break;
        }
        OmniDone();
        if (until && TickCount() >= until)
            return os.cur >= g.nVols || os.err;
    }
    return true;
}

/* Puts the new files in place: for an omnibus, finishes every book. */
OSErr BookSaveEnd(void)
{
    OSErr err;
    if (!g.omni || !os.on)
        return VolSaveEnd();
    while (os.cur < g.nVols && !os.err) {
        VolSaveStep(0);
        if (bs.err)
            os.err = bs.err;
        else
            OmniDone();
    }
    if (os.in) {                        /* stopped by an error */
        VolSaveCancel();
        VolOut(os.cur);
    }
    err = os.err;
    os.on = false;
    if (!err) {
        g.chgAny = false;
        WriteState(&g.spec);            /* the omnibus' own: the caret */
        FlushVol(NULL, g.spec.vRefNum);
    }
    return err;
}

void BookSaveCancel(void)
{
    if (os.on && g.omni) {
        if (os.in) {
            VolSaveCancel();
            VolOut(os.cur);
        }
        os.on = false;
        return;
    }
    VolSaveCancel();
    RangeAll();
}

/* ---------------------------------------------------------------- reading an omnibus */

/* Room for need more characters at m, while the text is being read in. */
static Boolean Room(long m, long need)
{
    if (g.bufSize - 16 - m >= need)
        return true;
    g.gapStart = m;
    return BufReserve(need + 16);
}

/* Reads file fs (size bytes) into the text at *m, as BookRead does. *known:
   what it holds */
static OSErr AppendFile(FSSpec *fs, long size, long *m, long left, FileKnown *known)
{
    unsigned char *raw = (unsigned char *)malloc(size + 1);
    long len = size;
    short ref;
    OSErr err;

    if (!raw)
        return memFullErr;
    known->date = FileDate(fs);
    err = FSpOpenDF(fs, fsRdPerm, &ref);
    if (!err) {
        err = FSRead(ref, &len, raw);
        if (!err || err == eofErr)
            err = len == size ? noErr : ioErr;      /* (only part of it) */
        FSClose(ref);
    }
    if (err) {
        free(raw);
        return err;
    }
    known->size = len;
    known->sum = SumBytes(0, raw, len);
    raw = FileLetters(raw, &len);       /* UTF-8 to Mac Roman */
    if (!raw)
        return memFullErr;
    raw[len] = CR;                      /* sentinel for ImportMarkdown */
    if (g.bufSize - 16 - *m - left < len) {
        g.gapStart = *m;
        if (!BufReserve(left + len + 16)) {
            free(raw);
            return memFullErr;
        }
    }
    *m += g.script ? ImportScript(raw, len, g.buf + *m, g.bufSize - 16 - *m - left)
                   : ImportMarkdown(raw, len, g.buf + *m, g.bufSize - 16 - *m - left);
    free(raw);
    return noErr;
}

static long DataSize(FSSpec *f)
{
    CInfoPBRec pb;
    Str63 name;
    if (GetInfo(f->vRefNum, f->parID, f->name, 0, &pb, name) != noErr)
        return -1;
    return pb.hFileInfo.ioFlLgLen;
}

/* Reads the n books of an omnibus into the text, each after its title's
   paragraph (kBookMark, then the title): its chapter files as BookRead
   reads a book's, or its one file. Fills in what each book's files hold. */
Boolean OmniRead(BookVol *v, short n, BookVol *lead)
{
    FileEnt **f = (FileEnt **)calloc(n, sizeof(FileEnt *));
    long *nf = (long *)calloc(n, sizeof(long));
    long total = 0, size, i, j, m = 0, base, left;
    OSErr err = noErr;
    FSSpec fs;

    if (!f || !nf) {
        err = memFullErr;
        goto fail;
    }
    for (i = 0; i < n; i++) {
        if (v[i].folder) {
            nf[i] = ListChapters(v[i].spec.vRefNum, v[i].spec.parID, &f[i], &size,
                                 v[i].skipFront);
            if (nf[i] < 0) {
                err = memFullErr;
                goto fail;
            }
            total += size + nf[i];
        } else {
            size = DataSize(&v[i].spec);
            if (size < 0) {
                err = fnfErr;
                goto fail;
            }
            total += size;
        }
        total += v[i].title[0] + 3;
    }
    size = lead ? DataSize(&lead->spec) : -1;
    if (size > 0)
        total += size;
    /* room to write in: a sixteenth more, so a long series' text (its
       several books) needn't be copied to grow while there is room left */
    if (!BufInit(total + total / 16 + 32768) && !BufInit(total + 32768)) {
        err = memFullErr;
        goto fail;
    }
    left = total;
    if (lead) {
        /* the omnibus' own front matter: a file in the series' folder,
           perhaps not made yet; a paragraph to write in, anyway */
        lead->segs = (SegRec *)malloc(sizeof(SegRec));
        if (!lead->segs) {
            err = memFullErr;
            goto fail;
        }
        lead->nSegs = 0;
        if (size >= 0) {
            left -= size;
            err = AppendFile(&lead->spec, size, &m, left, &lead->segs[0].known);
            if (err)
                goto fail;
            lead->segs[0].start = 0;
            lead->segs[0].end = m;
            memcpy(lead->segs[0].name, lead->spec.name, lead->spec.name[0] + 1);
            lead->nSegs = 1;
        }
        lead->savedLen = m;
        lead->rewriteAll = false;
        lead->folder = false;
    }
    for (i = 0; i < n; i++) {
        BookVol *b = &v[i];
        long k = b->folder ? nf[i] : 1;
        if (!Room(m, b->title[0] + 3)) {
            err = memFullErr;
            goto fail;
        }
        if (i > 0 || lead)
            g.buf[m++] = CR;
        g.buf[m++] = kBookMark;
        for (j = 1; j <= b->title[0]; j++)
            g.buf[m++] = b->title[j] < 0x20 ? ' ' : b->title[j];
        g.buf[m++] = CR;
        left -= b->title[0] + 3;
        base = m;
        b->segs = (SegRec *)malloc((k ? k : 1) * sizeof(SegRec));
        if (!b->segs) {
            err = memFullErr;
            goto fail;
        }
        if (!b->folder) {
            size = DataSize(&b->spec);
            left -= size;
            err = AppendFile(&b->spec, size, &m, left, &b->segs[0].known);
            if (err)
                goto fail;
            b->segs[0].start = 0;
            b->segs[0].end = m - base;
            memcpy(b->segs[0].name, b->spec.name, b->spec.name[0] + 1);
        } else {
            for (j = 0; j < k; j++) {
                FSMakeFSSpec(b->spec.vRefNum, b->spec.parID, f[i][j].name, &fs);
                left -= f[i][j].size + 1;
                b->segs[j].start = m - base;
                err = AppendFile(&fs, f[i][j].size, &m, left, &b->segs[j].known);
                if (err)
                    goto fail;
                if (j < k - 1) {
                    if (!Room(m, 1)) {
                        err = memFullErr;
                        goto fail;
                    }
                    g.buf[m++] = CR;
                }
                b->segs[j].end = m - base;
                memcpy(b->segs[j].name, f[i][j].name, f[i][j].name[0] + 1);
            }
        }
        b->nSegs = k;
        b->savedLen = m - base;
        b->rewriteAll = k == 0;
        b->words = -1;
    }
    g.gapStart = m;
    g.editCount++;
    g.folderBook = true;
    BookForget();
    g.savedLen = m;
    g.chgAny = false;
    g.rewriteAll = false;

    /* as in BookRead: a book whose files don't split where its text does
       is written again whole at its first save */
    for (i = 0; i < n; i++) {
        SegRec *now;
        long c;
        if (v[i].rewriteAll || !v[i].folder)
            continue;
        OmniRange((short)i, &rBase, &rEnd);
        rSpec = &v[i].spec;
        rNoFront = v[i].skipFront;
        c = Split(&now);
        if (c != v[i].nSegs)
            v[i].rewriteAll = true;
        else
            for (j = 0; j < c; j++)
                if (now[j].start != v[i].segs[j].start || now[j].end != v[i].segs[j].end)
                    v[i].rewriteAll = true;
        if (c > 0)
            free(now);
        RangeAll();
    }
    for (i = 0; i < n; i++)
        if (f[i])
            free(f[i]);
    free(f);
    free(nf);
    return true;

fail:
    RangeAll();
    if (f) {
        for (i = 0; i < n; i++)
            if (f[i])
                free(f[i]);
        free(f);
    }
    if (nf)
        free(nf);
    for (i = 0; i < n; i++)
        if (v[i].segs) {
            free(v[i].segs);
            v[i].segs = NULL;
        }
    if (lead && lead->segs) {
        free(lead->segs);
        lead->segs = NULL;
    }
    BufInit(16384);
    if (err == memFullErr)
        NoMemory();
    else
        ErrorAlert("Nova couldn't read a book of the series.", err);
    return false;
}
