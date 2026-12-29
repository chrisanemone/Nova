/* fdx.c: a Final Draft file (.fdx) turned into Fountain, the plain text a
 * Nova script is kept in, for File > Open and Add to Library.
 *
 * A Final Draft file is XML. Only a little of it matters here: in
 * <FinalDraft><Content>, each <Paragraph Type="..."> (a scene heading,
 * action, a character's name, a parenthetical, dialogue, a transition...)
 * with its text in <Text Style="Bold+Italic+Underline"> runs; a
 * <DualDialogue> inside a paragraph, for two people speaking at once; and
 * <TitlePage><Content>, the title page, whose paragraphs are just lines
 * placed on the page, so which is the title, the credit, the author and so
 * on is worked out from where they are. The rest (the page layout, the
 * element settings, revisions, scene numbers) isn't brought in.
 *
 * Each paragraph becomes a Fountain line (or lines) with a blank line
 * after it, but a speech's name, parentheticals and dialogue go together;
 * a line that Fountain would read as something else is forced (! for
 * action, . for a scene heading, > for a transition); bold, italic and
 * underline become **, * and _, and a *, _ or \ in the text is escaped.
 * The text stays UTF-8, as a .fountain file is.
 *
 * Its notes become [[notes]], which aren't printed. Final Draft has two
 * sorts. A paragraph of the kind Note is one on a line of its own. A
 * <ScriptNote> is pinned to a place: in <ScriptNotes>, after the script,
 * with Range="from,to" (Final Draft 13), counted in letters from the
 * script's start, one more for each paragraph's end and 3 for a whole
 * dual dialogue (nothing in it can be pointed at); or, in older files,
 * inside its paragraph. So the notes are read first (ReadNotes), and each
 * is put in its paragraph when that has been read.
 *
 * No Toolbox calls, so the shared tests can run it on Linux. */

#include <stdlib.h>
#include <string.h>

long FdxToFountain(const unsigned char *in, long n, unsigned char **out);

/* ---- a growing buffer ---- */

typedef struct {
    unsigned char *p;
    long n, cap;
    int err;
} Buf;

static void Put(Buf *b, const void *s, long len)
{
    if (b->err || len <= 0)
        return;
    if (b->n + len > b->cap) {
        long c = b->cap ? b->cap : 4096;
        unsigned char *q;
        while (c < b->n + len)
            c *= 2;
        q = (unsigned char *)realloc(b->p, c);
        if (!q) {
            b->err = 1;
            return;
        }
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, s, len);
    b->n += len;
}

static void PutC(Buf *b, int c)
{
    unsigned char x = (unsigned char)c;
    Put(b, &x, 1);
}

static void PutS(Buf *b, const char *s)
{
    Put(b, s, (long)strlen(s));
}

/* ---- the paragraph being read: its letters, each with its style ---- */

enum { kBold = 1, kItalic = 2, kUnder = 4, kNote = 8 };   /* kNote: a [[note]], as it is */

typedef struct {
    Buf c, s;               /* letters (UTF-8), and a style for each byte */
} Para;

static void ParaAdd(Para *p, int c, int style)
{
    PutC(&p->c, c);
    PutC(&p->s, style);
}

/* ---- kinds of paragraph ---- */

enum { kScene, kAction, kChar, kParen, kDialog, kTrans, kLyric, kAct, kEndAct, kNotePara, kCount };

static int KindOf(const char *t)
{
    static const struct { const char *name; int kind; } k[] = {
        { "Scene Heading", kScene }, { "Action", kAction }, { "General", kAction },
        { "Shot", kAction }, { "Character", kChar }, { "Parenthetical", kParen },
        { "Dialogue", kDialog }, { "Transition", kTrans }, { "Lyrics", kLyric },
        { "New Act", kAct }, { "Cold Opening", kAct }, { "Teaser", kAct },
        { "End of Act", kEndAct }, { "End of Teaser", kEndAct },
        { "Note", kNotePara }, { NULL, 0 }
    };
    int i;
    for (i = 0; k[i].name; i++)
        if (!strcmp(t, k[i].name))
            return k[i].kind;
    return kAction;
}

/* ---- reading the XML ---- */

/* The value of attribute name in a tag's attributes [a, a+len), into v
   (max bytes with its 0); false if it isn't there */
static int Attr(const unsigned char *a, long len, const char *name, char *v, int max)
{
    long i, m = (long)strlen(name);
    for (i = 0; i + m + 2 < len; i++) {
        if ((i == 0 || a[i - 1] == ' ' || a[i - 1] == '\t' || a[i - 1] == '\n' ||
             a[i - 1] == '\r') && !memcmp(a + i, name, m)) {
            long j = i + m, k = 0;
            unsigned char q;
            while (j < len && a[j] == ' ')
                j++;
            if (j >= len || a[j] != '=')
                continue;
            j++;
            while (j < len && a[j] == ' ')
                j++;
            if (j >= len || (a[j] != '"' && a[j] != '\''))
                continue;
            q = a[j++];
            while (j < len && a[j] != q && k < max - 1)
                v[k++] = (char)a[j++];
            v[k] = 0;
            return 1;
        }
    }
    return 0;
}

