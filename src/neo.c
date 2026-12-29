/* neo.c: a book written in NEO, brought in (File > Bring In Manuscript...,
 * the book's book.json chosen). A NEO book is a folder:
 *
 *   book.json           title, author, goal, days, the chapters in order,
 *                       their titles, kinds and outline notes, loose cards
 *   chapters/<id>.html  a chapter: a <p> a paragraph
 *   notes.html          the book's notes page; notes-<id>.html a chapter's
 *   stickies.json       the words of the placeholders, by their ids
 *   darlings.json       what was cut
 *
 * Out come the book's Markdown and the files Nova keeps beside it:
 * Notes.md, Darlings.md, Cards.md and Statistics.csv.
 *
 * Paragraphs: class "poetry" is a line of verse (| ), "flush" flush (^ ),
 * "litrpg" (a box in a game story) a quotation, "scene-break" a ***;
 * "ghost" is a section planned and not written. <span class="fn"
 * data-note> is a footnote, <span class="ph-mark" data-sid> a placeholder.
 * A paragraph with data-sec-id belongs to the outline note of that id,
 * which goes at the top of its section. Copyright, dedication and epigraph
 * pages go before the first chapter; a contents page is left out.
 *
 * Not brought in: covers, snapshots, alignment, print settings.
 * No Toolbox calls, so the shared tests can run it on Linux. */

#include <stdlib.h>
#include <string.h>
#include "import.h"
#include "neo.h"
#include "unnumb.h"

typedef unsigned char Boolean;
#define true 1
#define false 0

void *BigRoom(void *p, long n);                         /* buffer.c */
short PutUTF8(unsigned long u, unsigned char *o);       /* letters.c */

typedef const unsigned char *Text;

/* ---- JSON: places in the text, -1 for none. NEO writes it itself. ---- */

typedef struct { Text t; long n; } Json;

static long Ws(Json *j, long i)
{
    while (i < j->n && (j->t[i] == ' ' || j->t[i] == '\n' || j->t[i] == '\r' || j->t[i] == '\t'))
        i++;
    return i;
}

static long SkipString(Json *j, long i)
{
    for (i++; i < j->n && j->t[i] != '"'; i++)
        if (j->t[i] == '\\')
            i++;
    return i < j->n ? i + 1 : -1;
}

/* past the value at i */
static long Skip(Json *j, long i)
{
    long deep = 0;
    i = Ws(j, i);
    while (i >= 0 && i < j->n) {
        unsigned char c = j->t[i];
        if (c == '"') {
            i = SkipString(j, i);
            if (i < 0)
                return -1;
        } else if (c == '{' || c == '[') {
            deep++;
            i++;
        } else if (c == '}' || c == ']') {
            if (deep == 0)
                return i;
            deep--;
            i++;
        } else if (deep > 0)
            i++;
        else {                          /* a number, true, null */
            while (i < j->n && j->t[i] != ',' && j->t[i] != '}' && j->t[i] != ']' && j->t[i] > ' ')
                i++;
        }
        if (deep == 0)
            return i;
    }
    return -1;
}

/* The first thing in the object or array at i, or -1; then the next */
static long First(Json *j, long i)
{
    if (i < 0 || i >= j->n || (j->t[i] != '{' && j->t[i] != '['))
        return -1;
    i = Ws(j, i + 1);
    return i < j->n && j->t[i] != '}' && j->t[i] != ']' ? i : -1;
}

static long Next(Json *j, long i)
{
    if ((i = Skip(j, i)) < 0)
        return -1;
    i = Ws(j, i);
    return i < j->n && j->t[i] == ',' ? Ws(j, i + 1) : -1;
}

/* In an object, a thing is its key: the value after it */
static long Value(Json *j, long key)
{
    if (key < 0 || key >= j->n || j->t[key] != '"' || (key = SkipString(j, key)) < 0)
        return -1;
    key = Ws(j, key);
    return key < j->n && j->t[key] == ':' ? Ws(j, key + 1) : -1;
}

static Boolean KeyIs(Json *j, long i, const char *k, long n)
{
    return i + n + 1 < j->n && j->t[i] == '"' && memcmp(j->t + i + 1, k, n) == 0 && j->t[i + n + 1] == '"';
}

/* the value of key k in the object at i */
static long GetN(Json *j, long i, const char *k, long n)
{
    for (i = First(j, i); i >= 0; ) {
        long v = Value(j, i);
        if (v < 0)
            return -1;
        if (KeyIs(j, i, k, n))
            return v;
        if ((v = Skip(j, v)) < 0)
            return -1;
        v = Ws(j, v);
        i = v < j->n && j->t[v] == ',' ? Ws(j, v + 1) : -1;
    }
    return -1;
}

static long Get(Json *j, long i, const char *k)
{
    return GetN(j, i, k, (long)strlen(k));
}

static long Number(Json *j, long i)
{
    long v = 0;
    Boolean minus = false;
    if (i < 0)
        return 0;
    if (i < j->n && j->t[i] == '-')
        minus = true, i++;
    while (i < j->n && j->t[i] >= '0' && j->t[i] <= '9' && v < 100000000L)
        v = v * 10 + j->t[i++] - '0';
    return minus ? -v : v;
}

static long Hex4(Json *j, long i)
{
    long v = 0, k;
    for (k = 0; k < 4 && i + k < j->n; k++) {
        unsigned char c = j->t[i + k];
        v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : ((c | 32) - 'a' + 10) & 15);
    }
    return v;
}

/* the string at i as it is in UTF-8, on the end of o */
static void Raw(Json *j, long i, Buf *o)
{
    if (i < 0 || i >= j->n || j->t[i] != '"')
        return;
    for (i++; i < j->n && j->t[i] != '"'; i++) {
        unsigned char c = j->t[i], u8[4];
        if (c != '\\') {
            MdPutC(o, c);
            continue;
        }
        if (++i >= j->n)
            break;
        c = j->t[i];
        if (c == 'n')
            MdPutC(o, '\n');
        else if (c == 't')
            MdPutC(o, ' ');
        else if (c == 'u') {
            unsigned long u = (unsigned long)Hex4(j, i + 1);
            i += 4;
            if (u >= 0xD800 && u < 0xDC00 && i + 6 < j->n && j->t[i + 1] == '\\' && j->t[i + 2] == 'u') {
                u = 0x10000 + ((u - 0xD800) << 10) + ((unsigned long)Hex4(j, i + 3) - 0xDC00);
                i += 6;
            }
            MdPut(o, u8, PutUTF8(u, u8));
        } else if (c != 'r' && c != 'b' && c != 'f')
            MdPutC(o, c);
    }
}

