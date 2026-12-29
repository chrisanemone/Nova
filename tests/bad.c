/* bad.c - damaged files, and memory running out, for run.py: each must come
   to an error or a book, never a read or write outside a block (the address
   checker stops at one). bad <what> [file]; prints what is wrong, if
   anything. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nova.h"
#include "neo.h"
#include "docx.h"
#include "settings.h"

/* ---- memory: the call numbered failAt fails, and all after it (0: none) */
static long calls, failAt;
void *TestAlloc(void *p, long n)
{
    if (failAt && ++calls >= failAt)
        return NULL;
    return realloc(p, n);
}
void *BigRoom(void *p, long n)
{
    if (n == 0) {
        free(p);
        return NULL;
    }
    return TestAlloc(p, n);
}
static unsigned char *Exact(const char *s, long n)      /* no byte to spare */
{
    unsigned char *p = malloc(n);
    memcpy(p, s, n);
    return p;
}

/* a text that ends partway through a letter; and with ever less memory */
static void Text(void)
{
    static const char *cut[] = { "caf\303", "wait\342\200", "wait\342", "hm \360\237\230", "hm \360" };
    char big[9000];
    unsigned char *out;
    MsFound f;
    long i, n, k;
    for (i = 0; i < 5; i++) {
        n = strlen(cut[i]);
        memset(&f, 0, sizeof(f));
        if (ManuscriptIn(Exact(cut[i], n), n, (unsigned char *)"\001x", &out, &f) < 0)
            printf("cut letter %ld: not brought in\n", i);
        else
            BigRoom(out, 0);
    }
    /* 100 chapters: more than there is room for at first */
    for (i = n = 0; i < 100; i++)
        n += sprintf(big + n, "# Chapter %ld\n\nShe waited by the door.\n\n", i + 1);
    for (k = 1; k < 4000; k++) {
        unsigned char *in = Exact(big, n);
        calls = 0;
        failAt = k;
        memset(&f, 0, sizeof(f));
        i = ManuscriptIn(in, n, (unsigned char *)"\001x", &out, &f);
        failAt = 0;
        if (i >= 0)
            BigRoom(out, 0);
        if (calls < k) {                /* it never ran out: done */
            if (i < 0 || f.chapters != 100)
                printf("the whole text: %ld, %ld chapters\n", i, f.chapters);
            return;
        }
        if (i >= 0)
            printf("no memory at %ld, but brought in\n", k);
    }
    printf("memory never lasted\n");
}

/* a NEO book whose stickies or darlings stop anywhere */
static const char kStick[] = "[{\"text\": \"x\",   \"id\": \"s-x\", \"flag\": true}, {\"text\": \"y\" ,  \"id\" : \"s-y\"}]";
static const char kDarl[] = "[{\"id\": \"d-a\",  \"chapterId\": \"ch-x\", \"html\": \"<p>gone</p>\", \"text\": \"gone\", \"date\": \"2026-12-08T21:41:07.123Z\"}]";
static long stickN, darlN;
static unsigned char *Get(const char *name, long *n)
{
    static const char page[] = "<p>go <span class=\"ph-mark\" data-sid=\"s-y\">there</span> home</p>";
    if (strstr(name, "stickies")) return *n = stickN, Exact(kStick, stickN);
    if (strstr(name, "darlings")) return *n = darlN, Exact(kDarl, darlN);
    if (strstr(name, "ch-x")) return *n = sizeof(page) - 1, Exact(page, sizeof(page) - 1);
    return NULL;
}
static void Neo(void)
{
    static const char json[] = "{\"title\": \"T\", \"chapterOrder\": [\"ch-x\"]}";
    NeoBook b;
    short e;
    for (stickN = darlN = 1; stickN < sizeof(kStick) || darlN < sizeof(kDarl); ) {
        memset(&b, 0, sizeof(b));
        e = NeoRead(Exact(json, sizeof(json) - 1), sizeof(json) - 1, Get, 0, &b);
        if (e)
            printf("stickies cut at %ld: error %d\n", stickN, e);
        else
            NeoFree(&b);
        if (stickN < sizeof(kStick)) stickN++;
        if (darlN < sizeof(kDarl)) darlN++;
    }
}

