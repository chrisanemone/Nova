/*
 * markdown.c - recognises Markdown in one paragraph.
 *
 * Block level (from the paragraph's first characters):
 *   # Title       chapter          ## / ###   subheadings
 *   *** --- ___   scene break      > text     block quote
 *   - * + 1.      list item        | text     a line of verse
 *   ^ text        flush (no first-line indent)
 *                 anything else: body text
 *
 *   <!-- note -->  an outline card's note (shown grey, never printed)
 * Inline: *italic* **bold** __bold__ ***both*** _underline_ ~~struck~~ `code`
 *         \escape (_underline_ is Nova's own: Markdown has it as italics)
 *         [[a note to self]] (a placeholder: drawn in a dotted box)
 *         ^[a footnote] (shown as its number, open when the caret is in it)
 * Markup characters stay in the text and on screen; they are drawn plain.
 *
 * A screenplay (g.script) is Fountain instead: see ScriptKind. Its inline
 * marks are the same (__x__ is underlined too), and it is all in Courier.
 */
#include "nova.h"

static ParaInfo cache;
Boolean gFootExport;

int KindClass(int kind)
{
    if (g.script)
        return SC_SCRIPT;
    switch (kind) {
    case PK_H1: return SC_H1;
    case PK_BOOK: return SC_H1;
    case PK_H2: return SC_H2;
    case PK_H3: return SC_H3;
    default:    return SC_BODY;
    }
}

int ParaKind(long s, long e, short *prefix)
{
    long n = e - s, i, at = s;
    unsigned char c, d;
    short lv;

    if (g.script)
        return ScriptKind(s, e, prefix);
    *prefix = 0;
    if (n <= 0)
        return PK_EMPTY;
    c = BufAt(s);

    if (c == kBookMark) {
        *prefix = 1;
        return PK_BOOK;
    }
    if (c == '#') {
        lv = 0;
        i = s;
        while (i < e && BufAt(i) == '#' && lv < 7) {
            lv++;
            i++;
        }
        if (lv <= 6 && (i == e || BufAt(i) == ' ')) {
            if (i < e)
                i++;
            *prefix = (short)(i - s);
            return lv == 1 ? PK_H1 : lv == 2 ? PK_H2 : PK_H3;
        }
    }

    if (c == ' ') {             /* an item of a list inside a list? */
        while (at < e && at - s < 40 && BufAt(at) == ' ')
            at++;
        if (at - s < 2 || at == e)
            return PK_BODY;
        c = BufAt(at);
        n = e - at;
    }

    if (c == '*' || c == '-' || c == '_') {
        long count = 0;
        Boolean ok = true;
        for (i = at; i < e; i++) {
            d = BufAt(i);
            if (d == c)
                count++;
            else if (d != ' ') {
                ok = false;
                break;
            }
        }
        if (ok && count >= 3)
            return at > s ? PK_BODY : PK_BREAK;
    }

    if ((c == '-' || c == '*' || c == '+') && n >= 2 && BufAt(at + 1) == ' ') {
        *prefix = (short)(at + 2 - s);
        return PK_LIST;
    }

    if (c >= '0' && c <= '9') {
        i = at;
        while (i < e && i - at < 9 && BufAt(i) >= '0' && BufAt(i) <= '9')
            i++;
        if (i + 1 < e && (BufAt(i) == '.' || BufAt(i) == ')') && BufAt(i + 1) == ' ') {
            *prefix = (short)(i + 2 - s);
            return PK_LIST;
        }
    }

    if (at > s)
        return PK_BODY;

    if (c == '>') {
        *prefix = (n >= 2 && BufAt(s + 1) == ' ') ? 2 : 1;
        return PK_QUOTE;
    }

    /* "| " a line of verse, as in Pandoc's line blocks; "^ " a paragraph
       set flush, with no first-line indent. Alone, each is an empty one
       (a saved file loses the space after it). */
    if ((c == '|' || c == '^') && (n == 1 || BufAt(s + 1) == ' ')) {
        *prefix = n >= 2 ? 2 : 1;
        return c == '|' ? PK_POEM : PK_FLUSH;
    }

    /* "<!-- note -->" alone in its paragraph: a card's note */
    if (c == '<' && n >= 7 && BufAt(s + 1) == '!' && BufAt(s + 2) == '-' &&
        BufAt(s + 3) == '-') {
        long t = e;
        while (t > s + 4 && BufAt(t - 1) == ' ')
            t--;
        if (t - s >= 7 && BufAt(t - 1) == '>' && BufAt(t - 2) == '-' && BufAt(t - 3) == '-') {
            *prefix = (BufAt(s + 4) == ' ') ? 5 : 4;
            return PK_CARD;
        }
    }

    return PK_BODY;
}

/* Whether paragraph kind follows prev on the next line of a saved file,
   not after a blank line: list items, and the lines of a stanza of verse.
   gap: an empty paragraph came between (a stanza's end). */
Boolean ParasTouch(int prev, int kind, Boolean gap)
{
    return (kind == PK_LIST && prev == PK_LIST) || (kind == PK_POEM && prev == PK_POEM && !gap);
}

/* ---------------------------------------------------------------- Fountain

   A line's kind in a screenplay depends on its neighbours: a "block" is a
   run of lines with no blank line in it. A block's first line may be a
   scene heading (INT./EXT., after a blank line), a transition (capitals
   ending in TO:, with a blank line after), or a speaker (capitals, with
   lines under it: the rest of the block is their dialogue, a line
   starting "(" a parenthetical). Marks force a kind: ! action, @ speaker,
   . scene heading, > transition, > centred <, = synopsis, # section,
   ~ lyric, === page break. The first block is the title page if it starts
   "Key: value". */

#define kBlockLimit 6000        /* a block longer than this is all action */

