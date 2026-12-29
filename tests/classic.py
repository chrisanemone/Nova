# Builds classic.c: the classic Nova's own code for opening and saving a book,
# and for naming the files beside one, taken from src/doc.c, without the Mac.
import sys
s = open(sys.argv[1], encoding='latin-1').read()
# a long is 32 bits on the Mac, and the code in a file's name depends on it
assert 'unsigned long h = 5381' in s
s = s.replace('unsigned long h = 5381', 'unsigned int h = 5381')
def cut(a, b):
    i = s.index(a)
    return s[i:s.index(b, i)]
open(sys.argv[2], 'w', encoding='latin-1').write(r'''#include "nova.h"
#include <stdio.h>
#include <stdlib.h>
enum { fsFromStart = 1, ioErr = -36 };
static unsigned char file[4 << 20], text[4 << 20];
static long fileN;
OSErr SetEOF(short r, long n) { fileN = n; return 0; }
OSErr SetFPos(short r, short m, long n) { return 0; }
OSErr FSWrite(short r, long *n, const void *p) { memcpy(file + fileN, p, *n); fileN += *n; return 0; }
''' + cut('static Boolean IsBlank', 'static void ReadState')
    + cut('static struct {\n    short   ref;', 'void WriteState(')
    + cut('void MakeName(', '\n}\n') + '\n}\n'
    + cut('static Boolean HasMd(', '/* Whether name, in the folder')
    + (lambda t: t[t.index('void BlankBoneyard('):t.index('/* Whether the line at i of the text p')])(
        open(sys.argv[1].replace('doc.c', 'script.c'), encoding='latin-1').read())
    + cut('static Boolean IsLetter(', 'static void StartCounting(')
    + '''
Boolean EditReplace(long pos, long del, const unsigned char *ins, long n, long caret, Boolean typing)
{
    if (!BufReplace(pos, del, ins, n)) return false;
    g.selStart = g.selEnd = caret;
    return true;
}
''' + ''.join('static void %s(void) {}\n' % f for f in ('ViewDropGhost_', 'GhostUpdate_', 'AfterEdit_'))
    + (lambda t: ''.join(t[t.index(a):t.index(b, t.index(a))] for a, b in (
        ('static const unsigned char kUp[]', '\n/* A letter beyond Mac Roman'),
        ('static Boolean Opening(', '/* A script: offer the rest'),
        ('/* Type a run of plain characters', '/* One Enter: new paragraph.')))
        .replace('ViewDropGhost()', 'ViewDropGhost_()').replace('GhostUpdate()', 'GhostUpdate_()')
        .replace('AfterEdit()', 'AfterEdit_()').replace('ObscureCursor();', '')
        .replace('ScriptCaps(ParaStart(start), ParaEnd(start + del))', 'false')
        .replace('static void Script', 'void Script').replace('static Boolean FootLeave', 'Boolean FootLeave'))(
        open(sys.argv[1].replace('doc.c', 'edit.c'), encoding='latin-1').read())
    + (lambda t: ''.join(t[t.index(a):t.index(b)] for a, b in (
        ('static long pStart', 'static long k;'),
        ("/* the paragraph's words as read", 'static unsigned char said'),
        ('static long SentenceEnd(long from);', '/* what the voice is given')))
        + ('#define ALOUD_SEL(a, z) (inFoot = FootAround(a, z))\n' if 'FootAround(' in t else '#define ALOUD_SEL(a, z)\n'))(
        open(sys.argv[1].replace('doc.c', 'speak.c'), encoding='latin-1').read())
    + r'''
/* Counting words: what CountRange says, against a plain count of the text
   with the placeholders the page finds (GetPara) and the boneyard out of it */
static unsigned char pick[8192];
static long Plain(void)
{
    long len = BufLen(), s, e, i, n = 0, a, b;
    Boolean w = false;
    short k, note = 0;
    long from = 0;
    BufCopy(0, len, pick);
    for (s = 0; s <= len; s = e + 1) {
        ParaInfo *pi;
        e = ParaEnd(s);
        pi = GetPara(s, e);
        for (k = 0; k < pi->nNotes; k++) {
            if (pi->noteCut[k] & 2)     /* from a card's note or a synopsis on */
                for (i = s; i < e; i++) /* to the next line: not tried */
                    if ((i == s && BufAt(i) == '=') || (BufAt(i) == '<' && BufAt(i + 1) == '!'))
                        return -1;
            if (pi->noteCut[k] && g.script && BoneAny(0, len))
                return -1;              /* (nor across a boneyard) */
            for (i = s + pi->noteA[k]; i + 2 < s + pi->noteB[k]; i++)
                if (BufAt(i) == '-' && BufAt(i + 1) == '-' && BufAt(i + 2) == '>')
                    return -1;          /* (nor with a card's note's end in it) */
            a = s + pi->noteA[k] - (pi->noteCut[k] & 1 ? 0 : 2);
            b = s + pi->noteB[k] + (pi->noteCut[k] & 2 ? 1 : 2);
            for (i = a; i < b && i < len; i++)
                pick[i] = '.';
        }
    }
    if (g.script && BoneAny(0, len)) {
        for (i = 0; i + 1 < len; i++)   /* not half a placeholder as well */
            if ((pick[i] == '[' || pick[i] == ']') && pick[i + 1] == pick[i])
                return -1;
        for (k = 0; k < g.nBone; k++)
            for (i = g.bone[2 * k]; i < g.bone[2 * k + 1]; i++)
                if (BufAt(i) == '[' || BufAt(i) == ']')
                    return -1;
        for (k = 0; k < g.nBone; k++)
            for (i = g.bone[2 * k]; i < g.bone[2 * k + 1]; i++)
                pick[i] = pick[i] == 13 ? 13 : ' ';
    }
    for (i = 0; i <= len; i++) {
        int c = i < len ? pick[i] : 13;
        if (i == 0 || pick[i - 1] == 13)
            note = g.script && c == '=' ? 2 : 0;
        if (note == 1 && i > 2 && i >= from + 7 && !memcmp(pick + i - 3, "-->", 3))
            note = 0;
        if (!note && i + 4 <= len && !memcmp(pick + i, "<!--", 4)) {
            n += w; w = false; note = 1; from = i;
        }
        if (c == ' ' || c == 13) { n += w; w = false; }
        else if (c >= 'a' && c <= 'z' && !note) w = true;
    }
    return n;
}
static void Put(long pos, long del, const char *t)
{
    if (!BufReplace(pos, del, (const unsigned char *)t, strlen(t))) exit(3);
}
static void Wrong(const char *what, long got, long want)
{
    long i, len = BufLen();
    fprintf(stderr, "%s, %s: %ld words, should be %ld: ", g.script ? "script" : "book", what, got, want);
    for (i = 0; i < len; i++) { int c = BufAt(i); if (c == 13) fputs("|", stderr); else fputc(c, stderr); }
    fputc(10, stderr);
    exit(1);
}
/* Read Aloud: what would be spoken, a sentence between bars, with the
   footnotes shut (0), one open (1) or Show Markdown on (2); sel: only these
   words selected */
static int AloudTest(void)
{
    static const struct { const char *text; int mode; const char *sel, *want; } t[] = {
        { "He waited^[He always waited.], and left. She stayed.", 0, 0, "He waited, and left.|She stayed.|" },
        { "He waited^[He always waited.], and left. She stayed.", 1, 0, "He waited, and left.|She stayed.|" },
        { "He waited^[He always waited.], and left. She stayed.", 2, 0, "He waited, and left.|She stayed.|" },
        { "He left.^[So [he] said. Twice.] She stayed.", 2, 0, "He left.|She stayed.|" },
        { "One^[a] two^[b] three.", 2, 0, "One two three.|" },
        { "A^[see [[page]] here] b [[later]] c.", 2, 0, "A b c.|" },
        { "A [[later]] b^[see [[page]]] c.", 2, 0, "A b c.|" },
        { "He waited^[He always waited. Yes.], and left.", 2, "always waited. Yes", "always waited.|Yes|" },
        { "He waited^[He always waited.], and left.", 2, "^[He always waited.]", "He always waited.|" },
        { "He waited^[He always waited.], and left.", 2, "waited^[He always", "waited|" },
        { "Only *this* word.", 0, 0, "Only this word.|" },
    };
    int i;
    BufInit(8192);
    g.script = false;
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        char got[400];
        long n = strlen(t[i].text), a = 0, z = n, j, e;
        const char *at;
        got[0] = 0;
        Put(0, BufLen(), t[i].text);
        if (t[i].sel) {
            a = strstr(t[i].text, t[i].sel) - t[i].text;
            z = a + strlen(t[i].sel);
        }
        g.showMarks = t[i].mode == 2;
        at = strstr(t[i].text, "^[");
        g.fnOpen = t[i].mode == 1 ? at - t[i].text : -1;
        ParaCacheFlush();
        ALOUD_SEL(a, t[i].sel ? z : a);
        Gather(0, 0);
        for (j = 0; j < nSp; j = e) {
            int any = 0;
            while (j < nSp && (sp[j] == ' ' || map[j] < a))
                j++;
            e = SentenceEnd(j);
            for (; j < e; j++)
                if (map[j] < z)
                    any = 1, strncat(got, (char *)&sp[j], 1);
            if (any)
                strcat(got, "|");
        }
        if (strcmp(got, t[i].want)) {
            fprintf(stderr, "read aloud (%d) %s\n  got    %s\n  wanted %s\n", t[i].mode, t[i].text, got, t[i].want);
            return 1;
        }
    }
    g.showMarks = false;
    g.fnOpen = -1;
    return 0;
}

/* Typing: each letter through EdTypeRun, with Smart Punctuation on */
static void Type(const char *t)
{
    unsigned char c;
    for (; *t; t++) { c = *t; EdTypeRun(&c, 1); }
}
static int TypeTest(void)
{
    static const char *t[][2] = {
        { "The end  Next", "The end. Next" }, { "The end.  Next", "The end.  Next" },
        { "Why?  Oh", "Why?  Oh" }, { "It was 1984  Then", "It was 1984. Then" },
        { "a  b", "a. b" }, { "a   b", "a.  b" }, { "  a", "  a" }, { "so,  a", "so,  a" },
        { "*so*  a", "*so*. a" }, { "(so)  a", "(so). a" },
        { "\"So\"  a", "\xD2So\xD3. a" }, { "\"So!\"  a", "\xD2So!\xD3  a" },
        { "so--  a", "so\xD1  a" }, { "so...  a", "so\xC9  a" }, { "\x8E  a", "\x8E. a" },
        { "# So  a", "# So  a" }, { "## So  a", "## So  a" }, { "- so  a", "- so. a" },
        { "x\ra  b", "x\ra. b" }, { "x\r  b", "x\r  b" },
    };
    int i, mode;
    BufInit(8192);
    for (mode = 0; mode < 3; mode++)            /* 1: off; 2: a script */
        for (i = 0; i < sizeof t / sizeof t[0]; i++) {
            const char *want = t[i][mode ? 0 : 1];
            long n = strlen(want);
            if (mode && (strchr(t[i][0], '"') || strchr(t[i][0], '-') || strstr(t[i][0], "...")))
                continue;
            g.smart = mode != 1; g.script = mode == 2;
            Put(0, BufLen(), "");
            g.selStart = g.selEnd = 0;
            Type(t[i][0]);
            BufCopy(0, BufLen(), pick);
            if (BufLen() != n || memcmp(pick, want, n)) {
                fprintf(stderr, "typed %s (%d), got %.*s\n", t[i][0], mode, (int)BufLen(), pick);
                return 1;
            }
        }
    g.smart = true; g.script = false;           /* all in one go, and over a selection */
    Put(0, BufLen(), "one two");
    g.selStart = 4; g.selEnd = 7;
    EdTypeRun((const unsigned char *)"six  A", 6);
    BufCopy(0, BufLen(), pick);
    if (BufLen() != 10 || memcmp(pick, "one six. A", 10)) { fprintf(stderr, "a run: %.*s\n", (int)BufLen(), pick); return 1; }
    Put(0, BufLen(), "one two");
    g.selStart = 4; g.selEnd = 7;               /* a space over "two" isn't a second one */
    Type(" ");
    if (BufLen() != 5 || BufAt(3) != ' ') { fprintf(stderr, "over a selection\n"); return 1; }
    return 0;
}
static int CountTest(int seed)
{
    static const char *bit[] = { "a", "bc", "d", " ", " ", " ", "\r", "\r", "[[", "]]", "[[e f]]", "[[g",
        "h]]", "[", "]", "\\", "`", "*", "\r\r", "\r<!-- a [[b]] c -->\r", "\r= a b\r", "\r/* a b */\r" };
    int round, k, m = sizeof bit / sizeof bit[0];
    BufInit(8192);
    srand(seed);
    for (round = 0; round < 6000; round++) {
        long total, pos, del, wa, we, was, d;
        g.script = round & 1;
        Put(0, BufLen(), "");
        for (k = rand() % 14; k >= 0; k--)
            Put(BufLen(), 0, bit[rand() % m]);
        Put(rand() % (BufLen() + 1), 0, "");
        if ((total = CountRange(0, BufLen())) != (d = Plain()) && d >= 0) Wrong("counted", total, d);
        for (k = 0; k < 8; k++) {               /* as EditRaw keeps the count */
            const char *t = rand() % 3 ? bit[rand() % m] : "";
            long bones;
            pos = rand() % (BufLen() + 1);
            del = rand() % 3 ? 0 : rand() % (BufLen() - pos + 1);
            wa = ParaStart(pos); we = ParaEnd(pos + del);
            if (g.script) { wa = ScriptBlockStart(wa); we = ScriptBlockEnd(we); BoneAny(0, BufLen()); }
            bones = g.nBone;
            was = CountRange(wa, we);
            Put(pos, del, t);
            total += CountRange(wa, we + (long)strlen(t) - del) - was;
            if (g.script) { BoneAny(0, BufLen()); if (bones || g.nBone) total = CountRange(0, BufLen()); }
            if ((d = Plain()) < 0) continue;
            if (total != d) Wrong("after an edit", total, d);
            BufCopy(0, BufLen(), pick);
            if ((was = CountLetters(pick, BufLen(), g.script)) != d) Wrong("as a file", was, d);
        }
    }
    return 0;
}
int main(int argc, char **argv)
{
    static const char *tails[4] = { " Darlings.md", " Cards.md", " Words.md", " Settings.txt" };
    long n, m;
    int i;
    if (!strcmp(argv[1], "aloud"))
        return AloudTest();
    if (!strcmp(argv[1], "type"))
        return TypeTest();
    if (!strcmp(argv[1], "count"))
        return CountTest(argc > 2 ? atoi(argv[2]) : 7);
    if (!strcmp(argv[1], "name")) {             /* the files beside a book */
        Str255 book; Str63 out;
        book[0] = strlen(argv[2]);
        memcpy(book + 1, argv[2], book[0]);
        for (i = 0; i < 4; i++) {
            CompanionName(book, tails[i], false, out);
            printf("%s%.*s", i ? "|" : "", out[0], out + 1);
        }
        printf("\n");
        return 0;
    }
    {                                           /* open a file and save it */
        unsigned char *raw = malloc(sizeof file / 2 + 1);
        FILE *f = fopen(argv[2], "rb");
        if (!f || !raw) return 1;
        n = fread(raw, 1, sizeof file / 2, f);
        fclose(f);
        raw = FileLetters(raw, &n);             /* as ReadSingle does */
        raw[n] = 13;
        i = strlen(argv[2]);
        g.script = i > 9 && !strcmp(argv[2] + i - 9, ".fountain");
        m = g.script ? ImportScript(raw, n, text, sizeof text)
                     : ImportMarkdown(raw, n, text, sizeof text);
        free(raw);
    }
    BufInit(m + 64);
    memcpy(g.buf, text, m);
    g.gapStart = m;
    fileN = 0;
    WrBegin(0, 0, BufLen());
    while (!WrSome(1 << 20))
        ;
    fwrite(file, 1, fileN, stdout);
    return 0;
}
''')