/* A letter's code as UTF-8 */
static int Utf8(unsigned long u, unsigned char *o)
{
    if (u < 0x80) { o[0] = (unsigned char)u; return 1; }
    if (u < 0x800) { o[0] = 0xC0 | (u >> 6); o[1] = 0x80 | (u & 63); return 2; }
    if (u < 0x10000) {
        o[0] = 0xE0 | (u >> 12); o[1] = 0x80 | ((u >> 6) & 63); o[2] = 0x80 | (u & 63);
        return 3;
    }
    o[0] = 0xF0 | (u >> 18); o[1] = 0x80 | ((u >> 12) & 63);
    o[2] = 0x80 | ((u >> 6) & 63); o[3] = 0x80 | (u & 63);
    return 4;
}

/* An entity at in[i] ('&'): its letters into o; returns its length in the
   file, or 0 if it isn't one (the & is then just a letter) */
static long Entity(const unsigned char *in, long i, long n, unsigned char *o, int *on)
{
    static const struct { const char *name; char c; } e[] = {
        { "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' }, { "quot;", '"' }, { "apos;", '\'' },
        { NULL, 0 }
    };
    int k;
    if (i + 1 < n && in[i + 1] == '#') {
        long j = i + 2;
        unsigned long u = 0;
        int hex = j < n && (in[j] == 'x' || in[j] == 'X');
        if (hex)
            j++;
        for (; j < n && j - i < 12; j++) {
            unsigned char c = in[j];
            if (c >= '0' && c <= '9') u = u * (hex ? 16 : 10) + (c - '0');
            else if (hex && (c | 0x20) >= 'a' && (c | 0x20) <= 'f') u = u * 16 + ((c | 0x20) - 'a' + 10);
            else break;
        }
        if (j < n && in[j] == ';' && u > 0 && u < 0x110000) {
            *on = Utf8(u, o);
            return j + 1 - i;
        }
        return 0;
    }
    for (k = 0; e[k].name; k++) {
        long m = (long)strlen(e[k].name);
        if (i + 1 + m <= n && !memcmp(in + i + 1, e[k].name, m)) {
            o[0] = (unsigned char)e[k].c;
            *on = 1;
            return m + 1;
        }
    }
    return 0;
}

/* ---- writing Fountain ---- */

typedef struct {
    Buf o;
    int any;                /* a script line written */
    int speech;             /* in a speech: its lines go together */
    int newPage;            /* the next paragraph starts a page */
    long keyBang;           /* where a ! went only because the first line looked
                               like a title page's; -1 none (taken out if there
                               is a title page after all) */
} Out;

static int IsUpperCode(const unsigned char *t, long i, long n)
{
    unsigned char c = t[i];
    if (c >= 'A' && c <= 'Z')
        return 1;
    return c == 0xC3 && i + 1 < n && t[i + 1] >= 0x80 && t[i + 1] <= 0x9E && t[i + 1] != 0x97;
}

static int IsLowerCode(const unsigned char *t, long i, long n)
{
    unsigned char c = t[i];
    if (c >= 'a' && c <= 'z')
        return 1;
    return c == 0xC3 && i + 1 < n && t[i + 1] >= 0xA0 && t[i + 1] <= 0xBE && t[i + 1] != 0xB7;
}

/* Capitals, as Final Draft shows scene headings, names and transitions
   (a letter with an accent too, from the Latin ones) */
static void Upper(Para *p)
{
    long i;
    unsigned char *t = p->c.p;
    for (i = 0; i < p->c.n; i++) {
        if (p->s.p[i] & kNote)
            continue;
        if (t[i] >= 'a' && t[i] <= 'z')
            t[i] -= 32;
        else if (IsLowerCode(t, i, p->c.n))
            t[++i] -= 0x20;
    }
}

/* The paragraph's text, trimmed, with its styles marked and *, _ and \
   escaped, into m; lines split at line breaks */
static void Marked(Para *p, Buf *m)
{
    long a = 0, b = p->c.n, i, j;
    const unsigned char *c = p->c.p, *s = p->s.p;
    while (a < b && (c[a] == ' ' || c[a] == '\n'))
        a++;
    while (b > a && (c[b - 1] == ' ' || c[b - 1] == '\n'))
        b--;
    for (i = a; i < b; i = j) {
        int st = s[i];
        long x, y;
        for (j = i; j < b && s[j] == st && c[j] != '\n'; j++)
            ;
        if (j == i) {               /* a line break */
            PutC(m, '\n');
            j = i + 1;
            continue;
        }
        x = i;
        y = j;
        while (x < y && c[x] == ' ')
            PutC(m, c[x++]);
        if ((st & kNote) && x < y) {
            Put(m, c + x, y - x);
            x = y;
        }
        if (st && x < y) {
            long z = y;
            while (z > x && c[z - 1] == ' ')
                z--;
            if (st & kUnder) PutC(m, '_');
            if (st & kBold) PutS(m, "**");
            if (st & kItalic) PutC(m, '*');
            for (; x < z; x++) {
                if (c[x] == '*' || c[x] == '_' || c[x] == '\\')
                    PutC(m, '\\');
                PutC(m, c[x]);
            }
            if (st & kItalic) PutC(m, '*');
            if (st & kBold) PutS(m, "**");
            if (st & kUnder) PutC(m, '_');
        }
        for (; x < y; x++) {
            if (c[x] == '*' || c[x] == '_' || c[x] == '\\')
                PutC(m, '\\');
            PutC(m, c[x]);
        }
    }
}

