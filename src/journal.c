/*
 * journal.c - the book's journal: dated entries about the writing, kept
 * in a plain Markdown file beside the chapters ("Journal.md" in a book or
 * script folder, "<name> Journal.md" beside a single file). Never printed
 * or exported with the book.
 *
 * The file, newest first:
 *
 *   ## Sat, Dec 19, 2026 6:05 PM
 *   Mood: restless
 *   Listening to: Kind of Blue
 *   *812 words today, in 3. The Harbour*
 *
 *   The entry itself, as typed.
 *
 * An entry starts with its "## " line; the lines up to the first blank
 * line are its notes (Mood, Listening to, and the line Nova fills in when
 * the entry is made); the rest, up to the next "## " line, is the entry.
 * A line of the entry that starts with "##" is written "\##" so it doesn't
 * start an entry of its own (Markdown shows it as "##").
 *
 * Book > Journal... opens the window: the entries on the left, the one
 * picked on the right, editable. An entry is saved when another is picked
 * or the window closes; a new entry left blank is not kept.
 */
#include "nova.h"
#include <Lists.h>

enum { jDone = 1, jNew, jDelete, jList, jHead, jMoodLabel, jMood, jMusicLabel, jMusic, jBody, jMarks };

Boolean gJournalMarks;              /* Show Markdown, kept in the preferences */

#define kBodyMax 32000

static const char kIntro[] =
    "<!-- The journal kept with this book, newest entry first. Each entry "
    "starts with a \"## \" line holding its date. -->\r\r";

typedef struct {
    long at, end;       /* "## " .. the next entry */
    long hA, hB;        /* the date */
    long xA, xB;        /* the notes, up to the blank line */
    long mA, mB, lA, lB;/* Mood:, Listening to: */
    long iA, iB;        /* the first other note (Nova's line) */
    long bA, bB;        /* the entry */
} Ent;

static unsigned char *fbuf;
static long flen;
static Ent *el;
static long ne;

static FSSpec jf;
static short jBook = -1;

static DialogPtr dlg;
static ListHandle list;
static TEHandle te;
static ControlHandle bar;
static Boolean inBody, fresh, locked;
static long cur = -1;               /* the row shown */
static Str255 curHead, curInfo;     /* what's drawn above Mood */
static Str255 freshHead, freshInfo; /* the new entry's, not saved yet */
static unsigned char *rawBody;      /* the row's entry as it was, Markdown */
static long rawLen;
static Boolean edited;              /* the entry has been changed since */
static short jLH;                   /* the entry's line height */

/* ---------------------------------------------------------------- the file */

static Boolean JournalSpec(FSSpec *f)
{
    OSErr err;
    FSSpec *spec = &g.spec;
    Boolean folder = g.folderBook;

    if (!g.hasFile)
        return false;
    jBook = -1;
    if (g.omni) {
        jBook = OmniBookAt(g.selStart);
        if (jBook < 0 || jBook >= g.nVols)
            return false;
        spec = &g.vols[jBook].spec;
        folder = g.vols[jBook].folder;
    }
    if (folder)
        err = FSMakeFSSpec(spec->vRefNum, spec->parID, "\pJournal.md", f);
    else
        err = Companion(spec, " Journal.md", f);
    return err == noErr || err == fnfErr;
}

static void Forget(void)
{
    if (fbuf)
        free(fbuf);
    if (el)
        free(el);
    fbuf = NULL;
    el = NULL;
    flen = ne = 0;
}

static long LineEnd(long i)
{
    while (i < flen && fbuf[i] != CR)
        i++;
    return i;
}

static Boolean HeadAt(long i)
{
    return flen - i >= 3 && fbuf[i] == '#' && fbuf[i + 1] == '#' && fbuf[i + 2] == ' ';
}

/* "key" (ending in ':') at i, its value after any spaces into [a, b) */
static Boolean Note(long i, long e, const char *key, long *a, long *b)
{
    long k = strlen(key);
    if (i + k > e || memcmp(fbuf + i, key, k) != 0)
        return false;
    i += k;
    while (i < e && fbuf[i] == ' ')
        i++;
    *a = i;
    *b = e;
    return true;
}

