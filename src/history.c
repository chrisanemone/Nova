/*
 * history.c - Chapter > History... and Chapter > Keep This Version, as
 * NEO's chapter history: the chapter the caret is in, as it was.
 *
 * Two kinds of old version:
 *   - a day's: the chapter at the start of each day the book was open, from
 *     the daily copies backup.c keeps two weeks. In a book folder's copy
 *     the chapter is its own file, found by the title in its name and made
 *     sure of by its heading; in a single file's, the whole book is read
 *     and the chapter found by its heading. Days the chapter didn't change
 *     are left out (book folders: the files are the same).
 *   - a kept one: Keep This Version writes the chapter as it is now to a
 *     Markdown file of its own, "2026-12-16 00.31 Salt.md", in the book's
 *     Backups:Kept folder ("Nova Backups:<name> Kept" for a single file),
 *     kept until it is deleted here (to the Trash).
 * A chapter is known by its heading: one renamed has no history before.
 *
 * The window lists them, newest first, and shows the one chosen with a bar
 * beside each paragraph that is different now or gone. Restore puts it in
 * place of the chapter (one Undo), after keeping the chapter as it is, so
 * nothing is lost either way.
 */
#include "nova.h"

#define kHistoryDlg 194
#define kMaxDays    40
#define kMaxRead    (2048L * 1024)

enum { hRestore = 1, hDone, hDelete, hList, hPreview, hTitle, hInfo };

typedef struct {
    unsigned long when;         /* seconds: a day's start, or when kept */
    Boolean kept;
    Boolean whole;              /* a single file's copy: the whole book */
    FSSpec  f;
} Version;

typedef struct {
    long    s;                  /* into old */
    short   n;
    Boolean mark;               /* its paragraph is different now */
} PLine;

static Version *vs;
static short nv;
static long a0, a1;                     /* the chapter in the book now */
static Boolean front;                   /* the text before the first chapter */
static unsigned char head[256];         /* its heading line */
static short headLen;
static Str63 nameTitle;                 /* its file name's title */
static unsigned long *nowHash;          /* its paragraphs now, sorted */
static long nNow;

static unsigned char *old;              /* the version shown */
static long oldLen, oldWords, oldMarked;
static Boolean oldMissing;
static PLine *lines;
static long nLines, topLine;
static short lineH, ascent;

static DialogPtr dlg;
static ListHandle list;
static ControlHandle bar;

/* ---------------------------------------------------------------- the chapter now */

static long ChapStart(long i)
{
    return LineStart(g.chaps[i].line);
}

/* the chapter the caret is in: a0, a1 (to the next heading), front,
   head; false if there is none */
static Boolean FindChapter(void)
{
    long ci, len = BufLen(), e, bA = 0;

    RebuildChapters();
    ci = CurrentChapter();
    BackupUseBook(NULL, false);
    if (g.omni) {
        /* the caret's book: its history, and its text [bA, len) */
        short b = OmniBookAt(g.selStart);
        long k;
        if (b < 0 || b >= g.nVols)
            return false;
        OmniRange(b, &bA, &len);
        BackupUseBook(&g.vols[b].spec, g.vols[b].folder);
        if (ci >= 0 && ChapStart(ci) < bA)
            ci = -1;                    /* before its first chapter */
        if (ci < 0) {                   /* its front matter, up to that */
            for (k = 0; k < g.nChaps && ChapStart(k) < bA; k++)
                ;
            a0 = bA;
            a1 = k < g.nChaps && ChapStart(k) < len ? ChapStart(k) : len;
            front = true;
            headLen = 0;
            ChapterNameTitle(-1, nameTitle);
            return a1 > a0;
        }
    }
    front = ci < 0;
    if (front) {
        a0 = 0;
        a1 = g.nChaps ? ChapStart(0) : len;
        headLen = 0;
        ChapterNameTitle(-1, nameTitle);
    } else {
        a0 = ChapStart(ci);
        a1 = ci + 1 < g.nChaps ? ChapStart(ci + 1) : len;
        if (a1 > len)
            a1 = len;                   /* the book's end, in an omnibus */
        e = ParaEnd(a0);
        headLen = (short)(e - a0 > 255 ? 255 : e - a0);
        BufCopy(a0, headLen, head);
        ChapterNameTitle(a0, nameTitle);
    }
    return a1 > a0;
}

/* the end of the chapter's text: before the CR that ends it, if another
   chapter follows */
