/*
 * spell.c - Book > Check Spelling: on demand, as NEO's, without
 * underlines while writing.
 *
 * The words are built into Nova (dict.r, made by tools/mkdict.py from
 * SCOWL): one list of English words, and the spellings that differ, US or
 * UK (the UK list takes -ise and -ize). A list is sorted and front-coded
 * in blocks of about 512 bytes; the index says where each block starts and its first
 * word, so a look-up reads one block (ReadPartialResource), and the last
 * few blocks are kept. Words that are right are remembered by a hash for
 * the rest of the check, so a book's common words are looked up once.
 *
 * Beside the dictionary: the words learned for every book ("Words.md" in
 * the Nova Library folder), those learned for this book ("Words.md" in its
 * folder, or "<name> Words.md" beside a single file), one per line, and
 * the words Ignore All has passed while the book is open, and the book's
 * names: words it gives a capital mid-sentence at least twice (Names).
 *
 * What is checked: words, from the caret to the end and then from the
 * start; not notes (<!-- -->), placeholders ([[ ]]), words with digits,
 * words in capitals (acronyms), or web and mail addresses. A word that
 * starts a sentence may have a capital its dictionary entry hasn't; one
 * whose entry has a capital (London) must have it. 's after a known word
 * is right; a hyphenated word is right if each part is.
 */
#include "nova.h"

enum { dCommon, dUS, dUK, kLists };

#define kEntry   40             /* in an index: offset, words before, Str31 */
#define kCache   32
#define kBlockMax 600
#define kGood    2048           /* the hashes of words found right */
#define kMaxSugg 12            /* shown */

typedef struct {
    short           list, block;
    long            len;
    unsigned long   used;
    unsigned char   data[kBlockMax];
} Cache;

static Handle   idx[kLists], words[kLists], often[kLists], very[kLists];
static short    nBlocks[kLists];
static long     wordsSize[kLists];
static Boolean  dictOpen;
static Cache   *cache;
static unsigned long clock;
static unsigned long good[kGood];

static Boolean spellUS;         /* the US list, not the UK one (Prefs) */

static WordList shared, bookList, names, onceNames;

Boolean GetSpellUS(void) { return spellUS; }
void    SetSpellUS(Boolean us) { spellUS = us; }

/* ---------------------------------------------------------------- the dictionary */

static Boolean OpenDict(void)
{
    short save = CurResFile(), i;

    if (dictOpen)
        return true;
    UseResFile(g.appResFile);
    for (i = 0; i < kLists; i++) {
        idx[i] = Get1Resource('NOdx', 128 + i);
        often[i] = Get1Resource('NOdc', 128 + i);
        very[i] = Get1Resource('NOdv', 128 + i);
        if (!idx[i] || !often[i] || !very[i])
            break;
        HNoPurge(idx[i]);
        HNoPurge(often[i]);
        HNoPurge(very[i]);
        nBlocks[i] = *(short *)*idx[i];
        SetResLoad(false);
        words[i] = Get1Resource('NOdw', 128 + i);
        SetResLoad(true);
        if (!words[i])
            break;
        wordsSize[i] = GetResourceSizeOnDisk(words[i]);
    }
    UseResFile(save);
    if (i < kLists)
        return false;
    if (!cache)
        cache = (Cache *)NewPtrClear(sizeof(Cache) * kCache);
    if (!cache)
        return false;
    dictOpen = true;
    return true;
}

/* For checking, the lists in memory if there's room for them with plenty
   to spare. They stay, purgeable: memory running short takes them back,
   and look-ups go back to reading a block at a time. */
static void Whole(Boolean on)
{
    short i, save = CurResFile();
    UseResFile(g.appResFile);
    for (i = 0; i < kLists; i++) {
        if (on && !*words[i] && MaxBlock() > wordsSize[i] + 512L * 1024) {
            LoadResource(words[i]);
            if (*words[i])
                HPurge(words[i]);
        }
    }
    UseResFile(save);
}

static long Offset(short list, short b)
{
    unsigned char *e = (unsigned char *)*idx[list] + 2 + (long)b * kEntry;
    return ((long)e[0] << 24) | ((long)e[1] << 16) | ((long)e[2] << 8) | e[3];
}

static long Before(short list, short b)
{
    unsigned char *e = (unsigned char *)*idx[list] + 2 + (long)b * kEntry + 4;
    return ((long)e[0] << 24) | ((long)e[1] << 16) | ((long)e[2] << 8) | e[3];
}

static unsigned char *First(short list, short b)
{
    return (unsigned char *)*idx[list] + 2 + (long)b * kEntry + 8;
}

static short Compare(const unsigned char *a, short an, const unsigned char *b, short bn)
{
    short i, n = an < bn ? an : bn;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
    return an == bn ? 0 : an < bn ? -1 : 1;
}

static Cache *Block(short list, short b)
{
    short i, old = 0;
    Cache *c;
    long start, end;

    for (i = 0; i < kCache; i++) {
        c = &cache[i];
        if (c->len > 0 && c->list == list && c->block == b) {
            c->used = ++clock;
            return c;
        }
        if (c->used < cache[old].used)
            old = i;
    }
    c = &cache[old];
    start = Offset(list, b);
    end = b + 1 < nBlocks[list] ? Offset(list, b + 1) : wordsSize[list];
    if (end - start > kBlockMax || end <= start)
        return NULL;
    c->len = 0;
    ReadPartialResource(words[list], start, c->data, end - start);
    if (ResError() != noErr)
        return NULL;
    c->list = list;
    c->block = b;
    c->len = end - start;
    c->used = ++clock;
    return c;
}

/* How common the list's word number o is, by SCOWL's sizes: 4 (size 10,
   the most common), 3 (20), 2 (35), 1 (the rest). */