static void Parse(void)
{
    long i, cap = 0, j, e, k;
    Ent *nl, *t;

    ne = 0;
    for (i = 0; i < flen; i = LineEnd(i) + 1) {
        if (!HeadAt(i))
            continue;
        if (ne == cap) {
            nl = (Ent *)realloc(el, (cap = cap ? cap * 2 : 16) * sizeof(Ent));
            if (!nl)
                break;
            el = nl;
        }
        t = &el[ne++];
        memset(t, 0, sizeof(*t));
        t->at = i;
    }
    for (k = 0; k < ne; k++) {
        t = &el[k];
        t->end = k + 1 < ne ? el[k + 1].at : flen;
        t->hA = t->at + 3;
        t->hB = LineEnd(t->at);
        if (t->hB > t->end)
            t->hB = t->end;
        while (t->hB > t->hA && fbuf[t->hB - 1] == ' ')
            t->hB--;
        j = LineEnd(t->at) + 1;
        if (j > t->end)
            j = t->end;
        t->xA = j;
        t->iA = t->iB = -1;
        while (j < t->end && fbuf[j] != CR) {
            e = LineEnd(j);
            if (e > t->end)
                e = t->end;
            if (!Note(j, e, "Mood:", &t->mA, &t->mB) &&
                !Note(j, e, "Listening to:", &t->lA, &t->lB) && t->iA < 0) {
                t->iA = j;
                t->iB = e;
            }
            j = e + 1;
        }
        if (j > t->end)
            j = t->end;
        t->xB = j;
        t->bA = j < t->end ? j + 1 : t->end;     /* past the blank line */
        t->bB = t->end;
        while (t->bB > t->bA && fbuf[t->bB - 1] == CR)
            t->bB--;
    }
}