/* Would Fountain read the line [t, t+n) as a scene heading? */
static int LooksScene(const unsigned char *t, long n)
{
    static const char *const heads[] = { "INT./EXT", "INT/EXT", "INT", "EXT", "EST", "I/E", NULL };
    int i;
    long k;
    for (i = 0; heads[i]; i++) {
        long m = (long)strlen(heads[i]);
        for (k = 0; k < m && k < n; k++) {
            unsigned char c = t[k];
            if (c >= 'a' && c <= 'z')
                c -= 32;
            if (c != (unsigned char)heads[i][k])
                break;
        }
        if (k == m && m < n && (t[m] == '.' || t[m] == ' '))
            return 1;
    }
    return 0;
}

/* Capitals, with no small letters outside brackets */
static int Capitals(const unsigned char *t, long n)
{
    long i;
    int depth = 0, any = 0;
    for (i = 0; i < n; i++) {
        if (t[i] == '(')
            depth++;
        else if (t[i] == ')' && depth > 0)
            depth--;
        else if (!depth) {
            if (IsLowerCode(t, i, n))
                return 0;
            if (IsUpperCode(t, i, n))
                any = 1;
        }
    }
    return any;
}

static int EndsTo(const unsigned char *t, long n)
{
    while (n > 0 && t[n - 1] == ' ')
        n--;
    return n >= 3 && t[n - 1] == ':' && t[n - 2] == 'O' && t[n - 3] == 'T';
}

/* Would the first line of an action paragraph be read as something else? */
static int NeedsBang(Out *w, const unsigned char *t, long n, int lines)
{
    long i;
    if (n == 0)
        return 0;
    if (strchr("!~#=>@", t[0]) || LooksScene(t, n))
        return 1;
    if (t[0] == '.' && n > 1 && t[1] != '.')
        return 1;               /* (Nova's rule: ".." or "..." isn't a heading) */
    if (Capitals(t, n) && (lines > 1 || EndsTo(t, n)))
        return 1;               /* a name, or a transition */
    if (!w->any) {              /* "Word: ..." at the top is a title page's */
        for (i = 0; i < n && i < 32 && t[i] != ':'; i++)
            ;
        if (i < n && t[i] == ':')
            return 2;
    }
    return 0;
}

/* A line without its [[notes]] and the spaces before it */
static void NoNotes(const unsigned char *t, long n, Buf *b)
{
    long i;
    for (i = 0; i < n; i++) {
        if (i + 1 < n && t[i] == '[' && t[i + 1] == '[') {
            long j = i + 2;
            while (j + 1 < n && !(t[j] == ']' && t[j + 1] == ']'))
                j++;
            if (j + 1 < n) {
                i = j + 1;
                continue;
            }
        }
        if (t[i] != ' ' || b->n > 0)
            PutC(b, t[i]);
    }
    while (b->n > 0 && b->p[b->n - 1] == ' ')
        b->n--;
}

/* Writes the paragraph p of kind k: dual is 2 for the second speaker of a
   dual dialogue, centre if it is centred */
static void Emit(Out *w, Para *p, int k, int dual, int centre)
{
    Buf m = { 0 };
    long i, ls, le, line = 0, lines = 1;
    int opened = 0;             /* a parenthetical's "(" added */
    int inSpeech = w->speech && (k == kParen || k == kDialog || k == kLyric);

    if (k == kScene || k == kChar || k == kTrans)
        Upper(p);
    Marked(p, &m);
    if (m.err)
        w->o.err = 1;
    if (m.n == 0) {             /* nothing to show: a spacer */
        free(m.p);
        return;
    }
    for (i = 0; i < m.n; i++)
        if (m.p[i] == '\n')
            lines++;
    if (k == kChar || k == kTrans || k == kScene || k == kAct)
        for (i = 0; i < m.n; i++)   /* one line */
            if (m.p[i] == '\n')
                m.p[i] = ' ';
    if (w->any && !inSpeech)
        PutC(&w->o, '\n');
    if (w->newPage && w->any)
        PutS(&w->o, "===\n\n");
    w->newPage = 0;

    for (ls = 0; ls <= m.n; ls = le + 1, line++) {
        unsigned char *t;
        long n;
        for (le = ls; le < m.n && m.p[le] != '\n'; le++)
            ;
        if (le == ls && le == m.n && line > 0)
            break;
        if ((k == kChar || k == kTrans || k == kScene || k == kAct) && line > 0)
            break;
        t = m.p + ls;
        n = le - ls;
        switch (centre && (k == kAction) ? kEndAct : k) {
        case kScene:
            if (!LooksScene(t, n) || t[0] == '.')
                PutC(&w->o, '.');
            Put(&w->o, t, n);
            break;
        case kChar:
            if (!Capitals(t, n) || t[0] == '@' || t[0] == '!' || strchr("~#=>.", t[0]) ||
                LooksScene(t, n))
                PutC(&w->o, '@');
            Put(&w->o, t, n);
            if (dual == 2)
                PutS(&w->o, " ^");
            break;
        case kParen:
            if (line == 0 && t[0] != '(') {
                PutC(&w->o, '(');
                opened = 1;
            }
            Put(&w->o, t, n);
            if (opened && line == lines - 1 && (n == 0 || t[n - 1] != ')'))
                PutC(&w->o, ')');
            break;
        case kDialog:
            if (n == 0)
                PutS(&w->o, "  ");  /* a blank line inside a speech */
            else
                Put(&w->o, t, n);
            break;
        case kTrans:
            if (!EndsTo(t, n))
                PutS(&w->o, "> ");
            Put(&w->o, t, n);
            break;
        case kLyric:
            PutC(&w->o, '~');
            Put(&w->o, t, n);
            break;
        case kAct:
            PutS(&w->o, "# ");
            Put(&w->o, t, n);
            break;
        case kEndAct:
            if (n) {
                PutS(&w->o, "> ");
                Put(&w->o, t, n);
                PutS(&w->o, " <");
            }
            break;
        default: {              /* action */
            Buf b = { 0 };
            int bang;
            NoNotes(t, n, &b);
            bang = line == 0 ? NeedsBang(w, b.p, b.n, (int)lines)
                             : b.n > 0 && strchr("!~#=>@", b.p[0]) != NULL;
            if (!bang && line == 0)
                bang = NeedsBang(w, t, n, (int)lines);
            free(b.p);
            if (bang == 2)
                w->keyBang = w->o.n;
            if (bang)
                PutC(&w->o, '!');
            Put(&w->o, t, n);
            break;
        }
        }
        PutC(&w->o, '\n');
    }
    free(m.p);
    w->any = 1;
    w->speech = k == kChar || inSpeech;
}