/* v in figures, at least w of them (no sprintf: it adds 57K to the app) */
static void Num(Buf *o, long v, short w)
{
    char s[24];
    short k = 0;
    do
        s[k++] = (char)('0' + v % 10);
    while ((v /= 10) > 0);
    while (k < w)
        s[k++] = '0';
    while (k > 0)
        MdPutC(o, s[--k]);
}

/* a + id[0..n) + b, as a file's name */
static void FileName(char *f, const char *a, const char *id, long n, const char *b)
{
    strcpy(f, a);
    strncat(f, id, n);
    strcat(f, b);
}

/* ---- letters ---- */

/* the letter at *i of UTF-8 t, *i moved past it */
static unsigned long Letter(Text t, long n, long *i)
{
    unsigned char c = t[*i];
    short more = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    unsigned long u = more == 0 ? c : c & (0x3F >> more);
    (*i)++;
    while (more-- > 0 && *i < n && (t[*i] & 0xC0) == 0x80)
        u = u << 6 | (t[(*i)++] & 0x3F);
    return u;
}

/* UTF-8 t in Mac Roman, on one line: spaces for line ends */
static void Plain(Buf *o, Text t, long n)
{
    long i = 0, start = o->n;
    while (i < n) {
        unsigned long u = Letter(t, n, &i);
        if (u == '\n' || u == '\r' || u == '\t')
            u = ' ';
        if (u == 0x200B || u == 0xFEFF)
            continue;
        if (u == ' ' && (o->n == start || o->p[o->n - 1] == ' '))
            continue;
        MdPutU(o, u);
    }
    while (o->n > start && o->p[o->n - 1] == ' ')
        o->n--;
}

/* the string at i in Mac Roman, on one line */
static void Words(Json *j, long i, Buf *o)
{
    Buf r = { 0 };
    Raw(j, i, &r);
    if (r.err)
        o->err = 1;
    else
        Plain(o, r.p, r.n);
    BigRoom(r.p, 0);
}

static void PWords(Json *j, long i, unsigned char *s, short max)
{
    Buf b = { 0 };
    Words(j, i, &b);
    s[0] = (unsigned char)(b.n > max ? max : b.n);
    if (s[0])
        memcpy(s + 1, b.p, s[0]);
    BigRoom(b.p, 0);
}

/* An outline note as Nova has it, a paragraph of its own */
static void Note(Buf *o, Text t, long n)
{
    long i;
    MdPutS(o, "<!-- ");
    for (i = 0; i < n; i++) {
        if (t[i] == '>' && i >= 2 && t[i - 1] == '-' && t[i - 2] == '-')
            MdPutC(o, ' ');             /* or it would end there */
        MdPutC(o, t[i]);
    }
    MdPutS(o, " -->\n\n");
}

/* ---- a page: NEO's HTML as Markdown ---- */

typedef struct {
    Json *book, *stick;         /* book.json; stickies.json, or NULL */
    long notes;                 /* the chapter's outline notes in book (sectionNotes), or -1 */
    unsigned char *used;        /* which of them have been placed */
    long nNotes;
    Boolean notesPage;          /* a notes page: headings are bold, lists kept */
    Boolean flushAll;           /* a dedication, say: every paragraph flush */
    long words;                 /* paragraphs with something in them */
    Buf *o;
    long sect;                  /* where the section being written starts, in o */
    Buf t, st;                  /* the paragraph so far, and its styles */
    short b, i, u, s;           /* how deep in each */
    enum { kPlain, kVerse, kFlush, kBox, kScene, kGhost, kItem, kHeading } kind, was;
    Boolean gap;                /* an empty line of verse, if more follows */
} Page;

/* the value of attribute name in the tag t[a..e), into v; false if none */
static Boolean Attr(Text t, long a, long e, const char *name, Buf *v)
{
    long k = (long)strlen(name);
    v->n = 0;
    while (a < e) {
        while (a < e && t[a] > ' ' && t[a] != '"')
            a++;
        while (a < e && t[a] <= ' ')
            a++;
        if (a + k + 1 < e && memcmp(t + a, name, k) == 0 && t[a + k] == '=' && t[a + k + 1] == '"') {
            for (a += k + 2; a < e && t[a] != '"'; a++)
                MdPutC(v, t[a]);
            return true;
        }
        while (a < e && t[a] > ' ' && t[a] != '=')
            a++;
        if (a + 1 < e && t[a] == '=' && t[a + 1] == '"') {
            for (a += 2; a < e && t[a] != '"'; a++)
                ;
            a++;
        }
    }
    return false;
}

/* is word w one of those in v? */
static Boolean HasWord(Buf *v, const char *w)
{
    long k = (long)strlen(w), i;
    for (i = 0; i + k <= v->n; i++)
        if (memcmp(v->p + i, w, k) == 0 && (i == 0 || v->p[i - 1] == ' ') && (i + k == v->n || v->p[i + k] == ' '))
            return true;
    return false;
}

/* The entity at t[i] ('&'): its letter, *i moved past it; or '&' itself */
static unsigned long Entity(Text t, long n, long *i)
{
    static const struct { const char *s; unsigned long u; } known[] = {
        { "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' }, { "quot;", '"' }, { "apos;", '\'' }, { "nbsp;", 0xA0 }
    };
    long a = *i + 1;
    unsigned k;
    for (k = 0; k < sizeof(known) / sizeof(known[0]); k++) {
        long m = (long)strlen(known[k].s);
        if (a + m <= n && memcmp(t + a, known[k].s, m) == 0) {
            *i = a + m;
            return known[k].u;
        }
    }
    if (a < n && t[a] == '#') {
        unsigned long u = 0;
        Boolean hex = a + 1 < n && (t[a + 1] | 32) == 'x';
        long e = a + (hex ? 2 : 1), from = e;
        for (; e < n && e < from + 7 && t[e] != ';'; e++) {
            unsigned char c = t[e] | 32;
            if (t[e] >= '0' && t[e] <= '9')
                u = u * (hex ? 16 : 10) + (t[e] - '0');
            else if (hex && c >= 'a' && c <= 'f')
                u = u * 16 + (c - 'a' + 10);
            else
                break;
        }
        if (e > from && e < n && t[e] == ';') {
            *i = e + 1;
            return u;
        }
    }
    (*i)++;
    return '&';
}