/* numbers too long for a long, in Statistics.csv */
#include "stats.inc"
static void Stats(void)
{
    static const struct { const char *s; long want; } t[] = {
        { "1500", 1500 }, { "1,500", 1500 }, { "", -1 }, { "2147483647", 2147483647 },
        { "2147483648", -1 }, { "99999999999", -1 }, { "99999999999999999999999", -1 }
    };
    static const struct { const char *s; int day; } d[] = {
        { "2026-12-15", 1 }, { "12/15/26", 1 }, { "2026-13-15", 0 }, { "67562-12-15", 0 },
        { "12/15/67562", 0 }, { "2026-65548-15", 0 }, { "99999999999999999999999-12-15", 0 }
    };
    int i;
    for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (Number(t[i].s, t[i].s + strlen(t[i].s)) != t[i].want)
            printf("%s read as %ld\n", t[i].s, Number(t[i].s, t[i].s + strlen(t[i].s)));
    for (i = 0; i < sizeof(d) / sizeof(d[0]); i++)
        if ((DateDay(d[i].s, d[i].s + strlen(d[i].s)) != 0) != d[i].day)
            printf("%s %s a day\n", d[i].s, d[i].day ? "isn't" : "is");
}

/* settings in a damaged resource fork */
static long count[5] = { 10, -5, 99, 0, -7 };
static MsBook ms;
static void *res[2];
#define Handle void **
Handle Get1Resource(long type, short id)
{
    res[0] = count;
    res[1] = &ms;
    return type == kCountType ? (Handle)&res[0] : type == kMsType ? (Handle)&res[1] : NULL;
}
long GetHandleSize(Handle h) { return h == (Handle)&res[0] ? sizeof(count) : sizeof(ms); }
#include "fork.inc"
#undef Handle
static void Fork(void)
{
    BookSet *s = malloc(sizeof(BookSet)), *none = calloc(1, sizeof(BookSet));
    unsigned char *o;
    long n;
    int err;
    memset(&ms, 'x', sizeof(ms));
    ms.byline[0] = ms.headName[0] = ms.headTitle[0] = 255;
    SetFromFork(s);
    if (s->goal || s->colour || s->design)
        printf("goal %ld, colour %ld, design %ld\n", s->goal, s->colour, s->design);
    if (s->byline[0] > 63 || s->headName[0] > 63 || s->headTitle[0] > 63)
        printf("a name of %d letters\n", s->byline[0]);
    SetSame(s, s);
    o = SetWrite(NULL, 0, 0, none, s, &n, &err);
    free(o);
    free(none);
    free(s);
}

/* a note on a huge paragraph */
long FdxToFountain(const unsigned char *in, long n, unsigned char **out);
static void Slow(void)
{
    long k = 40000, n, i;
    char *b = malloc(k + 900);
    unsigned char *o = NULL;
    clock_t t;
    n = sprintf(b, "<?xml version=\"1.0\"?><FinalDraft DocumentType=\"Script\" Version=\"5\"><Content>"
                   "<Paragraph Type=\"Action\"><Text>");
    for (i = 0; i < k; i++)
        b[n++] = i % 6 == 5 ? ' ' : 'a';
    n += sprintf(b + n, "</Text></Paragraph></Content><ScriptNotes><ScriptNote Range=\"0,999999\"><Paragraph>"
                        "<Text>hi</Text></Paragraph></ScriptNote></ScriptNotes></FinalDraft>");
    t = clock();
    n = FdxToFountain((unsigned char *)b, n, &o);
    if (clock() - t > CLOCKS_PER_SEC)
        printf("a note on a huge paragraph took %ld s\n", (long)((clock() - t) / CLOCKS_PER_SEC));
    if (n < k)
        printf("%ld letters of it left\n", n);
    free(o);
    free(b);
}

/* a .docx with far more in it than it says: given up early on */
static long got;
static long Rd(WordFile *w, long at, void *to, long n)
{
    got += n;
    return fseek((FILE *)w->ref, at, SEEK_SET) ? -1 : (long)fread(to, 1, n, (FILE *)w->ref);
}
static void *Rs(void *p, long n) { return BigRoom(p, n); }
static void Word(const char *path)
{
    static WordFile w;
    FILE *f = fopen(path, "rb");
    w.ref = f;
    w.read = Rd;
    w.resize = Rs;
    fseek(f, 0, SEEK_END);
    w.length = ftell(f);
    if (ReadDocx(&w))
        printf("a Word file with a false size came in\n");
    if (got > 20000)               /* one bufferful, and where things are */
        printf("%ld of its %ld bytes read before that was noticed\n", got, w.length);
    fclose(f);
}

int main(int argc, char **argv)
{
    switch (argv[1][0]) {
    case 't': Text(); break;
    case 'n': Neo(); break;
    case 's': Stats(); break;
    case 'f': Fork(); break;
    case 'd': Slow(); break;
    case 'w': Word(argv[2]); break;
    }
    return 0;
}