static short Often(short list, long o)
{
    unsigned char m = 0x80 >> (o & 7);
    Boolean v = (((unsigned char *)*very[list])[o >> 3] & m) != 0;
    Boolean c = (((unsigned char *)*often[list])[o >> 3] & m) != 0;
    return v ? (c ? 4 : 3) : (c ? 2 : 1);
}

/* 0 not in the list; else how common it is (Often) */
static short InList(short list, const unsigned char *w, short n)
{
    short lo = 0, hi = nBlocks[list] - 1, mid, cl = 0, cmp;
    long k = 0, bn;
    unsigned char *bl;
    unsigned char cur[32], *f;
    long i;
    Cache *c;

    f = First(list, 0);
    if (Compare(f + 1, f[0], w, n) > 0)
        return 0;
    while (lo < hi) {               /* the last block starting at or before w */
        mid = (lo + hi + 1) / 2;
        f = First(list, mid);
        if (Compare(f + 1, f[0], w, n) <= 0)
            lo = mid;
        else
            hi = mid - 1;
    }
    if (*words[list]) {
        /* all in memory (Whole): the block in place */
        long start = Offset(list, lo);
        bl = (unsigned char *)*words[list] + start;
        bn = (lo + 1 < nBlocks[list] ? Offset(list, lo + 1) : wordsSize[list]) - start;
    } else {
        c = Block(list, lo);
        if (!c)
            return 0;
        bl = c->data;
        bn = c->len;
    }
    for (i = 0; i < bn; ) {
        cl = bl[i++];
        while (i < bn && bl[i] >= 32) {
            if (cl < 31)
                cur[cl++] = bl[i];
            i++;
        }
        cmp = Compare(cur, cl, w, n);
        if (cmp == 0)
            return Often(list, Before(list, lo) + k);
        if (cmp > 0)
            return 0;
        k++;
    }
    return 0;
}

/* ---------------------------------------------------------------- word lists */

static Boolean InWL(WordList *l, const unsigned char *w, short n)
{
    long i;
    for (i = 0; i < l->len; i += l->p[i] + 1)
        if (l->p[i] == n && memcmp(l->p + i + 1, w, n) == 0)
            return true;
    return false;
}

static void AddWL(WordList *l, const unsigned char *w, short n)
{
    unsigned char *p;
    if (n <= 0 || n > 63 || InWL(l, w, n))
        return;
    p = (unsigned char *)realloc(l->p, l->len + n + 1);
    if (!p)
        return;
    l->p = p;
    p[l->len] = (unsigned char)n;
    memcpy(p + l->len + 1, w, n);
    l->len += n + 1;
}

static void FreeWL(WordList *l)
{
    if (l->p)
        free(l->p);
    l->p = NULL;
    l->len = 0;
}

/* A file of words, one a line (CR or 0x0A), into l. */
/* adds the words of list file f to l */
static void ReadWL(FSSpec *f, WordList *l)
{
    short ref;
    long n = 0, i, s;
    unsigned char *t;

    if (FSpOpenDF(f, fsRdPerm, &ref) != noErr)
        return;
    GetEOF(ref, &n);
    t = (unsigned char *)malloc(n + 1);
    if (t) {
        FSRead(ref, &n, t);
        t = FileLetters(t, &n);         /* UTF-8 to Mac Roman */
    }
    if (t) {
        for (i = 0; i < n; ) {
            while (i < n && (t[i] == CR || t[i] == 0x0A || t[i] == ' ' || t[i] == '\t'))
                i++;
            s = i;
            while (i < n && t[i] != CR && t[i] != 0x0A)
                i++;
            {
                long e = i;
                while (e > s && (t[e - 1] == ' ' || t[e - 1] == '\t'))
                    e--;
                if (e > s)
                    AddWL(l, t + s, (short)(e - s > 63 ? 63 : e - s));
            }
        }
        free(t);
    }
    FSClose(ref);
}

/* Adds word w to list file f, rewriting the whole list in UTF-8 (one of
   Mac Roman, made before Nova wrote UTF-8, is converted with it). */
static OSErr AppendWord(FSSpec *f, const unsigned char *w, short n)
{
    short ref;
    long len = 0;
    OSErr err;
    unsigned char *t = NULL, *nt;

    err = FSpOpenDF(f, fsRdPerm, &ref);
    if (err == noErr) {
        GetEOF(ref, &len);
        t = (unsigned char *)malloc(len + 1);
        if (t)
            err = FSRead(ref, &len, t);
        FSClose(ref);
        if (!t)
            return memFullErr;
        if (err && err != eofErr) {
            free(t);
            return err;
        }
        t = FileLetters(t, &len);
        if (!t)
            return memFullErr;
    } else if (err != fnfErr)
        return err;
    nt = (unsigned char *)realloc(t, len + n + 2);
    if (!nt) {
        if (t)
            free(t);
        return memFullErr;
    }
    t = nt;
    if (len > 0 && t[len - 1] != CR)    /* a list edited by hand may not end its last line */
        t[len++] = CR;
    memcpy(t + len, w, n);
    len += n;
    t[len++] = CR;
    err = StoreFile(f, t, len);
    free(t);
    return err;
}

static Boolean SharedSpec(FSSpec *f)
{
    short vRef;
    long dir;
    OSErr err;
    if (!LibraryFolder(&vRef, &dir))
        return false;
    err = FSMakeFSSpec(vRef, dir, "\pWords.md", f);
    return err == noErr || err == fnfErr;
}

/* The word list of a book (spec, a folder's or a single file's) */
static Boolean ListSpec(FSSpec *spec, Boolean folder, FSSpec *f)
{
    OSErr err;
    if (folder)
        err = FSMakeFSSpec(spec->vRefNum, spec->parID, "\pWords.md", f);
    else
        err = Companion(spec, " Words.md", f);
    return err == noErr || err == fnfErr;
}