static long TextEnd(void)
{
    return a1 < BufLen() && a1 > a0 && BufAt(a1 - 1) == CR ? a1 - 1 : a1;
}

static unsigned long Hash(const unsigned char *p, long n)
{
    unsigned long h = 2166136261UL;
    while (n-- > 0)
        h = (h ^ *p++) * 16777619UL;
    return h;
}

static int CmpHash(const void *a, const void *b)
{
    unsigned long x = *(const unsigned long *)a, y = *(const unsigned long *)b;
    return x < y ? -1 : x > y;
}

/* the paragraphs of the chapter now, as hashes, for marking */
static void HashNow(void)
{
    long s = a0, e, end = TextEnd(), n = 0;
    unsigned char *t;

    nNow = 0;
    nowHash = NULL;
    if (end <= a0)
        return;
    t = (unsigned char *)malloc(end - a0);
    if (!t)
        return;
    BufCopy(a0, end - a0, t);
    for (e = 0; e < end - a0; e++)
        if (t[e] == CR)
            n++;
    nowHash = (unsigned long *)malloc((n + 1) * sizeof(unsigned long));
    if (nowHash) {
        for (s = 0, e = 0; e <= end - a0; e++)
            if (e == end - a0 || t[e] == CR) {
                if (e > s)
                    nowHash[nNow++] = Hash(t + s, e - s);
                s = e + 1;
            }
        qsort(nowHash, nNow, sizeof(unsigned long), CmpHash);
    }
    free(t);
}

static Boolean InNow(unsigned long h)
{
    long lo = 0, hi = nNow - 1, m;
    while (lo <= hi) {
        m = (lo + hi) / 2;
        if (nowHash[m] == h)
            return true;
        if (nowHash[m] < h)
            lo = m + 1;
        else
            hi = m - 1;
    }
    return false;
}

/* ---------------------------------------------------------------- files */

/* a file's data fork, malloc'd, with room for a sentinel after it */
static unsigned char *ReadAll(FSSpec *f, long *n)
{
    short ref;
    unsigned char *p = NULL;
    long len;

    if (FSpOpenDF(f, fsRdPerm, &ref) != noErr)
        return NULL;
    if (GetEOF(ref, &len) == noErr && len <= kMaxRead &&
        (p = (unsigned char *)malloc(len + 1)) != NULL) {
        if (FSRead(ref, &len, p) != noErr && len == 0) {
            free(p);
            p = NULL;
        }
        *n = len;
    }
    FSClose(ref);
    return p;
}

/* a Markdown file as the book holds text: Mac Roman, a paragraph a line */
static unsigned char *ReadText(FSSpec *f, long *n)
{
    unsigned char *raw = ReadAll(f, n), *out;
    long max, m;

    if (!raw)
        return NULL;
    raw = FileLetters(raw, n);
    if (!raw)
        return NULL;
    raw[*n] = CR;                       /* the sentinel ImportMarkdown wants */
    max = *n + *n / 2 + 64;             /* entities grow */
    out = (unsigned char *)malloc(max);
    if (out) {
        m = g.script ? ImportScript(raw, *n, out, max)     /* line for line */
                     : ImportMarkdown(raw, *n, out, max);
        while (!g.script && m > 0 && out[m - 1] == CR)
            m--;
        *n = m;
    }
    free(raw);
    return out;
}

/* whether the line at i of the text p (le: its end) starts a chapter:
   "# " in a book, a scene heading in a script */
static Boolean ChapLine(const unsigned char *p, long i, long le)
{
    if (g.script)
        return SceneLine(p, i, le);
    return le - i >= 2 && p[i] == '#' && p[i + 1] == ' ';
}

/* whether the text p starts with this chapter's heading (or, for the
   front matter, doesn't start with a chapter) */
static Boolean IsOurs(const unsigned char *p, long n)
{
    long e;
    for (e = 0; e < n && p[e] != CR; e++)
        ;
    if (front)
        return !ChapLine(p, 0, e);
    return e == headLen && !memcmp(p, head, headLen);
}

/* In a whole book's text, the chapter: moved to the front of p. */
static Boolean Extract(unsigned char *p, long *n)
{
    long s = -1, e = *n, i = 0, le;
    while (i < *n) {
        for (le = i; le < *n && p[le] != CR; le++)
            ;
        if (ChapLine(p, i, le)) {
            if (s >= 0) {
                e = i;
                break;
            }
            if (!front && le - i == headLen && !memcmp(p + i, head, headLen))
                s = i;
            if (front) {
                e = i;
                s = 0;
                break;
            }
        }
        i = le + 1;
    }
    if (front && s < 0)
        s = 0;
    if (s < 0)
        return false;
    while (e > s && p[e - 1] == CR)
        e--;
    memmove(p, p + s, e - s);
    *n = e - s;
    return true;
}