static void Char(Page *g, unsigned long u)
{
    long was = g->t.n;
    unsigned char sty = (g->b > 0 ? 1 : 0) | (g->i > 0 ? 2 : 0) | (g->u > 0 ? 4 : 0) | (g->s > 0 ? 8 : 0);
    if (u == 0x200B || u == 0xFEFF)
        return;
    if (u < ' ' || u == 0xA0)
        u = ' ';
    if (u == ' ' && (g->t.n == 0 || g->t.p[g->t.n - 1] == ' '))
        return;
    MdPutU(&g->t, u);
    for (; was < g->t.n; was++)
        MdPutC(&g->st, sty);
}

/* s, with entities, into the paragraph with no style (a note's words) */
static void Quiet(Page *g, Text s, long n)
{
    short b = g->b, i = g->i, u = g->u, k = g->s;
    long at = 0;
    g->b = g->i = g->u = g->s = 0;
    while (at < n) {
        if (s[at] == '&')
            Char(g, Entity(s, n, &at));
        else
            Char(g, Letter(s, n, &at));
    }
    g->b = b, g->i = i, g->u = u, g->s = k;
}

/* the paragraph is done */
static void End(Page *g)
{
    Buf *o = g->o;
    while (g->t.n > 0 && g->t.p[g->t.n - 1] == ' ')
        g->t.n--;
    g->st.n = g->t.n;
    if (g->kind == kScene) {
        MdPutS(o, "***\n\n");
        g->sect = o->n;
        g->gap = false;
    } else if (g->kind == kGhost)
        ;
    else if (g->t.n == 0) {
        if (g->kind == kVerse && g->was == kVerse)
            g->gap = true;              /* between verses */
        g->kind = kPlain;
        return;
    } else {
        Boolean flush = g->flushAll && g->kind == kPlain;
        if (g->kind == kVerse && g->was == kVerse) {
            o->n--;                     /* the next line of the same verse */
            if (g->gap)
                MdPutS(o, "|\n");
        }
        if (g->kind == kItem && g->was == kItem)
            o->n--;
        if (g->kind == kVerse)
            MdPutS(o, "| ");
        else if (g->kind == kFlush || flush)
            MdPutS(o, "^ ");
        else if (g->kind == kBox)
            MdPutS(o, "> ");
        else if (g->kind == kItem)
            MdPutS(o, "- ");
        else if (g->t.p[0] == '#')
            MdPutC(o, '\\');            /* or it would be a heading */
        if (g->kind == kHeading)
            memset(g->st.p, 1, g->st.n);
        MdStyled(o, g->t.p, g->st.p, g->t.n);
        MdPutS(o, "\n\n");
        g->gap = false;
        g->words++;
    }
    g->was = g->kind;
    g->kind = kPlain;
    g->t.n = g->st.n = 0;
}

/* The outline note whose id is id goes at the top of the section. */
static void Place(Page *g, Buf *id)
{
    long i, k = 0;
    if (g->notes < 0)
        return;
    for (i = First(g->book, g->notes); i >= 0; i = Next(g->book, i), k++) {
        long v = Get(g->book, i, "id");
        if (v >= 0 && k < g->nNotes && !g->used[k] && KeyIs(g->book, v, (const char *)id->p, id->n)) {
            Buf w = { 0 }, n = { 0 };
            g->used[k] = 1;
            Words(g->book, Get(g->book, i, "text"), &w);
            if (w.n > 0) {
                long at = g->sect;
                Buf *o = g->o;
                Note(&n, w.p, w.n);
                MdPut(o, n.p, n.n);     /* room for it; then the rest moves */
                if (!o->err && !n.err) {
                    memmove(o->p + at + n.n, o->p + at, o->n - n.n - at);
                    memcpy(o->p + at, n.p, n.n);
                    g->sect += n.n;
                }
            }
            if (w.err || n.err)
                g->o->err = 1;
            BigRoom(w.p, 0);
            BigRoom(n.p, 0);
            return;
        }
    }
}

/* A placeholder: [[its words]] */
static void Flag(Page *g, Buf *sid)
{
    Buf w = { 0 };
    if (g->stick) {
        long i;
        for (i = First(g->stick, 0); i >= 0; i = Next(g->stick, i)) {
            long v = Get(g->stick, i, "id");
            if (v >= 0 && KeyIs(g->stick, v, (const char *)sid->p, sid->n)) {
                Raw(g->stick, Get(g->stick, i, "text"), &w);
                break;
            }
        }
    }
    Quiet(g, (Text)"[[", 2);
    if (w.n > 0) {
        long i;
        for (i = 0; i < w.n; i++)       /* words, not HTML: no entities, and no early end */
            if (w.p[i] == ']' || w.p[i] == '&')
                w.p[i] = w.p[i] == '&' ? '+' : ')';
        Quiet(g, w.p, w.n);
    } else
        Quiet(g, (Text)"?", 1);
    Quiet(g, (Text)"]]", 2);
    BigRoom(w.p, 0);
}

static Boolean Tag(Text t, long a, long e, const char *name)
{
    long k = (long)strlen(name), i;
    if (e - a < k)
        return false;
    for (i = 0; i < k; i++)
        if ((t[a + i] | 32) != (unsigned char)name[i])
            return false;
    return a + k == e || t[a + k] <= ' ' || t[a + k] == '/';
}