static OSErr Load(void)
{
    short ref;
    OSErr err;
    long n;

    Forget();
    err = FSpOpenDF(&jf, fsRdPerm, &ref);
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

/* ---------------------------------------------------------------- an entry */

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

static void Span(long a, long b, Str255 s)
{
    long n = a >= 0 && b > a ? b - a : 0;
    if (n > 255)
        n = 255;
    memcpy(s + 1, fbuf + a, n);
    s[0] = (unsigned char)n;
}

static void Append(Str255 s, const unsigned char *p, long n)
{
    if (n > 255 - s[0])
        n = 255 - s[0];
    memcpy(s + 1 + s[0], p, n);
    s[0] += (unsigned char)n;
}

static void AppendC(Str255 s, const char *c)
{
    Append(s, (const unsigned char *)c, strlen(c));
}

/* the body text t (n characters, as typed) into out, "##" lines escaped */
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

/* the body as typed, from [a, b) of the file, into out */
static long Unescape(long a, long b, unsigned char *out)
{
    long o = 0, j;
    Boolean start = true;
    for (; a < b; a++) {
        if (start && fbuf[a] == '\\') {
            for (j = a; j < b && fbuf[j] == '\\'; j++)
                ;
            if (j + 1 < b && fbuf[j] == '#' && fbuf[j + 1] == '#')
                a++;
        }
        out[o++] = fbuf[a];
        start = fbuf[a] == CR;
    }
    return o;
}

static void NowHead(Str255 head)
{
    unsigned long now;
    Str255 t;
    GetDateTime(&now);
    IUDateString(now, abbrevDate, head);
    IUTimeString(now, false, t);
    AppendC(head, " ");
    Append(head, t + 1, t[0]);
}

/* "812 words today, in 3. The Harbour" */
static void MakeInfo(Str255 s)
{
    long w = TodayWords(), ch = CurrentChapter();
    Str255 num, lab;

    if (w == 0)
        PStrFromC(s, "No words yet today");
    else {
        NumToString(w, num);
        memcpy(s, num, num[0] + 1);
        AppendC(s, w == 1 ? " word today" : " words today");
    }
    if (ch >= 0 && ch < g.nChaps) {
        ChapterLabel(ch, lab);
        AppendC(s, ", in ");
        Append(s, lab + 1, lab[0]);
    }
}

/* the note shown without its Markdown "*...*" */
static void Plain(Str255 s)
{
    if (s[0] >= 2 && (s[1] == '*' || s[1] == '_') && s[s[0]] == s[1]) {
        memmove(s + 1, s + 2, s[0] - 2);
        s[0] -= 2;
    }
}

/* ---------------------------------------------------------------- styles

   With Show Markdown off, the entry is shown with its *italic*, **bold**
   and _underline_ as styles and without the marks, and written back with
   marks when saved. A mark counts only where Nova's page would take it:
   against a word on its inside, closed in the same paragraph. Other marks
   stay as typed; a * or _ typed as itself is saved as \* or \_. */

static Boolean WordChar(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80;
}

static Boolean Gap(unsigned char c)
{
    return c == ' ' || c == '\t' || c == CR;
}

static Boolean Escaped(unsigned char c)
{
    return c == '\\' || c == '*' || c == '_';
}

/* a closing run of ch (at least k) after j in its paragraph */
static Boolean Closer(const unsigned char *m, long n, long j, unsigned char ch, long k)
{
    long r;
    for (; j < n && m[j] != CR; j++) {
        if (m[j] == '\\') {
            j++;
            continue;
        }
        if (m[j] != ch)
            continue;
        for (r = j; r < n && m[r] == ch; r++)
            ;
        if (r - j >= k && !Gap(m[j - 1]) && (ch != '_' || r >= n || !WordChar(m[r])))
            return true;
        j = r - 1;
    }
    return false;
}

/* Markdown m (n characters) as text without its marks into out, each
   letter's face into face; the text's length */
long JInline(const unsigned char *m, long n, unsigned char *out, unsigned char *face)
{
    long i = 0, o = 0, k, r;
    unsigned char cur = 0, bits, c;
    Boolean in, outside;

    while (i < n) {
        c = m[i];
        if (c == CR) {
            cur = 0;
            out[o] = c;
            face[o++] = 0;
            i++;
            continue;
        }
        if (c == '\\' && i + 1 < n && Escaped(m[i + 1])) {
            out[o] = m[i + 1];
            face[o++] = cur;
            i += 2;
            continue;
        }
        if (c == '*' || c == '_') {
            for (r = i; r < n && m[r] == c; r++)
                ;
            k = r - i;
            bits = 0;
            if (c == '*' && k <= 3) {
                long used = 0;
                /* closing first (a word before it), then what's left opens:
                   "**a***b*" is bold a, then italic b */
                if (i > 0 && !Gap(m[i - 1])) {
                    if ((cur & bold) && (cur & italic))
                        used = k == 3 ? 3 : k;
                    else if ((cur & bold) && k >= 2)
                        used = 2;
                    else if ((cur & italic) && k != 2)
                        used = 1;
                    cur &= ~(used == 3 ? bold | italic : used == 2 ? bold : used == 1 ? italic : 0);
                }
                k -= used;
                bits = k == 3 ? bold | italic : k == 2 ? bold : k == 1 ? italic : 0;
                if (bits && !(cur & bits) && r < n && !Gap(m[r]) && Closer(m, n, r, c, k)) {
                    cur |= bits;
                    i = r;
                    continue;
                }
                if (k == 0) {
                    i = r;
                    continue;
                }
                i = r - k;                  /* the rest is as typed */
                bits = 0;
            } else if (c == '_' && k == 1)
                bits = underline;
            if (bits) {
                in = i > 0 && !Gap(m[i - 1]);           /* a word before it */
                outside = c != '_' || r >= n || !WordChar(m[r]);
                if ((cur & bits) == bits && in && outside) {
                    cur &= ~bits;
                    i = r;
                    continue;
                }
                if (!(cur & bits) && r < n && !Gap(m[r]) &&
                    (c != '_' || i == 0 || !WordChar(m[i - 1])) && Closer(m, n, r, c, k)) {
                    cur |= bits;
                    i = r;
                    continue;
                }
            }
            while (i < r) {
                out[o] = m[i++];
                face[o++] = cur;
            }
            continue;
        }
        out[o] = c;
        face[o++] = cur;
        i++;
    }
    return o;
}

const char *JMark(unsigned char b)
{
    return b == bold ? "**" : b == italic ? "*" : "_";
}

/* text t (n characters) with faces face as Markdown into out (room for
   4n); its length. face is changed. */
long JMarked(const unsigned char *t, long n, unsigned char *face, unsigned char *out)
{
    long i, j, o = 0;
    unsigned char st[3], want, have = 0, b, l, rt;
    short ns = 0, s, q;

    for (i = 0; i < n; i++)
        face[i] = t[i] == CR ? 0 : face[i] & (bold | italic | underline);
    for (i = 0; i < n; i++) {       /* spaces at a span's edge go outside it */
        if (t[i] != ' ' && t[i] != '\t')
            continue;
        l = rt = 0;
        for (j = i - 1; j >= 0 && (t[j] == ' ' || t[j] == '\t'); j--)
            ;
        if (j >= 0)
            l = face[j];
        for (j = i + 1; j < n && (t[j] == ' ' || t[j] == '\t'); j++)
            ;
        if (j < n)
            rt = face[j];
        face[i] &= l & rt;
    }
    for (i = 0; i <= n; i++) {
        want = i < n ? face[i] : 0;
        for (s = 0; s < ns && (want & st[s]); s++)
            ;
        for (q = ns - 1; q >= s; q--) {         /* innermost first */
            o = Put(out, o, JMark(st[q]));
            have &= ~st[q];
        }
        ns = s;
        for (b = bold; b <= underline; b <<= 1)
            if ((want & b) && !(have & b)) {
                o = Put(out, o, JMark(b));
                st[ns++] = b;
                have |= b;
            }
        if (i == n)
            break;
        if (t[i] == '*' || t[i] == '_' || (t[i] == '\\' && i + 1 < n && Escaped(t[i + 1])))
            out[o++] = '\\';
        out[o++] = t[i];
    }
    return o;
}

/* ---------------------------------------------------------------- the window */

static long Rows(void)
{
    return ne + (fresh ? 1 : 0);
}

static Ent *RowEnt(long row)
{
    if (fresh)
        row--;
    return row >= 0 && row < ne ? &el[row] : NULL;
}

static void ItemRect(short item, Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(dlg, item, &type, &h, r);
}

static void SetField(short item, ConstStr255Param s)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(dlg, item, &type, &h, &r);
    SetDialogItemText(h, s);
}