/* the title part of a chapter or kept file's name: after its number (or
   date and time) and before ".md" */
static Boolean NameTitle(ConstStr255Param name, Boolean kept, Str63 out)
{
    short i = 1, n = name[0];
    if (n < 4 || name[n - 2] != '.' || (name[n - 1] | 0x20) != 'm' || (name[n] | 0x20) != 'd')
        return false;
    n -= 3;
    if (kept) {
        if (n < 17)
            return false;
        i = 18;                         /* "2026-12-16 00.31 " */
        if (name[17] == '.')
            i = 21;                     /* "2026-12-16 00.31.05 " */
    } else {
        while (i <= n && name[i] >= '0' && name[i] <= '9')
            i++;
        if (i == 1)
            return false;
        if (i <= n && name[i] == '~')
            i++;
        if (i > n || name[i] != ' ')
            return false;
        i++;
    }
    out[0] = (unsigned char)(n - i + 1);
    memcpy(out + 1, name + i, out[0]);
    return true;
}

/* whether a file of that title can be this chapter's (its title may have
   been cut shorter) */
static Boolean TitleFits(ConstStr255Param t)
{
    Str63 a;
    if (t[0] == 0 || t[0] > nameTitle[0])
        return false;
    memcpy(a, nameTitle, nameTitle[0] + 1);
    a[0] = t[0];
    return EqualString(a, t, false, true);
}

static void Add(Version *v)
{
    Version *nvs;
    if (nv % 16 == 0) {
        nvs = (Version *)realloc(vs, (nv + 16) * sizeof(Version));
        if (!nvs)
            return;
        vs = nvs;
    }
    vs[nv++] = *v;
}

/* the versions kept of this chapter */
/* When a kept version was kept: its name says ("2026-12-16 00.31 "); the
   file's own date is lost when a book is copied by way of some servers. */
static unsigned long KeptWhen(ConstStr255Param name, unsigned long made)
{
    static const unsigned char at[] = { 1, 6, 9, 12, 15, 18 };
    DateTimeRec d;
    short v[6], i, k;

    memset(&d, 0, sizeof(d));
    for (i = 0; i < 6; i++) {
        short n = i ? 2 : 4;
        v[i] = 0;
        if (i == 5 && (name[0] < 20 || name[17] != '.'))
            break;                      /* no seconds in it */
        for (k = at[i]; k < at[i] + n; k++) {
            if (k > name[0] || name[k] < '0' || name[k] > '9')
                return made;
            v[i] = v[i] * 10 + name[k] - '0';
        }
    }
    if (v[0] < 1904 || v[0] > 2039 || v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 ||
        v[3] > 23 || v[4] > 59 || v[5] > 59)
        return made;
    d.year = v[0]; d.month = v[1]; d.day = v[2]; d.hour = v[3]; d.minute = v[4]; d.second = v[5];
    DateToSeconds(&d, &made);
    return made;
}

static void ListKept(void)
{
    short vRef, i;
    long dir;
    CInfoPBRec pb;
    Str63 name, t;
    Version v;
    unsigned char *p;
    long n;

    if (BackupKeptDir(false, &vRef, &dir) != noErr)
        return;
    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRef;
        pb.hFileInfo.ioDirID = dir;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            break;
        if ((pb.hFileInfo.ioFlAttrib & ioDirMask) || !NameTitle(name, true, t) || !TitleFits(t))
            continue;
        memset(&v, 0, sizeof(v));
        v.kept = true;
        v.when = KeptWhen(name, pb.hFileInfo.ioFlCrDat);
        FSMakeFSSpec(vRef, dir, name, &v.f);
        if ((p = ReadText(&v.f, &n)) != NULL) {     /* make sure: its heading */
            if (IsOurs(p, n))
                Add(&v);
            free(p);
        }
    }
}