/* ---- the title page ---- */

enum { tTitle, tCredit, tAuthor, tSource, tDate, tContact, tNotes, tCopy, tKeys };

typedef struct {
    Buf v[tKeys];           /* each key's lines, one a line */
    int nv[tKeys];
    int stage;              /* centred lines: 0 title, 1 after the credit, 2 source */
} Title;

static void TitleAdd(Title *t, int key, const unsigned char *s, long n)
{
    if (t->nv[key]++)
        PutC(&t->v[key], '\n');
    Put(&t->v[key], s, n);
}

static int StartsNoCase(const unsigned char *s, long n, const char *w)
{
    long i, m = (long)strlen(w);
    if (n < m)
        return 0;
    for (i = 0; i < m; i++) {
        unsigned char c = s[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != (unsigned char)w[i])
            return 0;
    }
    return 1;
}

static int HasNoCase(const unsigned char *s, long n, const char *w)
{
    long i;
    for (i = 0; i < n; i++)
        if (StartsNoCase(s + i, n - i, w))
            return 1;
    return 0;
}

/* Whether a whole line is a date: 7/8/1998, 2018-01-01, 8.7.98, or a month's
   name with numbers, such as January 1, 2018 or 1 Jan 2018 */
static int LooksDate(const unsigned char *s, long n)
{
    static const char *const months[12] = { "jan", "feb", "mar", "apr", "may", "jun",
                                            "jul", "aug", "sep", "oct", "nov", "dec" };
    long i, groups = 0, seps = 0, words = 0, month = 0;
    if (n < 6 || n > 30)
        return 0;
    for (i = 0; i < n;) {
        unsigned char c = s[i];
        if (c >= '0' && c <= '9') {
            long a = i;
            while (i < n && s[i] >= '0' && s[i] <= '9')
                i++;
            if (i - a > 4)
                return 0;
            groups++;
        } else if ((c | 32) >= 'a' && (c | 32) <= 'z') {
            long a = i, m;
            while (i < n && (s[i] | 32) >= 'a' && (s[i] | 32) <= 'z')
                i++;
            words++;
            for (m = 0; m < 12; m++)
                if (i - a >= 3 && StartsNoCase(s + a, i - a, months[m]))
                    month = 1;
        } else if (c == '/' || c == '-' || c == '.') {
            seps++;
            i++;
        } else if (c == ' ' || c == ',')
            i++;
        else
            return 0;
    }
    if (month)
        return words == 1 && groups >= 1 && groups <= 2;
    return words == 0 && groups == 3 && seps == 2;
}

/* One line of the title page, where Final Draft put it: align is 'C'
   (centred), 'R' (right) or 'L' (left, or not said) */
static void TitleLine(Title *t, const unsigned char *s, long n, int align)
{
    long i;
    int digit = 0;
    if (n == 0)
        return;
    for (i = 0; i < n; i++)
        if (s[i] >= '0' && s[i] <= '9')
            digit = 1;
    if (align == 'C') {
        /* "Written by", "Screenplay by", "by"...: the credit */
        int credit = n >= 2 && n <= 40 && StartsNoCase(s + n - 2, 2, "by") &&
                     (n == 2 || s[n - 3] == ' ');
        if (credit && t->stage < 2 && !t->nv[tCredit]) {
            TitleAdd(t, tCredit, s, n);
            t->stage = 1;
        } else if (HasNoCase(s, n, "based on") || HasNoCase(s, n, "adapted from") ||
                   t->stage == 2) {
            TitleAdd(t, tSource, s, n);
            t->stage = 2;
        } else if (t->stage == 1)
            TitleAdd(t, tAuthor, s, n);
        else if (!t->nv[tTitle] || !t->nv[tAuthor])
            TitleAdd(t, tTitle, s, n);
        else
            TitleAdd(t, tNotes, s, n);
    } else if (StartsNoCase(s, n, "copyright") || StartsNoCase(s, n, "(c)") ||
               (n >= 2 && s[0] == 0xC2 && s[1] == 0xA9))
        TitleAdd(t, tCopy, s, n);
    else if (!t->nv[tDate] && LooksDate(s, n))
        TitleAdd(t, tDate, s, n);
    else if (align == 'R')
        TitleAdd(t, digit && !t->nv[tDate] ? tDate : tNotes, s, n);
    else
        TitleAdd(t, tContact, s, n);
}