static void GetField(short item, Str255 s)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(dlg, item, &type, &h, &r);
    GetDialogItemText(h, s);
}

static void ListFont(Boolean on)
{
    TextFont(on ? kFontIDGeneva : 0);
    TextSize(on ? 10 : 0);
}

static void BodyRects(Rect *frame, Rect *view, Rect *sb)
{
    ItemRect(jBody, frame);
    *sb = *frame;
    sb->left = sb->right - 16;
    *view = *frame;
    view->right = sb->left;
    InsetRect(view, 4, 3);
}

static short BodyVisible(void)
{
    Rect v = (**te).viewRect;
    short n = (v.bottom - v.top) / jLH;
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
    return ((**te).viewRect.top - (**te).destRect.top) / jLH;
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
    TEScroll(0, (Top() - v) * jLH, te);
    Sync();
}

static pascal void Track(ControlHandle c, short part)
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
    SetControlValue(c, v);          /* kept within its range */
    BodyScrollTo(GetControlValue(c));
}

static void Focus(Boolean body)
{
    TEHandle dm = ((DialogPeek)dlg)->textH;
    if (body == inBody)
        return;
    inBody = body;
    if (body) {
        if (dm)
            TEDeactivate(dm);
        TEActivate(te);
    } else {
        TEDeactivate(te);
        if (dm)
            TEActivate(dm);
    }
}

static void DrawHead(void)
{
    Rect r;
    Str255 s;
    ItemRect(jHead, &r);
    EraseRect(&r);
    TextFont(0);
    TextSize(0);
    MoveTo(r.left, r.top + 12);
    memcpy(s, curHead, curHead[0] + 1);
    TruncString(r.right - r.left, s, smTruncEnd);
    DrawString(s);
    ListFont(true);
    MoveTo(r.left, r.top + 28);
    memcpy(s, curInfo, curInfo[0] + 1);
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
    if (item == jList) {
        ItemRect(jList, &r);
        ListFont(true);
        LUpdate(((GrafPtr)dlg)->visRgn, list);
        ListFont(false);
        InsetRect(&r, -1, -1);
        FrameRect(&r);
    } else if (item == jHead)
        DrawHead();
    else
        DrawBody();
}