/* The book's list; in an omnibus, that of the book holding text
   position pos */
static Boolean BookSpecAt(long pos, FSSpec *f)
{
    short b;
    if (!g.hasFile)
        return false;
    if (!g.omni)
        return ListSpec(&g.spec, g.folderBook, f);
    b = OmniBookAt(pos);
    return b >= 0 && b < g.nVols && ListSpec(&g.vols[b].spec, g.vols[b].folder, f);
}

/* The shared list and the book's; an omnibus, every one of its books'
   (a series' books share their names) */
static void LoadLists(void)
{
    FSSpec f;
    short i;
    FreeWL(&shared);
    FreeWL(&bookList);
    if (SharedSpec(&f))
        ReadWL(&f, &shared);
    if (g.omni) {
        for (i = 0; i < g.nVols; i++)
            if (ListSpec(&g.vols[i].spec, g.vols[i].folder, &f))
                ReadWL(&f, &bookList);
    } else if (BookSpecAt(0, &f))
        ReadWL(&f, &bookList);
}

/* The book's Ignore All words go when it closes. */
void SpellForget(void)
{
    FreeWL(&g.ignored);
}

/* ---------------------------------------------------------------- words */

static Boolean IsLetter(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0x80 && c <= 0x9F) ||
           c == 0xA7 || c == 0xAE || c == 0xAF || c == 0xBE || c == 0xBF ||
           (c >= 0xCB && c <= 0xCF) || c == 0xD8 || c == 0xD9 || (c >= 0xE5 && c <= 0xEF) ||
           (c >= 0xF1 && c <= 0xF4);
}

static Boolean IsWC(unsigned char c)
{
    return IsLetter(c) || (c >= '0' && c <= '9');
}

static Boolean IsUpper(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 0x80 && c <= 0x86) || c == 0xAE || c == 0xAF ||
           (c >= 0xCB && c <= 0xCE) || c == 0xD9 || (c >= 0xE5 && c <= 0xEF) || c == 0xF2 ||
           c == 0xF3 || c == 0xF4;
}

static unsigned char ToLower(unsigned char c)
{
    static const unsigned char hi[7] = { 0x8A, 0x8C, 0x8D, 0x8E, 0x96, 0x9A, 0x9F };
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    if (c >= 0x80 && c <= 0x86)
        return hi[c - 0x80];
    return c;
}

static unsigned char ToUpper(unsigned char c)
{
    static const unsigned char lo[7] = { 0x8A, 0x8C, 0x8D, 0x8E, 0x96, 0x9A, 0x9F };
    short i;
    if (c >= 'a' && c <= 'z')
        return c - 32;
    for (i = 0; i < 7; i++)
        if (c == lo[i])
            return 0x80 + i;
    return c;
}

/* In a list: the dictionary's (how common, Often), or one of the user's
   (counted as very common: the writer uses them). */
static short Listed(const unsigned char *w, short n)
{
    short r = InList(dCommon, w, n);
    if (r)
        return r;
    if ((r = InList(spellUS ? dUS : dUK, w, n)) != 0)
        return r;
    return InWL(&shared, w, n) || InWL(&bookList, w, n) || InWL(&g.ignored, w, n) ||
           InWL(&names, w, n) ? 4 : 0;
}

/* As written, or with its first letter small (a sentence's start). */
static short Known(const unsigned char *w, short n)
{
    unsigned char t[64];
    short r = Listed(w, n);
    if (r)
        return r;
    if (n > 0 && IsUpper(w[0]) && n < 64) {
        memcpy(t, w, n);
        t[0] = ToLower(t[0]);
        return Listed(t, n);
    }
    return 0;
}

/* For suggestions: the better of the two (A is known, a is common). */
static short Rank(const unsigned char *w, short n)
{
    unsigned char t[64];
    short r = Listed(w, n), r2;
    if (r < 4 && n > 0 && IsUpper(w[0]) && n < 64) {
        memcpy(t, w, n);
        t[0] = ToLower(t[0]);
        r2 = Listed(t, n);
        if (r2 > r)
            r = r2;
    }
    return r;
}

static unsigned long Hash(const unsigned char *w, short n)
{
    unsigned long h = 2166136261UL;
    short i;
    for (i = 0; i < n; i++)
        h = (h ^ w[i]) * 16777619UL;
    return h ? h : 1;
}

static Boolean WordOK(const unsigned char *raw, short n)
{
    unsigned char w[64];
    short i, upper = 0, s;
    unsigned long h;
    Boolean ok;

    if (n > 63 || n <= 1)
        return true;
    for (i = 0; i < n; i++) {
        unsigned char c = raw[i] == 0xD5 ? '\'' : raw[i];
        if (c >= '0' && c <= '9')
            return true;                /* 3rd, 1990s, B12 */
        if (IsUpper(c))
            upper++;
        w[i] = c;
    }
    if (upper == n || (upper >= 2 && upper >= n - 1))
        return true;                    /* NASA, IOUs */
    h = Hash(w, n);
    if (good[h % kGood] == h)
        return true;
    ok = Known(w, n) || (n > 2 && w[n - 2] == '\'' && w[n - 1] == 's' && Known(w, n - 2));
    if (!ok) {
        /* hyphenated: each part */
        for (i = 0; i < n && w[i] != '-'; i++)
            ;
        if (i < n) {
            ok = true;
            for (s = 0, i = 0; i <= n && ok; i++)
                if (i == n || w[i] == '-') {
                    ok = WordOK(w + s, i - s);
                    s = i + 1;
                }
        }
    }
    if (ok)
        good[h % kGood] = h;
    return ok;
}