static void TitleWrite(Title *t, Buf *o)
{
    static const char *const names[tKeys] = { "Title", "Credit", "Author", "Source",
                                              "Draft date", "Contact", "Notes", "Copyright" };
    static const int order[tKeys] = { tTitle, tCredit, tAuthor, tSource, tNotes, tDate,
                                      tContact, tCopy };
    int i, any = 0;
    for (i = 0; i < tKeys; i++) {
        int k = order[i];
        if (!t->nv[k])
            continue;
        any = 1;
        PutS(o, names[k]);
        PutC(o, ':');
        if (t->nv[k] == 1) {
            PutC(o, ' ');
            Put(o, t->v[k].p, t->v[k].n);
        } else {
            long a = 0, b;
            while (a <= t->v[k].n) {
                for (b = a; b < t->v[k].n && t->v[k].p[b] != '\n'; b++)
                    ;
                PutS(o, "\n    ");
                Put(o, t->v[k].p + a, b - a);
                a = b + 1;
            }
        }
        PutC(o, '\n');
    }
    if (any)
        PutC(o, '\n');
}

/* ---- notes ---- */

typedef struct {
    long tag;               /* where its tag is in the file */
    long from, to;          /* its Range, or from -1 */
    Buf t;                  /* its words */
    long put;               /* where in the paragraph being read it goes, or -1 */
    int used;
} Note;

typedef struct {
    Note *v;
    int n, cap, err;
} Notes;

/* A note's letter c, with what would end the [[note]] early kept apart;
   *brk: a new line came before it, shown as " / " */
static void NoteC(Buf *t, int c, int *brk)
{
    if (t->n == 0 && c == ' ')
        return;
    if (*brk && t->n > 0) {
        while (t->n > 0 && t->p[t->n - 1] == ' ')
            t->n--;
        PutS(t, " / ");
    }
    *brk = 0;
    if ((c == '[' && t->n == 0) ||
        ((c == '[' || c == ']') && t->n > 0 && t->p[t->n - 1] == c))
        PutC(t, ' ');
    PutC(t, c);
}

static void NoteDone(Buf *t)
{
    while (t->n > 0 && t->p[t->n - 1] == ' ')
        t->n--;
    if (t->n > 0 && t->p[t->n - 1] == ']')
        PutC(t, ' ');
}

/* The end of the tag at in[i]: its ">" (or n) */
static long TagEnd(const unsigned char *in, long i, long n)
{
    unsigned char q = 0;
    for (; i < n; i++) {
        if (q) {
            if (in[i] == q)
                q = 0;
        } else if (in[i] == '"' || in[i] == '\'')
            q = in[i];
        else if (in[i] == '>')
            break;
    }
    return i;
}

static int IsTag(const unsigned char *in, long i, long n, const char *name)
{
    long m = (long)strlen(name);
    return i + m < n && !memcmp(in + i, name, m) &&
           (in[i + m] == ' ' || in[i + m] == '>' || in[i + m] == '/' || in[i + m] == '\t' ||
            in[i + m] == '\n' || in[i + m] == '\r');
}

/* Every <ScriptNote> of the file, in order */
static void ReadNotes(const unsigned char *in, long n, Notes *ns)
{
    long i = 0, j;
    while (i < n) {
        Note *o;
        char v[200];
        int brk = 0, text = 0, k;
        if (in[i] != '<' || !IsTag(in, i, n, "<ScriptNote")) {
            i++;
            continue;
        }
        if (ns->n == ns->cap) {
            int c = ns->cap ? ns->cap * 2 : 32;
            o = (Note *)realloc(ns->v, c * sizeof(Note));
            if (!o) {
                ns->err = 1;
                return;
            }
            ns->v = o;
            ns->cap = c;
        }
        o = &ns->v[ns->n++];
        memset(o, 0, sizeof *o);
        o->tag = i;
        o->from = o->to = o->put = -1;
        j = TagEnd(in, i, n);
        if (Attr(in + i + 11, j - i - 11, "Range", v, sizeof v)) {
            char *c = strchr(v, ',');
            o->from = atol(v);
            o->to = c ? atol(c + 1) : o->from;
            if (o->to < o->from)
                o->to = o->from;
        }
        /* its title, if it has one, goes first */
        if (!Attr(in + i + 11, j - i - 11, "Name", v, sizeof v))
            v[0] = 0;
        if (j < n && in[j - 1] != '/')
            for (j++; j < n;) {
                if (in[j] == '<') {
                    long a = j;
                    if (IsTag(in, j, n, "</ScriptNote"))
                        break;
                    j = TagEnd(in, j, n);
                    if (IsTag(in, a, n, "<Paragraph"))
                        brk = 1;
                    else if (IsTag(in, a, n, "<Text"))
                        text = in[j - 1] != '/';
                    else if (IsTag(in, a, n, "</Text"))
                        text = 0;
                    j++;
                } else if (!text)
                    j++;
                else if (in[j] == '\n' || in[j] == '\r') {
                    brk = 1;
                    j++;
                } else {
                    unsigned char e[4];
                    int en = 0;
                    long len = in[j] == '&' ? Entity(in, j, n, e, &en) : 0;
                    if (len > 0) {
                        for (k = 0; k < en; k++)
                            NoteC(&o->t, e[k] < 0x20 ? ' ' : e[k], &brk);
                        j += len;
                    } else {
                        NoteC(&o->t, in[j] < 0x20 ? ' ' : in[j], &brk);
                        j++;
                    }
                }
            }
        NoteDone(&o->t);
        if (v[0]) {
            Buf b = { 0 };
            long m = (long)strlen(v), x;
            brk = 0;
            for (x = 0; x < m;) {
                unsigned char e[4];
                int en = 0;
                long len = v[x] == '&' ? Entity((unsigned char *)v, x, m, e, &en) : 0;
                if (len > 0) {
                    for (k = 0; k < en; k++)
                        NoteC(&b, e[k] < 0x20 ? ' ' : e[k], &brk);
                    x += len;
                } else
                    NoteC(&b, (unsigned char)v[x++], &brk);
            }
            NoteDone(&b);
            if (b.n > 0 && (o->t.n < b.n || memcmp(o->t.p, b.p, b.n))) {
                if (o->t.n > 0) {
                    PutS(&b, ": ");
                    Put(&b, o->t.p, o->t.n);
                }
                free(o->t.p);
                o->t = b;
            } else
                free(b.p);
        }
        if (o->t.err)
            ns->err = 1;
        i = j;
    }
}