/* The HTML t (n long, UTF-8) as Markdown, on the end of g->o. */
static void Html(Page *g, Text t, long n)
{
    long i = 0, hide = 0;               /* in how many spans, from one left out */
    Buf v = { 0 };
    g->t.n = g->st.n = 0;
    g->b = g->i = g->u = g->s = 0;
    g->kind = g->was = kPlain;
    g->gap = false;
    g->sect = g->o->n;
    while (i < n) {
        long a, e;
        Boolean close;
        if (t[i] != '<') {
            unsigned long u = t[i] == '&' ? Entity(t, n, &i) : Letter(t, n, &i);
            if (!hide && g->kind != kGhost && g->kind != kScene)
                Char(g, u);
            continue;
        }
        if (i + 3 < n && memcmp(t + i, "<!--", 4) == 0) {
            for (i += 4; i + 2 < n && memcmp(t + i, "-->", 3) != 0; i++)
                ;
            i += 3;
            continue;
        }
        a = ++i;
        {                               /* the tag's end, past any > in quotes */
            Boolean q = false;
            for (; i < n && (q || t[i] != '>'); i++)
                if (t[i] == '"')
                    q = !q;
        }
        e = i++;
        if (e > n)
            break;
        close = a < e && t[a] == '/';
        if (close)
            a++;
        if (Tag(t, a, e, "span")) {
            if (close) {
                if (hide > 0)
                    hide--;
                continue;
            }
            if (hide > 0) {
                hide++;
                continue;
            }
            Attr(t, a, e, "class", &v);
            if (HasWord(&v, "fn")) {
                hide = 1;
                if (Attr(t, a, e, "data-note", &v) && v.n > 0) {
                    while (g->t.n > 0 && g->t.p[g->t.n - 1] == ' ')
                        g->t.n--, g->st.n--;
                    Quiet(g, (Text)"^[", 2);
                    Quiet(g, v.p, v.n);
                    Quiet(g, (Text)"]", 1);
                }
            } else if (HasWord(&v, "ph-mark")) {
                hide = 1;
                Attr(t, a, e, "data-sid", &v);
                Flag(g, &v);
            } else if (HasWord(&v, "darling-anchor"))
                hide = 1;
            continue;
        }
        if (Tag(t, a, e, "b") || Tag(t, a, e, "strong"))
            g->b += close ? -1 : 1;
        else if (Tag(t, a, e, "i") || Tag(t, a, e, "em"))
            g->i += close ? -1 : 1;
        else if (Tag(t, a, e, "u"))
            g->u += close ? -1 : 1;
        else if (Tag(t, a, e, "s") || Tag(t, a, e, "strike") || Tag(t, a, e, "del"))
            g->s += close ? -1 : 1;
        else if (Tag(t, a, e, "br")) {
            short was = g->kind;
            if (g->t.n > 0 && (was == kVerse || was == kFlush || g->notesPage || g->flushAll)) {
                End(g);
                g->kind = was;
            } else if (!hide)
                Char(g, ' ');
        } else if (Tag(t, a, e, "p") || Tag(t, a, e, "div") || Tag(t, a, e, "li") || Tag(t, a, e, "blockquote") ||
                   Tag(t, a, e, "ul") || Tag(t, a, e, "ol") || (e - a >= 2 && (t[a] | 32) == 'h' && t[a + 1] >= '1' && t[a + 1] <= '6')) {
            if (close || g->t.n > 0)
                End(g);
            hide = 0;
            if (close)
                continue;
            g->b = g->i = g->u = g->s = 0;
            Attr(t, a, e, "class", &v);
            g->kind = HasWord(&v, "scene-break") ? kScene : HasWord(&v, "ghost") ? kGhost :
                      HasWord(&v, "litrpg") ? kBox : HasWord(&v, "poetry") ? kVerse :
                      HasWord(&v, "flush") ? kFlush : Tag(t, a, e, "li") ? kItem :
                      (t[a] | 32) == 'h' ? kHeading : kPlain;
            if (g->kind != kScene && Attr(t, a, e, "data-sec-id", &v))
                Place(g, &v);
        }
    }
    if (g->t.n > 0)
        End(g);
    if (g->t.err || g->st.err || v.err)
        g->o->err = 1;
    BigRoom(v.p, 0);
    BigRoom(g->t.p, 0);
    BigRoom(g->st.p, 0);
    memset(&g->t, 0, sizeof(Buf));
    memset(&g->st, 0, sizeof(Buf));
}

/* ---- the book ---- */

enum { cChapter, cUnnumbered, cPrologue, cEpilogue, cPart, cThanks, cAbout, cFront, cContents };

static short Kind(Json *j, long kinds, long id, long idN, long pro, long epi)
{
    static const struct { const char *s; short k; } known[] = {
        { "unnumbered", cUnnumbered }, { "prologue", cPrologue }, { "epilogue", cEpilogue }, { "part", cPart },
        { "acknowledgments", cThanks }, { "about", cAbout }, { "copyright", cFront }, { "dedication", cFront },
        { "epigraph", cFront }, { "contents", cContents }
    };
    long v = GetN(j, kinds, (const char *)j->t + id + 1, idN);
    unsigned k;
    if (v >= 0)
        for (k = 0; k < sizeof(known) / sizeof(known[0]); k++)
            if (KeyIs(j, v, known[k].s, (long)strlen(known[k].s)))
                return known[k].k;
    if (pro >= 0 && KeyIs(j, pro, (const char *)j->t + id + 1, idN))      /* NEO 1.0's */
        return cPrologue;
    if (epi >= 0 && KeyIs(j, epi, (const char *)j->t + id + 1, idN))
        return cEpilogue;
    return cChapter;
}

/* "2026-12-08T21:41:07.123Z" as "Dec 8, 2026 9:41 PM", zone minutes east
   of Greenwich */