/* In an omnibus of scripts, a script's title (kBookMark, then its
   name) is a block of its own, and the script after it starts afresh */
long ScriptBlockStart(long ps)
{
    long lim = ps - kBlockLimit, qs;
    if (g.omni && ps < BufLen() && BufAt(ps) == kBookMark)
        return ps;
    while (ps > 0 && ps > lim) {
        qs = ParaStart(ps - 1);
        if (qs == ps - 1)               /* the line before is blank */
            break;
        if (g.omni && BufAt(qs) == kBookMark)
            break;                      /* a script's title */
        ps = qs;
    }
    return ps;
}

long ScriptBlockEnd(long pe)
{
    long lim = pe + kBlockLimit, ne, len = BufLen();
    if (g.omni && BufAt(ParaStart(pe)) == kBookMark)
        return pe;
    while (pe < len && pe < lim) {
        ne = ParaEnd(pe + 1);
        if (ne == pe + 1)               /* the line after is blank */
            break;
        if (g.omni && BufAt(pe + 1) == kBookMark)
            break;
        pe = ne;
    }
    return pe;
}

/* Does a script start at line s: the text's first, or (in an omnibus)
   straight after a script's title? Its title page may be there. */
static Boolean ScriptTop(long s)
{
    return s == 0 || (g.omni && s > 0 && BufAt(ParaStart(s - 1)) == kBookMark);
}

static Boolean ScLower(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 0x87 && c <= 0x9F) || c == 0xBE || c == 0xBF ||
           c == 0xCF || c == 0xD8;
}

static Boolean ScUpper(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 0x80 && c <= 0x86) || (c >= 0xCB && c <= 0xCE) ||
           (c >= 0xE5 && c <= 0xF4 && c != 0xF0);
}

/* [*t, *u): the line without the spaces around it */
static void ScTrim(long s, long e, long *t, long *u)
{
    while (s < e && BufAt(s) == ' ')
        s++;
    while (e > s && BufAt(e - 1) == ' ')
        e--;
    *t = s;
    *u = e;
}

/* The end of [t, u) without the [[notes]] there: what's a mark at a
   line's end ("^", "<", "TO:") is one before a note too. t if they are
   all there is. */
static long ScNotesOff(long t, long u)
{
    long k;
    while (u - t >= 4 && BufAt(u - 1) == ']' && BufAt(u - 2) == ']') {
        for (k = u - 4; k >= t && !(BufAt(k) == '[' && BufAt(k + 1) == '['); k--)
            ;
        if (k < t)
            break;
        for (u = k; u > t && BufAt(u - 1) == ' '; u--)
            ;
    }
    return u;
}

static Boolean ScStarts(long t, long u, const char *w)
{
    for (; *w; w++, t++) {
        unsigned char c;
        if (t >= u)
            return false;
        c = BufAt(t);
        if (c >= 'a' && c <= 'z')
            c -= 32;
        if (c != (unsigned char)*w)
            return false;
    }
    return true;
}

static Boolean ScScene(long t, long u)
{
    static const char *const heads[] = { "INT./EXT", "INT/EXT", "INT", "EXT", "EST", "I/E", NULL };
    short i;
    for (i = 0; heads[i]; i++) {
        long n = strlen(heads[i]);
        if (ScStarts(t, u, heads[i]) && t + n < u &&
            (BufAt(t + n) == '.' || BufAt(t + n) == ' '))
            return true;
    }
    return false;
}

/* capitals, with no small letters outside brackets (an extension like
   "(cont'd)" may have them) */
static Boolean ScCapitals(long t, long u)
{
    short depth = 0;
    Boolean any = false;
    unsigned char c;
    for (; t < u; t++) {
        c = BufAt(t);
        if (c == '(')
            depth++;
        else if (c == ')' && depth > 0)
            depth--;
        else if (depth == 0) {
            if (ScLower(c))
                return false;
            if (ScUpper(c))
                any = true;
        }
    }
    return any;
}

static Boolean ScTitleKey(long s, long e)
{
    long i;
    unsigned char c;
    if (s >= e || !(ScUpper(BufAt(s)) || ScLower(BufAt(s))))
        return false;
    for (i = s; i < e && i - s < 32; i++) {
        c = BufAt(i);
        if (c == ':')
            return true;
        if (!(ScUpper(c) || ScLower(c) || c == ' ' || (c >= '0' && c <= '9')))
            return false;
    }
    return false;
}

/* the marks that set a line's kind wherever it is; 0 if none */
static int ScMarked(long s, long t, long u, short *prefix)
{
    unsigned char c = BufAt(t);
    long i = t + 1;
    switch (c) {
    case '!':
        *prefix = (short)(i - s);
        return PK_ACTION;
    case '~':
        *prefix = (short)(i - s);
        return PK_LYRIC;
    case '#':
        while (i < u && BufAt(i) == '#')
            i++;
        if (i < u && BufAt(i) == ' ')
            i++;
        *prefix = (short)(i - s);
        return PK_SECTION;
    case '=':
        while (i < u && BufAt(i) == '=')
            i++;
        if (i == u && u - t >= 3)
            return PK_PGBRK;
        i = t + 1;
        if (i < u && BufAt(i) == ' ')
            i++;
        *prefix = (short)(i - s);
        return PK_SYNOPSIS;
    case '>':
        if (i < u && BufAt(i) == ' ')
            i++;
        *prefix = (short)(i - s);
        u = ScNotesOff(t, u);
        return (u - t >= 2 && BufAt(u - 1) == '<') ? PK_CENTER : PK_TRANS;
    }
    return 0;
}

