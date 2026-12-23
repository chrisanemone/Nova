/*
 * pages.c - the shared front and back pages: copyright, dedication, "Also
 * by", acknowledgments, about the author, and any the writer adds, written
 * once for each pen name (the window is notes.c's) and put round every book
 * printed or exported, except a manuscript or a script.
 *
 * They are in "Shared Pages.md" in the library's folder:
 *
 *   <!-- ... -->
 *
 *   # Jo Storm
 *
 *   ## Front: Copyright
 *
 *   Copyright (c) [[year]] [[author]]
 *
 *   ## Back: About the Author
 *
 *   ...
 *
 * A "# " section for each pen name, its pages in order under "## Front: "
 * or "## Back: " and their names. A line of a page that starts with # is
 * written \#. A section no pen name has now is kept, after the others, and
 * is there again if the name is.
 *
 * [[title]], [[author]] and [[year]] in a page become the book's. Any other
 * [[note]] is a reminder to the writer, and left out (File > Print would
 * print it in its box, as it does a book's).
 *
 * Nothing here calls the Mac: tests/run.py builds this file on its own.
 */
#include <stdlib.h>
#include <string.h>
#include "pages.h"

#define CR 13

static const char kIntro[] =
    "<!-- Nova's shared pages: put before and after every book printed or exported. "
    "A \"# \" section for each pen name, a \"## Front: \" or \"## Back: \" one for each page. -->\r\r";

static const struct { const char *name; unsigned char back; } kFixed[kPagesFixed] = {
    { "Copyright", 0 }, { "Dedication", 0 }, { "Also By", 0 },
    { "Acknowledgments", 1 }, { "About the Author", 1 }
};

/* ---------------------------------------------------------------- the file */