static void FillList(long sel)
{
    long i, n = Rows();
    Cell c;
    Str255 t;
    Ent *e;

    ListFont(true);
    LSetDrawingMode(false, list);
    LDelRow(0, 0, list);
    if (n > 0)
        LAddRow((short)n, 0, list);
    for (i = 0; i < n; i++) {
        e = RowEnt(i);
        if (e)
            Span(e->hA, e->hB, t);
        else
            memcpy(t, freshHead, freshHead[0] + 1);
        SetPt(&c, 0, (short)i);
        LSetCell(t + 1, t[0], c, list);
    }
    if (sel >= n)
        sel = n - 1;
    if (sel >= 0) {
        SetPt(&c, 0, (short)sel);
        LSetSelect(true, c, list);
        LAutoScroll(list);
    }
    LSetDrawingMode(true, list);
    {   /* a shorter list leaves its old rows drawn below the new ones */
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

/* Puts Markdown m into the entry: as typed, or styled. */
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
    ts.tsFont = kFontIDGeneva;          /* the styled record forgets it */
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

/* The entry as Markdown, in a new block (*n long): as it was if it
   hasn't been changed. */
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

/* Shows row `row` on the right. */
static void ShowRow(long row)
{
    Ent *e = RowEnt(row);
    Str255 s;
    unsigned char *body = NULL;
    long n = 0;
    Rect frame, view, sb;

    cur = row;
    locked = false;
    if (e) {
        Span(e->hA, e->hB, curHead);
        Span(e->iA, e->iB, curInfo);
        Plain(curInfo);
        Span(e->mA, e->mB, s);
        SetField(jMood, s);
        Span(e->lA, e->lB, s);
        SetField(jMusic, s);
        body = (unsigned char *)malloc(e->bB - e->bA + 1);
        if (body)
            n = Unescape(e->bA, e->bB, body);
        if (!body || n > kBodyMax)
            locked = true;              /* (as saved, it would be cut) */
    } else {
        memcpy(curHead, freshHead, freshHead[0] + 1);
        memcpy(curInfo, freshInfo, freshInfo[0] + 1);
        SetField(jMood, "\p");
        SetField(jMusic, "\p");
    }
    {   /* the field being typed in shows its new text only when picked again */
        short focus = GetDialogKeyboardFocusItem(dlg);
        if (focus != jMusic)
            focus = jMood;
        SelectDialogItemText(dlg, focus == jMood ? jMusic : jMood, 0, 0);
        SelectDialogItemText(dlg, focus, 0, 0);
        if (inBody && ((DialogPeek)dlg)->textH)
            TEDeactivate(((DialogPeek)dlg)->textH);
    }
    if (rawBody)
        free(rawBody);
    rawBody = body;                     /* kept, for saving it unchanged */
    rawLen = body ? n : 0;
    edited = false;
    BodyRects(&frame, &view, &sb);
    (**te).destRect = (**te).viewRect;
    SetBody(body ? body : (unsigned char *)"", rawLen);
    Sync();
    InvalRect(&frame);
    ItemRect(jHead, &frame);
    InvalRect(&frame);
    if (locked && !body)
        ErrorAlert("There isn't enough memory to show this entry. It is safe in the "
                   "Journal.md file.", 0);
    else if (locked)
        ErrorAlert("This entry is too long to change here. All of it is safe in the "
                   "Journal.md file, but only its start is shown.", 0);
}

/* Saves the row shown, if it changed: false if that failed. A new entry
   with nothing in it is not saved (fresh stays set). */
static Boolean SaveRow(void)
{
    Ent *e;
    Str255 mood, music, info;
    long bn, n, o, at;
    unsigned char *entry, *out;
    unsigned char *body = NULL;
    Boolean blank;
    OSErr err;

    if (cur < 0)
        return true;
    e = RowEnt(cur);
    GetField(jMood, mood);
    GetField(jMusic, music);
    if (locked && e) {
        bn = e->bB - e->bA;             /* the file's, untouched */
    } else {
        body = GetBody(&bn);
        if (!body) {
            ErrorAlert("There isn't enough memory to save the journal entry.", 0);
            return false;
        }
        while (bn > 0 && (body[bn - 1] == CR || body[bn - 1] == ' '))
            bn--;
    }
    blank = bn == 0;
    if (!e && mood[0] == 0 && music[0] == 0 && blank) {
        if (body)
            free(body);
        return true;
    }

    n = 3 + (e ? e->hB - e->hA : 255) + 2 * (14 + 255 + 1) + (e ? e->xB - e->xA : 260) + 2 * bn + 16;
    entry = (unsigned char *)malloc(n);
    if (!entry) {
        if (body)
            free(body);
        ErrorAlert("There isn't enough memory to save the journal entry.", 0);
        return false;
    }
    o = Put(entry, 0, "## ");
    if (e) {
        memcpy(entry + o, fbuf + e->hA, e->hB - e->hA);
        o += e->hB - e->hA;
    } else
        o = PutP(entry, o, freshHead);
    o = Put(entry, o, "\r");
    if (mood[0]) {
        o = Put(entry, o, "Mood: ");
        o = PutP(entry, o, mood);
        o = Put(entry, o, "\r");
    }
    if (music[0]) {
        o = Put(entry, o, "Listening to: ");
        o = PutP(entry, o, music);
        o = Put(entry, o, "\r");
    }
    if (e) {                            /* its other notes, as they were */
        long j = e->xA, le;
        while (j < e->xB) {
            le = LineEnd(j);
            if (le > e->xB)
                le = e->xB;
            if (!Note(j, le, "Mood:", &at, &at) && !Note(j, le, "Listening to:", &at, &at)) {
                memcpy(entry + o, fbuf + j, le - j);
                o += le - j;
                entry[o++] = CR;
            }
            j = le + 1;
        }
    } else {
        PStrFromC(info, "*");
        Append(info, freshInfo + 1, freshInfo[0]);
        AppendC(info, "*");
        o = PutP(entry, o, info);
        o = Put(entry, o, "\r");
    }
    o = Put(entry, o, "\r");
    if (bn > 0) {
        if (locked && e) {
            memcpy(entry + o, fbuf + e->bA, bn);
            o += bn;
        } else
            o = Escape(body, bn, entry, o);
        o = Put(entry, o, "\r\r");
    }
    if (body)
        free(body);

    /* unchanged: nothing to write */
    if (e && e->end - e->at == o && memcmp(fbuf + e->at, entry, o) == 0) {
        free(entry);
        return true;
    }
    out = (unsigned char *)malloc(flen + o + sizeof(kIntro) + 4);
    if (!out) {
        free(entry);
        ErrorAlert("There isn't enough memory to save the journal entry.", 0);
        return false;
    }
    if (e) {
        memcpy(out, fbuf, e->at);
        n = e->at;
        memcpy(out + n, entry, o);
        n += o;
        memcpy(out + n, fbuf + e->end, flen - e->end);
        n += flen - e->end;
    } else {
        at = ne > 0 ? el[0].at : flen;  /* the newest goes first */
        if (flen == 0)
            n = Put(out, 0, kIntro);
        else {
            memcpy(out, fbuf, at);
            n = at;
            if (ne == 0) {              /* a blank line after what's there */
                if (fbuf[flen - 1] != CR)
                    out[n++] = CR;
                if (n < 2 || out[n - 2] != CR)
                    out[n++] = CR;
            }
        }
        memcpy(out + n, entry, o);
        n += o;
        memcpy(out + n, fbuf + at, flen - at);
        n += flen - at;
    }
    free(entry);
    err = StoreFile(&jf, out, n);
    free(out);
    if (err) {
        ErrorAlert("Nova couldn't save the journal entry.", err);
        return false;
    }
    if (!e)
        fresh = false;                  /* it is the newest now: still row 0 */
    err = Load();
    if (err)
        ErrorAlert("Nova couldn't read the journal file.", err);
    return true;
}

/* Picks row `row`, saving the one shown first. */
static void SwitchTo(long row)
{
    Boolean wasFresh = fresh && cur == 0;
    if (row == cur)
        return;
    if (!SaveRow()) {
        SelectRow(cur);
        return;
    }
    if (wasFresh && fresh) {            /* left blank: it goes */
        fresh = false;
        if (row > 0)
            row--;
    }
    cur = -1;
    FillList(row);
    ShowRow(row);
}

static void NewEntry(void)
{
    if (!SaveRow())
        return;
    if (!fresh) {
        fresh = true;
        cur = -1;
    }
    NowHead(freshHead);
    MakeInfo(freshInfo);
    FillList(0);
    ShowRow(0);
    Focus(true);
}

static void DeleteEntry(void)
{
    Ent *e = RowEnt(cur);
    unsigned char *out;
    long row = cur, n;
    OSErr err;

    if (!e) {                           /* the new one, not saved yet */
        if (ne == 0) {
            SysBeep(10);
            return;
        }
        fresh = false;
        row = 0;
    } else {
        if (CautionAlert(157, NULL) != 2)
            return;
        SetPort(dlg);
        out = (unsigned char *)malloc(flen + 1);
        if (!out) {
            ErrorAlert("There isn't enough memory to delete the entry.", 0);
            return;
        }
        memcpy(out, fbuf, e->at);
        n = e->at;
        memcpy(out + n, fbuf + e->end, flen - e->end);
        n += flen - e->end;
        err = StoreFile(&jf, out, n);
        free(out);
        if (err) {
            ErrorAlert("Nova couldn't change the journal file.", err);
            return;
        }
        err = Load();
        if (err)
            ErrorAlert("Nova couldn't read the journal file.", err);
    }
    cur = -1;
    if (Rows() == 0) {
        NewEntry();
        return;
    }
    if (row >= Rows())
        row = Rows() - 1;
    FillList(row);
    ShowRow(row);
}

/* Command-B, I, U: the style on or off for the selection (or what's
   typed next), or its marks around the selection with Show Markdown on. */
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
        {   /* the highlight is left half drawn */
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

/* The Show Markdown box: the entry shown the other way. */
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
    if (edited) {                       /* what it is now, as Markdown */
        if (rawBody)
            free(rawBody);
        rawBody = m;
        rawLen = n;
        edited = false;
    } else
        free(m);
    gJournalMarks = !gJournalMarks;
    GetDialogItem(dlg, jMarks, &type, &h, &r);
    SetControlValue((ControlHandle)h, gJournalMarks);
    (**te).destRect = (**te).viewRect;
    SetBody(rawBody ? rawBody : (unsigned char *)"", rawLen);
    Sync();
    ItemRect(jBody, &r);
    InvalRect(&r);
    SavePrefs();
}

static void SetCursorAt(Point p)
{
    Rect r;
    CursHandle ib;
    Rect fr, view, sb;
    BodyRects(&fr, &view, &sb);
    if (PtInRect(p, &view)) {
        ib = GetCursor(iBeamCursor);
        if (ib) {
            SetCursor(*ib);
            return;
        }
    }
    ItemRect(jMood, &r);
    if (!PtInRect(p, &r))
        ItemRect(jMusic, &r);
    if (PtInRect(p, &r) && (ib = GetCursor(iBeamCursor)) != NULL)
        SetCursor(*ib);
    else
        InitCursor();
}

static pascal Boolean Filter(DialogPtr d, EventRecord *ev, short *item)
{
    ModalFilterUPP std;
    Rect r;
    Point p;
    long before;
    short part, focus;
    ControlHandle c;
    static ControlActionUPP trackUPP;
    unsigned char ch;

    SetPort(d);
    switch (ev->what) {
    case nullEvent:
        if (inBody) {
            TEHandle dm = ((DialogPeek)d)->textH;
            if (dm && (**dm).active)    /* the window's activation woke it */
                TEDeactivate(dm);
            if (!(**te).active)
                TEActivate(te);
            TEIdle(te);
        }
        if (FrontWindow() == d) {
            GetMouse(&p);
            SetCursorAt(p);
        }
        break;
    case mouseDown:
        if (FrontWindow() != d)
            break;
        p = ev->where;
        GlobalToLocal(&p);
        ItemRect(jList, &r);
        if (PtInRect(p, &r)) {
            before = Selected();
            ListFont(true);
            LClick(p, ev->modifiers, list);
            ListFont(false);
            if (Selected() < 0)
                SelectRow(before >= 0 ? before : cur);
            else if (Selected() != cur)
                SwitchTo(Selected());
            *item = jList;
            return true;
        }
        part = FindControl(p, d, &c);
        if (c == bar && part) {
            if (part == kControlIndicatorPart) {
                TrackControl(c, p, NULL);
                BodyScrollTo(GetControlValue(c));
            } else {
                if (!trackUPP)
                    trackUPP = NewControlActionUPP(Track);
                TrackControl(c, p, trackUPP);
            }
            *item = jBody;
            return true;
        }
        ItemRect(jBody, &r);
        if (PtInRect(p, &r)) {
            Focus(true);
            TEClick(p, (ev->modifiers & shiftKey) != 0, te);
            Sync();
            *item = jBody;
            return true;
        }
        ItemRect(jMood, &r);
        if (!PtInRect(p, &r))
            ItemRect(jMusic, &r);
        if (PtInRect(p, &r))
            Focus(false);
        break;
    case keyDown:
    case autoKey:
        ch = ev->message & charCodeMask;
        focus = GetDialogKeyboardFocusItem(d);
        if (ev->modifiers & cmdKey) {
            switch (ch | 0x20) {
            case 'x': case 'c': case 'v': case 'a':
                if (inBody) {
                    if ((ch | 0x20) == 'c' || (!locked && (ch | 0x20) == 'x')) {
                        if ((ch | 0x20) == 'x') {
                            TECut(te);
                            edited = true;
                        }
                        else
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
                } else {
                    switch (ch | 0x20) {
                    case 'x': DialogCut(d); break;
                    case 'c': DialogCopy(d); break;
                    case 'v': DialogPaste(d); break;
                    case 'a': SelectDialogItemText(d, focus, 0, 32767); break;
                    }
                }
                *item = inBody ? jBody : focus;
                return true;
            case 'n':
                *item = jNew;
                return true;
            case 'b': case 'i': case 'u':
                if (inBody && !locked)
                    Emphasis((ch | 0x20) == 'b' ? bold : (ch | 0x20) == 'i' ? italic : underline);
                else
                    SysBeep(10);
                *item = inBody ? jBody : focus;
                return true;
            }
            break;
        }
        if (ch == 3 || (ch == 27 && !(ev->modifiers & cmdKey))) {   /* Enter, or Esc (nothing is lost) */
            *item = jDone;
            return true;
        }
        if (ch == '\t' || (ch == CR && !inBody)) {
            Boolean back = (ev->modifiers & shiftKey) != 0 && ch == '\t';
            if (inBody) {
                Focus(false);
                SelectDialogItemText(d, back ? jMusic : jMood, 0, 32767);
            } else if ((focus == jMusic && !back) || (focus == jMood && back)) {
                Focus(true);
            } else
                SelectDialogItemText(d, focus == jMood ? jMusic : jMood, 0, 32767);
            *item = inBody ? jBody : focus;
            return true;
        }
        if (inBody) {
            if (locked || ((**te).teLength >= kBodyMax &&
                           (ch >= ' ' || ch == CR || ch == '\t')))
                SysBeep(10);
            else {
                TEKey(ch, te);
                if (ch < 28 || ch > 31)     /* not an arrow key */
                    edited = true;
            }
            Sync();
            *item = jBody;
            return true;
        }
        break;
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

void ShowJournal(void)
{
    short item, type;
    Handle h;
    Rect r, view, bounds, frame, sb;
    Point cell;
    UserItemUPP drawUPP;
    ModalFilterUPP filterUPP;
    Str255 today;
    OSErr err;
    Boolean failed = false;

    if (!JournalSpec(&jf)) {
        ErrorAlert(g.omni ? "Put the cursor in one of the books first: each keeps its own journal."
                          : "Save the book first: its journal is kept in a file beside it.", 0);
        return;
    }
    err = Load();
    if (err) {
        ErrorAlert("Nova couldn't read the journal file.", err);
        return;
    }
    dlg = GetNewDialog(156, NULL, (WindowPtr)-1);
    if (!dlg) {
        Forget();
        return;
    }
    if (jBook >= 0) {                   /* "Journal: Tide Two" */
        Str255 t;
        PStrFromC(t, "Journal: ");
        Append(t, g.vols[jBook].title + 1, g.vols[jBook].title[0]);
        SetWTitle(dlg, t);
    }
    SetPort(dlg);
    drawUPP = NewUserItemUPP(DrawItem);
    filterUPP = NewModalFilterUPP(Filter);
    GetDialogItem(dlg, jList, &type, &h, &r);
    SetDialogItem(dlg, jList, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, jHead, &type, &h, &r);
    SetDialogItem(dlg, jHead, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, jBody, &type, &h, &r);
    SetDialogItem(dlg, jBody, type, (Handle)drawUPP, &r);

    ItemRect(jList, &view);
    view.right -= 15;
    SetRect(&bounds, 0, 0, 1, 0);
    SetPt(&cell, view.right - view.left, 14);
    ListFont(true);
    list = LNew(&view, &bounds, cell, 0, dlg, true, false, false, true);
    BodyRects(&frame, &view, &sb);
    te = TEStyleNew(&view, &view);      /* Geneva 10, as set */
    {
        FontInfo fi;
        GetFontInfo(&fi);
        jLH = fi.ascent + fi.descent + fi.leading;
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
        Forget();
        if (g.win)
            SetPort(g.win);
        return;
    }
    TEAutoView(true, te);
    GetDialogItem(dlg, jMarks, &type, &h, &r);
    SetControlValue((ControlHandle)h, gJournalMarks);
    (**list).selFlags = lOnlyOne;
    inBody = false;
    cur = -1;

    /* today's entry, or a new one if there's none yet */
    NowHead(today);
    {
        unsigned long now;
        Str255 date;
        Ent *e = ne > 0 ? &el[0] : NULL;
        GetDateTime(&now);
        IUDateString(now, abbrevDate, date);
        fresh = !(e && e->hB - e->hA > date[0] && fbuf[e->hA + date[0]] == ' ' &&
                  memcmp(fbuf + e->hA, date + 1, date[0]) == 0);
    }
    memcpy(freshHead, today, today[0] + 1);
    MakeInfo(freshInfo);
    FillList(0);
    ShowRow(0);
    SetDialogDefaultItem(dlg, jDone);
    SetDialogCancelItem(dlg, jDone);
    ShowWindow(dlg);
    InitCursor();
    Focus(true);
    if (!fresh) {                       /* today's: carry on at its end */
        TESetSelect(32767, 32767, te);
        Sync();
    }

    for (;;) {
        ModalDialog(filterUPP, &item);
        if (item == jDone) {
            if (SaveRow() || failed)    /* a second Done after a failure closes */
                break;
            failed = true;
        } else if (item == jNew)
            NewEntry();
        else if (item == jDelete)
            DeleteEntry();
        else if (item == jMarks)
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
    DisposeDialog(dlg);                 /* the scroll bar with it */
    dlg = NULL;
    bar = NULL;
    DisposeUserItemUPP(drawUPP);
    DisposeModalFilterUPP(filterUPP);
    if (g.win)
        SetPort(g.win);
    Forget();
}