/* The kind of the first line of a block, [s, e); more: lines follow it */
static int ScFirst(long s, long e, Boolean more, short *prefix)
{
    long t, u;
    int k;
    ScTrim(s, e, &t, &u);
    *prefix = 0;
    if (t >= u)
        return PK_ACTION;
    if ((k = ScMarked(s, t, u, prefix)) != 0)
        return k;
    if (BufAt(t) == '@') {
        *prefix = (short)(t + 1 - s);
        return PK_CHAR;
    }
    /* a forced scene heading needs words after the "." (Fountain's rule),
       so a stray full stop isn't an empty scene; only the line Tab just
       made a scene may be a "." alone, until the caret leaves it */
    if (BufAt(t) == '.' && (u == t + 1 ? s == g.dotPara : BufAt(t + 1) != '.')) {
        *prefix = (short)(t + 1 - s);
        return PK_SCENE;
    }
    if (ScScene(t, u))
        return PK_SCENE;
    u = ScNotesOff(t, u);
    if (u <= t)
        return PK_ACTION;               /* only a note */
    if (!more && u - t >= 3 && BufAt(u - 1) == ':' && BufAt(u - 2) == 'O' &&
        BufAt(u - 3) == 'T' && ScCapitals(t, u))
        return PK_TRANS;
    if (more) {
        if (BufAt(u - 1) == '^')        /* the second of a dual dialogue */
            for (u--; u > t && BufAt(u - 1) == ' '; u--)
                ;
        if (u > t && ScCapitals(t, u))
            return PK_CHAR;
    }
    return PK_ACTION;
}

int ScriptKind(long s, long e, short *prefix)
{
    long bs, t, u;
    short pre;
    int k;
    Boolean more;

    *prefix = 0;
    if (BoneLine(s, e))
        return PK_BONE;
    if (e <= s)
        return PK_EMPTY;
    if (BufAt(s) == kBookMark) {        /* a script's title, in an omnibus */
        *prefix = 1;
        return PK_BOOK;
    }
    bs = ScriptBlockStart(s);
    if (ScriptTop(bs) && ScTitleKey(bs, ParaEnd(bs)))
        return PK_TITLE;
    while (bs < s && BoneLine(bs, ParaEnd(bs)))
        bs = ParaEnd(bs) + 1;           /* boneyard lines: as if not there */
    if (bs == s) {
        more = e < BufLen() && ParaEnd(e + 1) != e + 1;
        return ScFirst(s, e, more, prefix);
    }
    if (ScFirst(bs, ParaEnd(bs), true, &pre) == PK_CHAR) {
        ScTrim(s, e, &t, &u);
        return (t < u && BufAt(t) == '(') ? PK_PAREN : PK_DIALOG;
    }
    ScTrim(s, e, &t, &u);
    if (t < u && (k = ScMarked(s, t, u, prefix)) != 0)
        return k;
    return PK_ACTION;
}

/* The kind line [s, e) will have as it is typed: a block's first line in
   capitals is taken for a speaker before the lines under it are there */
int ScriptKindIf(long s, long e)
{
    short pre;
    int k;
    if (BoneLine(s, e))
        return PK_BONE;
    if (e <= s || ScriptBlockStart(s) != s || BufAt(s) == kBookMark ||
        (ScriptTop(s) && ScTitleKey(s, e)))
        return ScriptKind(s, e, &pre);
    k = ScFirst(s, e, false, &pre);
    return k != PK_ACTION ? k : ScFirst(s, e, true, &pre);
}

/* The mark forcing line [s, e)'s kind ("@" speaker, "." scene heading,
   "> " transition) and its length, if the line needs it no longer: its
   capitals say as much. 0 if none, or it's needed. */
short ScriptSpareMark(long s, long e)
{
    long t, u, r;
    unsigned char c;
    ScTrim(s, e, &t, &u);
    if (t >= u)
        return 0;
    c = BufAt(t);
    r = t + 1;
    if (c == '>' && r < u && BufAt(r) == ' ')
        r++;
    u = ScNotesOff(t, u);
    if (r >= u || ScriptBlockStart(s) != s)
        return 0;
    if (c == '@') {
        if (BufAt(u - 1) == '^')
            for (u--; u > r && BufAt(u - 1) == ' '; u--)
                ;
        return (u > r && ScCapitals(r, u) && !ScScene(r, u)) ? (short)(r - s) : 0;
    }
    if (c == '.' && BufAt(r) != '.')
        return ScScene(r, u) ? (short)(r - s) : 0;
    if (c == '>' && BufAt(u - 1) != '<')
        return (u - r >= 3 && BufAt(u - 1) == ':' && BufAt(u - 2) == 'O' && BufAt(u - 3) == 'T' &&
                ScCapitals(r, u)) ? (short)(r - s) : 0;
    return 0;
}

/* Does c close what comes before it, so that a [[placeholder]] left out
   between a word and it leaves no space? "late [[check]])" */
Boolean NoteCloses(unsigned char c)
{
    return c == ')' || c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' ||
           c == ']' || c == 0xC9 || c == 0xD3 || c == 0xD5;
}

/* Is what's typed on line [s, e) put in capitals: a speaker, scene
   heading or transition asked for with its mark, or a scene heading? */
Boolean ScriptCaps(long s, long e)
{
    long t, u;
    unsigned char c;
    ScTrim(s, e, &t, &u);
    if (t >= u || ScriptBlockStart(s) != s)
        return false;
    c = BufAt(t);
    if (c == '@' || (c == '.' && (t + 1 >= u || BufAt(t + 1) != '.')))
        return true;
    if (c == '>') {
        u = ScNotesOff(t, u);
        return BufAt(u - 1) != '<' || u - t == 1;
    }
    return ScScene(t, u);
}