static unsigned char Low(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int Is(const unsigned char *t, long n, const char *w)
{
    long i;
    for (i = 0; i < n; i++)
        if (!w[i] || Low(t[i]) != Low((unsigned char)w[i]))
            return 0;
    return w[n] == 0;
}

static long LineEnd(const unsigned char *f, long n, long i)
{
    while (i < n && f[i] != CR)
        i++;
    return i;
}

/* the section [*a, *b) of pen: its "# " line to the next one's, or 0.
   first: if none has the name, the first there is. */
static int Section(const unsigned char *f, long n, const unsigned char *pen, int first,
                   long *a, long *b)
{
    long i = 0, e, one = -1, at = -1, k;
    while (i < n) {
        e = LineEnd(f, n, i);
        if (e - i >= 1 && f[i] == '#' && (e - i == 1 || f[i + 1] == ' ')) {
            long s = e - i > 1 ? i + 2 : e;
            for (k = e; k > s && f[k - 1] == ' '; k--)
                ;
            if (one < 0)
                one = i;
            if (at < 0 && k - s == pen[0] && memcmp(f + s, pen + 1, pen[0]) == 0)
                at = i;
        }
        i = e + 1;
    }
    if (at < 0 && first)
        at = one;
    if (at < 0)
        return 0;
    *a = at;
    i = LineEnd(f, n, at) + 1;
    while (i < n && !(f[i] == '#' && (i + 1 >= n || f[i + 1] == ' ' || f[i + 1] == CR)))
        i = LineEnd(f, n, i) + 1;
    *b = i > n ? n : i;
    return 1;
}

/* a page's text [a, b) of the file, its blank ends off and \# as # */
static unsigned char *Take(const unsigned char *f, long a, long b, long *n)
{
    unsigned char *t;
    long i, j, o = 0;
    int start = 1;
    while (a < b && f[a] == CR)
        a++;
    while (b > a && (f[b - 1] == CR || f[b - 1] == ' '))
        b--;
    *n = 0;
    t = (unsigned char *)malloc(b - a + 1);
    if (!t)
        return NULL;
    for (i = a; i < b; i++) {
        if (start && f[i] == '\\') {
            for (j = i; j < b && f[j] == '\\'; j++)
                ;
            start = 0;
            if (j < b && f[j] == '#')
                continue;
        }
        start = f[i] == CR;
        t[o++] = f[i];
    }
    *n = o;
    return t;
}

void PagesFree(SharedPage *pg, long npg)
{
    long i;
    for (i = 0; i < npg; i++) {
        if (pg[i].t)
            free(pg[i].t);
        pg[i].t = NULL;
        pg[i].n = 0;
    }
}

/* pen's pages into pg (room for kPagesMax): Nova's own always, empty if
   not written, the others in the file's order; the front ones first.
   Returns how many, or -1 (no memory). */
long PagesRead(const unsigned char *f, long n, const unsigned char *pen, int first,
               SharedPage *pg)
{
    long a, b, npg = 0, i, e, k, side;

    memset(pg, 0, kPagesMax * sizeof(SharedPage));
    for (side = 0; side < 2; side++) {
        for (k = 0; k < kPagesFixed; k++)
            if (kFixed[k].back == side) {
                pg[npg].name[0] = (unsigned char)strlen(kFixed[k].name);
                memcpy(pg[npg].name + 1, kFixed[k].name, pg[npg].name[0]);
                pg[npg].back = (unsigned char)side;
                pg[npg++].fixed = 1;
            }
        if (!Section(f, n, pen, first, &a, &b))
            continue;
        i = LineEnd(f, b, a) + 1;
        while (i < b) {
            long s, z, back, to = -1;
            e = LineEnd(f, b, i);
            if (!(e - i > 3 && f[i] == '#' && f[i + 1] == '#' && f[i + 2] == ' ')) {
                i = e + 1;
                continue;
            }
            s = i + 3;
            for (z = e; z > s && f[z - 1] == ' '; z--)
                ;
            back = 0;
            if (z - s >= 6 && Is(f + s, 6, "front:"))
                s += 6;
            else if (z - s >= 5 && Is(f + s, 5, "back:"))
                s += 5, back = 1;
            while (s < z && f[s] == ' ')
                s++;
            for (i = e + 1; i < b && !(b - i > 2 && f[i] == '#' && f[i + 1] == '#' && f[i + 2] == ' ');
                 i = LineEnd(f, b, i) + 1)
                ;
            if (i > b)
                i = b;
            if (back != side || s == z)
                continue;
            for (k = 0; k < npg; k++)
                if (pg[k].fixed && pg[k].back == side && !pg[k].t && pg[k].name[0] == z - s) {
                    long q;
                    for (q = 0; q < z - s && Low(pg[k].name[q + 1]) == Low(f[s + q]); q++)
                        ;
                    if (q == z - s)
                        to = k;
                }
            if (to < 0) {
                /* room kept for the back's own */
                if (npg >= kPagesMax - (side ? 0 : 2))
                    continue;
                to = npg++;
                pg[to].name[0] = (unsigned char)(z - s > 63 ? 63 : z - s);
                memcpy(pg[to].name + 1, f + s, pg[to].name[0]);
                pg[to].back = (unsigned char)side;
            }
            pg[to].t = Take(f, e + 1 < i ? e + 1 : i, i, &pg[to].n);
            if (!pg[to].t) {
                PagesFree(pg, npg);
                return -1;
            }
        }
    }
    return npg;
}

typedef struct { unsigned char *t; long n, cap; int bad; } Out;

static void Bytes(Out *o, const void *p, long n)
{
    if (n <= 0 || o->bad)
        return;
    if (o->n + n > o->cap) {
        long cap = (o->n + n) * 3 / 2 + 512;
        unsigned char *t = (unsigned char *)realloc(o->t, cap);
        if (!t) {
            o->bad = 1;
            return;
        }
        o->t = t;
        o->cap = cap;
    }
    memcpy(o->t + o->n, p, n);
    o->n += n;
}

static void Text(Out *o, const char *s)
{
    Bytes(o, s, (long)strlen(s));
}

static long Done(Out *o, unsigned char **out)
{
    while (o->n > 0 && o->t[o->n - 1] == CR)
        o->n--;
    Text(o, "\r");
    if (o->bad) {
        free(o->t);
        *out = NULL;
        return -1;
    }
    *out = o->t;
    return o->n;
}

/* the start of the first section (after the note at the top) */
static long Head(const unsigned char *f, long n)
{
    long i = 0;
    while (i < n && !(f[i] == '#' && (i + 1 >= n || f[i + 1] == ' ' || f[i + 1] == CR)))
        i = LineEnd(f, n, i) + 1;
    return i > n ? n : i;
}

/* a section as it is, a blank line after it */
static void Copy(Out *o, const unsigned char *f, long a, long b)
{
    while (b > a && f[b - 1] == CR)
        b--;
    if (b > a) {
        Bytes(o, f + a, b - a);
        Text(o, "\r\r");
    }
}

/* The file f with pen's pages as pg has them, in *out (malloc'd): its
   length, 0 if nothing is left in it (no file needed), -1 no memory. */
long PagesWrite(const unsigned char *f, long n, const unsigned char *pen, int first,
                const SharedPage *pg, long npg, unsigned char **out)
{
    Out o = { NULL, 0, 0, 0 };
    long a, b, h = Head(f, n), i, k, start;
    int any = 0;

    *out = NULL;
    if (!Section(f, n, pen, first, &a, &b))
        a = b = n;
    for (i = 0; i < npg; i++)
        if (pg[i].n > 0 || !pg[i].fixed)
            any = 1;
    Text(&o, kIntro);
    start = o.n;
    Copy(&o, f, h, a);
    if (any) {
        Text(&o, "# ");
        Bytes(&o, pen + 1, pen[0]);
        Text(&o, "\r\r");
        for (i = 0; i < npg; i++) {
            int line = 1;
            if (pg[i].n == 0 && pg[i].fixed)
                continue;
            Text(&o, pg[i].back ? "## Back: " : "## Front: ");
            Bytes(&o, pg[i].name + 1, pg[i].name[0]);
            Text(&o, "\r\r");
            for (k = 0; k < pg[i].n; k++) {
                if (line) {
                    long j;
                    for (j = k; j < pg[i].n && pg[i].t[j] == '\\'; j++)
                        ;
                    if (j < pg[i].n && pg[i].t[j] == '#')
                        Text(&o, "\\");
                }
                line = pg[i].t[k] == CR;
                Bytes(&o, pg[i].t + k, 1);
            }
            Text(&o, pg[i].n > 0 ? "\r\r" : "");
        }
    }
    Copy(&o, f, b, n);
    if (!o.bad && o.n == start) {
        free(o.t);
        return 0;
    }
    return Done(&o, out);
}

/* The file with pen's section under another name: 0 if it has none. */
long PagesRename(const unsigned char *f, long n, const unsigned char *pen, int first,
                 const unsigned char *now, unsigned char **out)
{
    Out o = { NULL, 0, 0, 0 };
    long a, b;
    *out = NULL;
    if (!Section(f, n, pen, first, &a, &b))
        return 0;
    Bytes(&o, f, a);
    Text(&o, "# ");
    Bytes(&o, now + 1, now[0]);
    Bytes(&o, f + LineEnd(f, n, a), n - LineEnd(f, n, a));
    return Done(&o, out);
}

/* The file with pen's section after the others (the name was removed). */
long PagesLast(const unsigned char *f, long n, const unsigned char *pen, unsigned char **out)
{
    Out o = { NULL, 0, 0, 0 };
    long a, b, h = Head(f, n);
    *out = NULL;
    if (!Section(f, n, pen, 0, &a, &b))
        return 0;
    Text(&o, kIntro);
    Copy(&o, f, h, a);
    Copy(&o, f, b, n);
    Copy(&o, f, a, b);
    return Done(&o, out);
}

/* ---------------------------------------------------------------- the text

   The pages as Nova keeps a book's text: a paragraph a line. A page with a
   heading is a "# " paragraph and its text, as a chapter is; a copyright
   page and a dedication have none, and the map says where they start. */

static void Fill(Out *o, const unsigned char *t, long n, const unsigned char *title,
                 const unsigned char *author, long year)
{
    long i = 0, j;
    char num[12];
    while (i < n) {
        if (i + 1 < n && t[i] == '[' && t[i + 1] == '[') {
            for (j = i + 2; j + 1 < n && !(t[j] == ']' && t[j + 1] == ']'); j++)
                ;
            if (j + 1 < n) {
                const unsigned char *p = NULL;
                if (Is(t + i + 2, j - i - 2, "title"))
                    p = title;
                else if (Is(t + i + 2, j - i - 2, "author"))
                    p = author;
                else if (Is(t + i + 2, j - i - 2, "year")) {
                    int k = 11;
                    long y = year;
                    num[k] = 0;
                    do {
                        num[--k] = (char)('0' + y % 10);
                        y /= 10;
                    } while (y > 0 && k > 0);
                    Text(o, num + k);
                }
                if (p)
                    Bytes(o, p + 1, p[0]);
                i = j + 2;
                continue;
            }
        }
        Bytes(o, t + i, 1);
        i++;
    }
}

static void Start(PageMap *map, long at, int bare, int centre, const unsigned char *label)
{
    PageStart *p = &map->p[map->n++];
    p->at = at;
    p->bare = (unsigned char)bare;
    p->centre = (unsigned char)centre;
    p->label[0] = label[0] > 63 ? 63 : label[0];
    memcpy(p->label + 1, label + 1, p->label[0]);
}

static void Page(Out *o, PageMap *map, long base, const SharedPage *pg,
                 const unsigned char *title, const unsigned char *author, long year)
{
    int copy = pg->fixed && Is(pg->name + 1, pg->name[0], "Copyright");
    int dedic = pg->fixed && Is(pg->name + 1, pg->name[0], "Dedication");
    int also = pg->fixed && Is(pg->name + 1, pg->name[0], "Also By");
    long i = 0, e;

    Start(map, base + o->n, copy || dedic, dedic, pg->name);
    if (!copy && !dedic) {
        Text(o, "# ");
        if (also && author[0]) {        /* "Also by Jo Storm" */
            Text(o, "Also by ");
            Bytes(o, author + 1, author[0]);
        } else
            Bytes(o, pg->name + 1, pg->name[0]);
        Text(o, "\r");
    }
    while (i < pg->n) {
        const unsigned char *t = pg->t + i;
        long was = o->n, from;
        e = LineEnd(pg->t, pg->n, i);
        /* lines, not paragraphs of a story: none is indented ("^ ") */
        if ((copy || dedic || also) && e > i && !strchr("#>|^", t[0]) &&
            !((t[0] == '-' || t[0] == '*') && e - i > 1 && (t[1] == ' ' || t[1] == t[0])))
            Text(o, "^ ");
        from = o->n;
        Fill(o, t, e - i, title, author, year);
        if (o->n == from)               /* a [[note]] alone: a blank line */
            o->n = was;
        Text(o, "\r");
        i = e + 1;
    }
}

/* The text to put before the book and after it, from the pages written,
   and where each will be. bookHeaded: the book starts with a heading.
   Returns 0 if there are none, -1 (no memory), else 1. */
int PagesMake(const SharedPage *pg, long npg, const unsigned char *title,
              const unsigned char *author, long year, long bookLen, int bookHeaded,
              unsigned char **front, long *nFront, unsigned char **back, long *nBack,
              PageMap *map)
{
    Out f = { NULL, 0, 0, 0 }, b = { NULL, 0, 0, 0 };
    long i;

    memset(map, 0, sizeof(*map));
    *front = *back = NULL;
    *nFront = *nBack = 0;
    for (i = 0; i < npg; i++)
        if (!pg[i].back && pg[i].n > 0)
            Page(&f, map, 0, &pg[i], title, author, year);
    if (f.n > 0)                        /* the book's own start: a new page */
        Start(map, f.n, !bookHeaded, 0, title);
    Text(&b, "\r");
    for (i = 0; i < npg; i++)
        if (pg[i].back && pg[i].n > 0)
            Page(&b, map, f.n + bookLen, &pg[i], title, author, year);
    if (b.n == 1)
        b.n = 0;
    else if (b.n > 0)
        b.n--;                          /* the last line has no end */
    if (f.bad || b.bad) {
        free(f.t);
        free(b.t);
        memset(map, 0, sizeof(*map));
        return -1;
    }
    *front = f.t;
    *nFront = f.n;
    *back = b.t;
    *nBack = b.n;
    if (map->n == 0)
        return 0;
    map->front = f.n;
    map->back = b.n > 0 ? f.n + bookLen + 1 : 0x7FFFFFFFL;
    map->on = 1;
    return 1;
}