/* A web or mail address: the run of text around [a, b) without spaces
   has "://", "@" or "www." in it. */
static Boolean Address(long a, long b)
{
    long len = BufLen(), s = a, e = b, i;
    while (s > 0 && a - s < 200) {
        unsigned char c = BufAt(s - 1);
        if (c == ' ' || c == CR || c == '\t' || c == '(' || c == '<')
            break;
        s--;
    }
    while (e < len && e - b < 200) {
        unsigned char c = BufAt(e);
        if (c == ' ' || c == CR || c == '\t' || c == ')' || c == '>')
            break;
        e++;
    }
    for (i = s; i < e; i++) {
        unsigned char c = BufAt(i);
        if (c == '@')
            return true;
        if (c == ':' && i + 2 < e && BufAt(i + 1) == '/' && BufAt(i + 2) == '/')
            return true;
        if ((c | 0x20) == 'w' && i + 3 < e && (BufAt(i + 1) | 0x20) == 'w' &&
            (BufAt(i + 2) | 0x20) == 'w' && BufAt(i + 3) == '.')
            return true;
    }
    return false;
}

/* The next word starting in [from, to), past notes and placeholders:
   [*a, *b). */
static Boolean NextWord(long from, long to, long *a, long *b)
{
    long p = from, len = BufLen(), s;
    unsigned char c;

    if (g.omni && p < len && BufAt(ParaStart(p)) == kBookMark)
        p = ParaEnd(p) + 1;             /* from within a title */
    while (p < to) {
        c = BufAt(p);
        if (c == kBookMark) {           /* a book's title, in an omnibus */
            p = ParaEnd(p) + 1;
            continue;
        }
        if (c == '<' && p + 3 < len && BufAt(p + 1) == '!' && BufAt(p + 2) == '-' &&
            BufAt(p + 3) == '-') {
            for (p += 4; p + 2 < len; p++)
                if (BufAt(p) == '-' && BufAt(p + 1) == '-' && BufAt(p + 2) == '>')
                    break;
            p += 3;
            continue;
        }
        if (c == '[' && p + 1 < len && BufAt(p + 1) == '[') {
            for (p += 2; p + 1 < len && BufAt(p) != CR; p++)
                if (BufAt(p) == ']' && BufAt(p + 1) == ']')
                    break;
            p += 2;
            continue;
        }
        if (!IsWC(c)) {
            p++;
            continue;
        }
        s = p;
        while (p < len) {
            c = BufAt(p);
            if (IsWC(c))
                p++;
            else if ((c == '\'' || c == 0xD5 || c == '-') && p + 1 < len && IsWC(BufAt(p + 1)))
                p++;
            else
                break;
        }
        *a = s;
        *b = p;
        return true;
    }
    return false;
}

/* The next word in [from, to) not known: [*a, *b). */
static Boolean NextBad(long from, long to, long *a, long *b)
{
    long s, e, p = from;
    unsigned char w[64];
    short n;

    while (NextWord(p, to, &s, &e)) {
        p = e;
        if (e - s > 63)
            continue;
        for (n = 0; n < e - s; n++)
            w[n] = BufAt(s + n);
        if (!WordOK(w, n) && !Address(s, e)) {
            *a = s;
            *b = e;
            return true;
        }
    }
    return false;
}

/* The book's names: words with a capital mid-sentence (after a letter,
   digit, comma, semicolon or dash, past spaces, quotes and Markdown
   marks), not in a heading, found so at least twice. 's is left off.
   One pass straight over the text's two runs either side of the gap: on
   an SE/30 going word by word (NextWord) took 12 s for 100,000 words.
   Notes and placeholders aren't skipped: a name there is still a name. */
static void Name(WordList *once, unsigned char *w, short n)
{
    short i;
    while (n > 0 && (w[n - 1] == '\'' || w[n - 1] == '-'))
        n--;
    if (n > 2 && w[n - 2] == '\'' && w[n - 1] == 's')
        n -= 2;
    for (i = 1; i < n && (IsUpper(w[i]) || !IsLetter(w[i])); i++)
        ;
    if (n < 2 || i == n || InWL(&names, w, n))
        return;                         /* MARA, shouted, isn't evidence */
    if (InWL(once, w, n))
        AddWL(&names, w, n);
    else
        AddWL(once, w, n);
}

static void Names(void)
{
    enum { kWord = 1, kUpper = 2, kInWord = 4, kSkip = 8 };
    static unsigned char kind[256];
    WordList *once = &onceNames;
    unsigned char w[64], *t, c, k;
    long n, i;
    short seg, wn = 0;
    Boolean inWord = false, keep = false, mid = false, lineStart = true, heading = false;

    if (!kind['a'])
        for (i = 0; i < 256; i++)
            kind[i] = (IsWC((unsigned char)i) ? kWord : 0) | (IsUpper((unsigned char)i) ? kUpper : 0) |
                      (i == '\'' || i == 0xD5 || i == '-' ? kInWord : 0) |
                      (i == ' ' || i == '\t' || i == '"' || i == '\'' || i == '*' || i == '_' ||
                       i == '~' || i == '(' || i == '[' || (i >= 0xD2 && i <= 0xD5) ? kSkip : 0);
    FreeWL(&names);
    FreeWL(once);
    for (seg = 0; seg < 2; seg++) {
        t = seg ? g.buf + g.gapEnd : g.buf;
        n = seg ? g.bufSize - g.gapEnd : g.gapStart;
        for (i = 0; i < n; i++) {
            c = t[i];
            k = kind[c];
            if (inWord) {
                if (k & (kWord | kInWord)) {
                    if (keep) {
                        if (wn < 63)
                            w[wn++] = c == 0xD5 ? '\'' : c;
                        else
                            keep = false;
                    }
                    continue;
                }
                inWord = false;
                if (keep)
                    Name(once, w, wn);
                mid = true;                     /* after a word */
            }
            if (k & kWord) {
                inWord = true;
                keep = (k & kUpper) && mid && !heading;
                w[0] = c;
                wn = 1;
                lineStart = false;
            } else if (c == CR) {
                lineStart = true;
                heading = mid = false;
            } else {
                if (lineStart && c == '#')
                    heading = true;
                lineStart = false;
                if (!(k & kSkip))
                    mid = c == ',' || c == ';' || c == 0xD0 || c == 0xD1;
            }
        }
    }
    if (inWord && keep)
        Name(once, w, wn);
}