/* Is the speaker's line [s, e) the second of a dual dialogue ("NAME ^")? */
Boolean ScriptCueDual(long s, long e)
{
    long t, u;
    ScTrim(s, e, &t, &u);
    u = ScNotesOff(t, u);
    return u > t && BufAt(u - 1) == '^';
}

/* Dual dialogue side by side: each column half wide, gap between */
void ScriptDualCols(short *half, short *gap)
{
    short cw = g.widths[SC_SCRIPT][0]['M'];
    *gap = 2 * cw;
    *half = (g.colWidth - *gap) / 2;
}

/* ...if each speech has room for 28 characters */
Boolean ScriptDualFits(void)
{
    return g.colWidth >= 58 * g.widths[SC_SCRIPT][0]['M'];
}

static Boolean IsSpace(unsigned char c)
{
    return c == ' ' || c == '\t' || c == CR || c == 0xCA;
}

static Boolean IsAlnum(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || (c >= 0x80 && c < 0xC0 && c != 0xA5) ||
           /* the capitals Apple added later, and OE, oe, Y and y umlaut */
           (c >= 0xCB && c <= 0xCF) || c == 0xD8 || c == 0xD9 ||
           (c >= 0xE5 && c <= 0xF4 && c != 0xF0);
}

/* Inline markup can only start at these characters: 1 = escape or code
   span, 2 = emphasis or strikethrough, 4 = a [[note]]. One scan of the paragraph records
   where they are; the passes below then visit only those places, which on
   a 68000-class Mac is far quicker than walking every character again. */
static unsigned char special[256];
static long *spos;              /* positions of special characters */
static long sposCap, nsp;

static int ScanMarkup(const unsigned char *ch, long from, long n)
{
    const unsigned char *p = ch + from, *e = ch + n;
    long *out;
    int f = 0;

    if (!special['*']) {
        special['\\'] = special['`'] = 1;
        special['*'] = special['_'] = special['~'] = 2;
        special['['] = special[']'] = 4;
        special['^'] = 8;
    }
    nsp = 0;
    if (sposCap < n - from) {
        long *np = (long *)realloc(spos, sizeof(long) * (n - from + 64));
        if (!np)
            return 0;               /* no memory: the paragraph shows plain */
        spos = np;
        sposCap = n - from + 64;
    }
    out = spos;
    while (p < e) {
        int k = special[*p++];
        if (k) {
            f |= k;
            *out++ = p - 1 - ch;
        }
    }
    nsp = out - spos;
    return f;
}

typedef struct {
    long pos, len, rem;
    unsigned char ch;
    Boolean canOpen, canClose;
} Delim;

static Delim *delims;
static long delimCap;

/* The extent of italic text set by the last ParseInline, for the slant
   padding pass: [itLo, itHi). */
static long itLo, itHi;

static void ParseMarks(ParaInfo *pi, int flags, unsigned char markBits);

static void ParseInline(ParaInfo *pi, int flags, unsigned char markBits)
{
    unsigned char *st = pi->st;
    long n = pi->end - pi->start;
    long from = pi->prefix;
    long i;

    itLo = n;
    itHi = 0;
    if (pi->kind == PK_BREAK)
        return;
    ParseMarks(pi, flags, markBits);
    /* ST_PROT is done with: its bit becomes ST_UNDER, where the matching
       left ST_ITPAD (free until GetPara sets it) */
    if (flags & 7)
        for (i = from; i < n; i++)
            if (st[i] & (ST_PROT | ST_ITPAD))
                st[i] = (st[i] & ~(ST_PROT | ST_ITPAD)) | ((st[i] & ST_ITPAD) ? ST_UNDER : 0);
}

