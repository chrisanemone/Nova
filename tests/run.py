#!/usr/bin/env python3
"""The shared books, opened and saved by the classic Nova's own code.

    python3 tests/run.py            check
    python3 tests/run.py --accept   the classic is right: store what it saves

books/*.md are opened and saved again, unchanged. What is saved must be the
same text, or exactly books/saved/<name> where Nova tidies something on
purpose, and saving it once more must change nothing. names.txt has the names
of the files beside a book. Needs a C compiler; no Mac.
"""
import glob, json, os, re, struct, subprocess, sys, tempfile, zlib
H = os.path.dirname(os.path.abspath(__file__)); R = os.path.dirname(H)
L = R + '/tools/layoutcheck'
bad = 0

def lines(b):
    """Line ends don't count: Nova writes LF, an older file may have CR."""
    return b.replace(b'\r\n', b'\n').replace(b'\r', b'\n')

def text(b):
    """The letters, whichever way they are stored: Nova writes UTF-8, and
    also reads Mac Roman."""
    try:
        t = b.decode('utf-8')
    except UnicodeDecodeError:
        t = b.decode('mac_roman')
    return lines(t.lstrip('\ufeff').encode('utf-8'))

def fail(what):
    global bad
    bad += 1
    print('FAILED', what)

with tempfile.TemporaryDirectory() as W:
    subprocess.check_call([sys.executable, H + '/classic.py', R + '/src/doc.c', W + '/classic.c'])
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment',
        '-I' + L + '/inc', '-I' + R + '/src', '-include', L + '/inc/stub.h',
        '-o', W + '/classic', W + '/classic.c', L + '/stubs.c', R + '/src/markdown.c', R + '/src/buffer.c', R + '/src/bone.c',
        R + '/src/letters.c'])
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='halt_on_error=1')

    def save(path):
        r = subprocess.run([W + '/classic', 'save', path], capture_output=True, env=env)
        if r.returncode:
            fail(os.path.basename(path) + ': ' + r.stderr.decode(errors='replace')[:400])
        return r.stdout

    # words: placeholders, card notes and a script's boneyard aren't counted
    r = subprocess.run([W + '/classic', 'count'], capture_output=True, env=env)
    if r.returncode:
        fail('counting words: ' + r.stderr.decode(errors='replace')[:600])

    # typing: quotes, dashes, and a full stop for two spaces
    r = subprocess.run([W + '/classic', 'type'], capture_output=True, env=env)
    if r.returncode:
        fail('typing: ' + r.stderr.decode(errors='replace')[:600])

    # Read Aloud: the words given to the voice
    r = subprocess.run([W + '/classic', 'aloud'], capture_output=True, env=env)
    if r.returncode:
        fail('reading aloud: ' + r.stderr.decode(errors='replace')[:600])

    books = sorted(glob.glob(H + '/books/*.md'))
    for b in books:
        n = os.path.basename(b); want = H + '/books/saved/' + n
        one = open(b, 'rb').read(); got = save(b)
        open(W + '/again.md', 'wb').write(got)
        if save(W + '/again.md') != got:
            fail(n + ': saving it a second time changes it')
        if b'\r' in got:
            fail(n + ': a CR in a classic file (it writes LF)')
        try:
            got.decode('utf-8')
        except UnicodeDecodeError:
            fail(n + ': not UTF-8')
        if '--accept' in sys.argv:
            if text(got) != text(one):      # stored in the book's own kind, for the Mac app's test
                os.makedirs(H + '/books/saved', exist_ok=True)
                kind = 'utf-8' if one.decode('utf-8', 'replace') == one.decode('utf-8', 'ignore') else 'mac_roman'
                open(want, 'wb').write(text(got).decode('utf-8').encode(kind))
            elif os.path.exists(want):
                os.remove(want)
            continue
        ok = text(open(want, 'rb').read() if os.path.exists(want) else one)
        got = text(got)
        if got != ok:
            fail(n + ': saved differently')
            a, c = ok.split(b'\n'), got.split(b'\n')
            for i in range(max(len(a), len(c))):
                x, y = a[i:i+1], c[i:i+1]
                if x != y:
                    x, y = (x or [b''])[0], (y or [b''])[0]
                    k = next((j for j in range(min(len(x), len(y))) if x[j] != y[j]), min(len(x), len(y)))
                    print('   line %d, from character %d: wanted %r, got %r' % (i + 1, k + 1, x[k:k+40], y[k:k+40])); break
    # screenplays (the classic, 2026-12-18): saved line for line, as they came
    scripts = sorted(glob.glob(H + '/scripts/*.fountain'))
    for b in scripts:
        n = os.path.basename(b)
        one = text(open(b, 'rb').read())
        got = save(b)
        open(W + '/again.fountain', 'wb').write(got)
        if save(W + '/again.fountain') != got:
            fail(n + ': saving it a second time changes it')
        want = one if one.endswith(b'\n') or not one else one + b'\n'
        if text(got) != want:
            fail(n + ': saved differently: %r' % text(got)[:200])
    # the sample library (samples/, tools/mksamples.py): each book and script
    # is as Nova would save it, so opening one changes nothing
    samples = sorted(glob.glob(R + '/samples/library/**/*.fountain', recursive=True) + [R + '/samples/Start Here.md'] +
                     [f for f in glob.glob(R + '/samples/library/**/*.md', recursive=True)
                      if not re.search(r'(Darlings|Cards|Words|Journal|Notes|Pages)\.md$', f)])
    for b in samples:
        n = os.path.relpath(b, R)
        r = subprocess.run([W + '/classic', 'open', b], capture_output=True, env=env)
        if r.returncode:
            fail(n + ': ' + r.stderr.decode(errors='replace')[:400]); continue
        a, c = text(r.stdout), text(open(b, 'rb').read())
        if a != c:
            k = next((k for k in range(min(len(a), len(c))) if a[k] != c[k]), min(len(a), len(c)))
            fail(n + ': saved differently: %r, was %r' % (a[max(0, k - 40):k + 40], c[max(0, k - 40):k + 40]))
    # Final Draft files (the classic, 2026-12-19): each fdx/*.fdx is brought in as
    # exactly fdx/*.fountain beside it
    open(W + '/fdxmain.c', 'w').write(r'''#include <stdio.h>
#include <stdlib.h>
long FdxToFountain(const unsigned char *in, long n, unsigned char **out);
int main(int argc, char **argv)
{
    static unsigned char buf[8 << 20];
    FILE *f = fopen(argv[1], "rb");
    long n = (long)fread(buf, 1, sizeof buf, f), m;
    unsigned char *o;
    fclose(f);
    m = FdxToFountain(buf, n, &o);
    if (m < 0) { fprintf(stderr, "not brought in: %ld\n", m); return 1; }
    fwrite(o, 1, (size_t)m, stdout);
    free(o);
    return 0;
}
''')
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment',
        '-o', W + '/fdx', W + '/fdxmain.c', R + '/src/fdx.c'])
    fdxs = sorted(glob.glob(H + '/fdx/*.fdx'))
    for b in fdxs:
        n = os.path.basename(b); want = b[:-4] + '.fountain'
        r = subprocess.run([W + '/fdx', b], capture_output=True, env=env)
        if r.returncode:
            fail(n + ': ' + r.stderr.decode(errors='replace')[:400]); continue
        if '--accept' in sys.argv:
            open(want, 'wb').write(r.stdout); continue
        if not os.path.exists(want) or open(want, 'rb').read() != r.stdout:
            fail(n + ': brought in differently')
    names = [l.rstrip('\n').split('|') for l in open(H + '/names.txt', encoding='utf-8') if l.strip() and l[0] != '#']
    for n in names:
        out = subprocess.check_output([W.encode() + b'/classic', b'name', n[0].encode('mac_roman')], env=env)
        got = out.decode('mac_roman').strip('\n').split('|')
        if got[:3] != n[1:]:
            fail('names for %s: %s' % (n[0], got))
    # the shared front and back pages (the classic, 2026-12-21): pages/Shared Pages.md
    # read, written, renamed and put round a book is pages/expected.txt
    open(W + '/pgmain.c', 'w').write(r'''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pages.h"
static void show(const char *what, const unsigned char *t, long n)
{
    long i;
    printf("=== %s (%s)\n", what, n < 0 ? "no" : n == 0 ? "empty" : "yes");
    for (i = 0; i < n; i++) putchar(t[i] == 13 ? 10 : t[i]);
    if (n > 0) putchar(10);
}
#define P(s) ((const unsigned char *)(s))
static void book(const SharedPage *pg, long k, const char *who, int headed)
{
    unsigned char *f, *b;
    long nf, nb, i;
    static PageMap m;
    int r = PagesMake(pg, k, P("\010Sea Salt"), P(who), 2026, 1000, headed, &f, &nf, &b, &nb, &m);
    printf("=== round a book: %d, front %ld back %ld\n", r, m.front, m.back);
    for (i = 0; i < m.n; i++)
        printf("%ld%s%s %.*s\n", m.p[i].at, m.p[i].bare ? " bare" : "", m.p[i].centre ? " centred" : "", m.p[i].label[0], m.p[i].label + 1);
    show("front", f, nf);
    show("back", b, nb);
    free(f); free(b);
}
int main(int argc, char **argv)
{
    static unsigned char buf[1 << 20];
    static SharedPage pg[kPagesMax], pg2[kPagesMax];
    FILE *fp = fopen(argv[1], "rb");
    long n = (long)fread(buf, 1, sizeof buf, fp), i, k, m, m2, k2;
    unsigned char *o, *o2;
    fclose(fp);
    for (i = 0; i < n; i++) if (buf[i] == 10) buf[i] = 13;
    k = PagesRead(buf, n, P("\010Jo Storm"), 0, pg);
    for (i = 0; i < k; i++)
        printf("%s%s %.*s: %ld\n", pg[i].back ? "back" : "front", pg[i].fixed ? "" : " own", pg[i].name[0], pg[i].name + 1, pg[i].n);
    m = PagesWrite(buf, n, P("\010Jo Storm"), 0, pg, k, &o);
    show("written", o, m);
    /* again: the same pages, the same file */
    k2 = PagesRead(o, m, P("\010Jo Storm"), 0, pg2);
    m2 = PagesWrite(o, m, P("\010Jo Storm"), 0, pg2, k2, &o2);
    printf("again: %s\n", k2 == k && m2 == m && !memcmp(o, o2, m) ? "the same" : "DIFFERENT");
    free(o2);
    book(pg, k, "\010Jo Storm", 1);
    book(pg, k, "", 0);
    PagesFree(pg2, k2);
    m2 = PagesRename(o, m, P("\010Jo Storm"), 0, P("\004Joan"), &o2);
    show("renamed", o2, m2); free(o2);
    m2 = PagesLast(o, m, P("\010Jo Storm"), &o2);
    show("removed: kept last", o2, m2);
    k2 = PagesRead(o2, m2, P("\006Nobody"), 1, pg2);        /* one name only: the first section */
    printf("only name: %s\n", k2 == 5 && pg2[3].n == 7 ? "Wren's" : "WRONG");
    PagesFree(pg2, k2); free(o2); free(o);
    k2 = PagesRead(buf, n, P("\006Nobody"), 0, pg2);
    m2 = PagesWrite(NULL, 0, P("\006Nobody"), 0, pg2, k2, &o2);
    show("nothing written", o2, m2);
    book(pg2, k2, "\006Nobody", 1);
    PagesFree(pg, k);
    return 0;
}
''')
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-I' + R + '/src', '-o', W + '/pg', W + '/pgmain.c', R + '/src/pages.c'])
    r = subprocess.run([W + '/pg', H + '/pages/Shared Pages.md'], capture_output=True)
    if r.returncode:
        fail('shared pages: ' + r.stderr.decode(errors='replace')[:600])
    elif '--accept' in sys.argv:
        open(H + '/pages/expected.txt', 'wb').write(r.stdout)
    elif not os.path.exists(H + '/pages/expected.txt') or open(H + '/pages/expected.txt', 'rb').read() != r.stdout:
        fail('shared pages: pages/expected.txt differs')
    # manuscripts (the classic, 2026-12-21): File > Bring In Manuscript; each
    # manuscripts/* (text, Markdown, RTF, Word) comes in as manuscripts/expected/<name>.md:
    # the title, byline and chapters found, then the book's Markdown
    open(W + '/msmain.c', 'w').write(r'''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { unsigned char title[256], author[256]; long chapters; } MsFound;
void *BigRoom(void *p, long n)
{
    if (n == 0) { free(p); return NULL; }
    return realloc(p, n);
}
long ManuscriptIn(unsigned char *in, long n, const unsigned char *fileName, unsigned char **out, MsFound *found);
int main(int argc, char **argv)
{
    static unsigned char name[256];
    unsigned char *buf = malloc(8 << 20);
    FILE *f = fopen(argv[1], "rb");
    long n = (long)fread(buf, 1, (8 << 20) - 1, f), m;
    const char *b = strrchr(argv[1], '/');
    unsigned char *o;
    MsFound fd;
    fclose(f);
    b = b ? b + 1 : argv[1];
    name[0] = (unsigned char)strlen(b);
    memcpy(name + 1, b, name[0]);
    m = ManuscriptIn(buf, n, name, &o, &fd);
    if (m < 0) { fprintf(stderr, "not brought in\n"); return 1; }
    printf("title: %.*s\nby: %.*s\nchapters: %ld\n---\n", fd.title[0], fd.title + 1, fd.author[0], fd.author + 1, fd.chapters);
    fwrite(o, 1, (size_t)m, stdout);
    free(o);
    return 0;
}
''')
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment',
        '-c', '-o', W + '/import.o', R + '/src/import.c'])
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment',
        '-I' + L + '/inc', '-I' + R + '/src', '-include', L + '/inc/stub.h',
        '-c', '-o', W + '/letters.o', R + '/src/letters.c'])
    subprocess.check_call([os.environ.get('CC', 'cc'), '-fsanitize=address,undefined',
        '-o', W + '/ms', W + '/msmain.c', W + '/import.o', W + '/letters.o'])
    # a .docx goes through src/docx.c first, which makes RTF of it
    open(W + '/dxmain.c', 'w').write(r'''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "docx.h"
static long Rd(WordFile *np, long at, void *to, long n)
{
    if (fseek((FILE *)np->ref, at, SEEK_SET)) return -1;
    return (long)fread(to, 1, (size_t)n, (FILE *)np->ref);
}
static void *Rs(void *p, long n)
{
    if (n == 0) { free(p); return NULL; }
    return realloc(p, (size_t)n);
}
static FILE *out;
static long Wr(WordFile *np, long at, const void *p, long n)
{
    if (fseek(out, at, SEEK_SET)) return -1;
    return (long)fwrite(p, 1, (size_t)n, out);
}
int main(int argc, char **argv)     /* a .docx: its RTF; an .rtf and a name: the .docx */
{
    static WordFile np;
    FILE *f = fopen(argv[1], "rb");
    np.ref = f; np.read = Rd; np.resize = Rs;
    fseek(f, 0, SEEK_END); np.length = ftell(f);
    if (argc > 2) { np.write = Wr; out = fopen(argv[2], "wb"); }
    if (!(argc > 2 ? MakeDocx(&np) : ReadDocx(&np))) { fprintf(stderr, "%s\n", np.why); return 1; }
    if (out) fclose(out);
    else fwrite(np.out, 1, (size_t)np.outLength, stdout);
    free(np.out); fclose(f);
    return 0;
}
''')
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-I' + R + '/src',
        '-o', W + '/dx', W + '/dxmain.c', R + '/src/docx.c', R + '/src/todocx.c'])
    mss = sorted(f for f in glob.glob(H + '/manuscripts/*') if os.path.isfile(f))
    for b in mss:
        n = os.path.basename(b)
        want = H + '/manuscripts/expected/' + os.path.splitext(n)[0] + '.md'
        if b.endswith('.docx'):
            r = subprocess.run([W + '/dx', b], capture_output=True, env=env)
            if r.returncode:
                fail(n + ': ' + r.stderr.decode(errors='replace')[:400]); continue
            os.makedirs(W + '/rtf', exist_ok=True)
            b = W + '/rtf/' + n
            open(b, 'wb').write(r.stdout)
        r = subprocess.run([W + '/ms', b], capture_output=True, env=env)
        if r.returncode:
            fail(n + ': ' + r.stderr.decode(errors='replace')[:400]); continue
        got = r.stdout.decode('mac_roman').encode('utf-8')
        if '--accept' in sys.argv:
            os.makedirs(os.path.dirname(want), exist_ok=True)
            open(want, 'wb').write(got); continue
        if not os.path.exists(want) or open(want, 'rb').read() != got:
            fail(n + ': brought in differently')
    # Export > Word (the classic, 2026-12-21): word/*.rtf, as Nova exports them, made into
    # .docx by src/todocx.c. It must be a sound zip of sound XML, in the order
    # Word insists on, and bring in the same book as the RTF does
    import io, zipfile, xml.etree.ElementTree as ET
    WN = '{http://schemas.openxmlformats.org/wordprocessingml/2006/main}'
    order = {'pPr': 'pStyle keepNext pageBreakBefore tabs spacing ind jc outlineLvl sectPr',
             'rPr': 'rStyle rFonts b i strike sz szCs u vertAlign',
             'sectPr': 'headerReference type pgSz pgMar pgNumType titlePg'}
    words = sorted(glob.glob(H + '/word/*.rtf'))
    for b in words:
        n = os.path.basename(b); d = W + '/made.docx'
        r = subprocess.run([W + '/dx', b, d], capture_output=True, env=env)
        if r.returncode:
            fail(n + ': ' + r.stderr.decode(errors='replace')[:400]); continue
        z = zipfile.ZipFile(d); flat = {}
        if z.testzip():
            fail(n + ': the zip is damaged')
        for i in z.namelist():
            x = ET.fromstring(z.read(i))
            for e in x.iter():
                k = e.tag.replace(WN, '')
                if k in order:
                    kids = [c.tag.replace(WN, '') for c in e]
                    if any(c not in order[k].split() for c in kids) or \
                            kids != sorted(kids, key=order[k].split().index):
                        fail(n + ': %s has %s in %s' % (i, kids, k))
            flat[i] = z.read(i).decode('utf-8').replace('<w:p>', '\n<w:p>') + '\n'
        ids = [set(re.findall(r'<w:%s w:id="(\d+)"' % k, flat['word/' + f])) - {'0'} for k, f in
               (('footnoteReference', 'document.xml'), ('footnote', 'footnotes.xml'))]
        if ids[0] != ids[1]:
            fail(n + ': the footnotes and their numbers differ')
        want = H + '/word/expected/' + n[:-4] + '.xml'
        got = ''.join('== %s\n%s' % (i, flat[i]) for i in
                      ('word/document.xml', 'word/footnotes.xml', 'word/header1.xml', 'docProps/core.xml'))
        if '--accept' in sys.argv or '--accept-word' in sys.argv:
            os.makedirs(os.path.dirname(want), exist_ok=True)
            open(want, 'w', encoding='utf-8').write(got)
        elif not os.path.exists(want) or open(want, encoding='utf-8').read() != got:
            fail(n + ': made differently')
        open(W + '/back.rtf', 'wb').write(subprocess.run([W + '/dx', d], capture_output=True, env=env).stdout)
        two = [subprocess.run([W + '/ms', f], capture_output=True, env=env).stdout for f in (b, W + '/back.rtf')]
        if two[0] != two[1]:
            fail(n + ': the Word file brings in a different book from the RTF')
    # NEO's books (the classic, 2026-12-21): neo/<folder> as NEO writes one comes in
    # as neo/expected/<folder>.md: what was found, the book, and the files beside it
    open(W + '/neomain.c', 'w').write(r"""#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neo.h"
void *BigRoom(void *p, long n)
{
    if (n == 0) { free(p); return NULL; }
    return realloc(p, n);
}
static const char *dir;
static unsigned char *get(const char *name, long *n)
{
    char p[1000];
    FILE *f;
    unsigned char *b;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if (!(f = fopen(p, "rb"))) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); rewind(f);
    b = malloc(*n + 1);
    fread(b, 1, *n, f); fclose(f);
    return b;
}
static void show(const char *s, unsigned char *t, long n) { printf("\n=== %s\n", s); fwrite(t, 1, n, stdout); }
int main(int argc, char **argv)
{
    NeoBook b;
    long n, cut;
    unsigned char *j;
    short e;
    dir = argv[1];
    j = get("book.json", &n);
    /* a damaged book.json, cut anywhere, is an error or a book, never a crash */
    for (cut = 0; cut < n; cut += 7) {
        unsigned char *c = malloc(cut ? cut : 1);
        memcpy(c, j, cut);
        if (NeoRead(c, cut, get, 0, &b) == 0) { fprintf(stderr, "a cut book.json was taken\n"); return 1; }
    }
    if ((e = NeoRead(j, n, get, -300, &b)) != 0) { printf("error %d %s\n", e, b.missing); return 0; }
    printf("title: %.*s\nby: %.*s\nchapters: %ld\ngoal: %ld\ndarlings: %ld\n", b.title[0], b.title + 1,
           b.author[0], b.author + 1, b.chapters, b.goal, b.darlings);
    show("the book", b.md, b.mdN);
    show("Notes.md", b.notes, b.notesN);
    show("Darlings.md", b.darl, b.darlN);
    show("Cards.md", b.cards, b.cardsN);
    show("Statistics.csv", b.stats, b.statsN);
    NeoFree(&b);
    return 0;
}
""")
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment', '-I' + R + '/src',
        '-o', W + '/neo', W + '/neomain.c', R + '/src/neo.c', W + '/import.o', W + '/letters.o'])
    neos = sorted(d for d in glob.glob(H + '/neo/*') if os.path.exists(d + '/book.json'))
    for b in neos:
        n = os.path.basename(b)
        want = H + '/neo/expected/' + n + '.md'
        r = subprocess.run([W + '/neo', b], capture_output=True, env=env)
        if r.returncode:
            fail(n + ': ' + r.stderr.decode(errors='replace')[:900]); continue
        got = r.stdout.decode('mac_roman').encode('utf-8')
        if '--accept' in sys.argv or ('--accept-neo' in sys.argv):
            open(want, 'wb').write(got); continue
        if not os.path.exists(want) or open(want, 'rb').read() != got:
            fail(n + ': the NEO book came in differently')
    # the same books written as NEO keeps them (src/neoout.c), and read again:
    # each must come back as it was, or exactly as neo/again/<name>.md where
    # NEO has no such thing (a list, a "chapter" cut in another way)
    t = open(W + '/classic.c', encoding='latin-1').read()
    t = t[:t.index('int main(')] + r"""
#include "neo.h"
#include "neoout.h"
#include "pages.h"
#include <sys/stat.h>
void *BigRoom(void *p, long n) { if (n) return realloc(p, n); free(p); return NULL; }
static const char *dir, *outd;
static FILE *of;
static unsigned char *get(const char *name, long *n)
{
    char p[999];
    FILE *f;
    unsigned char *b;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if (!(f = fopen(p, "rb"))) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); rewind(f);
    b = malloc(*n + 1);
    fread(b, 1, *n, f); fclose(f);
    return b;
}
static void opn(const char *name)
{
    char p[999];
    if (of) abort();
    if (strlen(strrchr(name, '/') ? strrchr(name, '/') + 1 : name) > 31) abort();
    snprintf(p, sizeof p, "%s/%s", outd, name);
    if (!(of = fopen(p, "wbx"))) abort();
}
static void put(unsigned char b) { fputc(b, of); }
static void shut(void) { fclose(of); of = NULL; }
static unsigned char *let(unsigned char *t, long *n) { return t && *n ? FileLetters(t, n) : NULL; }
int main(int argc, char **argv)
{
    NeoBook b;
    NeoSave s;
    long n, m;
    unsigned char *raw, folder[32];
    char p[999];
    dir = argv[1]; outd = argv[2];
    memset(&s, 0, sizeof s);
    raw = get("book.json", &n);
    if (raw) {
        if (NeoRead(raw, n, get, -300, &b)) return 3;
    } else {                                    /* a book of Nova's */
        memset(&b, 0, sizeof b);
        b.md = get("book.md", &b.mdN);
        b.notes = get("Notes.md", &b.notesN);
        b.darl = get("Darlings.md", &b.darlN);
        b.cards = get("Cards.md", &b.cardsN);
        b.stats = get("Statistics.csv", &b.statsN);
        memcpy(b.title, "\024Ada\325s \"Long\" Caf\216 #2", 21);
        b.goal = 5000;
    }
    raw = malloc(b.mdN + 2);
    memcpy(raw, b.md, b.mdN);
    n = b.mdN;
    raw = FileLetters(raw, &n);
    raw[n] = 13;
    m = ImportMarkdown(raw, n, text, sizeof text);
    BufInit(m + 64);
    memcpy(g.buf, text, m);
    g.gapStart = m;
    gFootExport = true;
    raw = get("Shared Pages.md", &n);
    if (raw) {                                  /* with the shared pages round it (library.c's PagesIn) */
        static SharedPage pg[kPagesMax];
        unsigned char *f, *k;
        long nf, nk;
        raw = FileLetters(raw, &n);
        m = PagesRead(raw, n, (void *)"\010Jo Storm", 0, pg);
        PagesMake(pg, m, b.title, (void *)"\010Jo Storm", 2026, BufLen(), 0, &f, &nf, &k, &nk, &gPages);
        if (!BufReserve(nf + nk) || !BufReplace(BufLen(), 0, k, nk) || !BufReplace(0, 0, f, nf)) return 7;
    }
    n = BufLen();
    s.title = b.title; s.author = b.author; s.series = (void *)"";
    s.stamp = "t1abcdxy"; s.now = "2026-12-21T18:04:00.000Z"; s.zone = -300;
    NeoFolder(b.title, s.stamp, folder);
    s.folder = folder;
    printf("%.*s\n", folder[0], folder + 1);
    if (folder[0] > 31) return 4;
    s.goal = b.goal;
    s.words = 7;
    s.notes = let(b.notes, &b.notesN); s.notesN = b.notesN;
    s.darl = let(b.darl, &b.darlN); s.darlN = b.darlN;
    s.cards = let(b.cards, &b.cardsN); s.cardsN = b.cardsN;
    s.stats = let(b.stats, &b.statsN); s.statsN = b.statsN;
    s.open = opn; s.put = put; s.close = shut;
    snprintf(p, sizeof p, "%s/chapters", outd);
    mkdir(outd, 0755); mkdir(p, 0755);
    if (g.bufSize < 0) return 5;
    m = NeoWrite(&s);
    if (BufLen() != n || of) return 6;
    return m;
}
"""
    open(W + '/outmain.c', 'w', encoding='latin-1').write(t)
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment', '-I' + L + '/inc', '-I' + R + '/src',
        '-include', L + '/inc/stub.h', '-o', W + '/out', W + '/outmain.c', L + '/stubs.c', W + '/import.o']
        + [R + '/src/' + f for f in ('neo.c', 'neoout.c', 'pages.c', 'markdown.c', 'buffer.c', 'bone.c', 'letters.c')])
    outs = neos + sorted(d for d in glob.glob(H + '/neo/*') if os.path.exists(d + '/book.md'))
    kept = 0
    for b in outs:
        n = os.path.basename(b); d = W + '/out-' + n
        r = subprocess.run([W + '/out', b, d], capture_output=True, env=env)
        if r.returncode == 3:
            continue                    # (a script, or one that can't be read)
        if r.returncode:
            fail(n + ' to NEO: ' + r.stderr.decode(errors='replace')[:900]); continue
        try:
            j = json.load(open(d + '/book.json', encoding='utf-8'))
            json.load(open(d + '/darlings.json', encoding='utf-8')); st = json.load(open(d + '/stickies.json', encoding='utf-8'))
        except ValueError as e:
            fail(n + ' to NEO: not JSON: ' + str(e)); continue
        files = {c + '.html' for c in j['chapterOrder']}
        if files != set(os.listdir(d + '/chapters')) or j['id'] != r.stdout.decode().strip():
            fail(n + ' to NEO: its chapters and its files differ')
        pages = ''.join(open(d + '/chapters/' + f, encoding='utf-8').read() for f in sorted(files))
        if sorted(re.findall('data-sid="([^"]*)"', pages)) != sorted(s['id'] for s in st):
            fail(n + ' to NEO: its placeholders and their marks differ')
        if not set(s['id'] for v in j['sectionNotes'].values() for s in v) <= set(re.findall('data-sec-id="([^"]*)"', pages)):
            fail(n + " to NEO: a section's note has no section")
        r = subprocess.run([W + '/neo', d], capture_output=True, env=env)
        got = r.stdout.decode('mac_roman').encode('utf-8')
        same = H + '/neo/expected/' + n + '.md'; want = H + '/neo/again/' + n + '.md'
        same = os.path.exists(same) and open(same, 'rb').read() == got
        if '--accept' in sys.argv or '--accept-neo' in sys.argv:
            if not same:
                os.makedirs(H + '/neo/again', exist_ok=True); open(want, 'wb').write(got)
            elif os.path.exists(want):
                os.remove(want)
        elif not same and (not os.path.exists(want) or open(want, 'rb').read() != got):
            fail(n + ': written as a NEO book, it came back differently')
        kept += 1
    # a book's settings file (settings/cases.json): read, changed, and written by settings.c
    sets = []
    if os.path.exists(H + '/settings/cases.json'):
        sets = json.load(open(H + '/settings/cases.json', encoding='utf-8'))['cases']
    subprocess.check_call([os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char',
        '-fsanitize=address,undefined', '-fno-sanitize=alignment', '-I' + L + '/inc', '-I' + R + '/src',
        '-include', L + '/inc/stub.h', '-o', W + '/set', H + '/setmain.c', L + '/stubs.c', R + '/src/settings.c', R + '/src/letters.c'])
    if sets:
        for n, want in json.load(open(H + '/settings/cases.json', encoding='utf-8'))['names']:
            got = subprocess.check_output([W.encode() + b'/classic', b'name', n.encode('mac_roman')], env=env).decode('mac_roman').strip('\n').split('|')[3]
            if got != want:
                fail('settings, the name for %s: %s' % (n, got))
    KEYS = {'Goal': 'goal', 'Cover colour': 'colour', 'Cover design': 'design', 'Shared pages': 'noPages', 'Byline': 'byline',
            'Header name': 'headName', 'Header title': 'headTitle', 'One front matter': 'oneFront'}
    def roman(t):
        return b''.join(c.encode('mac_roman') if c.encode('mac_roman', 'ignore') else b'&#x%X;' % ord(c) for c in t)
    def fits(t):                        # what Nova shows of a long one: 63 bytes, no code cut
        o = b''
        for c in t:
            if len(o + roman(c)) > 63: break
            o += roman(c)
        return o
    def said(k, v):
        if k == 'Shared pages': return str(int(not v))
        return fits(v).hex() if isinstance(v, str) else str(int(v))
    for c in sets:
        raw = bytes.fromhex(c['fileHex']) if 'fileHex' in c else None if c.get('file') is None else c['file'].encode('utf-8')
        q = ['series %d' % (c.get('kind') == 'series'), 'file ' + ('-' if raw is None else raw.hex())]
        for k, v in c['old'].items():
            q += ['old note ' + x for x in v[-32:]] if k == 'Dismissed note' else ['old %s %s' % (KEYS[k], said(k, v))]
        q.append('read')
        for k, v in c.get('change', {}).items():
            if k == 'dismiss': q += ['change note ' + x for x in ([v] if isinstance(v, str) else v)]
            else: q.append('change %s %s' % (KEYS[k], said(k, v)))
        r = subprocess.run([W + '/set'], input='\n'.join(q).encode() + b'\n', capture_output=True, env=env)
        if r.returncode:
            fail('settings, ' + c['name'] + ': ' + r.stderr.decode(errors='replace')[:600]); continue
        want = {k: '0' for k in KEYS.values()}; want.update(byline='', headName='', headTitle='')
        want.update({KEYS[k]: said(k, v) for k, v in c['read'].items() if k in KEYS})
        head, tail = re.match(rb'(.*?\n)(written .*|same)\Z', r.stdout, re.S).groups()
        got = [l.split(' ', 1) for l in head.decode().splitlines()]
        if {k: v for k, v in got if k != 'note'} != want or [v for k, v in got if k == 'note'] != c['read'].get('Dismissed note', [])[-32:]:
            fail('settings, ' + c['name'] + ': read as ' + head.decode())
        got = raw if tail == b'same' else tail[8:]
        want = c.get('written'); want = None if want is None else want.encode('utf-8')
        if got != want:
            fail('settings, ' + c['name'] + ': written %r, not %r' % (got, want))
    # damaged files, and memory running out (bad.c): never a crash
    src = lambda n: open(R + '/src/' + n, encoding='latin-1').read()
    def part(n, a, b):
        t = src(n); i = t.index(a); return t[i:t.index(b, i)]
    open(W + '/stats.inc', 'w', encoding='latin-1').write("""typedef struct { short year, month, day, hour, minute, second, dayOfWeek; } DateTimeRec;
static void DateToSeconds(DateTimeRec *d, unsigned long *s) { *s = 86400UL * (1 + d->day); }
""" + part('progress.c', '/* a number, or -1 for none', 'static void ParseLine('))
    open(W + '/fork.inc', 'w', encoding='latin-1').write("#define kFrontType 'FOom'\n" +
        part('setfile.c', '/* The settings in the resource file', "/* The file's settings over s"))
    CC = [os.environ.get('CC', 'cc'), '-std=gnu99', '-g', '-w', '-funsigned-char', '-fsanitize=address,undefined',
          '-fno-sanitize=alignment', '-I' + L + '/inc', '-I' + R + '/src', '-I' + W, '-include', L + '/inc/stub.h']
    open(W + '/lean.c', 'w').write('#include <stdlib.h>\n#include <string.h>\nvoid *TestAlloc(void *p, long n);\n'
        '#define realloc TestAlloc\n#define malloc(n) TestAlloc(NULL, n)\n#include "import.c"\n')
    subprocess.check_call(CC + ['-c', '-o', W + '/lean.o', W + '/lean.c'])
    subprocess.check_call(CC + ['-o', W + '/bad', H + '/bad.c', W + '/lean.o'] +
                          [R + '/src/' + n + '.c' for n in ('neo', 'letters', 'settings', 'fdx', 'docx')])
    lots = b'<w:document><w:body><w:p><w:r><w:t>' + b' ' * (32 << 20)
    z = zlib.compressobj(9, zlib.DEFLATED, -15); z = z.compress(lots) + z.flush()
    nm = b'word/document.xml'
    one = struct.pack('<4s5H3L2H', b'PK\3\4', 20, 0, 8, 0, 0, 0, len(z), 1000, len(nm), 0) + nm + z
    cen = struct.pack('<4s6H3L5H2L', b'PK\1\2', 20, 20, 0, 8, 0, 0, 0, len(z), 1000, len(nm), 0, 0, 0, 0, 0, 0) + nm
    open(W + '/false.docx', 'wb').write(one + cen + struct.pack('<4s4H2LH', b'PK\5\6', 0, 0, 1, 1, len(cen), len(one), 0))
    bads = ('text', 'neo', 'statistics', 'fork', 'draft', 'word')
    for b in bads:
        r = subprocess.run([W + '/bad', b, W + '/false.docx'], capture_output=True, env=env)
        if r.returncode or r.stdout:
            fail('damaged ' + b + ': ' + (r.stdout + r.stderr).decode(errors='replace')[:700])
print('shared books, classic: ' + ('%d failed' % bad if bad else '%d sample pages, %d books, %d scripts, %d Final Draft files, %d manuscripts, %d made into Word, %d NEO books, %d written for NEO, %d settings files, %d names and %d kinds of damage right' % (len(samples), len(books), len(scripts), len(fdxs), len(mss), len(words), len(neos), kept, len(sets), len(names), len(bads))))
sys.exit(bad > 0)