/* For Case > Sentence case (edit.c): the book's names, read now. */
void BookNames(void)
{
    Names();
}

static Boolean InNames(WordList *l, unsigned char *w, short n)
{
    long i;
    short m = n, k;
    if (m > 2 && w[m - 2] == '\'' && (w[m - 1] == 's' || w[m - 1] == 'S'))
        m -= 2;
    for (i = 0; i < l->len; i += l->p[i] + 1) {
        if (l->p[i] != m)
            continue;
        for (k = 0; k < m && ToLower(ToUpper(l->p[i + 1 + k])) == ToLower(ToUpper(w[k])); k++)
            ;
        if (k < m)
            continue;
        memcpy(w, l->p + i + 1, m);
        if (m < n)
            w[m + 1] = 's';
        return true;
    }
    return false;
}

/* Whether w (n letters, ' for the curly apostrophe) is a name in the
   book, in any case, 's or not; if so w is given the name's capitals.
   For changing case a capital mid-sentence once is enough: losing a
   name's capital is worse than keeping one too many. */
Boolean NameInBook(unsigned char *w, short n)
{
    return InNames(&names, w, n) || InNames(&onceNames, w, n);
}

/* Change All: every word in the book spelled w[0..n) (or with a capital
   where w has a small first letter) becomes to (with a capital to match),
   as one undo step. *start, the check's starting place, and *at, where it
   goes on from, follow the changes before them. Returns how many. */
static long ChangeAll(const unsigned char *w, short n, ConstStr255Param to, long *start, long *at)
{
    long *hits = NULL, nHits = 0, cap = 0, s, e, p = 0, len = BufLen(), i, done = 0;
    unsigned char t[256];
    short k;
    Boolean upper;

    while (NextWord(p, len, &s, &e)) {
        p = e;
        if (e - s != n)
            continue;
        for (k = 0; k < n; k++) {
            unsigned char c = BufAt(s + k);
            if (c != w[k] && !(k == 0 && ToLower(c) == w[k] && IsUpper(c) && !IsUpper(w[k])))
                break;
        }
        if (k < n)
            continue;
        if (nHits == cap) {
            long *h = (long *)realloc(hits, (cap + 64) * sizeof(long));
            if (!h)
                break;
            hits = h;
            cap += 64;
        }
        hits[nHits++] = s;
    }
    if (!nHits)
        return 0;
    BeginBatch();
    UndoStep(true);
    for (i = nHits - 1; i >= 0; i--) {     /* from the end: places hold */
        s = hits[i];
        upper = IsUpper(BufAt(s)) && !IsUpper(w[0]);
        memcpy(t, to + 1, to[0]);
        if (upper && to[0])
            t[0] = ToUpper(t[0]);
        if (!EditReplace(s, n, t, to[0], s + to[0], false))
            break;                          /* no memory for it */
        done++;
        if (s < *start)
            *start += to[0] - n;
        if (s < *at)
            *at += to[0] - n;
    }
    UndoStep(false);
    EndBatch();
    free(hits);
    return done;
}

/* ---------------------------------------------------------------- suggestions */

/* Suggestions are the known words one change away: two letters swapped,
   one missing, one too many, one wrong, or two words run together. The
   guesses (some 50 for each letter) are gathered first, sorted, and looked
   up in one pass through each list, so each block is read once. Common
   words come first, then each kind in the order above. */

#define kMaxGuess 22            /* longer words get no suggestions */

typedef struct {
    unsigned char   w[kMaxGuess + 2];
    unsigned char   n;
    unsigned char   rank;       /* 0 unknown, else Often's */
    short           group;      /* the suggestion it stands for */
} Guess;

static Guess   *guess;
static short    nGuess, nGroups;
static short    groupRank[2 * (kMaxGuess + 1) * 28];
static unsigned char groupWord[2 * (kMaxGuess + 1) * 28][kMaxGuess + 2];

static short nSugg;
static Str63 sugg[kMaxSugg];

/* A guess t: shown as t (capitalised if cap), and right if t or, with cap,
   its capitalised form is in a list. */
static void Guessed(const unsigned char *t, short n, Boolean cap)
{
    short gi = nGroups;
    if (n <= 0 || n > kMaxGuess + 1 || nGroups >= (short)(sizeof(groupRank) / sizeof(short)))
        return;
    groupRank[gi] = 0;
    groupWord[gi][0] = (unsigned char)n;
    memcpy(groupWord[gi] + 1, t, n);
    if (cap)
        groupWord[gi][1] = ToUpper(t[0]);
    nGroups++;
    memcpy(guess[nGuess].w, t, n);
    guess[nGuess].n = (unsigned char)n;
    guess[nGuess].rank = 0;
    guess[nGuess].group = gi;
    nGuess++;
    if (cap && ToUpper(t[0]) != t[0]) {
        memcpy(guess[nGuess].w, groupWord[gi] + 1, n);
        guess[nGuess].n = (unsigned char)n;
        guess[nGuess].rank = 0;
        guess[nGuess].group = gi;
        nGuess++;
    }
}