static void ParseMarks(ParaInfo *pi, int flags, unsigned char markBits)
{
    unsigned char *ch = pi->ch, *st = pi->st;
    long n = pi->end - pi->start;
    long from = pi->prefix;
    long i, j, k, t, u, nd = 0;


    /* escapes and code spans first: their contents are protected */
    for (t = 0; (flags & 1) && t < nsp; t++) {
        i = spos[t];
        if (special[ch[i]] != 1)
            continue;
        if (ch[i] == '\\' && i + 1 < n) {
            st[i] |= markBits;
            st[i + 1] |= ST_PROT;
            if (t + 1 < nsp && spos[t + 1] == i + 1)
                t++;                    /* the escaped character */
        } else if (ch[i] == '`' && !g.script) {
            for (u = t + 1; u < nsp && ch[spos[u]] != '`'; u++)
                ;
            if (u < nsp) {
                j = spos[u];
                st[i] |= markBits;
                st[j] |= markBits;
                for (k = i + 1; k < j; k++)
                    st[k] |= ST_CODE | ST_PROT;
                t = u;
            }
        }
    }

    /* [[notes]]: their text is protected from emphasis */
    for (t = 0; (flags & 4) && t < nsp; t++) {
        i = spos[t];
        if (ch[i] != '[' || i + 1 >= n || ch[i + 1] != '[' || i < from ||
            (st[i] & ST_PROT) || (st[i + 1] & ST_PROT))
            continue;
        for (u = t + 2; u < nsp; u++) {
            j = spos[u];
            if (j <= i + 1)
                continue;
            if (ch[j] == '[' && j + 1 < n && ch[j + 1] == '[')
                break;                          /* another opens first */
            if (ch[j] == ']' && j + 1 < n && ch[j + 1] == ']' && !(st[j] & ST_PROT))
                break;
        }
        if (u >= nsp || ch[spos[u]] != ']')
            continue;
        j = spos[u];
        st[i] |= markBits;
        st[i + 1] |= markBits;
        st[j] |= markBits;
        st[j + 1] |= markBits;
        for (k = i + 2; k < j; k++)
            st[k] |= ST_PROT;
        if (pi->nNotes < kMaxNotes) {
            pi->noteA[pi->nNotes] = i + 2;
            pi->noteB[pi->nNotes] = j;
            pi->noteCut[pi->nNotes] = 0;
            pi->nNotes++;
        }
        while (t + 1 < nsp && spos[t + 1] <= j + 1)
            t++;
    }

    /* ^[footnotes]: the brackets inside may pair up, as in Pandoc */
    for (t = 0; (flags & 8) && !g.script && t < nsp; t++) {
        long depth = 0;
        i = spos[t];
        if (ch[i] != '^' || i + 1 >= n || ch[i + 1] != '[' || i < from ||
            (st[i] & (ST_PROT | ST_MARK)) || (st[i + 1] & (ST_PROT | ST_MARK)))
            continue;
        for (u = t + 1; u < nsp; u++) {
            j = spos[u];
            if (j <= i || (st[j] & ST_PROT))
                continue;
            if (ch[j] == '[')
                depth++;
            else if (ch[j] == ']' && --depth == 0)
                break;
        }
        if (u >= nsp)
            continue;
        j = spos[u];
        st[i] |= markBits;
        st[i + 1] |= markBits;
        st[j] |= markBits;
        if (pi->nFoot < kMaxFoot) {
            pi->footA[pi->nFoot] = (short)i;
            pi->footB[pi->nFoot] = (short)j;
            pi->nFoot++;
        }
        t = u;
    }

    if (!(flags & 2))
        return;

    /* collect runs of *, _ and ~ */
    if (delimCap < n) {
        Delim *nd2 = (Delim *)realloc(delims, sizeof(Delim) * (n + 16));
        if (!nd2)
            return;
        delims = nd2;
        delimCap = n + 16;
    }
    for (t = 0; t < nsp;) {
        unsigned char c, prev, next;
        Delim *d;
        i = spos[t];
        c = ch[i];
        if (special[c] != 2 || (st[i] & (ST_PROT | ST_MARK)) || (c == '~' && g.script)) {
            t++;
            continue;
        }
        j = i;
        while (j < n && ch[j] == c && !(st[j] & (ST_PROT | ST_MARK)))
            j++;
        while (t < nsp && spos[t] < j)
            t++;
        prev = (i > from) ? ch[i - 1] : ' ';
        next = (j < n) ? ch[j] : ' ';
        d = &delims[nd++];
        d->pos = i;
        d->len = d->rem = j - i;
        d->ch = c;
        d->canOpen = !IsSpace(next);
        d->canClose = !IsSpace(prev);
        if (c == '_') {
            if (IsAlnum(prev))
                d->canOpen = false;
            if (IsAlnum(next))
                d->canClose = false;
        }
    }

    /* match closers with the nearest earlier opener */
    for (i = 0; i < nd; i++) {
        Delim *cl = &delims[i];
        if (!cl->canClose)
            continue;
        while (cl->rem > 0) {
            Delim *op = NULL;
            long m, innerA, innerB, a;
            unsigned char bit;
            for (k = i - 1; k >= 0; k--) {
                if (delims[k].ch == cl->ch && delims[k].canOpen && delims[k].rem > 0) {
                    op = &delims[k];
                    break;
                }
            }
            if (!op)
                break;
            m = (op->rem >= 2 && cl->rem >= 2 && !(g.script && cl->ch == '_')) ? 2 : 1;
            if (cl->ch == '~' && m != 2)
                break;                      /* strikethrough needs ~~ */
            innerA = op->pos + op->rem;                 /* just after the opener */
            innerB = cl->pos + (cl->len - cl->rem);     /* start of the closer   */
            /* _underline_ (marked ST_ITPAD for now: ParseInline); __bold__
               as in Markdown, but in a script, where it's underlined too */
            bit = cl->ch == '~' ? ST_STRIKE : (cl->ch == '_' && m == 1) ? ST_ITPAD :
                  (m == 2) ? ST_BOLD : ST_ITALIC;
            for (a = innerA; a < innerB; a++)
                st[a] |= bit;
            if (bit == ST_ITALIC && innerA < innerB) {
                if (innerA < itLo)
                    itLo = innerA;
                if (innerB > itHi)
                    itHi = innerB;
            }
            for (a = innerA - m; a < innerA; a++)
                st[a] |= markBits;
            for (a = innerB; a < innerB + m; a++)
                st[a] |= markBits;
            op->rem -= m;
            cl->rem -= m;
        }
    }
}

/* The kind of the paragraph that ends just before s (at the CR at s - 1),
   and its start; -1 if there is none. Only short paragraphs are looked at
   closely: a long one is taken for prose. */
static int PrevKind(long s, long *ps)
{
    long p = s - 1, lim = s - 1 - 160;
    short pre;
    if (s <= 0)
        return -1;
    if (s >= 4 && BufAt(s - 2) == '>' && BufAt(s - 3) == '-' && BufAt(s - 4) == '-')
        lim = s - 1 - 4000;             /* a card's note may be long */
    while (p > 0 && p > lim && BufAt(p - 1) != CR)
        p--;
    if (p > 0 && BufAt(p - 1) != CR)
        return PK_BODY;
    *ps = p;
    return ParaKind(p, s - 1, &pre);
}

/* A chapter's first paragraph: right after its heading, or after one
   blank line after it, or after the chapter card's note (cards.c). */
static Boolean OpensChapter(long s)
{
    long ps;
    int k = PrevKind(s, &ps);
    if (k == PK_EMPTY)
        k = PrevKind(ps, &ps);
    if (k == PK_CARD) {
        k = PrevKind(ps, &ps);
        if (k == PK_EMPTY)
            k = PrevKind(ps, &ps);
    }
    return k == PK_H1;
}

static Boolean IsQuote(unsigned char c)
{
    return c == '"' || c == '\'' || c == 0xD2 || c == 0xD4;    /* " ' “ ‘ */
}