static void Date(Text d, long n, short zone, Buf *o)
{
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int y, m, k, h, mi;
    char c[24];
    if (n < 16)
        return;
    memcpy(c, d, 16);
    c[16] = 0;
    y = atoi(c), m = atoi(c + 5), k = atoi(c + 8), h = atoi(c + 11), mi = atoi(c + 14);
    if (m < 1 || m > 12)
        return;
    {
        static const char len[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int at = h * 60 + mi + zone;
#define DAYS(m) (len[(m) - 1] + ((m) == 2 && y % 4 == 0))
        if (at < 0) {
            at += 1440;
            if (--k < 1) {
                if (--m < 1)
                    m = 12, y--;
                k = DAYS(m);
            }
        } else if (at >= 1440) {
            at -= 1440;
            if (++k > DAYS(m)) {
                k = 1;
                if (++m > 12)
                    m = 1, y++;
            }
        }
        h = at / 60;
        mi = at % 60;
    }
    MdPut(o, mon + 3 * (m - 1), 3);
    MdPutC(o, ' ');
    Num(o, k, 1);
    MdPutS(o, ", ");
    Num(o, y, 1);
    MdPutC(o, ' ');
    Num(o, h % 12 ? h % 12 : 12, 1);
    MdPutC(o, ':');
    Num(o, mi, 2);
    MdPutS(o, h < 12 ? " AM" : " PM");
}

typedef struct { char day[11]; long a, b; } Day;

static int ByDay(const void *a, const void *b)
{
    return strcmp(((const Day *)a)->day, ((const Day *)b)->day);
}

/* its days as Statistics.csv, oldest first */
static void Days(Json *j, long at, Buf *o)
{
    Day *r = NULL;
    long n = 0, i, k = 0;
    for (i = First(j, at); i >= 0; i = Next(j, Value(j, i)))
        n++;
    if (n == 0 || !(r = (Day *)malloc(n * sizeof(Day)))) {
        if (n > 0)
            o->err = 1;
        return;
    }
    for (i = First(j, at); i >= 0; i = Next(j, Value(j, i))) {
        long v = Value(j, i), q;
        for (q = 0; q < 10; q++)        /* "2026-12-08" */
            if (i + 1 + q >= j->n || !(q == 4 || q == 7 ? j->t[i + 1 + q] == '-' :
                                       j->t[i + 1 + q] >= '0' && j->t[i + 1 + q] <= '9'))
                break;
        if (q == 10 && i + 11 < j->n && j->t[i + 11] == '"') {
            memcpy(r[k].day, j->t + i + 1, 10);
            r[k].day[10] = 0;
            r[k].a = Number(j, Get(j, v, "start"));
            r[k].b = Number(j, Get(j, v, "end"));
            k++;
        }
    }
    qsort(r, k, sizeof(Day), ByDay);
    if (k > 0)
        MdPutS(o, "Date,Words at start,Words at end,Words written,Minutes writing,Minutes open\n");
    for (i = 0; i < k; i++) {
        MdPutS(o, r[i].day);
        MdPutC(o, ',');
        Num(o, r[i].a > 0 ? r[i].a : 0, 1);     /* (below 0 if older words were cut) */
        MdPutC(o, ',');
        Num(o, r[i].b, 1);
        MdPutC(o, ',');
        Num(o, r[i].b > r[i].a ? r[i].b - r[i].a : 0, 1);
        MdPutS(o, ",,\n");
    }
    free(r);
}

/* A notes page as a section of Notes.md, under name (NULL: the book's) */
static void NotesPage(Page *g, Buf *o, NeoFile get, const char *file, Buf *name)
{
    long n, i;
    unsigned char *h = get(file, &n);
    Buf p = { 0 };
    if (!h)
        return;
    g->o = &p;
    g->words = 0;
    Html(g, h, n);
    BigRoom(h, 0);
    if (g->words > 0) {
        if (name) {
            MdPutS(o, "## ");
            MdPut(o, name->p, name->n > 47 ? 47 : name->n);
            MdPutS(o, "\n\n");
        }
        for (i = 0; i < p.n; i++)
            MdPutC(o, p.p[i]);
    }
    if (p.err)
        o->err = 1;
    BigRoom(p.p, 0);
}

/* ---- where a darling was ---- */

typedef struct { long at, end; } Spot;  /* a chapter, in the Markdown */

/* is there a space at t[i] (or its last byte: a no-break one is C2 A0)? */
static Boolean Space(Text t, long n, long i)
{
    return t[i] == ' ' || (t[i] == 0xC2 && i + 1 < n && t[i + 1] == 0xA0) ||
           (t[i] == 0xA0 && i > 0 && t[i - 1] == 0xC2);
}

/* Is t[i] left out of a comparison: spaces, line ends and the marks */
static Boolean Quieted(unsigned char c)
{
    return c <= ' ' || strchr("*_~|^>\\", c) != NULL;
}

/* From i, past what NEO's words for a place haven't got: marks, a note
   on a card, a footnote, a placeholder. */
static long PastMarks(Text t, long i, long end)
{
    for (;;) {
        const char *to = NULL;
        if (i + 1 < end && t[i] == '^' && t[i + 1] == '[')
            to = "]";
        else if (i + 1 < end && t[i] == '[' && t[i + 1] == '[')
            to = "]]";
        else if (i + 3 < end && memcmp(t + i, "<!--", 4) == 0)
            to = "-->";
        if (to) {
            long k = (long)strlen(to);
            while (i + k <= end && memcmp(t + i, to, k) != 0)
                i++;
            i += k;
        } else if (i < end && Quieted(t[i]))
            i++;
        else
            return i < end ? i : end;
    }
}

/* s's place in t[from..end), marks aside: where it starts (*a) and ends */
static Boolean FindWords(Text t, long from, long end, Buf *s, long *a, long *b)
{
    long i, j, k;
    if (s->n == 0)
        return false;
    for (i = PastMarks(t, from, end); i < end; i = PastMarks(t, i + 1, end)) {
        if (t[i] != s->p[0])
            continue;
        for (j = i, k = 1; k < s->n; k++) {
            j = PastMarks(t, j + 1, end);
            if (j >= end || t[j] != s->p[k])
                break;
        }
        if (k == s->n) {
            *a = i;
            *b = j + 1;
            return true;
        }
    }
    return false;
}

/* the string key of darling i, only its letters; *space: it ends in one */
static void Letters(Json *j, long i, const char *key, Buf *o, Boolean *space)
{
    Buf r = { 0 }, m = { 0 };
    long k, at = 0;
    Raw(j, Get(j, i, key), &r);
    *space = r.n > 0 && Space(r.p, r.n, r.n - 1);
    while (at < r.n) {
        unsigned long u = Letter(r.p, r.n, &at);
        if (u != 0x2691 && u != 0x200B && u != 0xA0 && u != 0xFFFD)     /* (a placeholder's flag) */
            MdPutU(&m, u);
    }
    for (k = 0; k < m.n; k++)
        if (!Quieted(m.p[k]))
            MdPutC(o, m.p[k]);
    if (r.err || m.err)
        o->err = 1;
    BigRoom(r.p, 0);
    BigRoom(m.p, 0);
}

/* up to 60 letters of the book, t[a..e), as darlings.c keeps them */
static void Anchor(Buf *o, Text t, long a, long e)
{
    for (; a < e; a++) {
        if (t[a] == '\n') {
            if (a + 1 < e && t[a + 1] == '\n')
                a++;
            MdPutS(o, "\\r");
        } else {
            if (t[a] == '\\')
                MdPutC(o, '\\');
            MdPutC(o, t[a]);
        }
    }
}

/* The lines "before: " and "after: " of darling i, cut from chapter c.
   NEO keeps the 60 letters either side as they look, paragraphs run
   together; Nova looks for its own text, marks and all, so the place is
   found here and written as Nova would. True if it was cut from between
   two spaces, now one: it needs one after it, going back. */
static Boolean Around(Buf *o, Buf *md, Spot *c, Json *j, long i)
{
    Buf pre = { 0 }, suf = { 0 }, all = { 0 };
    Boolean space, no, two = false;
    long a, b, at = -1;
    Letters(j, i, "anchorPrefix", &pre, &space);
    Letters(j, i, "anchorSuffix", &suf, &no);
    if (c && pre.n + suf.n > 0) {
        Text t = md->p;
        MdPut(&all, pre.p, pre.n);
        MdPut(&all, suf.p, suf.n);
        if (pre.n > 0 && FindWords(t, c->at, c->end, &all, &a, &b)) {
            all.n = pre.n;              /* there: where do the first words end? */
            FindWords(t, a, c->end, &all, &a, &at);
        } else if (pre.n > 0 && FindWords(t, c->at, c->end, &pre, &a, &b))
            at = b;
        else if (FindWords(t, c->at, c->end, &suf, &a, &b))
            at = a;
        if (at >= 0 && pre.n > 0) {     /* past the marks that close with it */
            while (at < c->end && (t[at] == '*' || t[at] == '_' || t[at] == '~') && t[at] == t[at - 1])
                at++;
            if (space && at < c->end && t[at] == ' ') {
                long v = Get(j, i, "anchorSuffix");
                at++;
                two = v >= 0 && Space(j->t + v + 1, j->n - v - 1, 0);
            }
        }
    }
    MdPutS(o, "\nbefore: ");
    if (at >= 0)
        Anchor(o, md->p, at - 60 > c->at ? at - 60 : c->at, at);
    MdPutS(o, "\nafter: ");
    if (at >= 0)
        Anchor(o, md->p, at, at + 60 < c->end ? at + 60 : c->end);
    MdPutC(o, '\n');
    if (pre.err || suf.err || all.err)
        o->err = 1;
    BigRoom(pre.p, 0);
    BigRoom(suf.p, 0);
    BigRoom(all.p, 0);
    return two;
}

static void Give(Buf *b, unsigned char **p, long *n)
{
    while (b->n > 0 && b->p[b->n - 1] == '\n')
        b->n--;
    if (b->n == 0) {
        BigRoom(b->p, 0);
        *p = NULL;
        *n = 0;
        return;
    }
    MdPutC(b, '\n');
    MdPutC(b, 0);                       /* a sentinel, for ImportMarkdown */
    *p = b->p;
    *n = b->n - 1;
}

void NeoFree(NeoBook *b)
{
    BigRoom(b->md, 0);
    BigRoom(b->notes, 0);
    BigRoom(b->darl, 0);
    BigRoom(b->cards, 0);
    BigRoom(b->stats, 0);
    b->md = b->notes = b->darl = b->cards = b->stats = NULL;
}

short NeoRead(unsigned char *json, long n, NeoFile get, short zone, NeoBook *b)
{
    Json j, stick, darl;
    Page g;
    Buf md = { 0 }, notes = { 0 }, dars = { 0 }, cards = { 0 }, stats = { 0 }, labels = { 0 }, name = { 0 }, w = { 0 };
    unsigned char *sticks = NULL, *dj = NULL;
    long order, titles, kinds, cnotes, snotes, pro, epi, i, k, total = 0, parts = 0, num = 0, from, nSpots = 0;
    Spot *spots = NULL;
    short err = 0;
    Boolean begun = false;
    char file[80];

    memset(b, 0, sizeof(*b));
    memset(&g, 0, sizeof(g));
    j.t = json;
    j.n = n;
    if (n >= 3 && json[0] == 0xEF)      /* a byte-order mark */
        j.t += 3, j.n -= 3;
    if ((k = Ws(&j, 0)) > 0)
        j.t += k, j.n -= k;
    order = j.n > 0 && j.t[0] == '{' && Skip(&j, 0) > 0 ? Get(&j, 0, "chapterOrder") : -1;
    if (order < 0 || j.t[order] != '[') {
        BigRoom(json, 0);
        return kNeoNot;
    }
    i = Get(&j, 0, "format");
    if (i >= 0 && KeyIs(&j, i, "screenplay", 10)) {
        BigRoom(json, 0);
        return kNeoScript;
    }
    PWords(&j, Get(&j, 0, "title"), b->title, 200);
    PWords(&j, Get(&j, 0, "author"), b->author, 63);
    if (b->title[0] == 8 && memcmp(b->title + 1, "Untitled", 8) == 0)
        b->title[0] = 0;
    if (b->author[0] == 9 && memcmp(b->author + 1, "Anonymous", 9) == 0)
        b->author[0] = 0;
    b->goal = Number(&j, Get(&j, 0, "wordGoal"));
    titles = Get(&j, 0, "chapterTitles");
    kinds = Get(&j, 0, "chapterKinds");
    cnotes = Get(&j, 0, "chapterNotes");
    snotes = Get(&j, 0, "sectionNotes");
    pro = Get(&j, 0, "prologue");
    epi = Get(&j, 0, "epilogue");
    sticks = get("stickies.json", &stick.n);
    stick.t = sticks;
    g.book = &j;
    g.stick = sticks && stick.n > 0 && sticks[0] == '[' ? &stick : NULL;
    g.notes = -1;

    /* the notes page for the book, what else its title page says first */
    {
        static const char *const more[2][2] = { { "subtitle", "Subtitle: " }, { "series", "Series: " } };
        for (k = 0; k < 2; k++) {
            w.n = 0;
            Words(&j, Get(&j, 0, more[k][0]), &w);
            if (w.n > 0) {
                MdPutS(&notes, more[k][1]);
                MdPut(&notes, w.p, w.n);
                MdPutS(&notes, "\n\n");
            }
        }
        g.notesPage = true;
        NotesPage(&g, &notes, get, "notes.html", NULL);
        g.notesPage = false;
    }

    for (i = First(&j, order); i >= 0; i = Next(&j, i))
        total++;
    if (total > 0 && !(spots = (Spot *)malloc(total * sizeof(Spot))))
        md.err = 1;
    for (i = First(&j, order); i >= 0 && !err; i = Next(&j, i)) {
        const char *id = (const char *)j.t + i + 1;
        long idN = SkipString(&j, i) - i - 2, hn, start, v;
        short kind;
        unsigned char *h;
        if (j.t[i] != '"' || idN < 1 || idN > 60)
            continue;
        kind = Kind(&j, kinds, i, idN, i == First(&j, order) ? pro : -1, Next(&j, i) < 0 ? epi : -1);
        if (kind == cContents)
            continue;
        FileName(file, "chapters/", id, idN, ".html");
        h = get(file, &hn);
        if (!h) {
            FileName(b->missing, "", id, idN > 50 ? 50 : idN, ".html");
            err = kNeoMissing;
            break;
        }
        from = md.n;
        g.o = &md;
        g.words = 0;
        g.flushAll = kind == cFront;
        g.notes = GetN(&j, snotes, id, idN);
        g.nNotes = 0;
        for (v = First(&j, g.notes); v >= 0; v = Next(&j, v))
            g.nNotes++;
        g.used = g.nNotes ? (unsigned char *)calloc(g.nNotes, 1) : NULL;
        if (g.nNotes && !g.used)
            g.nNotes = 0, md.err = 1;
        /* its name */
        name.n = w.n = 0;
        Words(&j, GetN(&j, titles, id, idN), &w);
        if (kind == cPrologue || kind == cEpilogue) {
            MdPutS(&name, kind == cPrologue ? "Prologue" : "Epilogue");
            if (w.n > 0)
                MdPutS(&name, ": ");
        } else if (kind == cThanks || kind == cAbout)
            MdPutS(&name, kind == cThanks ? "Acknowledgments" : "About the Author");
        else if (kind == cFront && w.n == 0) {  /* (needs its name if it comes after a heading) */
            static const char *const front[] = { "Copyright", "Dedication", "Epigraph" };
            long v = GetN(&j, kinds, id, idN);
            for (k = 0; k < 3; k++)
                if (v >= 0 && v + 1 < j.n && (j.t[v + 1] | 32) == (front[k][0] | 32))
                    MdPutS(&name, front[k]);
        }
        if (kind != cThanks && kind != cAbout && kind != cPart)
            MdPut(&name, w.p, w.n);
        if (!begun && (kind == cFront || (kind == cUnnumbered && name.n == 0 && g.nNotes == 0 &&
                                          GetN(&j, cnotes, id, idN) < 0))) {
            if (md.n > 0)               /* before the first chapter, with no heading */
                MdPutS(&md, "***\n\n");
            Html(&g, h, hn);
        } else {
            Buf body = { 0 };
            Boolean bare;
            g.o = &body;
            Html(&g, h, hn);
            start = 0;
            if (kind == cPart) {        /* its first line is its title */
                static const struct { const char *s; short v; } rom[] = {
                    { "X", 10 }, { "IX", 9 }, { "V", 5 }, { "IV", 4 }, { "I", 1 } };
                long left = ++parts;
                MdPutS(&name, "Part ");         /* I, II, as NEO */
                for (k = 0; k < 5; k++)
                    for (; left >= rom[k].v; left -= rom[k].v)
                        MdPutS(&name, rom[k].s);
                if (body.n > 0 && !strchr("|>*<\\", body.p[0]) && body.p[0] < 0x80) {
                    if (body.n > 2 && body.p[0] == '^' && body.p[1] == ' ')
                        start = 2;
                    MdPutS(&name, ": ");
                    for (; start < body.n && body.p[start] != '\n'; start++)
                        MdPutC(&name, body.p[start]);
                    while (start < body.n && body.p[start] == '\n')
                        start++;
                }
            }
            /* a story of one chapter has no heading, unless it needs one */
            w.n = 0;
            Words(&j, GetN(&j, cnotes, id, idN), &w);
            bare = total == 1 && kind == cChapter && name.n == 0 && w.n == 0 && g.nNotes == 0;
            if (!bare) {
                MdPutS(&md, name.n > 0 ? "# " : "#");
                MdPut(&md, name.p, name.n);
                MdPutS(&md, "\n\n");
                if (name.n == 0 || !UnnumberedName(name.p, name.n)) {
                    num++;
                    if (name.n == 0) {
                        MdPutS(&name, "Chapter ");
                        Num(&name, num, 1);
                    }
                }
            } else if (name.n == 0)
                MdPutS(&name, "Chapter 1");
            begun = true;
            b->chapters++;
            if (w.n > 0) {              /* the chapter's note; the first section's goes with it */
                if (body.n > start + 5 && memcmp(body.p + start, "<!-- ", 5) == 0) {
                    MdPutS(&w, " / ");
                    for (v = start + 5; v + 4 < body.n && memcmp(body.p + v, " -->", 4) != 0; v++)
                        MdPutC(&w, body.p[v]);
                    start = v + 6;
                    if (start > body.n)
                        start = body.n;
                }
                Note(&md, w.p, w.n);
            }
            MdPut(&md, body.p + start, body.n - start);
            if (body.err)
                md.err = 1;
            BigRoom(body.p, 0);
            for (v = First(&j, g.notes), k = 0; v >= 0; v = Next(&j, v), k++)
                if (k < g.nNotes && !g.used[k]) {   /* a section with no place yet */
                    w.n = 0;
                    Words(&j, Get(&j, v, "text"), &w);
                    if (w.n > 0) {
                        MdPutS(&md, "***\n\n");
                        Note(&md, w.p, w.n);
                    }
                }
        }
        BigRoom(h, 0);
        free(g.used);
        g.used = NULL;
        g.notes = -1;
        g.nNotes = 0;
        g.flushAll = false;
        if (kind != cFront) {           /* id, name, place: for the darlings */
            if (spots && nSpots < total) {
                spots[nSpots].at = from;
                spots[nSpots++].end = md.n;
            }
            MdPut(&labels, id, idN);
            MdPutC(&labels, '\t');
            MdPut(&labels, name.p, name.n);
            MdPutC(&labels, '\n');
        }
        FileName(file, "notes-", id, idN, ".html");
        g.notesPage = true;
        NotesPage(&g, &notes, get, file, &name);
        g.notesPage = false;
    }

    /* the loose cards */
    for (i = err ? -1 : First(&j, Get(&j, 0, "looseCards")); i >= 0; i = Next(&j, i)) {
        Buf r = { 0 };
        w.n = 0;
        Words(&j, Get(&j, i, "text"), &w);
        Raw(&j, Get(&j, i, "html"), &r);
        if (w.n > 0 || r.n > 0) {
            if (cards.n == 0)
                MdPutS(&cards, "<!-- Loose cards: ideas for this book that have no place in it yet. "
                               "Nova reads this file back: each card starts with a *** line. -->\n\n");
            MdPutS(&cards, "***\n\n");
            if (w.n > 0)
                Note(&cards, w.p, w.n);
            g.o = &cards;
            if (r.n > 0)
                Html(&g, r.p, r.n);
        }
        if (r.err)
            cards.err = 1;
        BigRoom(r.p, 0);
    }

    /* the darlings: newest first, as NEO has them */
    if (!err && (dj = get("darlings.json", &darl.n)) != NULL && darl.n > 0 && dj[0] == '[') {
        darl.t = dj;
        for (i = First(&darl, 0); i >= 0; i = Next(&darl, i)) {
            Buf r = { 0 };
            Buf pass = { 0 };
            long id = Get(&darl, i, "chapterId"), q, e, c = -1, k2;
            Boolean two;
            g.o = &pass;
            g.words = 0;
            Raw(&darl, Get(&darl, i, "html"), &r);
            if (r.n == 0) {             /* (only its words were kept) */
                Buf t = { 0 };
                Raw(&darl, Get(&darl, i, "text"), &t);
                for (q = 0; q < t.n; q++)
                    if (t.p[q] == '<')
                        MdPutS(&r, "&lt;");
                    else if (t.p[q] == '&')
                        MdPutS(&r, "&amp;");
                    else if (t.p[q] == '\n')
                        MdPutS(&r, "<p>");
                    else
                        MdPutC(&r, t.p[q]);
                if (t.err)
                    r.err = 1;
                BigRoom(t.p, 0);
            }
            Html(&g, r.p, r.n);
            if (g.words > 0) {
                b->darlings++;
                if (dars.n == 0)
                    MdPutS(&dars, "<!-- Passages cut from this book with Send to Darlings, newest first. "
                                  "Nova reads this file back: keep the note above each one. -->\n\n");
                MdPutS(&dars, "<!-- darling\ndate: ");
                r.n = 0;
                Raw(&darl, Get(&darl, i, "date"), &r);
                Date(r.p, r.n, zone, &dars);
                MdPutS(&dars, "\nfrom: ");
                q = dars.n;
                if (id >= 0 && darl.t[id] == '"') {
                    long m = SkipString(&darl, id) - id - 2, a;
                    for (a = 0, k2 = 0; a < labels.n; a = e + 1, k2++) {
                        for (e = a; labels.p[e] != '\n'; e++)
                            ;
                        if (m > 0 && a + m < e && labels.p[a + m] == '\t' && memcmp(labels.p + a, darl.t + id + 1, m) == 0) {
                            MdPut(&dars, labels.p + a + m + 1, e - a - m - 1);
                            c = k2;
                            break;
                        }
                    }
                }
                if (dars.n == q)
                    Words(&darl, Get(&darl, i, "chapterLabel"), &dars);
                two = Around(&dars, &md, c >= 0 && c < nSpots ? &spots[c] : NULL, &darl, i);
                MdPutS(&dars, "-->\n");
                /* the spaces it was cut with; a paragraph a line, as Nova cuts */
                r.n = 0;
                Raw(&darl, Get(&darl, i, "text"), &r);
                if (r.n > 0 && Space(r.p, r.n, 0))
                    MdPutC(&dars, ' ');
                while (pass.n > 0 && pass.p[pass.n - 1] == '\n')
                    pass.n--;
                for (q = 0; q < pass.n; q++)
                    if (pass.p[q] != '\n' || pass.p[q + 1] != '\n')
                        MdPutC(&dars, pass.p[q]);
                if (two || (r.n > 1 && Space(r.p, r.n, r.n - 1)))
                    MdPutC(&dars, ' ');
                MdPutS(&dars, "\n\n");
            }
            if (pass.err)
                dars.err = 1;
            BigRoom(pass.p, 0);
            if (r.err)
                dars.err = 1;
            BigRoom(r.p, 0);
        }
    }
    if (!err)
        Days(&j, Get(&j, 0, "dailyCounts"), &stats);

    if (notes.n > 0) {                  /* its heading, as notes.c writes it */
        static const char intro[] = "<!-- Notes kept with this book: its own first, then a \"## \" section for "
                                    "each chapter, under the chapter's name. -->\n\n";
        long m = sizeof(intro) - 1;
        MdPut(&notes, intro, m);
        if (!notes.err) {
            memmove(notes.p + m, notes.p, notes.n - m);
            memcpy(notes.p, intro, m);
        }
    }
    if (b->darlings == 0)
        dars.n = 0;
    if (b->chapters == 0 && !err && md.n == 0)
        MdPutS(&md, "#\n");
    if (!err && (md.err || notes.err || dars.err || cards.err || stats.err || labels.err || name.err || w.err))
        err = kNeoRoom;
    BigRoom(json, 0);
    BigRoom(sticks, 0);
    BigRoom(dj, 0);
    BigRoom(labels.p, 0);
    free(spots);
    BigRoom(name.p, 0);
    BigRoom(w.p, 0);
    Give(&md, &b->md, &b->mdN);
    Give(&notes, &b->notes, &b->notesN);
    Give(&dars, &b->darl, &b->darlN);
    Give(&cards, &b->cards, &b->cardsN);
    Give(&stats, &b->stats, &b->statsN);
    if (err)
        NeoFree(b);
    return err;
}