static int ByWord(const void *a, const void *b)
{
    const Guess *x = (const Guess *)a, *y = (const Guess *)b;
    return Compare(x->w, x->n, y->w, y->n);
}

/* The block of list that would hold w, or -1. */
static short BlockFor(short list, const unsigned char *w, short n)
{
    short lo = 0, hi = nBlocks[list] - 1, mid;
    unsigned char *f = First(list, 0);
    if (Compare(f + 1, f[0], w, n) > 0)
        return -1;
    while (lo < hi) {
        mid = (lo + hi + 1) / 2;
        f = First(list, mid);
        if (Compare(f + 1, f[0], w, n) <= 0)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

/* The sorted guesses against one list, front to back. */
static void Sweep(short list)
{
    short k, b = -1, cl = -1, r;
    long i = 0, bn = 0, ord = 0;
    unsigned char cur[32], *bl = NULL;
    Cache *c;

    for (k = 0; k < nGuess; k++) {
        Guess *gs = &guess[k];
        short lo = BlockFor(list, gs->w, gs->n);
        if (lo < 0)
            continue;
        if (lo != b) {
            if (*words[list]) {
                long start = Offset(list, lo);
                bl = (unsigned char *)*words[list] + start;
                bn = (lo + 1 < nBlocks[list] ? Offset(list, lo + 1) : wordsSize[list]) - start;
            } else {
                c = Block(list, lo);
                if (!c) {
                    b = -1;
                    continue;
                }
                bl = c->data;
                bn = c->len;
            }
            b = lo;
            i = 0;
            cl = -1;
            ord = Before(list, lo) - 1;
        }
        while (cl < 0 || Compare(cur, cl, gs->w, gs->n) < 0) {
            if (i >= bn) {
                cl = -2;
                break;
            }
            cl = bl[i++];
            while (i < bn && bl[i] >= 32) {
                if (cl < 31)
                    cur[cl++] = bl[i];
                i++;
            }
            ord++;
        }
        if (cl == -2) {
            cur[0] = 255;               /* past this block's end: stays so */
            cl = 1;
            continue;
        }
        if (Compare(cur, cl, gs->w, gs->n) == 0) {
            r = Often(list, ord);
            if (r > gs->rank)
                gs->rank = (unsigned char)r;
        }
    }
}

/* With Smart Punctuation on, a correction's apostrophes are curly, as the
   ones typed in the book are. */
static void Curl(unsigned char *s)
{
    short i;
    if (g.smart)
        for (i = 1; i <= s[0]; i++)
            if (s[i] == '\'')
                s[i] = 0xD5;
}

static void Suggest(const unsigned char *raw, short n)
{
    static const char letters[] = "etaoinsrhldcumfpgwybvkxjqz'";
    unsigned char w[64], t[66];
    short i, j, k, m, r;
    Boolean cap;

    nSugg = 0;
    nGuess = nGroups = 0;
    if (n > kMaxGuess || n < 1)
        return;
    if (!guess)
        /* (a word with a capital has two to each group: Guessed) */
        guess = (Guess *)NewPtr(sizeof(Guess) * 2 * 2 * (kMaxGuess + 1) * 28);
    if (!guess)
        return;
    for (i = 0; i < n; i++)
        w[i] = raw[i] == 0xD5 ? '\'' : raw[i];
    cap = IsUpper(w[0]);
    if (cap)
        w[0] = ToLower(w[0]);
    /* two letters swapped */
    for (i = 0; i + 1 < n; i++) {
        memcpy(t, w, n);
        t[i] = w[i + 1];
        t[i + 1] = w[i];
        Guessed(t, n, cap);
    }
    /* one missing */
    for (i = 0; i <= n; i++)
        for (k = 0; letters[k]; k++) {
            memcpy(t, w, i);
            t[i] = letters[k];
            memcpy(t + i + 1, w + i, n - i);
            Guessed(t, n + 1, cap);
        }
    /* one too many */
    for (i = 0; i < n; i++) {
        for (j = 0, k = 0; j < n; j++)
            if (j != i)
                t[k++] = w[j];
        Guessed(t, n - 1, cap);
    }
    /* one letter wrong */
    for (i = 0; i < n; i++)
        for (k = 0; letters[k]; k++) {
            if ((unsigned char)letters[k] == w[i])
                continue;
            memcpy(t, w, n);
            t[i] = letters[k];
            Guessed(t, n, cap);
        }

    /* look them up: the lists, then the user's words */
    qsort(guess, nGuess, sizeof(Guess), ByWord);
    Sweep(dCommon);
    Sweep(spellUS ? dUS : dUK);
    for (k = 0; k < nGuess; k++) {
        Guess *gs = &guess[k];
        if (InWL(&names, gs->w, gs->n))
            gs->rank = 5;               /* the book's own names come first */
        else if (!gs->rank && (InWL(&shared, gs->w, gs->n) || InWL(&bookList, gs->w, gs->n) ||
                               InWL(&g.ignored, gs->w, gs->n)))
            gs->rank = 4;
        if (gs->rank > groupRank[gs->group])
            groupRank[gs->group] = gs->rank;
    }

    /* by how common, most first: at each level, two words run together
       ("alot": as common as the rarer of the two, and only common ones,
       or names split into nonsense), then single words, each kind in its
       order; the same word once */
    for (r = 5; r >= 1; r--) {
        for (i = 1; i < n && nSugg < kMaxSugg; i++) {
            short left, right;
            memcpy(t, w, n);
            if (cap)
                t[0] = ToUpper(t[0]);
            left = (i > 1 || t[0] == 'a' || t[0] == 'I' || t[0] == 'A') ? Rank(t, i) : 0;
            right = left ? ((n - i > 1 || t[i] == 'a') ? Rank(t + i, n - i) : 0) : 0;
            if (left >= 3 && right >= 3 && (left < right ? left : right) == r) {
                memmove(t + i + 1, t + i, n - i);
                t[i] = ' ';
                sugg[nSugg][0] = (unsigned char)(n + 1);
                memcpy(sugg[nSugg] + 1, t, n + 1);
                nSugg++;
            }
        }
        for (i = 0; i < nGroups && nSugg < kMaxSugg; i++) {
            if (groupRank[i] != r)
                continue;
            for (m = 0; m < nSugg; m++)
                if (EqualString(sugg[m], groupWord[i], true, true))
                    break;
            if (m == nSugg) {
                memcpy(sugg[nSugg], groupWord[i], groupWord[i][0] + 1);
                nSugg++;
            }
        }
    }
    for (i = 0; i < nSugg; i++)
        Curl(sugg[i]);
}

/* ---------------------------------------------------------------- the dialog */

enum { kSpellDlg = 190, sChange = 1, sDone, sIgnore, sIgnoreAll, sLearn, sLearnBook,
       sWord, sLabel, sTo, sList, sUK, sUS, sChangeAll };

static DialogPtr dlg;
static ListHandle list;

static void ItemRect(short item, Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(dlg, item, &type, &h, r);
}

static pascal void DrawList(DialogPtr d, short item)
{
    Rect r;
    (void)d;
    ItemRect(item, &r);
    LUpdate(((GrafPtr)dlg)->visRgn, list);
    InsetRect(&r, -1, -1);
    FrameRect(&r);
}

static short Chosen(void)
{
    Cell c;
    SetPt(&c, 0, 0);
    return LGetSelect(true, &c, list) ? c.v : -1;
}

static void UseChoice(void)
{
    short k = Chosen(), type;
    Handle h;
    Rect r;
    if (k < 0 || k >= nSugg)
        return;
    GetDialogItem(dlg, sTo, &type, &h, &r);
    SetDialogItemText(h, sugg[k]);
    SelectDialogItemText(dlg, sTo, 0, 32767);
}

static pascal Boolean Filter(DialogPtr d, EventRecord *ev, short *item)
{
    ModalFilterUPP std;
    Rect r;
    Point p;

    if (ev->what == updateEvt && (WindowPtr)ev->message != d) {
        UpdateWindowNow((WindowPtr)ev->message);
        return false;
    }
    if (ev->what == mouseDown && FrontWindow() == d) {
        p = ev->where;
        SetPort(d);
        GlobalToLocal(&p);
        ItemRect(sList, &r);
        if (PtInRect(p, &r)) {
            Boolean dbl = LClick(p, ev->modifiers, list);
            UseChoice();
            *item = dbl && Chosen() >= 0 ? sChange : 0;
            return true;
        }
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

static void Radios(void)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(dlg, sUK, &type, &h, &r);
    SetControlValue((ControlHandle)h, !spellUS);
    GetDialogItem(dlg, sUS, &type, &h, &r);
    SetControlValue((ControlHandle)h, spellUS);
}

static UserItemUPP drawUPP;
static ModalFilterUPP filterUPP;

static Boolean MakeDialog(void)
{
    short type;
    Handle h;
    Rect r, view, bounds;
    Point cell;
    Rect scr = qd.screenBits.bounds;

    dlg = GetNewDialog(kSpellDlg, NULL, (WindowPtr)-1);
    if (!dlg)
        return false;
    /* low on the screen: the word shows above it */
    r = dlg->portRect;
    MoveWindow(dlg, (scr.right - (r.right - r.left)) / 2,
               scr.bottom - (r.bottom - r.top) - 10, false);
    SetPort(dlg);
    if (!drawUPP)
        drawUPP = NewUserItemUPP(DrawList);
    if (!filterUPP)
        filterUPP = NewModalFilterUPP(Filter);
    GetDialogItem(dlg, sList, &type, &h, &r);
    SetDialogItem(dlg, sList, type, (Handle)drawUPP, &r);
    view = r;
    view.right -= 15;
    SetRect(&bounds, 0, 0, 1, 0);
    SetPt(&cell, view.right - view.left, 16);
    TextFont(kFontIDGeneva);
    TextSize(10);
    list = LNew(&view, &bounds, cell, 0, dlg, true, false, false, true);
    TextFont(0);
    TextSize(0);
    if (!list) {
        LeavePort(dlg);
        DisposeDialog(dlg);
        dlg = NULL;
        return false;
    }
    (**list).selFlags = lOnlyOne;
    SetDialogDefaultItem(dlg, sChange);
    SetDialogCancelItem(dlg, sDone);
    Radios();
    return true;
}

static void CloseSpell(void)
{
    if (!dlg)
        return;
    LDispose(list);
    list = NULL;
    LeavePort(dlg);
    LeavePort(dlg);
    DisposeDialog(dlg);
    dlg = NULL;
}

/* The word [a, b) in the dialog, with what it might be. */
static void Fill(long a, long b)
{
    unsigned char w[64];
    Str255 s;
    short n = (short)(b - a), i, type;
    Handle h;
    Rect r;
    Cell c;

    for (i = 0; i < n; i++)
        w[i] = BufAt(a + i);
    SetWatch();
    Suggest(w, n);
    InitCursor();
    PStrFromC(s, "Not in the dictionary: \xD2");
    memcpy(s + 1 + s[0], w, n);
    s[0] += n;
    s[++s[0]] = 0xD3;
    GetDialogItem(dlg, sWord, &type, &h, &r);
    SetDialogItemText(h, s);
    LSetDrawingMode(false, list);
    LDelRow(0, 0, list);
    if (nSugg)
        LAddRow(nSugg, 0, list);
    for (i = 0; i < nSugg; i++) {
        SetPt(&c, 0, i);
        LSetCell(sugg[i] + 1, sugg[i][0], c, list);
    }
    if (nSugg) {
        SetPt(&c, 0, 0);
        LSetSelect(true, c, list);
    }
    LSetDrawingMode(true, list);
    SetPort(dlg);
    EraseRect(&(**list).rView);     /* rows of the last word, gone */
    ItemRect(sList, &r);
    InvalRect(&r);
    GetDialogItem(dlg, sTo, &type, &h, &r);
    if (nSugg)
        SetDialogItemText(h, sugg[0]);
    else {
        s[0] = (unsigned char)n;
        memcpy(s + 1, w, n);
        SetDialogItemText(h, s);
    }
    SelectDialogItemText(dlg, sTo, 0, 32767);
    /* a book not saved yet has no folder for its words */
    GetDialogItem(dlg, sLearnBook, &type, &h, &r);
    HiliteControl((ControlHandle)h, g.hasFile ? 0 : 255);
}

/* The word at [a, b), shown above the dialog: halfway between the top of
   the page and the dialog, or a third of the way down if that's less. */
static void ShowWord(long a, long b)
{
    Point top;
    short room, px, viewH;

    SetPort(g.win);
    CloseTyping();
    viewH = g.textRect.bottom - g.textRect.top;
    SetPt(&top, 0, g.textRect.top);
    LocalToGlobal(&top);
    room = (**((WindowPeek)dlg)->strucRgn).rgnBBox.top - top.v;
    px = room / 2 - 12;
    if (px > viewH / 3)
        px = viewH / 3;
    if (px < 0)
        px = 0;
    ShowNear(a, px);
    SetSel(a, b);
    g.anchor = a;
    DrawStatus(false);
}

/* ---------------------------------------------------------------- Check Spelling */

void SpellCheck(void)
{
    long start, pos, a, b, limit;
    Boolean wrapped, done = false;
    short item, i, type;
    unsigned char w[64];
    short n;
    Handle h;
    Rect r;
    Str255 to;
    FSSpec f;

    if (!g.win || g.outline)
        return;
    if (!OpenDict()) {
        ErrorAlert("Nova's dictionary couldn't be read.", ResError());
        return;
    }
    memset(good, 0, sizeof(good));
    LoadLists();
    SetWatch();
    Names();
    Whole(true);
    CloseTyping();
    start = g.selStart;
    while (start > 0 && IsWC(BufAt(start - 1)))
        start--;
    pos = start;
    wrapped = false;        /* (from the very start, going round finds nothing) */

    for (;;) {
        SetWatch();
        limit = wrapped ? start : BufLen();
        if (!NextBad(pos, limit, &a, &b)) {
            if (!wrapped) {
                wrapped = true;
                pos = 0;
                continue;
            }
            done = true;
            break;
        }
        InitCursor();
        if (!dlg && !MakeDialog())
            break;
        ShowWord(a, b);
        SetPort(dlg);
        Fill(a, b);
        ShowWindow(dlg);
        SelectWindow(dlg);
        n = (short)(b - a);
        for (i = 0; i < n; i++)
            w[i] = BufAt(a + i);
        for (;;) {
            ModalDialog(filterUPP, &item);
            if (item == sUK || item == sUS) {
                spellUS = item == sUS;
                Radios();
                SavePrefs();
                memset(good, 0, sizeof(good));
                if (WordOK(w, n))
                    break;              /* right in this spelling: on */
                Fill(a, b);
                continue;
            }
            if ((item >= sChange && item <= sLearnBook) || item == sChangeAll)
                break;
        }
        if (item == sDone)
            break;
        if (item == sUK || item == sUS) {
            pos = b;
            continue;
        }
        switch (item) {
        case sChange:
            GetDialogItem(dlg, sTo, &type, &h, &r);
            GetDialogItemText(h, to);
            Curl(to);
            if (to[0] == 0 || (to[0] == n && memcmp(to + 1, w, n) == 0)) {
                pos = b;
                break;
            }
            SetPort(g.win);
            EditReplace(a, n, to + 1, to[0], a + to[0], false);
            if (a < start)
                start += to[0] - n;
            pos = a + to[0];
            break;
        case sChangeAll:
            GetDialogItem(dlg, sTo, &type, &h, &r);
            GetDialogItemText(h, to);
            Curl(to);
            if (to[0] == 0 || (to[0] == n && memcmp(to + 1, w, n) == 0)) {
                pos = b;
                break;
            }
            SetPort(g.win);
            pos = a;
            ChangeAll(w, n, to, &start, &pos);
            pos += to[0];               /* past this one, now changed */
            break;
        case sIgnore:
            pos = b;
            break;
        case sIgnoreAll:
            for (i = 0; i < n; i++)
                if (w[i] == 0xD5)       /* as words are looked up */
                    w[i] = '\'';
            AddWL(&g.ignored, w, n);
            pos = b;
            break;
        case sLearn:
        case sLearnBook:
            for (i = 0; i < n; i++)
                if (w[i] == 0xD5)
                    w[i] = '\'';
            if (item == sLearn ? SharedSpec(&f) : BookSpecAt(a, &f)) {
                OSErr err = AppendWord(&f, w, n);
                if (err)
                    ErrorAlert("Nova couldn't add the word to the list.", err);
            }
            AddWL(item == sLearn ? &shared : &bookList, w, n);
            pos = b;
            break;
        }
    }
    CloseSpell();
    DrawPendingUpdates();       /* the page under the dialog */
    InitCursor();
    if (g.win) {
        SetPort(g.win);
        if (done) {
            if (g.selStart != g.selEnd || pos != start) {
                SetSel(start, start);
                g.anchor = start;
                EnsureVisible(start);
            }
            NoteMessage("The spelling check is done.");
        }
    }
}