static void NoteAdd(Para *p, const Buf *t)
{
    long i;
    ParaAdd(p, '[', kNote);
    ParaAdd(p, '[', kNote);
    for (i = 0; i < t->n; i++)
        ParaAdd(p, t->p[i], kNote);
    ParaAdd(p, ']', kNote);
    ParaAdd(p, ']', kNote);
}

/* A note on a line of its own */
static void OwnLine(Out *w, const Buf *t)
{
    Para q = { { 0 }, { 0 } };
    if (t->n == 0)
        return;
    NoteAdd(&q, t);
    if (q.c.err || q.s.err)
        w->o.err = 1;
    else
        Emit(w, &q, w->speech ? kDialog : kAction, 0, 0);
    free(q.c.p);
    free(q.s.p);
}

/* Letters as Final Draft counts them (UTF-16) in the first n bytes */
static long Units(const Para *p, long n)
{
    long i, u = 0;
    for (i = 0; i < n; i++) {
        unsigned char c = p->c.p[i];
        if ((c & 0xC0) != 0x80)
            u += c >= 0xF0 ? 2 : 1;
    }
    return u;
}

/* The paragraph p with the notes that go in it (put >= 0); where a space
   goes, so that the words read the same without the note */
static void Weave(Para *p, Notes *ns, Out *w)
{
    Para r = { { 0 }, { 0 } };
    long i;
    int k;
    for (i = 0; i <= p->c.n; i++) {
        for (k = 0; k < ns->n; k++)
            if (ns->v[k].put == i && !ns->v[k].used) {
                int st = i > 0 && i < p->c.n && p->s.p[i - 1] == p->s.p[i] ? p->s.p[i] : 0;
                int before = r.c.n > 0 ? r.c.p[r.c.n - 1] : ' ';
                int after = i < p->c.n ? p->c.p[i] : '\n';
                int gap = before != ' ' && before != '\n';
                ns->v[k].used = 1;
                ns->v[k].put = -1;
                if (ns->v[k].t.n == 0)
                    continue;
                if (gap && (after == ' ' || after == '\n'))
                    ParaAdd(&r, ' ', st);
                NoteAdd(&r, &ns->v[k].t);
                if (!gap && after != ' ' && after != '\n')
                    ParaAdd(&r, ' ', st);
            }
        if (i < p->c.n)
            ParaAdd(&r, p->c.p[i], p->s.p[i]);
    }
    if (r.c.err || r.s.err)
        w->o.err = 1;
    free(p->c.p);
    free(p->s.p);
    *p = r;
}

/* The notes waiting (put >= 0), each on a line of its own */
static void Waiting(Out *w, Notes *ns)
{
    int k;
    for (k = 0; k < ns->n; k++)
        if (ns->v[k].put >= 0 && !ns->v[k].used) {
            ns->v[k].used = 1;
            ns->v[k].put = -1;
            OwnLine(w, &ns->v[k].t);
        }
}

/* A script paragraph p of kind k, with its notes: in the words of action
   or a speech, at the end of a scene heading. In a name or a parenthetical
   they wait for the speech's next words; elsewhere they go on a line after
   it. off is where it starts, as Range counts, or -1 (a dual dialogue) */
static void Finish(Out *w, Para *p, int k, int dual, int centre, Notes *ns, long off)
{
    long n = p->c.n, a = 0, b = n, i, u;
    int j, any = 0;
    if (ns->n > 0) {
        while (a < b && (p->c.p[a] == ' ' || p->c.p[a] == '\n'))
            a++;
        while (b > a && (p->c.p[b - 1] == ' ' || p->c.p[b - 1] == '\n'))
            b--;
        u = off >= 0 ? Units(p, n) : 0;
        for (j = 0; j < ns->n; j++) {
            Note *o = &ns->v[j];
            if (off >= 0 && !o->used && o->from >= off && o->from <= off + u) {
                long to = o->to - off, at = 0;      /* Units(p, i), as i goes on */
                for (i = 0; i < n; i++)
                    if ((p->c.p[i] & 0xC0) != 0x80) {
                        if (at >= to)
                            break;
                        at += p->c.p[i] >= 0xF0 ? 2 : 1;
                    }
                o->put = i;
            }
            if (o->put >= 0 && !o->used) {
                any = 1;
                if (o->put < a) o->put = a;
                if (o->put > b) o->put = b;
            }
        }
    }
    if (k == kNotePara) {
        Buf t = { 0 };
        int brk = 0;
        for (i = 0; i < n; i++)
            if (p->c.p[i] == '\n')
                brk = 1;
            else
                NoteC(&t, p->c.p[i], &brk);
        NoteDone(&t);
        OwnLine(w, &t);
        free(t.p);
        Waiting(w, ns);
        return;
    }
    if (!any) {
        Emit(w, p, k, dual, centre);
        return;
    }
    if (a < b && (k == kScene || k == kDialog || (k == kAction && !centre))) {
        if (k == kScene)
            for (j = 0; j < ns->n; j++)
                if (ns->v[j].put >= 0)
                    ns->v[j].put = b;
        Weave(p, ns, w);
        Emit(w, p, k, dual, centre);
        return;
    }
    Emit(w, p, k, dual, centre);
    if (k == kChar || k == kParen) {
        for (j = 0; j < ns->n; j++)
            if (ns->v[j].put >= 0)
                ns->v[j].put = 0;       /* the start of what is said next */
        return;
    }
    Waiting(w, ns);
}