/* The drop cap: the first letter of a chapter's opening paragraph, with
   an opening quotation mark before it. Hidden in the text, so the lines
   beside it make room for it (layout.c) and it is drawn there (view.c). */
static void FindCap(ParaInfo *pi)
{
    long n = pi->end - pi->start, i = 0, j;
    pi->capN = 0;
    if (!g.dropCaps || (pi->kind != PK_BODY && pi->kind != PK_FLUSH) ||
        InPages(pi->start) || !OpensChapter(pi->start))
        return;
    if (pi->kind == PK_FLUSH)
        i = pi->prefix;                 /* past its "^ " */
    while (i < n && (pi->st[i] & ST_MARK))
        i++;
    if (i >= n)
        return;
    j = i;
    if (IsQuote(pi->ch[i])) {
        j = i + 1;
        while (j < n && (pi->st[j] & ST_MARK))
            j++;
        if (j >= n)
            return;
    }
    if (!IsAlnum(pi->ch[j]) || (pi->nNotes > 0 && j >= pi->noteA[0] - 2))
        return;                         /* (a [[placeholder]] first: none) */
    pi->capAt[pi->capN++] = i;
    if (j != i)
        pi->capAt[pi->capN++] = j;
    pi->st[i] |= ST_HIDE;
    pi->st[j] |= ST_HIDE;
    pi->plain = false;
}

/* Footnotes shut: only the "^" shows, as the note's number, unless Show
   Markdown is on or the caret is in the note (g.fnOpen). Print and export
   turn Show Markdown off, and take the notes' words from footA/footB. */
static void FootStyle(ParaInfo *pi)
{
    short k, j, n;
    long i;
    for (k = 0; k < pi->nFoot; k++) {
        long a = pi->footA[k], b = pi->footB[k];
        pi->footNum[k] = FootNumber(pi->start + a);
        if (g.showMarks || gFootExport || pi->start + a == g.fnOpen)
            continue;
        pi->st[a] = ST_FNCALL;
        for (i = a + 1; i <= b; i++)
            pi->st[i] = ST_HIDE | ST_MARK;
        pi->plain = false;
        /* a [[placeholder]] in the shut note: folded away with it */
        for (j = n = 0; j < pi->nNotes; j++)
            if (pi->noteA[j] <= a || pi->noteA[j] > b) {
                pi->noteA[n] = pi->noteA[j];
                pi->noteB[n] = pi->noteB[j];
                pi->noteCut[n] = pi->noteCut[j];
                n++;
            }
        pi->nNotes = n;
    }
}

/* A card's note: "<!--" and "-->" (and a space inside each) are markup. */
static void MarkCardNote(ParaInfo *pi, Boolean hide)
{
    long n = pi->end - pi->start, i, t = n;
    unsigned char m = hide ? ST_MARK | ST_HIDE : ST_MARK;
    while (t > 0 && pi->ch[t - 1] == ' ')
        t--;
    t -= 3;                                 /* "-->" */
    if (t > pi->prefix && pi->ch[t - 1] == ' ')
        t--;
    for (i = 0; i < pi->prefix && i < n; i++)
        pi->st[i] = m;
    for (i = t; i < n; i++)
        pi->st[i] = m;
    pi->plain = false;
}

/* The cache is keyed by g.editCount, which each book counts on its own:
   forget it when another book is swapped in. */
static void BlockFlush(void);

void ParaCacheFlush(void)
{
    cache.version = -1;
    BlockFlush();
}

/* A script's line: its marks hidden like a heading's (the "@" of a
   speaker, the " ^" of a dual dialogue, the "<" of centred text), a scene
   heading in bold, sections bold, synopses and lyrics in italics */
static void ScriptStyle(ParaInfo *pi, Boolean hide)
{
    long n = pi->end - pi->start, i, t = n;
    unsigned char add = 0;
    if (hide) {
        for (i = 0; i < pi->prefix && i < n; i++)
            pi->st[i] |= ST_MARK | ST_HIDE;
        while (t > 0 && pi->ch[t - 1] == ' ')
            t--;
        if (pi->kind == PK_CHAR || pi->kind == PK_CENTER) {
            long v = ScNotesOff(pi->start, pi->start + t) - pi->start;
            if (v < t)
                n = t = v;              /* (a [[note]] after the mark: shown) */
        }
        if (t > pi->prefix && ((pi->kind == PK_CHAR && pi->ch[t - 1] == '^') ||
                               (pi->kind == PK_CENTER && pi->ch[t - 1] == '<'))) {
            for (t--; t > pi->prefix && pi->ch[t - 1] == ' '; t--)
                ;
            for (i = t; i < n; i++)
                pi->st[i] |= ST_MARK | ST_HIDE;
        }
        n = pi->end - pi->start;
    } else
        for (i = 0; i < pi->prefix && i < n; i++)
            pi->st[i] |= ST_MARK;
    switch (pi->kind) {
    case PK_SCENE:
    case PK_SECTION:  add = ST_BOLD;    break;
    case PK_SYNOPSIS:
    case PK_LYRIC:    add = ST_ITALIC;  break;
    }
    if (add)
        for (i = pi->prefix; i < n; i++)
            if (!(pi->st[i] & ST_MARK))
                pi->st[i] |= add;
    pi->plain = false;
}

/* In a script, *italics*, **bold** and _underlining_ may run from line
   to line within a block (the lines with no blank line between), as in
   Fountain's own sample, where a whole song is in italics; never past a
   blank line. So may a [[note]] (Fountain's rule too). Escapes are still
   found line by line. The
   block's styles are worked out once for each edit and kept here; a line
   then takes its share. Marks are kept unhidden here, hidden per line. */