/* in a book folder's daily copy, the chapter's file */
static Boolean FindInDay(BackupRef *b, FSSpec *f)
{
    short i;
    CInfoPBRec pb;
    Str63 name, t;
    unsigned char *p;
    long n;
    Boolean ok;

    for (i = 1; ; i++) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = b->vRef;
        pb.hFileInfo.ioDirID = b->dir;
        pb.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != noErr)
            return false;
        if ((pb.hFileInfo.ioFlAttrib & ioDirMask) || !NameTitle(name, false, t) || !TitleFits(t))
            continue;
        if (front && !(name[1] == '0' && name[2] == '0'))
            continue;
        FSMakeFSSpec(b->vRef, b->dir, name, f);
        if ((p = ReadText(f, &n)) == NULL)
            continue;
        ok = IsOurs(p, n);
        free(p);
        if (ok)
            return true;
    }
}

static int CmpDay(const void *a, const void *b)
{
    unsigned long x = ((const BackupRef *)a)->day, y = ((const BackupRef *)b)->day;
    return x < y ? 1 : x > y ? -1 : 0;     /* newest first */
}

static int CmpWhen(const void *a, const void *b)
{
    unsigned long x = ((const Version *)a)->when, y = ((const Version *)b)->when;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* the days' versions; a book folder's only where the file changed */
static void ListDays(void)
{
    BackupRef *b;
    short nb, i;
    Version v;
    unsigned char *p;
    long n;
    unsigned long h, lastHash = 0;
    Boolean any = false;

    b = (BackupRef *)malloc(kMaxDays * sizeof(BackupRef));
    if (!b)
        return;
    nb = BackupDays(b, kMaxDays);
    qsort(b, nb, sizeof(BackupRef), CmpDay);
    for (i = nb - 1; i >= 0; i--) {     /* oldest first, to see changes */
        memset(&v, 0, sizeof(v));
        v.when = b[i].day * 86400UL;
        if (b[i].dir == 0) {
            v.whole = true;
            v.f = b[i].file;
            Add(&v);
            continue;
        }
        if (!FindInDay(&b[i], &v.f))
            continue;
        if ((p = ReadAll(&v.f, &n)) == NULL)
            continue;
        h = Hash(p, n);
        free(p);
        if (any && h == lastHash)
            continue;                   /* the same as the day before */
        any = true;
        lastHash = h;
        Add(&v);
    }
    free(b);
}

/* ---------------------------------------------------------------- the version shown */

static void FreeOld(void)
{
    if (old)
        free(old);
    if (lines)
        free(lines);
    old = NULL;
    lines = NULL;
    oldLen = nLines = topLine = oldWords = oldMarked = 0;
    oldMissing = false;
}

static Boolean AddLine(long s, long n, Boolean mark)
{
    PLine *nl;
    if (nLines % 256 == 0) {
        nl = (PLine *)realloc(lines, (nLines + 256) * sizeof(PLine));
        if (!nl)
            return false;
        lines = nl;
    }
    lines[nLines].s = s;
    lines[nLines].n = (short)n;
    lines[nLines].mark = mark;
    nLines++;
    return true;
}

/* old's paragraphs broken into lines width wide, each marked if it isn't
   in the chapter now */
static void Wrap(short width)
{
    long s = 0, e, i, brk;
    short w;
    Boolean mark, in = false;

    oldWords = oldMarked = 0;
    for (i = 0; i < oldLen; i++) {
        unsigned char c = old[i];
        Boolean letter = c > ' ' && c != CR;
        if (letter && !in)
            oldWords++;
        in = letter;
    }
    while (s <= oldLen) {
        for (e = s; e < oldLen && old[e] != CR; e++)
            ;
        mark = e > s && !InNow(Hash(old + s, e - s));
        if (mark)
            oldMarked++;
        if (e == s && !AddLine(s, 0, false))
            return;
        while (s < e) {                 /* as much as fits, broken at a space */
            w = 0;
            brk = -1;
            for (i = s; i < e; i++) {
                w += CharWidth(old[i]);
                if (w > width)
                    break;
                if (old[i] == ' ')
                    brk = i;
            }
            if (i < e && brk > s)
                i = brk + 1;
            else if (i == s)
                i = s + 1;
            if (!AddLine(s, i - s, mark))
                return;
            s = i;
        }
        s = e + 1;
    }
}

static void ItemRect(short item, Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(dlg, item, &type, &h, r);
}

static short VisLines(void)
{
    Rect r;
    ItemRect(hPreview, &r);
    return (r.bottom - r.top - 6) / lineH;
}

static long Selected(void)
{
    Cell c;
    SetPt(&c, 0, 0);
    return LGetSelect(true, &c, list) ? c.v : -1;
}

/* the version k into old, laid out */
static void Load(long k)
{
    Rect r;
    long max;

    FreeOld();
    if (k < 0 || k >= nv)
        return;
    SetWatch();
    old = ReadText(&vs[k].f, &oldLen);
    if (old && vs[k].whole && !Extract(old, &oldLen)) {
        free(old);
        old = NULL;
    }
    oldMissing = old == NULL;
    if (old) {
        ItemRect(hPreview, &r);
        TextFont(kFontIDGeneva);
        TextSize(10);
        Wrap(r.right - r.left - 15 - 14);
    }
    max = nLines - VisLines();
    SetControlMaximum(bar, max > 0 ? (max > 32000 ? 32000 : max) : 0);
    SetControlValue(bar, 0);
    InitCursor();
}

static void DrawPreview(void)
{
    Rect r, in, m;
    long i;
    short y, vis;
    RgnHandle was = NewRgn();

    ItemRect(hPreview, &r);
    r.right -= 15;
    EraseRect(&r);
    FrameRect(&r);
    in = r;
    InsetRect(&in, 1, 1);
    GetClip(was);
    ClipRect(&in);
    TextFont(kFontIDGeneva);
    TextSize(10);
    TextFace(0);
    if (nv == 0 || oldMissing) {
        static const char none[] =
            "No earlier versions of this chapter yet. Nova keeps the chapter as it was at "
            "the start of each day you write, for two weeks, and Chapter > Keep This "
            "Version keeps it as it is now until you delete it.";
        static const char gone[] =
            "This chapter isn't in that day's copy of the book. It may have had another "
            "title then.";
        static const char sNone[] =
            "No earlier versions of this scene yet. Nova keeps the script as it was at "
            "the start of each day you write, for two weeks, and Scene > Keep This "
            "Version keeps the scene as it is now until you delete it.";
        static const char sGone[] =
            "This scene isn't in that day's copy of the script. It may have had another "
            "heading then.";
        InsetRect(&in, 6, 4);
        if (nv == 0)
            TETextBox(g.script ? sNone : none, (g.script ? sizeof(sNone) : sizeof(none)) - 1,
                      &in, teFlushLeft);
        else
            TETextBox(g.script ? sGone : gone, (g.script ? sizeof(sGone) : sizeof(gone)) - 1,
                      &in, teFlushLeft);
    } else {
        vis = VisLines();
        y = r.top + 3 + ascent;
        for (i = topLine; i < nLines && i < topLine + vis + 1; i++, y += lineH) {
            if (lines[i].mark) {
                SetRect(&m, r.left + 4, y - ascent, r.left + 7, y - ascent + lineH);
                FillRect(&m, &qd.black);
            }
            MoveTo(r.left + 12, y);
            DrawText(old + lines[i].s, 0, lines[i].n);
        }
    }
    SetClip(was);
    DisposeRgn(was);
}

static void AddStr(Str255 s, const char *t)
{
    while (*t && s[0] < 255)
        s[++s[0]] = (unsigned char)*t++;
}

static void AddNum(Str255 s, long n)      /* with commas: 2,638 */
{
    char tmp[16];
    short len = 0, digits = 0;
    do {
        if (digits && digits % 3 == 0)
            tmp[len++] = ',';
        tmp[len++] = (char)('0' + n % 10);
        n /= 10;
        digits++;
    } while (n > 0);
    while (len > 0 && s[0] < 255)
        s[++s[0]] = (unsigned char)tmp[--len];
}

static void DrawInfo(void)
{
    Rect r, m;
    Str255 s;

    ItemRect(hInfo, &r);
    EraseRect(&r);
    if (!old)
        return;
    TextFont(kFontIDGeneva);
    TextSize(9);
    s[0] = 0;
    AddNum(s, oldWords);
    AddStr(s, oldWords == 1 ? " word. " : " words. ");
    if (oldMarked == 0)
        AddStr(s, "The same as now.");
    else {
        AddNum(s, oldMarked);
        AddStr(s, oldMarked == 1 ? " paragraph" : " paragraphs");
        AddStr(s, " marked: different now, or gone.");
    }
    if (oldMarked) {
        SetRect(&m, r.left + 4, r.top + 2, r.left + 7, r.top + 12);
        FillRect(&m, &qd.black);
    }
    MoveTo(r.left + 12, r.top + 10);
    DrawString(s);
    TextSize(10);                       /* the list's, kept in the port */
}

/* ---------------------------------------------------------------- the window */

static void ShowButtons(void)
{
    short type;
    Handle h;
    Rect r;
    long k = Selected();
    GetDialogItem(dlg, hRestore, &type, &h, &r);
    HiliteControl((ControlHandle)h, k >= 0 && old && !g.readOnly ? 0 : 255);
    GetDialogItem(dlg, hDelete, &type, &h, &r);
    HiliteControl((ControlHandle)h, k >= 0 && vs[k].kept ? 0 : 255);
}

static void Choose(void)
{
    Load(Selected());
    DrawPreview();
    DrawInfo();
    ShowButtons();
}

static pascal void DrawItem(DialogPtr d, short item)
{
    Rect r;
    (void)d;
    if (item == hList) {
        ItemRect(hList, &r);
        r.right -= 15;
        EraseRect(&r);                  /* rows that have gone, too */
        r.right += 15;
        TextFont(kFontIDGeneva);        /* the list draws in the port's */
        TextSize(10);
        LUpdate(((GrafPtr)dlg)->visRgn, list);
        InsetRect(&r, -1, -1);
        FrameRect(&r);
    } else if (item == hInfo)
        DrawInfo();
    else
        DrawPreview();
}

static void PvScrollTo(long t)
{
    long max = GetControlMaximum(bar);
    if (t > max)
        t = max;
    if (t < 0)
        t = 0;
    if (t == topLine)
        return;
    topLine = t;
    SetControlValue(bar, (short)t);
    DrawPreview();
}

static pascal void BarAction(ControlHandle c, short part)
{
    long page = VisLines() - 1;
    (void)c;
    switch (part) {
    case kControlUpButtonPart:   PvScrollTo(topLine - 1); break;
    case kControlDownButtonPart: PvScrollTo(topLine + 1); break;
    case kControlPageUpPart:     PvScrollTo(topLine - page); break;
    case kControlPageDownPart:   PvScrollTo(topLine + page); break;
    }
}

static pascal Boolean Filter(DialogPtr d, EventRecord *ev, short *item)
{
    static ControlActionUPP actionUPP;
    ModalFilterUPP std;
    ControlHandle c;
    Rect r;
    Point p;
    long before;
    short part;

    if (!actionUPP)
        actionUPP = NewControlActionUPP(BarAction);
    if (ev->what == mouseDown && FrontWindow() == d) {
        p = ev->where;
        SetPort(d);
        GlobalToLocal(&p);
        ItemRect(hList, &r);
        if (PtInRect(p, &r)) {
            before = Selected();
            LClick(p, ev->modifiers, list);
            if (Selected() != before)
                Choose();
            *item = hList;
            return true;
        }
        part = FindControl(p, d, &c);
        if (c == bar && part) {
            if (part == kControlIndicatorPart) {
                TrackControl(c, p, NULL);
                topLine = -1;
                PvScrollTo(GetControlValue(c));
            } else
                TrackControl(c, p, actionUPP);
            *item = hPreview;
            return true;
        }
    }
    if (ev->what == keyDown && FrontWindow() == d) {
        unsigned char k = ev->message & charCodeMask;
        long s = Selected();
        Cell cell;
        if ((k == kUpArrowCharCode && s > 0) || (k == kDownArrowCharCode && s >= 0 && s < nv - 1)) {
            SetPt(&cell, 0, (short)s);
            LSetSelect(false, cell, list);
            cell.v += k == kUpArrowCharCode ? -1 : 1;
            LSetSelect(true, cell, list);
            LAutoScroll(list);
            Choose();
            *item = hList;
            return true;
        }
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

/* a date without its weekday ("Dec 16, 2026"), to fit the list */
static void AddDate(Str255 t, unsigned long secs)
{
    Str255 d;
    short i, from = 1;
    DateString((long)secs, abbrevDate, d, NULL);
    for (i = 1; i < d[0]; i++)
        if (d[i] == ',' && d[i + 1] == ' ') {
            from = i + 2;
            break;
        }
    if (from > d[0] - 4)
        from = 1;                       /* not as expected: all of it */
    memcpy(t + 1 + t[0], d + from, d[0] - from + 1);
    t[0] += d[0] - from + 1;
}

static void Label(Version *v, Str255 t)
{
    Str255 d;
    t[0] = 0;
    if (v->kept) {
        AddStr(t, "Kept ");
        AddDate(t, v->when);
        AddStr(t, ", ");
        TimeString((long)v->when, false, d, NULL);
        memcpy(t + 1 + t[0], d + 1, d[0]);
        t[0] += d[0];
    } else {
        AddStr(t, "Start of ");
        AddDate(t, v->when + 43200UL);
    }
}

static void FillList(short sel)
{
    short i;
    Cell c;
    Str255 t;

    LSetDrawingMode(false, list);
    LDelRow(0, 0, list);
    if (nv > 0)
        LAddRow(nv, 0, list);
    for (i = 0; i < nv; i++) {
        Label(&vs[i], t);
        SetPt(&c, 0, i);
        LSetCell(t + 1, t[0], c, list);
    }
    if (sel >= nv)
        sel = nv - 1;
    if (sel >= 0) {
        SetPt(&c, 0, sel);
        LSetSelect(true, c, list);
        LAutoScroll(list);
    }
    LSetDrawingMode(true, list);
}

static void Forget(void)
{
    FreeOld();
    if (vs)
        free(vs);
    if (nowHash)
        free(nowHash);
    vs = NULL;
    nowHash = NULL;
    nv = 0;
    nNow = 0;
}

/* ---------------------------------------------------------------- keeping */

/* "2026-12-16 00.31 " */
static void Stamp(unsigned long secs, Boolean seconds, Str63 out)
{
    DateTimeRec d;
    short v[6], i, k = 0, n = seconds ? 6 : 5;
    static const char sep[] = "-- ..";
    SecondsToDate(secs, &d);
    v[0] = d.year; v[1] = d.month; v[2] = d.day; v[3] = d.hour; v[4] = d.minute; v[5] = d.second;
    for (i = 0; i < n; i++) {
        if (i == 0) {
            out[++k] = '0' + v[0] / 1000;
            out[++k] = '0' + v[0] / 100 % 10;
        }
        out[++k] = '0' + v[i] / 10 % 10;
        out[++k] = '0' + v[i] % 10;
        if (i < n - 1)
            out[++k] = sep[i];
    }
    out[++k] = ' ';
    out[0] = (unsigned char)k;
}

/* The chapter as it is now into a file of its own; noErr, or why not */
static OSErr Keep(void)
{
    short vRef, ref, pass;
    long dir;
    unsigned long now;
    Str63 name;
    FSSpec f;
    OSErr err;

    if ((err = BackupKeptDir(true, &vRef, &dir)) != noErr)
        return err;
    GetDateTime(&now);
    for (pass = 0; pass < 2; pass++) {
        Stamp(now, pass == 1, name);
        {
            Str63 t;
            short room = 31 - name[0] - 3;
            memcpy(t, nameTitle, nameTitle[0] + 1);
            if (t[0] > room)
                t[0] = (unsigned char)room;
            memcpy(name + 1 + name[0], t + 1, t[0]);
            name[0] += t[0];
            memcpy(name + 1 + name[0], ".md", 3);
            name[0] += 3;
        }
        err = FSMakeFSSpec(vRef, dir, name, &f);
        if (err == fnfErr)
            break;
    }
    if (err != fnfErr)
        return err ? err : dupFNErr;
    if ((err = FSpCreate(&f, kCreator, kDocType, smSystemScript)) != noErr)
        return err;
    if ((err = FSpOpenDF(&f, fsRdWrPerm, &ref)) != noErr) {
        FSpDelete(&f);
        return err;
    }
    if (WrBegin(ref, a0, TextEnd()) == noErr)
        WrSome(0);
    err = WrErr();
    FSClose(ref);
    if (err)
        FSpDelete(&f);
    FlushVol(NULL, vRef);
    return err;
}

static Boolean Ready(void)
{
    if (!g.win)
        return false;
    if (!g.hasFile) {
        ErrorAlert("Save the book first: its history is kept in a folder beside it.", 0);
        return false;
    }
    if (!FindChapter()) {
        SysBeep(10);
        return false;
    }
    return true;
}

/* Chapter > Keep This Version */
void KeepVersion(void)
{
    OSErr err;
    if (!Ready())
        return;
    SetWatch();
    err = Keep();
    InitCursor();
    if (err)
        ErrorAlert(g.script ? "Nova couldn't keep a copy of the scene."
                            : "Nova couldn't keep a copy of the chapter.", err);
    else
        NoteAlert(195, NULL);           /* kept: History lists it */
}

/* ---------------------------------------------------------------- restoring */

static void Restore(void)
{
    OSErr err;
    long end;

    SetWatch();
    err = Keep();                       /* the chapter as it is, first */
    InitCursor();
    if (err) {
        ErrorAlert(g.script ? "Nova couldn't keep a copy of the scene as it is, so it hasn't "
                              "put the old version back."
                            : "Nova couldn't keep a copy of the chapter as it is, so it hasn't "
                              "put the old version back.", err);
        return;
    }
    end = TextEnd();
    CloseTyping();
    if (!EditReplace(a0, end - a0, old, oldLen, a0, false))
        return;
    CloseTyping();
    SetSel(a0, a0);
    g.anchor = a0;
    EnsureVisible(a0);
    DrawStatus(false);
}

/* Chapter > History... */
void ShowHistory(void)
{
    short item, type;
    Handle h;
    Rect r, view, bounds;
    Point cell;
    UserItemUPP drawUPP;
    ModalFilterUPP filterUPP;
    FontInfo fi;
    Str255 t;
    long k;
    Boolean restore = false;

    if (!Ready())
        return;
    SetWatch();
    HashNow();
    ListKept();
    ListDays();
    qsort(vs, nv, sizeof(Version), CmpWhen);
    dlg = GetNewDialog(kHistoryDlg, NULL, (WindowPtr)-1);
    if (!dlg) {
        Forget();
        InitCursor();
        return;
    }
    SetPort(dlg);
    t[0] = 0;
    AddStr(t, "History of \xD2");
    if (front)
        AddStr(t, g.script ? "Opening" : "Front Matter");
    else {
        short i = 0;
        while (i < headLen && (head[i] == '#' || head[i] == ' '))
            i++;
        if (t[0] + headLen - i < 250) {
            memcpy(t + 1 + t[0], head + i, headLen - i);
            t[0] += headLen - i;
        }
    }
    AddStr(t, "\xD3");
    GetDialogItem(dlg, hTitle, &type, &h, &r);
    SetDialogItemText(h, t);
    drawUPP = NewUserItemUPP(DrawItem);
    filterUPP = NewModalFilterUPP(Filter);
    GetDialogItem(dlg, hList, &type, &h, &r);
    SetDialogItem(dlg, hList, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, hPreview, &type, &h, &r);
    SetDialogItem(dlg, hPreview, type, (Handle)drawUPP, &r);
    r.left = r.right - 16;
    bar = NewControl(dlg, &r, "\p", true, 0, 0, 0, scrollBarProc, 0);
    GetDialogItem(dlg, hInfo, &type, &h, &r);
    SetDialogItem(dlg, hInfo, type, (Handle)drawUPP, &r);

    TextFont(kFontIDGeneva);
    TextSize(10);
    GetFontInfo(&fi);
    lineH = fi.ascent + fi.descent + fi.leading + 1;
    ascent = fi.ascent;
    ItemRect(hList, &view);
    view.right -= 15;
    SetRect(&bounds, 0, 0, 1, 0);
    SetPt(&cell, view.right - view.left, 15);
    list = LNew(&view, &bounds, cell, 0, dlg, true, false, false, true);
    if (!list) {
        LeavePort(dlg);
        DisposeDialog(dlg);
        Forget();
        InitCursor();
        return;
    }
    (**list).selFlags = lOnlyOne;
    FillList(0);
    Load(Selected());
    SetDialogDefaultItem(dlg, hDone);
    SetDialogCancelItem(dlg, hDone);
    ShowButtons();
    ShowWindow(dlg);
    InitCursor();

    for (;;) {
        ModalDialog(filterUPP, &item);
        k = Selected();
        if (item == hDone)
            break;
        if (item == hRestore && k >= 0 && old) {
            restore = true;
            break;
        }
        if (item == hDelete && k >= 0 && vs[k].kept) {
            FSSpec f = vs[k].f;
            ToTrash(&f);
            memmove(&vs[k], &vs[k + 1], (nv - k - 1) * sizeof(Version));
            nv--;
            SetPort(dlg);
            FillList((short)k);
            ItemRect(hList, &r);
            InsetRect(&r, -1, -1);
            InvalRect(&r);
            Choose();
        }
    }
    LDispose(list);
    list = NULL;
    LeavePort(dlg);
    DisposeDialog(dlg);
    dlg = NULL;
    bar = NULL;
    DisposeUserItemUPP(drawUPP);
    DisposeModalFilterUPP(filterUPP);
    if (g.win)
        SetPort(g.win);
    if (restore)
        Restore();
    Forget();
}