/* ---- the whole file ---- */

enum { eOther, eFinalDraft, eContent, eTitlePage, eDual, ePara, eText };

static int ElemOf(const unsigned char *s, long n)
{
    static const struct { const char *name; int e; } k[] = {
        { "FinalDraft", eFinalDraft }, { "Content", eContent }, { "TitlePage", eTitlePage },
        { "DualDialogue", eDual }, { "Paragraph", ePara }, { "Text", eText }, { NULL, 0 }
    };
    int i;
    for (i = 0; k[i].name; i++)
        if ((long)strlen(k[i].name) == n && !memcmp(s, k[i].name, n))
            return k[i].e;
    return eOther;
}

#define kDepth 64

/* The Fountain text of the Final Draft file in[0..n): *out is malloc'd
   (the caller frees it). Returns its length, or -1 if in isn't a Final
   Draft script, or -2 if memory runs out. */
long FdxToFountain(const unsigned char *in, long n, unsigned char **out)
{
    int stack[kDepth], depth = 0, sawRoot = 0;
    int where = 0;              /* the paragraph being read: 0 none, 1 script, 2 title page */
    int kind = kAction, centre = 0, style = 0, inText = 0, dual = 0;
    int paraAt = -1;            /* the stack depth of the paragraph being read */
    char align = 'L';
    Para p = { { 0 }, { 0 } };
    Title t;
    Out w;
    Buf all = { 0 };
    long paraTag = 0;           /* where that paragraph's tag is in the file */
    long i = 0, off = 0;        /* off: letters so far, as a note's Range counts */
    int nk = 0;
    Notes ns = { 0 };

    *out = NULL;
    memset(&t, 0, sizeof t);
    memset(&w, 0, sizeof w);
    w.keyBang = -1;
    if (n >= 3 && in[0] == 0xEF && in[1] == 0xBB && in[2] == 0xBF)
        i = 3;                  /* a byte-order mark */
    ReadNotes(in, n, &ns);
    while (i < n) {
        if (in[i] != '<') {
            if (inText && where) {
                unsigned char c = in[i], e[4];
                int en, k;
                long len;
                if (c == '&' && (len = Entity(in, i, n, e, &en)) > 0) {
                    for (k = 0; k < en; k++)
                        ParaAdd(&p, e[k], style);
                    i += len;
                    continue;
                }
                if (c == '\r') {
                    if (i + 1 < n && in[i + 1] == '\n')
                        i++;
                    c = '\n';
                } else if (c == '\t')
                    c = ' ';
                if (c >= 0x20 || c == '\n')
                    ParaAdd(&p, c, style);
            }
            i++;
            continue;
        }
        if (i + 4 <= n && !memcmp(in + i, "<!--", 4)) {
            long j = i + 4;
            while (j + 3 <= n && memcmp(in + j, "-->", 3))
                j++;
            i = j + 3;
            continue;
        }
        if (i + 9 <= n && !memcmp(in + i, "<![CDATA[", 9)) {
            long j = i + 9;
            while (j + 3 <= n && memcmp(in + j, "]]>", 3)) {
                if (inText && where)
                    ParaAdd(&p, in[j] == '\t' ? ' ' : in[j], style);
                j++;
            }
            i = j + 3;
            continue;
        }
        if (i + 1 < n && (in[i + 1] == '?' || in[i + 1] == '!')) {
            while (i < n && in[i] != '>')
                i++;
            i++;
            continue;
        }
        {                       /* a tag */
            long a = i + 1, nameEnd, attrEnd, j, tag = i;
            int closing = 0, selfClose = 0, e, parent, grand;
            char q = 0;
            if (a < n && in[a] == '/') {
                closing = 1;
                a++;
            }
            for (nameEnd = a; nameEnd < n && in[nameEnd] != ' ' && in[nameEnd] != '>' &&
                              in[nameEnd] != '/' && in[nameEnd] != '\t' &&
                              in[nameEnd] != '\n' && in[nameEnd] != '\r'; nameEnd++)
                ;
            for (j = nameEnd; j < n; j++) {
                if (q) {
                    if (in[j] == q)
                        q = 0;
                } else if (in[j] == '"' || in[j] == '\'')
                    q = (char)in[j];
                else if (in[j] == '>')
                    break;
            }
            attrEnd = j;
            if (attrEnd > nameEnd && in[attrEnd - 1] == '/')
                selfClose = 1;
            i = j + 1;
            e = ElemOf(in + a, nameEnd - a);
            if (closing) {
                if (depth > 0)
                    depth--;
                if (e == eText)
                    inText = 0;
                else if (e == eDual) {
                    int k;
                    dual = 0;
                    for (k = 0; k < ns.n; k++)      /* pinned to the dual dialogue */
                        if (!ns.v[k].used && ns.v[k].from >= off && ns.v[k].from < off + 3)
                            ns.v[k].put = 0;
                    Waiting(&w, &ns);
                    off += 3;
                }
                else if (e == ePara && where && depth == paraAt) {
                    if (where == 1) {
                        if (kind == kChar && dual)
                            dual++;     /* the first name makes it 2 for the second */
                        {
                            long u = Units(&p, p.c.n);
                            /* a note waiting for a speech that didn't come */
                            if (kind != kDialog && kind != kParen && kind != kNotePara)
                                for (j = 0; j < ns.n; j++)
                                    if (ns.v[j].put >= 0 && ns.v[j].tag < paraTag) {
                                        ns.v[j].used = 1;
                                        ns.v[j].put = -1;
                                        OwnLine(&w, &ns.v[j].t);
                                    }
                            Finish(&w, &p, kind, dual == 3 ? 2 : 0, centre, &ns,
                                   dual ? -1 : off);
                            if (!dual)
                                off += u + 1;
                        }
                    } else if (where == 2) {
                        Buf m = { 0 };
                        long s = 0, k;
                        Marked(&p, &m);
                        /* the title page plain: no marks, no escapes */
                        for (k = 0; k <= m.n; k++)
                            if (k == m.n || m.p[k] == '\n') {
                                long x, y = 0;
                                unsigned char *l = m.p + s;
                                for (x = 0; x < k - s; x++)
                                    if (l[x] == '\\' && x + 1 < k - s)
                                        l[y++] = l[++x];
                                    else if (l[x] != '*' && (l[x] != '_'))
                                        l[y++] = l[x];
                                TitleLine(&t, l, y, align);
                                s = k + 1;
                            }
                        free(m.p);
                    }
                    where = 0;
                    p.c.n = p.s.n = 0;
                }
                continue;
            }
            parent = depth > 0 ? stack[depth - 1] : -1;
            grand = depth > 1 ? stack[depth - 2] : -1;
            if (!sawRoot) {
                if (e != eFinalDraft)
                    break;      /* not a Final Draft file */
                sawRoot = 1;
            }
            if (e == eOther && where == 1 && depth == paraAt + 1) {
                while (nk < ns.n && ns.v[nk].tag < tag)
                    nk++;
                if (nk < ns.n && ns.v[nk].tag == tag && ns.v[nk].from < 0)
                    ns.v[nk].put = p.c.n;   /* an older file's note, in its place */
            }
            if (e == ePara) {
                char v[64];
                int script = (parent == eContent && grand == eFinalDraft) || parent == eDual;
                int title = parent == eContent && grand == eTitlePage;
                if (Attr(in + nameEnd, attrEnd - nameEnd, "StartsNewPage", v, sizeof v) &&
                    !strcmp(v, "Yes") && script)
                    w.newPage = 1;
                if (script || title) {
                    where = script ? 1 : 2;
                    paraAt = depth;
                    paraTag = tag;
                    p.c.n = p.s.n = 0;
                    kind = kAction;
                    if (Attr(in + nameEnd, attrEnd - nameEnd, "Type", v, sizeof v))
                        kind = KindOf(v);
                    align = 'L';
                    if (Attr(in + nameEnd, attrEnd - nameEnd, "Alignment", v, sizeof v))
                        align = !strcmp(v, "Center") ? 'C' : !strcmp(v, "Right") ? 'R' : 'L';
                    centre = align == 'C';
                    if (selfClose) {    /* <Paragraph .../>: an empty one */
                        if (where == 1 && !dual) {
                            Finish(&w, &p, kind, 0, centre, &ns, off);
                            off++;
                        }
                        where = 0;
                    }
                }
            } else if (e == eDual) {
                where = 0;      /* the paragraph holding it says nothing itself */
                p.c.n = p.s.n = 0;
                dual = 1;
            } else if (e == eText && where && depth == paraAt + 1 && !selfClose) {
                char v[64];
                style = 0;
                if (Attr(in + nameEnd, attrEnd - nameEnd, "Style", v, sizeof v)) {
                    if (strstr(v, "Bold")) style |= kBold;
                    if (strstr(v, "Italic")) style |= kItalic;
                    if (strstr(v, "Underline")) style |= kUnder;
                }
                inText = 1;
            }
            if (!selfClose && depth < kDepth)
                stack[depth++] = e;
        }
    }
    free(p.c.p);
    free(p.s.p);
    if (sawRoot)                /* notes with no place (or past the end) */
        for (nk = 0; nk < ns.n; nk++)
            if (!ns.v[nk].used)
                OwnLine(&w, &ns.v[nk].t);
    for (nk = 0; nk < ns.n; nk++)
        free(ns.v[nk].t.p);
    free(ns.v);
    if (ns.err)
        w.o.err = 1;
    if (!sawRoot) {
        free(w.o.p);
        for (i = 0; i < tKeys; i++)
            free(t.v[i].p);
        return -1;
    }
    TitleWrite(&t, &all);
    if (all.n > 0 && w.keyBang >= 0) {  /* below a title page: no need */
        memmove(w.o.p + w.keyBang, w.o.p + w.keyBang + 1, w.o.n - w.keyBang - 1);
        w.o.n--;
    }
    for (i = 0; i < tKeys; i++)
        free(t.v[i].p);
    Put(&all, w.o.p, w.o.n);
    free(w.o.p);
    if (all.err || w.o.err) {
        free(all.p);
        return -2;
    }
    if (!all.p)
        PutC(&all, '\n');
    *out = all.p;
    return all.n;
}