#define kBlkNotes 64
static struct {
    long start, end, version, cap;
    unsigned char *ch, *st;
    Boolean marks;                      /* any *, _ in it */
    short nn;
    long na[kBlkNotes], nb[kBlkNotes];  /* notes, as buffer positions */
} blk = { -1, -1, -1, 0, NULL, NULL, false, 0 };

static void BlockFlush(void)
{
    blk.start = -1;
}

static Boolean BlockStyle(ParaInfo *pi, long s, long e, Boolean hide)
{
    long bs, be, n = e - s, len, ls, le, i;
    short k;

    if (n <= 0)
        return false;
    bs = ScriptBlockStart(s);
    be = ScriptBlockEnd(e);
    if (bs == s && be == e)
        return false;                   /* a line on its own */
    len = be - bs;
    if (blk.start != bs || blk.end != be || blk.version != g.editCount) {
        static ParaInfo lp;             /* (big for the stack) */
        int f;
        if (blk.cap < len + 1) {
            unsigned char *a = (unsigned char *)malloc(len + 256);
            unsigned char *b = (unsigned char *)malloc(len + 256);
            if (!a || !b) {
                if (a) free(a);
                if (b) free(b);
                blk.start = -1;
                return false;           /* no memory: line by line */
            }
            if (blk.ch) free(blk.ch);
            if (blk.st) free(blk.st);
            blk.ch = a;
            blk.st = b;
            blk.cap = len + 256;
        }
        blk.start = bs;
        blk.end = be;
        blk.version = g.editCount;
        blk.nn = 0;
        blk.marks = false;
        BufCopy(bs, len, blk.ch);
        memset(blk.st, 0, len + 1);
        for (ls = bs; ls <= be; ls = le + 1) {
            le = ParaEnd(ls);
            if (le > be)
                le = be;
            lp.ch = blk.ch + (ls - bs);
            lp.st = blk.st + (ls - bs);
            lp.start = ls;
            lp.end = le;
            lp.kind = ParaKind(ls, le, &lp.prefix);
            lp.nNotes = 0;
            f = lp.prefix < le - ls ? ScanMarkup(lp.ch, lp.prefix, le - ls) : 0;
            if (f & 6)
                blk.marks = true;
            if (f & 1)
                ParseMarks(&lp, 1, ST_MARK);
        }
        if (blk.marks && ((f = ScanMarkup(blk.ch, 0, len)) & 6)) {
            lp.ch = blk.ch;
            lp.st = blk.st;
            lp.start = bs;
            lp.end = be;
            lp.kind = PK_ACTION;
            lp.prefix = 0;
            lp.nNotes = 0;
            ParseMarks(&lp, f & 6, ST_MARK);
            for (k = 0; k < lp.nNotes && blk.nn < kBlkNotes; k++, blk.nn++) {
                blk.na[blk.nn] = bs + lp.noteA[k];
                blk.nb[blk.nn] = bs + lp.noteB[k];
            }
        }
        for (i = 0; i < len; i++)       /* as ParseInline leaves it */
            if (blk.st[i] & (ST_PROT | ST_ITPAD))
                blk.st[i] = (blk.st[i] & ~(ST_PROT | ST_ITPAD)) |
                            ((blk.st[i] & ST_ITPAD) ? ST_UNDER : 0);
    }
    if (!blk.marks)
        return false;                   /* nothing to carry over */
    memcpy(pi->st, blk.st + (s - bs), n);
    if (hide)
        for (i = 0; i < n; i++)
            if (pi->st[i] & ST_MARK)
                pi->st[i] |= ST_HIDE;
    pi->nNotes = 0;
    for (k = 0; k < blk.nn && pi->nNotes < kMaxNotes; k++) {
        long a = blk.na[k], b = blk.nb[k];
        unsigned char cut = 0;
        if (a - 2 >= e || b + 2 <= s)
            continue;                   /* (brackets and all) not on this line */
        if (a - 2 < s) {
            cut |= 1;                   /* begun on a line before */
            if (a < s)
                a = s;
        }
        if (b + 2 > e) {
            cut |= 2;                   /* ends on a line after */
            if (b > e)
                b = e;
        }
        pi->noteA[pi->nNotes] = a - s;
        pi->noteB[pi->nNotes] = b - s;
        pi->noteCut[pi->nNotes] = cut;
        pi->nNotes++;
    }
    itLo = 0;
    itHi = n;
    return true;
}

/* Just past the "]]" of paragraph s's note k (of pi, from GetPara):
   lines on, if it runs onto them */
long NoteEnd(ParaInfo *pi, short k)
{
    long p = pi->start + pi->noteB[k], len = BufLen();
    if (!(pi->noteCut[k] & 2))
        return p + 2;
    while (p + 1 < len && !(BufAt(p) == ']' && BufAt(p + 1) == ']'))
        p++;
    return p + 1 < len ? p + 2 : len;
}

/* Where note k of pi starts, its "[[", lines back if it began there */
long NoteStart(ParaInfo *pi, short k)
{
    long p = pi->start + pi->noteA[k];
    if (!(pi->noteCut[k] & 1))
        return p - 2;
    while (p > 1 && !(BufAt(p - 2) == '[' && BufAt(p - 1) == '['))
        p--;
    return p > 1 ? p - 2 : 0;
}

ParaInfo *GetPara(long s, long e)
{
    long n = e - s, i;
    int flags;
    Boolean hide = (!g.showMarks || g.readOnly) && s != g.revealStart;   /* Nova Help: always */

    if (cache.ch && cache.start == s && cache.end == e && cache.version == g.editCount &&
        cache.hidden == hide)
        return &cache;

    if (cache.cap < n + 1) {
        long cap = n + 256;
        unsigned char *a = (unsigned char *)malloc(cap);
        unsigned char *b = (unsigned char *)malloc(cap);
        if (!a || !b) {
            if (a) free(a);
            if (b) free(b);
            /* fall back to an unstyled view of as much as fits */
            n = cache.cap > 0 ? cache.cap - 1 : 0;
            e = s + n;
        } else {
            if (cache.ch) free(cache.ch);
            if (cache.st) free(cache.st);
            cache.ch = a;
            cache.st = b;
            cache.cap = cap;
        }
    }
    if (!cache.ch) {
        cache.ch = (unsigned char *)malloc(256);
        cache.st = (unsigned char *)malloc(256);
        cache.cap = 256;
        if (n > 255) {
            n = 255;
            e = s + n;
        }
    }

    cache.start = s;
    cache.end = e;
    cache.version = g.editCount;
    BufCopy(s, n, cache.ch);
    memset(cache.st, 0, n + 1);
    cache.kind = ParaKind(s, e, &cache.prefix);
    cache.nNotes = 0;
    cache.nFoot = 0;
    /* With markup hidden, every paragraph but the one being edited shows
       only its text: inline markers, and heading and quote prefixes. */
    if (g.script && BlockStyle(&cache, s, e, hide))
        flags = 2;                      /* (its marks may be lines away) */
    else {
        flags = cache.prefix < n ? ScanMarkup(cache.ch, cache.prefix, n) : 0;
        ParseInline(&cache, flags, hide ? ST_MARK | ST_HIDE : ST_MARK);
    }

    /* QuickDraw slants italics to the right, into the following space:
       give the last letter of each italic run a little extra room */
    if (flags & 2) {
        long lo = itLo > cache.prefix ? itLo : cache.prefix;
        long hi = itHi < n ? itHi : n;
        for (i = lo; i < hi; i++) {
            long j;
            if (!(cache.st[i] & ST_ITALIC) || (cache.st[i] & ST_MARK) || cache.ch[i] == ' ')
                continue;
            j = i + 1;
            while (j < n && (cache.st[j] & ST_MARK) && hide)
                j++;                            /* hidden markers don't count */
            if (j < n && (cache.st[j] & ST_ITALIC) && !(cache.st[j] & ST_MARK))
                continue;
            if (j < n || i + 1 < n)
                cache.st[i] |= ST_ITPAD;
        }
    }

    cache.hidden = hide;
    cache.plain = flags == 0;
    if (((hide && (cache.kind == PK_H1 || cache.kind == PK_H2 || cache.kind == PK_H3 ||
                   cache.kind == PK_QUOTE || cache.kind == PK_POEM ||
                   cache.kind == PK_FLUSH)) || cache.kind == PK_BOOK) &&
        cache.prefix > 0 && n > 0) {
        for (i = 0; i < cache.prefix && i < n; i++)
            cache.st[i] |= ST_HIDE;
        cache.plain = false;
    }
    if (cache.nFoot > 0)
        FootStyle(&cache);
    if (cache.kind == PK_CARD)
        MarkCardNote(&cache, hide);
    if (g.script && n > 0) {
        ScriptStyle(&cache, hide);
        BoneStyle(&cache);
    }
    FindCap(&cache);
    return &cache;
}

/* GetPara, with the [[notes]] in its shut footnotes too, which it leaves
   out as they don't show: for finding them. Good until the next GetPara. */
ParaInfo *GetParaNotes(long s, long e)
{
    ParaInfo *pi = GetPara(s, e);
    Boolean was = gFootExport;
    if (pi->nFoot == 0 || was)
        return pi;
    gFootExport = true;
    ParaCacheFlush();
    pi = GetPara(s, e);
    gFootExport = was;
    ParaCacheFlush();                   /* (what pi holds stays) */
    return pi;
}

void SetRunStyle(int sc, unsigned char st)
{
    short size = g.fontSize, font = g.fontNum;
    Style face = 0;

    switch (sc) {
    case SC_H1: size = g.fontSize * 2;  break;
    case SC_H2: size = g.fontSize + 6;  break;
    case SC_H3: size = g.fontSize + 2;  break;
    case SC_SCRIPT: font = g.courier;   break;
    }
    if (sc != SC_BODY && sc != SC_SCRIPT)
        face |= bold;
    if (!(st & ST_MARK)) {
        if ((st & ST_CODE) && sc == SC_BODY) {
            font = g.codeFont;
            face = 0;
        } else {
            if (st & ST_BOLD)
                face |= bold;
            if (st & ST_ITALIC)
                face |= italic;
        }
    }
    TextFont(font);
    TextSize(size);
    TextFace(face);
}

/* ---- the shared pages round a book being printed or exported (pages.h) */

PageMap gPages;

int InPages(long s)
{
    return gPages.on && (s < gPages.front || s >= gPages.back);
}

int PageStarts(long s)
{
    short i;
    if (gPages.on)
        for (i = 0; i < gPages.n; i++)
            if (gPages.p[i].at == s)
                return i;
    return -1;
}

int PageCentred(long s)
{
    short i;
    if (!InPages(s))
        return 0;
    for (i = gPages.n - 1; i >= 0; i--)
        if (gPages.p[i].at <= s)
            return gPages.p[i].centre;
    return 0;
}

#include "unnumb.h"

/* "# Prologue" and "# Epilogue" are not numbered, as in NEO; nor (Nova's own,
   2026-12-21) are a Preface, a Foreword and an Introduction */
Boolean TitleIsUnnumbered(ParaInfo *pi)
{
    long n = (pi->end - pi->start) - pi->prefix;
    const unsigned char *t = pi->ch + pi->prefix;
    if (InPages(pi->start))
        return true;                    /* a shared page is no chapter */
    return UnnumberedName(t, n);
}
