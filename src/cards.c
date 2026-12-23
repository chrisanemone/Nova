/*
 * cards.c - Book > Outline: the book as index cards, as in NEO.
 *
 * The cards read like a page: left to right, then down to the next row.
 * Each chapter starts with a card showing its number, and its sections
 * (the text after each *** break) follow it on the same grey mat, which
 * is rounded where the chapter starts and ends and cut square where it
 * carries on to the next row. A card shows its note; with none, the
 * first line of its writing in quotes; with no writing, a prompt.
 *
 * A note lives in the text, under the heading or the *** that starts its
 * card, as a paragraph of its own: "<!-- What happens here -->". So it
 * moves with the writing, survives any other editor, and other Markdown
 * apps hide it. On the page it shows grey (view.c); it is never printed,
 * exported or counted.
 *
 * Click a card to select it, click it again (or Return) to write on it.
 * Return or Esc: done. Tab: on to the next card. Option-Return: a new card
 * after this one. Double-click: back to the page, at that card. Drag a
 * card to move it, writing and all: a chapter among the chapters, a
 * section anywhere after the first chapter card. Every change is one
 * edit of the text, so Undo puts it back.
 *
 * The board belongs to the book in g (g.board); the page's own drawing is
 * switched off while it shows (view.c: ClipText).
 *
 * A script (g.script) has the same board in Fountain's terms: its acts
 * ("#" sections) are the chapter cards, its scenes the section cards, and
 * a card's note is the scene's synopsis, a "= ..." line under its heading.
 * What comes before the first act or scene (the title page, FADE IN) is
 * the first card, "Opening", which takes no note. A blank line is kept
 * between the moved parts, as a script keeps them in its text. An act
 * can't be made a scene or a scene an act here, and there are no loose
 * cards.
 */
#include "nova.h"

enum { CK_CHAP, CK_SECT, CK_NEW, CK_NEWCHAP };

/* Three sizes of card (Size > Larger and Smaller while the outline shows):
   the middle one fits 3 beside the sidebar on a 9" screen. */
typedef struct {
    short minW, maxW, cardH, headH, footH;
    short body;         /* the note's size (Geneva) */
    short num, title;   /* a chapter's number (book font), its title (Geneva) */
} Zoom;
static const Zoom kZoom[3] = {
    {  72, 104,  60, 19, 12,  9, 14,  9 },
    { 104, 150,  86, 22, 13,  9, 18,  9 },
    { 150, 216, 124, 27, 15, 12, 24, 12 },
};
#define Z       (&kZoom[g.board ? B->zoom : 1])
#define kMinW   (Z->minW)
#define kMaxW   (Z->maxW)
#define kCardH  (Z->cardH)
#define kGapX   14      /* between cards: two mats' edges and a little */
#define kGapY   18
#define kPad    12      /* round the board */
#define kMat    5       /* the mat shows this much round each card */
#define kHeadH  (Z->headH)
#define kFootH  (Z->footH)
#define kNoteMax 2000   /* characters on a card */
#define kLooseHead 26   /* above the loose cards: their heading */
#define kLineH  20      /* the list: a line for each card */
#define kListSize 12
#define kWordsW 74      /* room for its words, at the right */

typedef struct {
    unsigned char kind;
    long    a, b;           /* its text [a, b): the heading or ***, up to the next */
    long    anchorEnd;      /* end of the heading or *** paragraph */
    long    noteP, noteE;   /* its note paragraph, or -1 */
    long    first;          /* its first paragraph of writing, or -1 */
    long    words;          /* -1: not counted yet */
    short   num;            /* chapter: its number, 0 unnumbered; section: letter */
    long    chap;           /* which chapter (0 on), for the mats */
    Boolean story;          /* the book has no chapters: "The story" */
} Card;

/* a loose card (loose.c): its text [a, b) in g.loose */
typedef struct {
    long    a, b;
    long    noteP, noteE;   /* its note paragraph, or -1 */
    long    first;          /* its first paragraph of writing, or -1 */
    long    words;
    Boolean fresh;          /* being written, not in the text yet */
} Loose;

typedef struct {
    Card   *c;
    long    n, cap;
    Loose  *lc;             /* the loose cards, in their own row */
    long    nl, lcap;
    long    lver;           /* g.editCount when they were read */
    long    version;        /* g.editCount when built; -1 stale */
    Rect    area;           /* g.textRect it was laid out for */
    short   cols, cw, x0;
    long    height;         /* of the whole board */
    long    scroll;         /* pixels scrolled down */
    long    sel;            /* the selected card, or -1 */
    TEHandle te;            /* writing on card `editing` */
    long    editing;
    long    counted;        /* cards before this have their words */
    long    builtLen;       /* Hi() when built */
    short   zoom;           /* 0 small, 1, 2 large: kZoom */
    Boolean list;           /* shown as a list of lines, not cards */
    long    pendOpen;       /* clicked again: opens once no double-click comes */
    unsigned long pendWhen;
} Board;

#define B ((Board *)g.board)

/* The text the board shows: the whole book, or in an omnibus the book the
   caret is in, [Lo(), Hi()) (its title not included, nor the CR before
   the next book's). Worked out again after each edit. */
static short rBook = -1, rWas = -2;
static long rEdit = -1, rLo, rHi;
static void *rBoard;

static void Range(void)
{
    if (rEdit == g.editCount && rBoard == g.board && rWas == rBook)
        return;
    rEdit = g.editCount;
    rBoard = g.board;
    rWas = rBook;
    if (g.omni && rBook >= 0)
        OmniRange(rBook, &rLo, &rHi);
    else {
        rLo = 0;
        rHi = BufLen();
    }
}
static long Lo(void) { Range(); return rLo; }
static long Hi(void) { Range(); return rHi; }

/* In an omnibus: the book the caret is in, from the layout's titles */
static short CaretBook(void)
{
    long li, k;
    short b = 0;
    if (!g.omni || g.nBooks <= 0)
        return -1;
    li = LineOfPos(g.selStart);
    for (k = 0; k < g.nBooks; k++)
        if (g.bookLines[k] <= li)
            b = (short)k;
    return b;
}

static Boolean NewBoard(void)
{
    if (g.board)
        return true;
    g.board = calloc(1, sizeof(Board));
    if (!g.board)
        return false;
    B->version = -1;
    B->lver = -1;
    B->zoom = 1;
    B->sel = -1;
    B->editing = -1;
    B->pendOpen = -1;
    return true;
}

static Card *AddCard(void)
{
    if (B->n == B->cap) {
        long cap = B->cap ? B->cap * 2 : 64;
        Card *nc = (Card *)realloc(B->c, cap * sizeof(Card));
        if (!nc)
            return NULL;
        B->c = nc;
        B->cap = cap;
    }
    memset(&B->c[B->n], 0, sizeof(Card));
    B->c[B->n].noteP = B->c[B->n].noteE = B->c[B->n].first = -1;
    B->c[B->n].words = -1;
    return &B->c[B->n++];
}

/* ---------------------------------------------------------------- reading the book */

/* The cards, from the text. Words are counted later, in idle time. */
static long ChapterEnd(long i);

static void Build(void)
{
    long len = Hi(), s = Lo(), e, nch = -1, num = 0;
    short pre, letter = 0, scene = 0;
    int k;
    Card *cur = NULL;
    Boolean expectNote = false, any = false;

    /* the last cards, to keep the words of those an edit didn't touch */
    long oldN = B->n, oldLen = B->builtLen, i, j, delta;
    Card *old = oldN > 0 ? (Card *)malloc(oldN * sizeof(Card)) : NULL;
    if (old)
        memcpy(old, B->c, oldN * sizeof(Card));
    else
        oldN = 0;

    B->n = 0;
    B->counted = 0;
    B->version = g.editCount;
    B->builtLen = len;

    /* a book without chapters is one story, its sections after it (a
       script without acts: its opening, then its scenes) */
    for (s = Lo(); s <= len && !any; s = e + 1) {
        e = ParaEnd(s);
        any = s < len && BufAt(s) == '#' &&
              ParaKind(s, e, &pre) == (g.script ? PK_SECTION : PK_H1);
    }
    s = Lo();
    if (!any || g.script) {             /* (a script's opening is always shown,
                                           and scenes before its first act) */
        cur = AddCard();
        if (!cur) {
            if (old)
                free(old);
            return;
        }
        cur->kind = CK_CHAP;
        cur->story = true;
        cur->a = Lo();
        nch = 0;
        expectNote = true;
    }
    while (s <= len) {
        e = ParaEnd(s);
        k = ParaKind(s, e, &pre);
        if (g.script)                   /* act, scene, synopsis */
            k = k == PK_SECTION ? PK_H1 : k == PK_SCENE ? PK_BREAK :
                k == PK_SYNOPSIS ? PK_CARD : k == PK_BREAK ? PK_ACTION : k;
        if (k == PK_H1 || (k == PK_BREAK && nch >= 0)) {
            if (cur)
                cur->b = s;
            cur = AddCard();
            if (!cur) {
                if (old)
                    free(old);      /* (out of memory) */
                return;
            }
            cur->a = s;
            cur->anchorEnd = e;
            if (k == PK_H1) {
                ParaInfo *pi = GetPara(s, e);
                cur->kind = CK_CHAP;
                cur->num = g.script || TitleIsUnnumbered(pi) ? 0 : (short)++num;
                nch++;
                letter = 0;
            } else {
                cur->kind = CK_SECT;
                cur->num = g.script ? (short)++scene : letter++;
            }
            cur->chap = nch;
            expectNote = true;
        } else if (k == PK_EMPTY) {
            ;
        } else if (k == PK_CARD && expectNote && cur && !(g.script && cur->story)) {
            cur->noteP = s;
            cur->noteE = e;
            expectNote = false;
        } else {
            expectNote = false;
            if (cur && cur->first < 0 && k != PK_BREAK && k != PK_CARD)
                cur->first = s;
        }
        s = e + 1;
    }
    if (cur)
        cur->b = len;

    /* before the edit the cards are where they were; after it, moved by
       as much as the text grew */
    delta = len - oldLen;
    for (i = 0; i < B->n && i < oldN; i++) {
        if (B->c[i].a != old[i].a || B->c[i].b != old[i].b || B->c[i].kind != old[i].kind)
            break;
        B->c[i].words = old[i].words;
    }
    for (i = B->n - 1, j = oldN - 1; i >= 0 && j >= 0; i--, j--) {
        if (B->c[i].a != old[j].a + delta || B->c[i].b != old[j].b + delta ||
            B->c[i].kind != old[j].kind)
            break;
        B->c[i].words = old[j].words;
    }
    if (old)
        free(old);
    if (g.script)
        for (i = 0; i < B->n; i++)
            if (B->c[i].kind == CK_CHAP && !B->c[i].story)
                B->c[i].words = -1;
}

/* The note's text (between "<!-- " and " -->"): where it starts, *from,
   and its whole length (a card holds kNoteMax of it). */
static long NoteSpan(Card *c, long *from)
{
    long s, e;
    if (c->noteP < 0)
        return 0;
    s = c->noteP + (g.script ? 1 : 4);  /* "= ..." or "<!-- ... -->" */
    e = c->noteE;
    while (e > s && BufAt(e - 1) == ' ')
        e--;
    if (!g.script)
        e -= 3;
    while (s < e && BufAt(s) == ' ')
        s++;
    while (e > s && BufAt(e - 1) == ' ')
        e--;
    *from = s;
    return e > s ? e - s : 0;
}

/* The note's text into t, at most max characters; its length there. */
static long NoteText(Card *c, unsigned char *t, long max)
{
    long s = 0, n = NoteSpan(c, &s);
    if (n > max)
        n = max;
    if (n > 0)
        BufCopy(s, n, t);
    return n;
}

/* A section's letter: A, B... Z, AA, AB... */
static void SectLetter(short num, Str255 s)
{
    s[0] = 0;
    if (num >= 26)
        s[++s[0]] = (unsigned char)('A' + (num / 26 - 1) % 26);
    s[++s[0]] = (unsigned char)('A' + num % 26);
}

/* Paragraph [s, e) as it reads into t (markup left out), at most max
   characters; its length. A heading without its "# ". */
static long Readable(long s, long e, unsigned char *t, long max)
{
    ParaInfo *pi = GetPara(s, e);
    long n = pi->end - pi->start, i, k = 0;
    Boolean skip = pi->kind == PK_H1 || pi->kind == PK_H2 || pi->kind == PK_H3 ||
                   pi->kind == PK_QUOTE || pi->kind == PK_POEM || pi->kind == PK_FLUSH ||
                   (g.script && pi->kind == PK_SECTION);
    for (i = skip ? pi->prefix : 0; i < n && k < max; i++) {
        if (pi->st[i] & ST_MARK)
            continue;
        if (pi->ch[i] == ' ' && (k == 0 || t[k - 1] == ' '))
            continue;
        t[k++] = pi->ch[i];
    }
    while (k > 0 && t[k - 1] == ' ')
        k--;
    return k;
}

/* The words of each card, a few at a time. True if any were counted. */
static Boolean CountSome(unsigned long until)
{
    Boolean any = false;
    while (B->counted < B->n && TickCount() < until) {
        Card *c = &B->c[B->counted];
        if ((c->kind == CK_CHAP || c->kind == CK_SECT) && c->words < 0) {
            long from = c->story ? c->a : (c->anchorEnd < Hi() ? c->anchorEnd + 1 : c->anchorEnd);
            /* a script's act: all its scenes' words (its own text is
               only its synopsis) */
            long to = g.script && c->kind == CK_CHAP && !c->story ? ChapterEnd(B->counted)
                                                                   : c->b;
            c->words = from < to ? CountRange(from, to) : 0;
        }
        B->counted++;
        any = true;
    }
    return any;
}

/* ---------------------------------------------------------------- the loose cards */

/* No loose cards: in an omnibus, or a script */
static Boolean NoLoose(void)
{
    return g.omni || g.script;
}

static Loose *AddLoose(void)
{
    if (B->nl == B->lcap) {
        long cap = B->lcap ? B->lcap * 2 : 16;
        Loose *nc = (Loose *)realloc(B->lc, cap * sizeof(Loose));
        if (!nc)
            return NULL;
        B->lc = nc;
        B->lcap = cap;
    }
    memset(&B->lc[B->nl], 0, sizeof(Loose));
    B->lc[B->nl].noteP = B->lc[B->nl].noteE = B->lc[B->nl].first = -1;
    return &B->lc[B->nl++];
}

static Boolean IsWordByte(unsigned char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') || ch >= 0x80 || ch == '\'';
}

/* The loose cards, from g.loose: each starts at a *** line. */
static void ParseLoose(void)
{
    long len, s, e, i;
    Loose *cur = NULL;
    Boolean expectNote = false;

    B->nl = 0;
    B->lver = g.editCount;
    if (NoLoose())
        return;
    if (!LooseLoad())
        return;
    len = g.looseLen;
    for (s = 0; s <= len && len > 0; s = e + 1) {
        e = s;
        while (e < len && g.loose[e] != CR)
            e++;
        if (e - s == 3 && memcmp(g.loose + s, "***", 3) == 0) {
            if (cur)
                cur->b = s;
            cur = AddLoose();
            if (!cur)
                return;
            cur->a = s;
            cur->b = len;
            expectNote = true;
        } else if (cur && e > s) {
            if (expectNote && e - s >= 7 && memcmp(g.loose + s, "<!--", 4) == 0 &&
                memcmp(g.loose + e - 3, "-->", 3) == 0) {
                cur->noteP = s;
                cur->noteE = e;
            } else {
                if (cur->first < 0)
                    cur->first = s;
                for (i = s; i < e; i++)
                    if (IsWordByte(g.loose[i]) && (i == s || !IsWordByte(g.loose[i - 1])))
                        cur->words++;
            }
            expectNote = false;
        }
    }
}

/* A loose card's note: where it starts, *from, and its whole length. */
static long LooseSpan(Loose *c, long *from)
{
    long s, e;
    if (c->noteP < 0)
        return 0;
    s = c->noteP + 4;
    e = c->noteE - 3;
    while (s < e && g.loose[s] == ' ')
        s++;
    while (e > s && g.loose[e - 1] == ' ')
        e--;
    *from = s;
    return e > s ? e - s : 0;
}

/* A loose card's note into t, at most max characters; its length there. */
static long LooseNote(Loose *c, unsigned char *t, long max)
{
    long s = 0, n = LooseSpan(c, &s);
    if (n > max)
        n = max;
    if (n > 0)
        memcpy(t, g.loose + s, n);
    return n;
}

/* ---------------------------------------------------------------- layout */

/* Slots: the book's cards, the "+ Chapter" tile, then on a row of their
   own (below a heading) the loose cards and a "+ Card" tile. */
static long LB(void)        /* the first loose card's slot */
{
    long k = B->n + 1, c = B->cols > 0 ? B->cols : 1;
    return (k + c - 1) / c * c;
}

static long Slots(void)
{
    if (NoLoose())
        return LB();            /* (no loose cards: they're each book's) */
    return LB() + B->nl + 1;
}

/* (The list doesn't show the loose cards: it has no slots for them.) */
static Boolean IsLoose(long i)
{
    return !B->list && i >= LB() && i < LB() + B->nl;
}

static long BoardHeight(void)
{
    if (B->list)
        return 2 * kPad + (B->n + 2) * kLineH;
    long rows = (Slots() + B->cols - 1) / B->cols;
    return 2 * kPad + rows * (kCardH + kGapY) - kGapY + (NoLoose() ? 0 : kLooseHead);
}

static void Arrange(void)
{
    short w = g.textRect.right - g.textRect.left;
    long rows;
    B->area = g.textRect;
    if (B->list) {
        B->cols = 1;
        B->cw = w - 2 * kPad;
        B->x0 = kPad;
        B->height = BoardHeight();
        return;
    }
    B->cols = (w - 2 * kPad + kGapX) / (kMinW + kGapX);
    if (B->cols < 1)
        B->cols = 1;
    B->cw = (w - 2 * kPad - (B->cols - 1) * kGapX) / B->cols;
    if (B->cw > kMaxW)
        B->cw = kMaxW;
    B->x0 = (w - (B->cols * B->cw + (B->cols - 1) * kGapX)) / 2;
    B->height = BoardHeight();
    (void)rows;
}

static long ViewH(void)
{
    return g.textRect.bottom - g.textRect.top;
}

static long MaxScroll(void)
{
    long m = B->height - ViewH();
    return m > 0 ? m : 0;
}

/* Slot i's rectangle in the window (scrolled). */
static short NoteX(long i);
static Boolean Fresh(long i);

static void SlotRect(long i, Rect *r)
{
    long col = i % B->cols, row = i / B->cols;
    long top = g.textRect.top + kPad + row * (kCardH + kGapY) - B->scroll;
    if (B->list) {              /* a line */
        top = g.textRect.top + kPad + i * kLineH - B->scroll;
        if (top < -20000) top = -20000;
        if (top > 20000) top = 20000;
        r->left = g.textRect.left + kPad;
        r->right = g.textRect.right - kPad;
        r->top = (short)top;
        r->bottom = r->top + kLineH;
        return;
    }
    if (i >= LB())
        top += kLooseHead;
    if (top < -20000) top = -20000;
    if (top > 20000) top = 20000;
    r->left = g.textRect.left + B->x0 + (short)col * (B->cw + kGapX);
    r->right = r->left + B->cw;
    r->top = (short)top;
    r->bottom = r->top + kCardH;
}

static void BodyRect(long i, Rect *r)
{
    SlotRect(i, r);
    if (B->list) {              /* the note's part of the line */
        r->left += NoteX(i);
        r->right -= kWordsW;
        r->top += 2;
        r->bottom -= 2;
        return;
    }
    r->top += IsLoose(i) ? 7 : kHeadH;
    r->bottom -= kFootH + 4;
    r->left += 6;
    r->right -= 5;
}

static long SlotAt(Point pt)
{
    long i, first, last;
    Rect r;
    if (!PtInRect(pt, &g.textRect))
        return -1;
    if (B->list) {
        i = (pt.v - g.textRect.top - kPad + B->scroll);
        if (i < 0)
            return -1;
        i /= kLineH;
        return i < B->n ? i : -1;
    }
    first = (B->scroll - kPad) / (kCardH + kGapY) * B->cols;
    if (first < 0)
        first = 0;
    last = first + (ViewH() / (kCardH + kGapY) + 3) * B->cols;
    for (i = first; i < Slots() && i <= last; i++) {
        if (i > B->n && i < LB())
            continue;           /* the rest of the row after + Chapter */
        SlotRect(i, &r);
        if (PtInRect(pt, &r))
            return i;
    }
    return -1;
}

/* ---------------------------------------------------------------- drawing */

static void Words(Str255 s, long n)
{
    Str255 num;
    long k = 0, i;
    if (n < 0) {
        s[0] = 0;
        return;
    }
    NumToString(n, num);
    s[0] = 0;
    for (i = 1; i <= num[0]; i++) {
        s[++k] = num[i];
        if ((num[0] - i) % 3 == 0 && i < num[0])
            s[++k] = ',';
    }
    s[0] = (unsigned char)k;
    PStrFromC(num, n == 1 ? " word" : " words");
    memcpy(s + 1 + s[0], num + 1, num[0]);
    s[0] += num[0];
}

/* Grey text where it reads: on a black-and-white screen dithered 9-point
   letters break up, so there it stays black. */
static void Grey(Boolean on)
{
    TextMode(on && ColourScreen() ? grayishTextOr : srcOr);
}

static void Geneva(short size, Style face)
{
    TextFont(kFontIDGeneva);
    TextSize(size);
    TextFace(face);
}

/* The mat behind a row's run of one chapter's cards, from slot i to j. */
static void DrawMat(long i, long j)
{
    Rect a, b, m;
    Boolean roundL, roundR;
    SlotRect(i, &a);
    SlotRect(j, &b);
    SetRect(&m, a.left - kMat, a.top - kMat, b.right + kMat, a.bottom + kMat);
    roundL = B->c[i].kind == CK_CHAP || B->c[i].kind == CK_NEWCHAP;
    roundR = j + 1 >= B->n || B->c[j + 1].kind == CK_CHAP || B->c[j + 1].kind == CK_NEWCHAP;
    FillRoundRect(&m, 14, 14, &qd.ltGray);
    if (!roundL) {
        Rect h = m;
        h.right = h.left + 10;
        FillRect(&h, &qd.ltGray);
    }
    if (!roundR) {
        Rect h = m;
        h.left = h.right - 10;
        FillRect(&h, &qd.ltGray);
    }
}

static void DrawCard(long i)
{
    Card *c = &B->c[i];
    Rect r, box;
    Str255 s, t;
    static unsigned char text[kNoteMax + 4];
    long n = 0;
    Boolean grey = false, quote = false;
    short x;

    SlotRect(i, &r);
    EraseRect(&r);
    FrameRect(&r);
    MoveTo(r.left + 2, r.bottom);           /* a shadow: an index card */
    LineTo(r.right, r.bottom);
    LineTo(r.right, r.top + 2);
    if (i == B->sel) {
        Rect h = r;
        InsetRect(&h, 1, 1);
        FrameRect(&h);
        InsetRect(&h, 1, 1);
        FrameRect(&h);
    }

    /* the head: a chapter's number and title, a section's letter */
    x = r.left + 6;
    if (c->kind == CK_CHAP || c->kind == CK_NEWCHAP) {
        TextFont(g.fontNum);
        TextFace(bold);
        if (c->story || c->num == 0 || c->kind == CK_NEWCHAP) {
            TextSize(Z->title + 3);
            if (c->story)
                PStrFromC(s, g.script ? "Opening" : "The story");
            else if (c->kind == CK_NEWCHAP)
                PStrFromC(s, g.script ? "New act" : "New chapter");
            else
                s[0] = (unsigned char)Readable(c->a, c->anchorEnd, s + 1, 60);
            TruncString(r.right - x - 6, s, smTruncEnd);
            MoveTo(x, r.top + kHeadH - 6);
            DrawString(s);
        } else {
            NumToString(c->num, s);
            TextSize(Z->num);
            MoveTo(x, r.top + kHeadH - 3);
            DrawString(s);
            x += StringWidth(s) + 5;
            t[0] = (unsigned char)Readable(c->a, c->anchorEnd, t + 1, 60);
            Geneva(Z->title, bold);
            TruncString(r.right - x - 6, t, smTruncEnd);
            MoveTo(x, r.top + kHeadH - 5);
            DrawString(t);
        }
    } else {
        TextFont(g.fontNum);
        TextSize(Z->title + 3);
        TextFace(bold);
        if (c->kind == CK_NEW)
            PStrFromC(s, g.script ? "New scene" : "New card");
        else if (g.script)
            NumToString(c->num, s);     /* the scene's number, as in the sidebar */
        else
            SectLetter(c->num, s);
        MoveTo(x, r.top + kHeadH - 6);
        DrawString(s);
        if (g.script && c->kind == CK_SECT) {   /* and its heading */
            x += StringWidth(s) + 5;
            t[0] = (unsigned char)Readable(c->a, c->anchorEnd, t + 1, 60);
            Geneva(Z->title, bold);
            TruncString(r.right - x - 6, t, smTruncEnd);
            MoveTo(x, r.top + kHeadH - 5);
            DrawString(t);
        }
    }

    /* the foot: its words */
    Geneva(9, 0);
    if (c->kind == CK_CHAP || c->kind == CK_SECT) {
        if (c->words == 0)
            PStrFromC(s, "not written yet");
        else
            Words(s, c->words);
        MoveTo(r.left + 6, r.bottom - 5);
        Grey(true);
        DrawString(s);
        Grey(false);
    }

    /* the body: the note, or the first line in quotes, or a prompt */
    if (i == B->editing && B->te) {
        TEUpdate(&r, B->te);
        TextFace(0);
        return;
    }
    n = NoteText(c, text, kNoteMax);
    if (n == 0 && c->first >= 0 && !(g.script && c->story)) {
        long k = Readable(c->first, ParaEnd(c->first), text + 1, 240);
        /* in quotes, unless it opens with one of its own */
        Boolean own = k > 0 && (text[1] == 0xD2 || text[1] == '"');
        if (own)
            memmove(text, text + 1, k);
        else
            text[0] = 0xD2;             /* “ */
        n = own ? k : k + 1;
        if (k == 240)
            text[n++] = 0xC9;           /* … */
        if (!own)
            text[n++] = 0xD3;           /* ” */
        quote = true;
    }
    if (n == 0) {
        PStrFromC(s, g.script ? (c->story ? "The title page and what comes before the first scene"
                                 : c->kind == CK_CHAP || c->kind == CK_NEWCHAP
                                 ? "What happens in this act\xC9" : "What happens in this scene\xC9")
                  : c->kind == CK_CHAP || c->kind == CK_NEWCHAP
                  ? "What happens in this chapter\xC9" : "What happens in this section\xC9");
        memcpy(text, s + 1, s[0]);
        n = s[0];
        grey = true;
    }
    BodyRect(i, &box);
    Geneva(Z->body, quote ? italic : 0);
    Grey(grey);
    TETextBox(text, n, &box, teFlushLeft);
    Grey(false);
    TextFace(0);
}

static void DrawLoose(long k)
{
    Loose *c = &B->lc[k];
    long i = LB() + k, n;
    Rect r, box;
    Str255 s;
    static unsigned char text[kNoteMax + 4];
    Boolean grey = false, quote = false;

    SlotRect(i, &r);
    EraseRect(&r);
    FrameRect(&r);
    MoveTo(r.left + 2, r.bottom);
    LineTo(r.right, r.bottom);
    LineTo(r.right, r.top + 2);
    if (i == B->sel) {
        Rect h = r;
        InsetRect(&h, 1, 1);
        FrameRect(&h);
        InsetRect(&h, 1, 1);
        FrameRect(&h);
    }
    Geneva(9, 0);
    if (c->words > 0) {
        Words(s, c->words);
        MoveTo(r.left + 6, r.bottom - 5);
        Grey(true);
        DrawString(s);
        Grey(false);
    }
    if (i == B->editing && B->te) {
        TEUpdate(&r, B->te);
        return;
    }
    n = LooseNote(c, text, kNoteMax);
    if (n == 0 && c->first >= 0) {
        long e = c->first, k2 = 0;
        while (e < g.looseLen && g.loose[e] != CR && k2 < 240)
            text[1 + k2++] = g.loose[e++];
        text[0] = 0xD2;
        n = k2 + 1;
        if (k2 == 240)
            text[n++] = 0xC9;
        text[n++] = 0xD3;
        quote = true;
    }
    if (n == 0) {
        PStrFromC(s, "Write a note\xC9");
        memcpy(text, s + 1, s[0]);
        n = s[0];
        grey = true;
    }
    BodyRect(i, &box);
    Geneva(Z->body, quote ? italic : 0);
    Grey(grey);
    TETextBox(text, n, &box, teFlushLeft);
    Grey(false);
    TextFace(0);
}

/* ---------------------------------------------------------------- the list */

static Boolean IsSect(Card *c)
{
    return c->kind == CK_SECT || c->kind == CK_NEW;
}

static void Title(Card *c, Str255 t)
{
    if (c->story)
        PStrFromC(t, g.script ? "Opening" : "The story");
    else if (c->kind == CK_NEWCHAP)
        t[0] = 0;
    else
        t[0] = (unsigned char)Readable(c->a, c->anchorEnd, t + 1, 60);
}

/* Where the note starts on line i, from the line's left: after a
   chapter's number and title, or a section's letter. */
static short NoteX(long i)
{
    Card *c = &B->c[i];
    Str255 t;
    short w, cap = B->cw / 3;
    if (IsSect(c) && !(g.script && c->kind == CK_SECT))
        return 56;
    if (IsSect(c)) {                    /* a scene: its number and heading */
        Title(c, t);
        Geneva(kListSize, bold);
        w = StringWidth(t);
        if (w > cap)
            w = cap;
        return 28 + 28 + w + 14;
    }
    Title(c, t);
    Geneva(kListSize, bold);
    w = StringWidth(t);
    if (w > cap)
        w = cap;
    return 28 + w + (w ? 14 : 0);
}

static void DrawLine(long i)
{
    Card *c = &B->c[i];
    Rect r, box, e;
    Str255 s;
    static unsigned char text[kNoteMax + 4];
    long n;
    short base, nx, len;
    Boolean grey = false;

    SlotRect(i, &r);
    if (r.bottom < g.textRect.top || r.top > g.textRect.bottom)
        return;
    SetRect(&e, g.textRect.left, r.top, g.textRect.right, r.bottom);
    EraseRect(&e);
    base = r.top + 14;
    nx = NoteX(i);
    Geneva(kListSize, bold);
    if (IsSect(c)) {
        if (c->kind == CK_NEW)
            PStrFromC(s, "\xA5");
        else if (g.script)
            NumToString(c->num, s);
        else
            SectLetter(c->num, s);
        MoveTo(r.left + 28, base);
        DrawString(s);
        if (g.script && c->kind == CK_SECT) {
            Title(c, s);
            TruncString(nx - 56 - 14, s, smTruncEnd);
            MoveTo(r.left + 56, base);
            DrawString(s);
        }
    } else {
        if (i > 0) {                /* a chapter starts under a rule */
            PenPat(&qd.gray);
            MoveTo(r.left, r.top);
            LineTo(r.right, r.top);
            PenNormal();
        }
        if (c->kind == CK_NEWCHAP)
            PStrFromC(s, "+");
        else if (c->num > 0 && !c->story)
            NumToString(c->num, s);
        else
            s[0] = 0;
        MoveTo(r.left, base);
        DrawString(s);
        Title(c, s);
        TruncString(nx - 28 - (s[0] ? 14 : 0), s, smTruncEnd);
        MoveTo(r.left + 28, base);
        DrawString(s);
    }
    Geneva(9, 0);
    if ((c->kind == CK_CHAP || c->kind == CK_SECT) && c->words >= 0) {
        if (c->words == 0)
            PStrFromC(s, "not written yet");
        else
            Words(s, c->words);
        MoveTo(r.right - StringWidth(s), base);
        Grey(true);
        DrawString(s);
        Grey(false);
    }
    if (i == B->editing && B->te) {
        TEUpdate(&r, B->te);
        return;
    }
    n = NoteText(c, text, kNoteMax);
    if (n == 0 && i == B->sel && !(g.script && c->story)) {     /* (the opening: none) */
        PStrFromC(s, g.script ? (IsSect(c) ? "What happens in this scene\xC9"
                                           : "What happens in this act\xC9")
                  : IsSect(c) ? "What happens in this section\xC9"
                              : "What happens in this chapter\xC9");
        memcpy(text, s + 1, s[0]);
        n = s[0];
        grey = true;
    }
    BodyRect(i, &box);
    Geneva(kListSize, 0);
    len = (short)(n > 255 ? 255 : n);
    TruncText(box.right - box.left, (Ptr)text, &len, smTruncEnd);
    MoveTo(box.left, base);
    Grey(grey);
    DrawText(text, 0, len);
    Grey(false);
    if (i == B->sel) {              /* the line chosen: a bar at its left */
        Rect m;
        SetRect(&m, r.left - 9, r.top + 3, r.left - 6, r.bottom - 3);
        PaintRect(&m);
    }
}

static void DrawList(void)
{
    long i;
    Rect r;
    for (i = 0; i < B->n; i++)
        DrawLine(i);
    SlotRect(B->n, &r);
    r.top += kLineH / 2;
    r.bottom = r.top + 2 * kLineH;
    if (r.top < g.textRect.bottom) {
        static const char hint[] =
            "Return: a new chapter. Tab: make it a section, or a new section "
            "after one. Shift-Tab: a chapter again. Delete on an empty line "
            "takes it away. Double-click: go to the page.";
        static const char shint[] =
            "Return: a new scene. On a new line, Shift-Tab makes it an act and "
            "Tab a scene again. Delete on an empty line takes it away. "
            "Double-click: go to the page.";
        Geneva(9, 0);
        Grey(true);
        if (g.script)
            TETextBox(shint, sizeof(shint) - 1, &r, teFlushLeft);
        else
            TETextBox(hint, sizeof(hint) - 1, &r, teFlushLeft);
        Grey(false);
    }
}

static void DrawSlot(long i)
{
    if (B->list) {
        if (i >= 0 && i < B->n)
            DrawLine(i);
        return;
    }
    if (i >= 0 && i < B->n)
        DrawCard(i);
    else if (IsLoose(i))
        DrawLoose(i - LB());
}

static void DrawTile(long i, const char *label)
{
    Rect r;
    Str255 s;
    SlotRect(i, &r);
    EraseRect(&r);
    PenPat(&qd.gray);
    FrameRect(&r);
    PenNormal();
    Geneva(9, 0);
    PStrFromC(s, label);
    MoveTo((r.left + r.right - StringWidth(s)) / 2, (r.top + r.bottom) / 2 + 3);
    DrawString(s);
}

static void DrawAddTile(void)
{
    DrawTile(B->n, g.script ? "+ Act" : "+ Chapter");
}

/* The loose cards' row: a heading, the cards, "+ Card". */
static void DrawLooseRow(void)
{
    Rect r;
    long k;
    short top, left;

    if (NoLoose())
        return;
    SlotRect(LB(), &r);
    top = r.top - kLooseHead;
    if (top > g.textRect.bottom)
        return;
    left = g.textRect.left + B->x0;
    PenPat(&qd.gray);
    MoveTo(left, top + 3);
    LineTo(left + B->cols * B->cw + (B->cols - 1) * kGapX, top + 3);
    PenNormal();
    Geneva(9, bold);
    MoveTo(left, top + 17);
    DrawString("\pLoose cards");
    Geneva(9, 0);
    Grey(true);
    DrawString(g.looseErr ? "\p   these couldn't be read"
               : B->nl ? "\p   drag one onto the board to give it a place"
                       : "\p   ideas that have no place yet");
    Grey(false);
    for (k = 0; k <= B->nl; k++) {
        SlotRect(LB() + k, &r);
        if (r.bottom < g.textRect.top || r.top > g.textRect.bottom)
            continue;
        if (k < B->nl)
            DrawLoose(k);
        else
            DrawTile(LB() + k, "+ Card");
    }
}

static void Ensure(void)
{
    short b = CaretBook();
    if (b != rBook || rBoard != g.board) {   /* another book's cards */
        rBook = b;
        B->version = -1;
    }
    if (B->version != g.editCount)
        Build();
    if (B->lver != g.editCount)
        ParseLoose();
    if (!EqualRect(&B->area, &g.textRect) || B->cols == 0)
        Arrange();
    else
        B->height = BoardHeight();
    if (B->scroll > MaxScroll())
        B->scroll = MaxScroll();
    if (B->scroll < 0)
        B->scroll = 0;
}

void CardsDraw(void)
{
    long i, j, first, last;
    RgnHandle old;
    Rect r;

    if (!g.outline || !NewBoard())
        return;
    Ensure();
    old = NewRgn();
    GetClip(old);
    ClipRect(&g.textRect);
    ViewPageColors();
    EraseRect(&g.textRect);
    PenNormal();
    if (B->list) {
        DrawList();
        SetClip(old);
        DisposeRgn(old);
        ViewPlainColors();
        return;
    }
    first = (B->scroll - kPad) / (kCardH + kGapY);
    if (first < 0)
        first = 0;
    first *= B->cols;
    last = first + (ViewH() / (kCardH + kGapY) + 2) * B->cols;
    if (last >= B->n)
        last = B->n - 1;
    /* the mats, a row's run of one chapter at a time */
    for (i = first; i <= last; i = j + 1) {
        j = i;
        while (j + 1 <= last && (j + 1) / B->cols == i / B->cols &&
               B->c[j + 1].chap == B->c[i].chap && B->c[j + 1].kind != CK_CHAP &&
               B->c[j + 1].kind != CK_NEWCHAP)
            j++;
        DrawMat(i, j);
    }
    for (i = first; i <= last; i++)
        DrawCard(i);
    if (B->n <= last + B->cols)
        DrawAddTile();
    DrawLooseRow();
    SetClip(old);
    DisposeRgn(old);
    ViewPlainColors();
    (void)r;
}

static void Redraw(void)
{
    GrafPtr save;
    GetPort(&save);
    SetPort(g.win);
    CardsDraw();
    SetPort(save);
}

/* ---------------------------------------------------------------- scrolling */

void CardsScrollbar(void)
{
    long mt;
    short max, val;
    if (!g.vbar || !NewBoard())
        return;
    Ensure();
    mt = MaxScroll();
    max = mt > 32000 ? 32000 : (short)mt;
    val = mt > 32000 ? (short)(B->scroll * 32000.0 / mt) : (short)B->scroll;
    if (GetControlMaximum(g.vbar) != max)
        SetControlMaximum(g.vbar, max);
    if (GetControlValue(g.vbar) != val)
        SetControlValue(g.vbar, val);
}

static void ScrollBoard(long to)
{
    long mt = MaxScroll();
    if (to > mt) to = mt;
    if (to < 0) to = 0;
    if (to == B->scroll)
        return;
    if (B->te) {        /* the note being written moves with its card */
        short d = (short)(B->scroll - to);
        OffsetRect(&(**B->te).destRect, 0, d);
        OffsetRect(&(**B->te).viewRect, 0, d);
    }
    B->scroll = to;
    Redraw();
    CardsScrollbar();
}

void CardsScrollTo(short value)
{
    long mt;
    if (!NewBoard())
        return;
    mt = MaxScroll();
    ScrollBoard(mt > 32000 ? (long)(value * (double)mt / 32000.0) : value);
}

void CardsScrollPart(short part)
{
    long row = B->list ? kLineH : kCardH + kGapY, page = ViewH() - row / 2;
    if (!NewBoard())
        return;
    if (page < row)
        page = row;
    switch (part) {
    case kControlUpButtonPart:   ScrollBoard(B->scroll - row / 2); break;
    case kControlDownButtonPart: ScrollBoard(B->scroll + row / 2); break;
    case kControlPageUpPart:     ScrollBoard(B->scroll - page);    break;
    case kControlPageDownPart:   ScrollBoard(B->scroll + page);    break;
    }
}

static void ShowSlot(long i)
{
    Rect r;
    SlotRect(i, &r);
    if (r.top - kMat < g.textRect.top)
        ScrollBoard(B->scroll - (g.textRect.top - (r.top - kPad)));
    else if (r.bottom + kMat > g.textRect.bottom)
        ScrollBoard(B->scroll + (r.bottom + kPad - g.textRect.bottom));
}

/* ---------------------------------------------------------------- selection */

/* Where the caret goes for card i: the start of its writing, or else
   just after its heading. */
static long CaretFor(long i)
{
    Card *c = &B->c[i];
    long len = Hi();
    if (c->first >= 0)
        return c->first;
    if (c->story)
        return Lo();
    return c->anchorEnd < len ? c->anchorEnd + 1 : c->anchorEnd;
}

static long CardAt(long pos)
{
    long i;
    for (i = B->n - 1; i >= 0; i--)
        if (B->c[i].a <= pos && B->c[i].kind <= CK_SECT)
            return i;
    return B->n > 0 ? 0 : -1;
}

static void Select(long i, Boolean moveCaret)
{
    long old = B->sel;
    if (i >= B->n && !IsLoose(i))
        i = !B->list && B->nl > 0 && i >= LB() ? LB() + B->nl - 1 : B->n - 1;
    B->sel = i;
    if (i >= 0 && i < B->n && moveCaret && B->c[i].kind <= CK_SECT) {
        long p = CaretFor(i);
        SetSel(p, p);
        g.anchor = p;
        DrawStatus(false);
    }
    if (old != i) {
        GrafPtr save;
        GetPort(&save);
        SetPort(g.win);
        ClipRect(&g.textRect);
        ViewPageColors();
        DrawSlot(old);
        DrawSlot(i);
        ViewPlainColors();
        ClipRect(&g.win->portRect);
        SetPort(save);
    }
    if (i >= 0)
        ShowSlot(i);
}

/* After an edit or a move, the card holding the caret. */
void CardsFollowCaret(void)
{
    if (!g.outline || !NewBoard())
        return;
    Ensure();
    B->sel = -1;
    Select(CardAt(g.selStart), false);
    Redraw();
    CardsScrollbar();
}

/* ---------------------------------------------------------------- changing the text */

/* False (after a message) if there's no memory for it. */
static Boolean Edit(long pos, long del, const unsigned char *ins, long n, long caret)
{
    Boolean ok;
    HideCaret();
    CloseTyping();
    ok = EditReplace(pos, del, ins, n, caret, false);
    CloseTyping();
    return ok;
}

/* A note made fit for "<!-- ... -->": one line, no "--" to end it early. */
static long CleanNote(unsigned char *t, long n)
{
    long i, k = 0;
    for (i = 0; i < n; i++) {
        unsigned char ch = t[i];
        if (ch == CR || ch == '\t' || ch == 10)
            ch = ' ';
        if (ch == ' ' && (k == 0 || t[k - 1] == ' '))
            continue;
        if (ch == '-' && k > 0 && t[k - 1] == '-')
            continue;
        t[k++] = ch;
    }
    while (k > 0 && (t[k - 1] == ' ' || t[k - 1] == '-'))
        k--;
    return k;
}

/* "<!-- note -->" into out; its length. */
static long Wrap(unsigned char *out, const unsigned char *t, long n)
{
    if (g.script) {                     /* a synopsis */
        out[0] = '=';
        out[1] = ' ';
        memcpy(out + 2, t, n);
        return n + 2;
    }
    memcpy(out, "<!-- ", 5);
    memcpy(out + 5, t, n);
    memcpy(out + 5 + n, " -->", 4);
    return n + 9;
}

/* Card i's note becomes t (n characters; none removes it). Returns
   where its card now starts. */
static long SetNote(long i, unsigned char *t, long n)
{
    Card *c = &B->c[i];
    static unsigned char out[kNoteMax + 64];
    long len = Hi(), k = 0, pos, caret = g.selStart;

    n = CleanNote(t, n);
    if (c->kind == CK_NEW || c->kind == CK_NEWCHAP) {
        if (n == 0)
            return -1;
        pos = c->a;
        /* (in memory one CR ends a paragraph: the blank lines between
           them are the file's, doc.c) */
        if (pos > 0 && BufAt(pos - 1) != CR)
            out[k++] = CR;
        if (g.script) {
            /* a new act or scene, a blank line round each part: the
               heading's for the writer to put right on the page */
            const char *h = c->kind == CK_NEWCHAP ? "# New act" : ".NEW SCENE";
            if (pos > 0 && (pos < 2 || BufAt(pos - 2) != CR))
                out[k++] = CR;
            memcpy(out + k, h, strlen(h));
            k += strlen(h);
            out[k++] = CR;
            out[k++] = CR;
            k += Wrap(out + k, t, n);
            if (pos < len) {
                out[k++] = CR;
                out[k++] = CR;
            }
        } else {
            if (c->kind == CK_NEWCHAP)
                out[k++] = '#';
            else {
                memcpy(out + k, "***", 3);
                k += 3;
            }
            out[k++] = CR;
            k += Wrap(out + k, t, n);
            if (pos < len)
                out[k++] = CR;
        }
        if (caret >= pos)
            caret += k;
        Edit(pos, 0, out, k, caret);
        return pos;
    }
    if (c->noteP >= 0) {
        if (n == 0) {           /* the note's paragraph */
            long from = c->story ? c->noteP : c->anchorEnd;
            long to = c->noteE;
            if (c->story && to < len)
                to++;
            if (caret > to)
                caret -= to - from;
            else if (caret > from)
                caret = from;
            Edit(from, to - from, NULL, 0, caret);
        } else {
            long old = c->noteE - c->noteP;
            k = Wrap(out, t, n);
            if (caret > c->noteE)
                caret += k - old;
            else if (caret > c->noteP)
                caret = c->noteP;
            Edit(c->noteP, old, out, k, caret);
        }
        return c->a;
    }
    if (n == 0 || (g.script && c->story))
        return c->a;
    if (c->story) {             /* first thing in the book */
        k = Wrap(out, t, n);
        if (len > Lo())
            out[k++] = CR;
        pos = Lo();
    } else {
        out[k++] = CR;
        if (g.script)
            out[k++] = CR;              /* a blank line before it */
        k += Wrap(out + k, t, n);
        pos = c->anchorEnd;
    }
    if (caret >= pos)
        caret += k;
    Edit(pos, 0, out, k, caret);
    return c->a;
}

/* Moves the text [a, b) to p, a paragraph start outside it (or the end
   of the book), as `body` (n characters, no CR at its end): one edit. */
static void MoveText(long a, long b, long p, const unsigned char *body, long n)
{
    long len = Hi(), from, k;
    unsigned char *buf;

    if (p >= a && p <= b) {             /* in place: only its text changes */
        buf = (unsigned char *)malloc(n + 3);
        if (!buf)
            goto nomem;
        memcpy(buf, body, n);
        k = n;
        if (b < len) {
            buf[k++] = CR;
            if (g.script)
                buf[k++] = CR;
        }
        Edit(a, b - a, buf, k, a);
        free(buf);
        return;
    }
    from = a < p ? a : p;
    buf = (unsigned char *)malloc((a < p ? p : b) - from + n + 8);
    if (!buf)
        goto nomem;
    k = 0;
    if (p < a) {
        /* [p, a) stays after it: the text, a CR, then that */
        memcpy(buf, body, n);
        k = n;
        buf[k++] = CR;
        if (g.script)
            buf[k++] = CR;              /* (a script keeps its blank lines) */
        BufCopy(p, a - p, buf + k);
        k += a - p;
        if (b == len)                   /* it came from the end of the book */
            while (k > 0 && buf[k - 1] == CR)
                k--;
        Edit(from, b - from, buf, k, p);
    } else {
        long start;
        BufCopy(b, p - b, buf);
        k = p - b;
        if (p == len) {
            while (k > 0 && buf[k - 1] == CR)
                k--;
            buf[k++] = CR;
            if (g.script)
                buf[k++] = CR;
        }
        start = from + k;
        memcpy(buf + k, body, n);
        k += n;
        if (p < len) {
            buf[k++] = CR;
            if (g.script)
                buf[k++] = CR;
        }
        Edit(from, p - from, buf, k, start);
    }
    free(buf);
    return;
nomem:
    ErrorAlert("There isn't enough memory to move that card.", 0);
}

/* [a, b) without its last CRs, a new kind of first line in place of its
   heading or *** (head: "#" or "***", or NULL to keep it): a copy to free,
   its length in *n. */
static unsigned char *Body(long a, long anchorEnd, long b, const char *head, long *n)
{
    long m = b, hl = head ? strlen(head) : 0, from = head ? anchorEnd : a;
    unsigned char *t;
    while (m > from && BufAt(m - 1) == CR)
        m--;
    t = (unsigned char *)malloc(hl + (m - from) + 2);
    if (!t) {
        ErrorAlert("There isn't enough memory to move that card.", 0);
        return NULL;
    }
    memcpy(t, head, hl);
    BufCopy(from, m - from, t + hl);
    *n = hl + (m - from);
    return t;
}

/* The end of the chapter card i starts: the next chapter's start. */
static long ChapterEnd(long i)
{
    for (i++; i < B->n; i++)
        if (B->c[i].kind == CK_CHAP)
            return B->c[i].a;
    return Hi();
}

/* A script's act card i, before the act card at slot k (or the end):
   the sidebar's MoveChapter moves scenes, so the text is moved here */
static void MoveAct(long i, long k)
{
    Card *c = &B->c[i];
    long e = ChapterEnd(i), p = k < B->n ? B->c[k].a : Hi(), n;
    unsigned char *t;
    if (p >= c->a && p <= e)
        return;
    if (k < B->n && B->c[k].story)
        return;                 /* the opening stays first */
    t = Body(c->a, c->anchorEnd, e, NULL, &n);
    if (t) {
        MoveText(c->a, e, p, t, n);
        free(t);
    }
}

/* Moves section card i to before slot `to` (a card or the end). */
static void MoveSection(long i, long to)
{
    Card *c = &B->c[i];
    long p, n;
    unsigned char *t;

    if (to < B->n) {
        Card *tc = &B->c[to];
        if (to == 0 || tc->story)
            return;             /* there's no chapter before it */
        p = tc->a;
    } else
        p = Hi();
    if (p >= c->a && p <= c->b)
        return;                 /* where it is already */
    t = Body(c->a, c->anchorEnd, c->b, NULL, &n);
    if (t) {
        MoveText(c->a, c->b, p, t, n);
        free(t);
    }
}

/* Section card i becomes a chapter of its own, after the one it was in
   (untitled: "#"), its note now the chapter's. */
static void SectionToChapter(long i)
{
    Card *c = &B->c[i];
    long k, n;
    unsigned char *t;
    if (c->kind != CK_SECT || g.script)
        return;
    for (k = i; k >= 0 && B->c[k].kind != CK_CHAP; k--)
        ;
    t = Body(c->a, c->anchorEnd, c->b, "#", &n);
    if (t) {
        MoveText(c->a, c->b, k >= 0 ? ChapterEnd(k) : Hi(), t, n);
        free(t);
    }
}

/* Chapter card i becomes the last section of chapter card `into`: its
   heading becomes a ***, its sections follow. */
static void ChapterIntoSection(long i, long into)
{
    Card *c = &B->c[i];
    long e = ChapterEnd(i), n, k, from;
    unsigned char *t;
    char *head;
    if (c->kind != CK_CHAP || c->story || into == i || B->c[into].kind != CK_CHAP ||
        g.script)
        return;
    /* nothing is lost: its title goes in front of its note, "Title: note",
       or becomes the note if it has none */
    k = c->noteP >= 0 ? c->noteE - c->noteP : 0;
    head = (char *)malloc(c->anchorEnd - c->a + k + 32);
    if (!head) {
        ErrorAlert("There isn't enough memory to move that card.", 0);
        return;
    }
    strcpy(head, "***");
    from = c->anchorEnd;
    {
        unsigned char *p = (unsigned char *)head + 9;       /* past "***", CR, "<!-- " */
        k = CleanNote(p, Readable(c->a, c->anchorEnd, p, c->anchorEnd - c->a));
        if (k > 0) {
            if (c->noteP >= 0) {
                if (NoteSpan(c, &from) > 0) {
                    if (!strchr(".:;!?", p[k - 1]))
                        p[k++] = ':';
                    p[k++] = ' ';
                    k += NoteText(c, p + k, c->noteE - c->noteP);
                }
                from = c->noteE;
            }
            head[3] = CR;
            memcpy(head + 4, "<!-- ", 5);
            strcpy((char *)p + k, " -->");
        }
    }
    t = Body(c->a, from, e, head, &n);
    free(head);
    if (t) {
        MoveText(c->a, e, ChapterEnd(into), t, n);
        free(t);
    }
}

/* The chapter card before chapter card i, or -1. */
static long ChapterBefore(long i)
{
    for (i--; i >= 0; i--)
        if (B->c[i].kind == CK_CHAP)
            return i;
    return -1;
}

/* ---------------------------------------------------------------- writing on a card */

Boolean CardsEditing(void)
{
    return g.outline && g.board && B->te != NULL;
}

static void OpenEditor(long i)
{
    Rect r;
    static unsigned char t[kNoteMax + 4];
    long n;
    Boolean loose = IsLoose(i);
    if (i < 0 || (i >= B->n && !loose))
        return;
    Select(i, !loose && B->c[i].kind <= CK_SECT);
    ShowSlot(i);
    if (g.readOnly || (g.script && !loose && B->c[i].story)) {
        SysBeep(10);                /* Nova Help: cards are for reading; */
        return;                     /* a script's opening takes no note */
    }
    if ((loose ? LooseSpan(&B->lc[i - LB()], &n) : NoteSpan(&B->c[i], &n)) > kNoteMax) {
        /* the rest of it would be lost when the card is put down */
        ErrorAlert(loose
                   ? "That note is too long to write on a card, which holds 2,000 "
                     "characters. All of it is safe in the book's Cards.md file."
                   : "That note is too long to write on a card, which holds 2,000 "
                     "characters. All of it is safe in the book: double-click the "
                     "card to see it on the page.", 0);
        return;
    }
    BodyRect(i, &r);
    SetPort(g.win);
    Geneva(B->list ? kListSize : Z->body, 0);
    ViewPageColors();
    if (B->list) {              /* one line: it runs on to the right */
        Rect d = r;
        d.right = d.left + 4000;
        B->te = TENew(&d, &r);
    } else
        B->te = TENew(&r, &r);
    if (!B->te) {
        ViewPlainColors();
        return;
    }
    B->editing = i;
    TEAutoView(true, B->te);
    n = loose ? LooseNote(&B->lc[i - LB()], t, kNoteMax) : NoteText(&B->c[i], t, kNoteMax);
    TESetText(t, n, B->te);
    TESetSelect(n, n, B->te);
    ClipRect(&g.textRect);
    DrawSlot(i);
    ClipRect(&g.win->portRect);
    TEActivate(B->te);
    ViewPlainColors();
}

/* The text of loose card k without the CRs after it, into a new block;
   its length in *n. */
static unsigned char *LooseCopy(long k, long *n)
{
    Loose *c = &B->lc[k];
    long m = c->b;
    unsigned char *t;
    while (m > c->a && g.loose[m - 1] == CR)
        m--;
    t = (unsigned char *)malloc(m - c->a + 2);
    if (!t) {
        ErrorAlert("There isn't enough memory to move that card.", 0);
        return NULL;
    }
    memcpy(t, g.loose + c->a, m - c->a);
    *n = m - c->a;
    return t;
}

/* Takes loose card k out of the loose cards (with the edit before: join). */
static void LooseCut(long k, Boolean join)
{
    Loose *c = &B->lc[k];
    if (c->b >= g.looseLen && c->a > 0)
        LooseEdit(c->a - 1, g.looseLen - (c->a - 1), NULL, 0, join);
    else
        LooseEdit(c->a, c->b - c->a, NULL, 0, join);
}

/* Puts t (n characters, a card from ***) in the loose cards before byte p
   (or at the end). t must have room for one more character: a copy here
   could fail for lack of memory, with the card gone from where it was. */
static void LoosePut(long p, unsigned char *t, long n, Boolean join)
{
    if (p >= g.looseLen) {
        if (g.looseLen > 0) {
            memmove(t + 1, t, n);
            t[0] = CR;
            n++;
        }
        LooseEdit(g.looseLen, 0, t, n, join);
    } else {
        t[n++] = CR;
        LooseEdit(p, 0, t, n, join);
    }
}

/* After a change to the loose cards: the board again, card i selected. */
static long LooseAfter(long i)
{
    ParseLoose();
    Arrange();
    if (i >= LB() + B->nl)
        i = B->nl > 0 ? LB() + B->nl - 1 : -1;
    B->sel = i;
    Redraw();
    CardsScrollbar();
    if (i >= 0)
        Select(i, false);
    return i;
}

/* Puts down loose card i, saving its note t (n characters). */
static long CloseLoose(long i, unsigned char *t, long n)
{
    long k = i - LB(), m = 0;
    Loose *c = &B->lc[k];
    static unsigned char out[kNoteMax + 64], was[kNoteMax + 4];

    if (!c->fresh && LooseNote(c, was, kNoteMax) == n && memcmp(t, was, n) == 0)
        return LooseAfter(i);           /* not changed */
    n = CleanNote(t, n);
    if (c->fresh) {
        if (n == 0) {                   /* left empty: no card */
            B->nl--;
            return LooseAfter(i - 1 >= LB() ? i - 1 : -1);
        }
        memcpy(out, "***\r", 4);
        m = 4 + Wrap(out + 4, t, n);
        LoosePut(g.looseLen, out, m, false);
    } else if (c->noteP >= 0) {
        if (n == 0)
            LooseEdit(c->noteP - 1, c->noteE - (c->noteP - 1), NULL, 0, false);
        else {
            m = Wrap(out, t, n);
            if (m != c->noteE - c->noteP ||
                memcmp(out, g.loose + c->noteP, m) != 0)
                LooseEdit(c->noteP, c->noteE - c->noteP, out, m, false);
        }
    } else if (n > 0) {
        out[0] = CR;
        m = 1 + Wrap(out + 1, t, n);
        LooseEdit(c->a + 3, 0, out, m, false);
    }
    return LooseAfter(i);
}

/* A new loose card, written on straight away. */
static void NewLoose(void)
{
    Loose *c;
    if (NoLoose()) {
        SysBeep(10);
        return;
    }
    if (!LooseLoad()) {
        LooseAlert();
        return;
    }
    if (!(c = AddLoose()))
        return;
    c->a = c->b = g.looseLen;
    c->fresh = true;
    Arrange();
    B->sel = LB() + B->nl - 1;
    Redraw();
    CardsScrollbar();
    OpenEditor(B->sel);
}

/* Section card i goes to the loose cards, its writing with it. */
static void SectionToLoose(long i)
{
    Card *c = &B->c[i];
    long len = Hi(), n, a = c->a, b = c->b;
    unsigned char *t;

    if (c->kind != CK_SECT || NoLoose())
        return;
    if (!LooseLoad()) {
        LooseAlert();
        return;
    }
    t = Body(a, c->anchorEnd, b, "***", &n);
    if (!t)
        return;
    if (!LooseRoom(n + 1)) {    /* before it leaves the book */
        free(t);
        return;
    }
    if (b >= len && a > Lo())
        Edit(a - 1, len - (a - 1), NULL, 0, a - 1);
    else
        Edit(a, b - a, NULL, 0, a);
    LoosePut(g.looseLen, t, n, true);
    free(t);
    Build();
    LooseAfter(LB() + B->nl);   /* (the last: ParseLoose counts it) */
    Select(LB() + B->nl - 1, false);
}

/* Loose card k goes on the board, before slot `to` (a card or the end). */
static void LooseToBoard(long k, long to)
{
    long len = Hi(), p, n;
    unsigned char *t, *out;
    Boolean ok;

    if (to < B->n) {
        Card *tc = &B->c[to];
        if (to == 0 || tc->story)
            return;             /* there's no chapter before it */
        p = tc->a;
    } else
        p = len;
    t = LooseCopy(k, &n);
    if (!t)
        return;
    out = (unsigned char *)malloc(n + 2);
    if (!out) {
        free(t);
        return;
    }
    if (p < len) {
        memcpy(out, t, n);
        out[n] = CR;
        ok = Edit(p, 0, out, n + 1, p);
    } else {
        long m = 0;
        if (len > 0)
            out[m++] = CR;
        memcpy(out + m, t, n);
        ok = Edit(len, 0, out, m + n, len + m);
    }
    if (ok)                     /* else it stays a loose card */
        LooseCut(k, true);
    free(out);
    free(t);
    Build();
    ParseLoose();
    Arrange();
    CardsFollowCaret();
}

/* Loose card k moves to before loose card `to` (or the end: B->nl). */
static void LooseMove(long k, long to)
{
    long n, p, da, dl;
    unsigned char *t;
    Loose *c = &B->lc[k];

    if (to == k || to == k + 1)
        return;
    t = LooseCopy(k, &n);
    if (!t)
        return;
    if (!LooseRoom(2)) {
        free(t);
        return;
    }
    if (c->b >= g.looseLen && c->a > 0) {
        da = c->a - 1;
        dl = g.looseLen - da;
    } else {
        da = c->a;
        dl = c->b - c->a;
    }
    p = to < B->nl ? B->lc[to].a : g.looseLen;
    if (p > da)
        p -= dl;
    LooseEdit(da, dl, NULL, 0, false);
    LoosePut(p, t, n, true);
    free(t);
    LooseAfter(LB() + (to > k ? to - 1 : to));
}

/* Deletes loose card k. */
static void LooseDelete(long k)
{
    LooseCut(k, false);
    LooseAfter(LB() + k);
}

/* Puts down the card being written on, saving its note. Returns the slot
   to go on from (the card itself, after any change), or -1. */
static long CloseEditor(void)
{
    long i = B->editing, n, at, pos;
    static unsigned char t[kNoteMax + 4], was[kNoteMax + 4];
    CharsHandle h;
    Boolean fresh;

    if (!B->te)
        return -1;
    h = TEGetText(B->te);
    n = (**B->te).teLength;
    if (n > kNoteMax)
        n = kNoteMax;
    memcpy(t, *h, n);
    TEDispose(B->te);
    B->te = NULL;
    B->editing = -1;
    if (IsLoose(i))
        return CloseLoose(i, t, n);
    fresh = B->c[i].kind == CK_NEW || B->c[i].kind == CK_NEWCHAP;
    if (!fresh && NoteText(&B->c[i], was, kNoteMax) == n && memcmp(t, was, n) == 0)
        pos = B->c[i].a;        /* not changed: the book isn't either */
    else
        pos = SetNote(i, t, n);
    if (B->version != g.editCount || fresh) {
        Build();
        Arrange();
    }
    at = pos >= 0 ? CardAt(pos) : -1;
    if (fresh && pos >= 0) {
        /* the new card: the one starting where it was put */
        long k;
        for (k = 0; k < B->n; k++)
            if (B->c[k].a >= pos && B->c[k].kind <= CK_SECT &&
                (k == 0 || B->c[k].a != B->c[k - 1].a)) {
                at = k;
                break;
            }
    }
    if (at < 0)             /* a new card left empty: the one it came after */
        at = fresh ? i - 1 : i;
    if (at >= B->n)
        at = B->n - 1;
    B->sel = at;
    Redraw();
    CardsScrollbar();
    Select(at, true);
    return at;
}

/* Saves the note being written, if any (before a save, a close...). */
void CardsCommit(void)
{
    if (CardsEditing()) {
        GrafPtr save;
        GetPort(&save);
        CloseEditor();
        SetPort(save);
    }
}

/* CardsCommit before something is done with chapter i (an index into
   g.chaps). The note may be a new chapter's, which then joins the book:
   the chapters after it are one further on. Returns chapter i's index now. */
long CardsCommitChapter(long i)
{
    long n, k;
    if (!CardsEditing())
        return i;
    RebuildChapters();
    n = g.nChaps;
    CardsCommit();
    RebuildChapters();
    if (g.nChaps > n) {                 /* the caret is on the new card */
        k = ChapterOfLine(LineOfPos(g.selStart));
        if (k >= 0 && i >= k)
            i++;
    }
    return i;
}

/* A new card after slot i: a section, or a chapter if `chapter`. */
static void NewCardAfter(long i, Boolean chapter)
{
    Card *c;
    long at, pos, k;
    if (B->n == 0)
        return;
    if (i < 0)
        i = B->n - 1;
    if (i >= B->n)
        i = B->n - 1;
    if (chapter) {
        /* after the chapter's last card */
        while (i + 1 < B->n && B->c[i + 1].kind == CK_SECT)
            i++;
    }
    pos = B->c[i].b;
    if (!AddCard())
        return;
    at = i + 1;
    for (k = B->n - 1; k > at; k--)
        B->c[k] = B->c[k - 1];
    c = &B->c[at];
    memset(c, 0, sizeof(Card));
    c->kind = chapter ? CK_NEWCHAP : CK_NEW;
    c->a = c->b = pos;
    c->noteP = c->noteE = c->first = -1;
    c->words = -1;
    c->chap = chapter ? B->c[i].chap + 1 : B->c[i].chap;
    for (k = at + 1; k < B->n && chapter; k++)
        B->c[k].chap++;
    B->counted = 0;
    B->sel = at;
    Arrange();
    Redraw();
    CardsScrollbar();
    OpenEditor(at);
}

/* ---------------------------------------------------------------- the list's keys */

/* Writing on line i (a new one) goes on as the other kind of line. */
static void Reopen(long i)
{
    static unsigned char t[kNoteMax + 4];
    long n = (**B->te).teLength;
    if (n > kNoteMax)
        n = kNoteMax;
    memcpy(t, *TEGetText(B->te), n);
    TEDispose(B->te);
    B->te = NULL;
    B->editing = -1;
    OpenEditor(i);
    if (B->te) {
        TESetText(t, n, B->te);
        TESetSelect(n, n, B->te);
        ClipRect(&g.textRect);
        ViewPageColors();
        DrawSlot(i);
        ViewPlainColors();
        ClipRect(&g.win->portRect);
    }
}

/* Tab (back: Shift-Tab) on line i. A chapter's line becomes a section of
   the chapter before, writing and all; a section's line gets a new one
   after it; Shift-Tab makes a section and the ones after it a chapter of
   their own (its *** becomes "#": nothing moves). */
static void ListTab(long i, Boolean back)
{
    Card *c;
    if (i < 0 || i >= B->n)
        return;
    c = &B->c[i];
    if (Fresh(i)) {
        if (back ? c->kind == CK_NEW : c->kind == CK_NEWCHAP) {
            c->kind = back ? CK_NEWCHAP : CK_NEW;
            if (B->te && B->editing == i)
                Reopen(i);
            else
                DrawSlot(i);
        }
        return;
    }
    if (g.script && c->kind != CK_SECT) {
        SysBeep(5);             /* acts and scenes stay as they are */
        return;
    }
    if (back) {
        if (c->kind != CK_SECT || g.script) {
            SysBeep(5);
            return;
        }
        Edit(c->a, c->anchorEnd - c->a, (const unsigned char *)"#", 1, c->a);
    } else if (c->kind == CK_SECT) {
        NewCardAfter(i, false);
        return;
    } else if (c->kind == CK_CHAP && !c->story && ChapterBefore(i) >= 0) {
        ChapterIntoSection(i, ChapterBefore(i));
    } else {
        SysBeep(5);
        return;
    }
    CardsFollowCaret();
    if (B->sel >= 0)
        OpenEditor(B->sel);
}

/* Takes away line i's card if there's nothing in it: no writing and no
   notes, in it or in the sections under a chapter, nor a title. True if
   it went. */
static Boolean ListRemove(long i)
{
    Card *c = &B->c[i];
    long len = Hi(), a = c->a, e, k, s, chapters = 0;
    unsigned char ch;
    short pre;
    if (c->kind == CK_SECT)
        e = c->b;
    else if (c->kind == CK_CHAP && !c->story) {
        for (k = 0; k < B->n; k++)
            if (B->c[k].kind == CK_CHAP)
                chapters++;
        if (chapters < 2 || Readable(a, c->anchorEnd, &ch, 1) > 0)
            return false;
        e = ChapterEnd(i);
    } else
        return false;
    for (s = c->anchorEnd + 1; s < e; s = ParaEnd(s) + 1) {
        k = ParaKind(s, ParaEnd(s), &pre);
        if (k != PK_EMPTY && k != PK_BREAK)
            return false;       /* there's writing, or a note: that stays */
    }
    if (e >= len && a > Lo())
        Edit(a - 1, len - (a - 1), NULL, 0, a - 1);
    else
        Edit(a, e - a, NULL, 0, a > Lo() ? a - 1 : Lo());
    CardsFollowCaret();
    return true;
}

/* A key while writing on a line of the list; true if it was taken. */
static Boolean ListKey(unsigned char c, short mods)
{
    long i = B->editing, at;
    Boolean fresh = Fresh(i), empty = (**B->te).teLength == 0;

    if (c == CR || c == 3) {            /* always a new chapter, as in NEO */
        if (fresh && empty) {
            CloseEditor();
            return true;
        }
        at = CloseEditor();
        if (at >= 0)
            NewCardAfter(at, !g.script);    /* (a script: a new scene) */
        return true;
    }
    if (c == '\t') {
        if (fresh) {
            ListTab(i, (mods & shiftKey) != 0);
            return true;
        }
        at = CloseEditor();
        if (at >= 0)
            ListTab(at, (mods & shiftKey) != 0);
        return true;
    }
    if (c == 0x1E || c == 0x1F) {       /* up, down */
        at = CloseEditor();
        if (at >= 0 && !(fresh && empty))
            at += c == 0x1E ? -1 : 1;
        else if (at >= 0 && c == 0x1F)
            at++;               /* (the empty new line went: the next is here) */
        if (at >= 0 && at < B->n)
            OpenEditor(at);
        return true;
    }
    if (c == 8 && empty) {
        if (fresh) {
            at = CloseEditor();
            if (at >= 0)
                OpenEditor(at);
            return true;
        }
        at = CloseEditor();
        if (at >= 0 && ListRemove(at)) {
            if (B->sel >= 0)
                OpenEditor(B->sel);
        } else
            SysBeep(5);
        return true;
    }
    return false;
}

/* Book > Outline as List: the outline as lines, or as cards again. */
void CardsListToggle(void)
{
    Boolean entering = !g.outline;
    if (!g.win)
        return;
    if (entering) {
        CardsToggle();
        if (!g.outline)
            return;
    }
    CardsCommit();
    B->list = entering ? true : !B->list;
    B->cols = 0;
    B->pendOpen = -1;
    Ensure();
    if (B->sel >= B->n)
        B->sel = -1;
    if (B->sel >= 0)
        ShowSlot(B->sel);
    SetPort(g.win);
    InvalRect(&g.textRect);
    CardsScrollbar();
}

Boolean CardsListing(void)
{
    return g.outline && g.board && B->list;
}

/* ---------------------------------------------------------------- the board's events */

static void Leave(long i)
{
    long p;
    RideAgain();
    CardsCommit();
    if (i >= 0 && i < B->n && B->c[i].kind <= CK_SECT) {
        p = CaretFor(i);
        SetSel(p, p);
        g.anchor = p;
    }
    g.outline = false;
    SetPort(g.win);
    InvalRect(&g.textRect);
    UpdateScrollbar();
    EnsureVisible(g.selStart);
    UpdateScrollbar();
    DrawStatus(true);
}

/* Size > Larger and Smaller while the outline shows: bigger or smaller
   cards (d: +1 or -1). */
void CardsZoom(short d)
{
    short z;
    if (!g.outline || !NewBoard())
        return;
    z = B->zoom + d;
    if (B->list || z < 0 || z > 2) {
        SysBeep(5);
        return;
    }
    CardsCommit();
    B->zoom = z;
    B->cols = 0;
    Ensure();
    if (B->sel >= 0)
        ShowSlot(B->sel);
    SetPort(g.win);
    InvalRect(&g.textRect);
    CardsScrollbar();
}

/* The cards' size (0-2), or -1 in the list. */
short CardsZoomLevel(void)
{
    if (!g.board || B->list)
        return -1;
    return B->zoom;
}

/* Book > Outline: the cards, or back to the page. */
void CardsToggle(void)
{
    if (!g.win)
        return;
    if (g.outline) {
        Leave(NewBoard() ? B->sel : -1);
        return;
    }
    if (!NewBoard()) {
        ErrorAlert("There isn't enough memory for the outline.", 0);
        return;
    }
    HideCaret();
    CloseTyping();
    g.outline = true;
    LooseRetry();
    B->version = B->lver = -1;
    B->cols = 0;
    Ensure();
    B->sel = CardAt(g.selStart);
    SetPort(g.win);
    InvalRect(&g.textRect);
    if (B->sel >= 0) {
        Rect r;
        SlotRect(B->sel, &r);
        if (r.bottom + kPad > g.textRect.bottom)
            B->scroll += r.bottom + kPad - g.textRect.bottom;
        Ensure();
    }
    CardsScrollbar();
    if (g.looseErr)
        LooseAlert();
}

void CardsLeave(void)
{
    if (g.outline)
        Leave(NewBoard() ? B->sel : -1);
}

/* Where a card dragged to pt would go: before slot k (B->n: the end).
   The slot's left edge for the insertion bar into r. */
/* The gap nearest pt, given by the slot after it: among the book's cards
   (which & 1) and the loose cards (which & 2). */
static long DropSlot(Point pt, Rect *bar, short which)
{
    long i, best = -1, bestD = 0x7FFFFFFF;
    Rect r;
    if (B->list) {                  /* the line between two rows */
        i = (pt.v - g.textRect.top - kPad + B->scroll + kLineH / 2) / kLineH;
        if (pt.v - g.textRect.top - kPad + B->scroll + kLineH / 2 < 0)
            i = 0;
        if (i > B->n)
            i = B->n;
        SlotRect(i, &r);
        SetRect(bar, r.left, r.top - 2, r.right, r.top + 1);
        return i;
    }
    for (i = 0; i <= LB() + B->nl; i++) {
        long dx, dy, d;
        if (i <= B->n ? !(which & 1) : (i < LB() || !(which & 2) || NoLoose()))
            continue;
        SlotRect(i, &r);
        if (r.bottom < g.textRect.top - kCardH || r.top > g.textRect.bottom + kCardH)
            continue;
        /* the gap before slot i: its left edge, its middle height */
        dx = pt.h - (r.left - kGapX / 2);
        dy = pt.v - (r.top + r.bottom) / 2;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        d = dx + 3 * dy;
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    if (best >= 0) {
        SlotRect(best, &r);
        SetRect(bar, r.left - kGapX / 2 - 1, r.top - 2, r.left - kGapX / 2 + 2, r.bottom + 2);
    }
    return best;
}

/* A chapter card dragged over the middle of another chapter's card: that
   card (it would become a section of it), its frame in r; else -1. */
static long IntoCard(long i, Point pt, Rect *r)
{
    long k = SlotAt(pt);
    Rect m;
    if (i >= B->n || B->c[i].kind != CK_CHAP || B->c[i].story || k < 0 || k >= B->n || k == i ||
        B->c[k].kind != CK_CHAP || B->c[k].story)
        return -1;
    SlotRect(k, r);
    m = *r;
    if (B->list)                    /* a line: its middle, top to bottom */
        InsetRect(&m, 0, (m.bottom - m.top) / 4);
    else
        InsetRect(&m, (m.right - m.left) / 4, 0);
    if (!PtInRect(pt, &m))
        return -1;
    InsetRect(r, 3, 3);
    return k;
}

/* XOR: the insertion bar, or a 3-pixel frame round a card. */
static void Mark(const Rect *r, Boolean frame)
{
    if (frame) {
        Rect in = *r;
        InsetRect(&in, 3, 3);
        PaintRect(r);
        PaintRect(&in);
    } else
        PaintRect(r);
}

/* Drags card i from pt; moves it if dropped somewhere new. */
static Boolean Drag(long i, Point pt)
{
    Rect r, ghost, bar, oldBar;
    Point now, last = pt;
    long target = -1, into = -1;
    Boolean moved = false, barOn = false, oldInto = false;
    Boolean fromLoose = IsLoose(i);
    short which = fromLoose || B->c[i].kind == CK_SECT ? 3 : 1;
    unsigned long tick;

    SlotRect(i, &r);
    ghost = r;
    ClipRect(&g.textRect);
    PenMode(patXor);
    PenPat(&qd.gray);
    while (StillDown()) {
        GetMouse(&now);
        if (!moved) {
            if ((now.h - pt.h) * (now.h - pt.h) + (now.v - pt.v) * (now.v - pt.v) < 25)
                continue;
            moved = true;
            FrameRect(&ghost);
        }
        if (now.v < g.textRect.top || now.v > g.textRect.bottom) {
            /* near the edges, the board scrolls */
            FrameRect(&ghost);
            if (barOn) {
                PenPat(&qd.black);
                Mark(&oldBar, oldInto);
            }
            barOn = false;
            PenNormal();
            ClipRect(&g.win->portRect);
            ScrollBoard(B->scroll + (now.v < g.textRect.top ? -12 : 12));
            ClipRect(&g.textRect);
            PenMode(patXor);
            PenPat(&qd.gray);
            FrameRect(&ghost);
            tick = TickCount();
            while (TickCount() < tick + 2)
                ;
        }
        if (now.h == last.h && now.v == last.v && barOn)
            continue;
        FrameRect(&ghost);
        OffsetRect(&ghost, now.h - last.h, now.v - last.v);
        last = now;
        into = g.script ? -1 : IntoCard(i, now, &bar);   /* (acts don't merge) */
        target = into >= 0 ? -1 : DropSlot(now, &bar, which);
        if (into >= 0) {
            /* onto a chapter: a thick frame round it in place of the bar */
            InsetRect(&bar, 1, 1);
        }
        if (barOn && (!EqualRect(&bar, &oldBar) || (target < 0 && into < 0))) {
            PenPat(&qd.black);
            Mark(&oldBar, oldInto);
            barOn = false;
        }
        if ((target >= 0 || into >= 0) && !barOn) {
            PenPat(&qd.black);
            Mark(&bar, into >= 0);
            oldBar = bar;
            oldInto = into >= 0;
            barOn = true;
        }
        PenPat(&qd.gray);
        FrameRect(&ghost);
    }
    if (moved) {
        FrameRect(&ghost);
        if (barOn) {
            PenPat(&qd.black);
            Mark(&oldBar, oldInto);
        }
    }
    PenNormal();
    ClipRect(&g.win->portRect);
    if (!moved || (target < 0 && into < 0))
        return moved;

    SetWatch();
    if (fromLoose) {
        long k = i - LB();
        if (target >= LB())
            LooseMove(k, target - LB());
        else
            LooseToBoard(k, target);
        InitCursor();
        return true;
    }
    if (target >= LB() && B->c[i].kind == CK_SECT) {
        SectionToLoose(i);
        InitCursor();
        return true;
    }
    if (into >= 0) {
        ChapterIntoSection(i, into);
    } else if (B->c[i].kind == CK_CHAP && !B->c[i].story) {
        /* among the chapters: before the chapter whose card follows the gap */
        long k = target, to;
        while (k < B->n && B->c[k].kind != CK_CHAP)
            k++;
        to = k < B->n ? B->c[k].chap : B->c[B->n - 1].chap + 1;
        if (g.script)
            MoveAct(i, k);
        else if (to != B->c[i].chap && to != B->c[i].chap + 1)
            MoveChapter(B->c[i].chap, to);
    } else if (B->c[i].kind == CK_SECT) {
        MoveSection(i, target);
    }
    InitCursor();
    CardsFollowCaret();
    return true;
}

/* Control-click on card i: what can be done with it. */
enum { cmWrite = 1, cmGo, cmSep1, cmShape };
static void CardMenu(long i, Point pt)
{
    MenuHandle m = NewMenu(250, "\p");
    Card *c = i < B->n ? &B->c[i] : B->c;
    long r;
    short item;
    if (!m)
        return;
    if (IsLoose(i)) {
        AppendMenu(m, "\pWrite on Card;Delete Card");
        InsertMenu(m, -1);
        LocalToGlobal(&pt);
        InitCursor();
        r = PopUpMenuSelect(m, pt.v, pt.h, 0);
        DeleteMenu(250);
        DisposeMenu(m);
        if (HiWord(r) && LoWord(r) == 1)
            OpenEditor(i);
        else if (HiWord(r) && LoWord(r) == 2)
            LooseDelete(i - LB());
        return;
    }
    AppendMenu(m, g.script ? "\pWrite on Card;Go to Page" : "\pWrite on Card;Go to Page;(-");
    if (g.script)
        ;                       /* acts and scenes stay as they are */
    else if (c->kind == CK_SECT)
        AppendMenu(m, g.omni ? "\pMake Own Chapter;(Move to Loose Cards"
                             : "\pMake Own Chapter;Move to Loose Cards");
    else if (c->kind == CK_CHAP && !c->story && ChapterBefore(i) >= 0)
        AppendMenu(m, "\pMake Section of Chapter Before");
    else
        AppendMenu(m, "\p(Make Own Chapter");
    InsertMenu(m, -1);
    LocalToGlobal(&pt);
    InitCursor();
    r = PopUpMenuSelect(m, pt.v, pt.h, 0);
    DeleteMenu(250);
    DisposeMenu(m);
    item = LoWord(r);
    if (HiWord(r) == 0)
        return;
    switch (item) {
    case cmWrite: OpenEditor(i); break;
    case cmGo:    Leave(i); break;
    case cmShape + 1:
        SetWatch();
        SectionToLoose(i);
        InitCursor();
        break;
    case cmShape:
        SetWatch();
        if (c->kind == CK_SECT)
            SectionToChapter(i);
        else
            ChapterIntoSection(i, ChapterBefore(i));
        InitCursor();
        CardsFollowCaret();
        break;
    }
}

void CardsClick(Point pt, short mods, unsigned long when)
{
    static unsigned long lastWhen;
    static long lastSlot = -1;
    long i;
    Boolean dbl;

    if (!NewBoard())
        return;
    Ensure();
    if (B->te) {
        if (PtInRect(pt, &(**B->te).viewRect)) {
            TEClick(pt, (mods & shiftKey) != 0, B->te);
            return;
        }
        CloseEditor();
    }
    i = SlotAt(pt);
    dbl = i >= 0 && i == lastSlot && when - lastWhen <= GetDblTime();
    lastWhen = when;
    lastSlot = i;
    B->pendOpen = -1;
    if (i < 0) {
        Select(-1, false);
        return;
    }
    if (i == B->n) {                /* + Chapter */
        lastSlot = -1;
        NewCardAfter(B->n - 1, true);
        return;
    }
    if (i == LB() + B->nl) {        /* + Card */
        lastSlot = -1;
        NewLoose();
        return;
    }
    if (mods & controlKey) {        /* the card's menu */
        lastSlot = -1;
        Select(i, true);
        CardMenu(i, pt);
        return;
    }
    if (dbl && IsLoose(i)) {        /* a loose card has no page: write on it */
        OpenEditor(i);
        return;
    }
    if (dbl) {                      /* back to the page, at this card */
        Leave(i);
        return;
    }
    if (B->list) {                  /* a line: drag it, or write on it */
        Select(i, true);
        if (!Drag(i, pt)) {
            B->pendOpen = i;
            B->pendWhen = when;
        }
        return;
    }
    if (i != B->sel) {
        Select(i, true);
        Drag(i, pt);
        return;
    }
    if (!Drag(i, pt)) {
        /* a click on the selected card: write on it, unless this is the
           start of a double-click (as the Finder does with names) */
        B->pendOpen = i;
        B->pendWhen = when;
    }
}

static void Step(long d)
{
    long i = B->sel < 0 ? 0 : B->sel + d;
    long last = !B->list && B->nl > 0 ? LB() + B->nl - 1 : B->n - 1;
    if (i < 0)
        i = 0;
    if (i > last)
        i = last;
    if (i >= B->n && i < LB())          /* the gap after + Chapter */
        i = d > 0 && B->nl > 0 ? LB() : B->n - 1;
    Select(i, true);
}

static Boolean Fresh(long i)
{
    if (IsLoose(i))
        return B->lc[i - LB()].fresh;
    return i >= 0 && i < B->n && (B->c[i].kind == CK_NEW || B->c[i].kind == CK_NEWCHAP);
}

void CardsKey(unsigned char c, unsigned char code, short mods)
{
    (void)code;
    if (!NewBoard())
        return;
    Ensure();
    if (B->te) {
        long i = B->editing;
        Boolean fresh = Fresh(i), loose = IsLoose(i);
        if (B->list && ListKey(c, mods))
            return;
        if (c == CR || c == 3) {
            Boolean empty = (**B->te).teLength == 0;
            long at = CloseEditor();
            /* Option-Return, or Return on a new card with words on it: on
               to another new card, so an outline can be typed straight
               through; Return on an empty one stops there */
            if ((at >= 0 || loose) && ((mods & optionKey) || (fresh && !empty))) {
                if (loose)
                    NewLoose();
                else
                    NewCardAfter(at, false);
            }
            return;
        }
        if (c == 0x1B) {            /* Esc: done */
            CloseEditor();
            return;
        }
        if (c == '\t') {
            long at = CloseEditor();
            if (at >= 0) {
                at += (mods & shiftKey) ? -1 : 1;
                if (at >= B->n && at < LB())
                    at = (mods & shiftKey) ? B->n - 1 : LB();
                if (at >= 0 && (at < B->n || IsLoose(at)))
                    OpenEditor(at);
            }
            return;
        }
        if (c == 8 || c >= 0x1C) {
            if (c >= 0x20 && c != 0x7F && (**B->te).teLength >= kNoteMax) {
                SysBeep(5);
                return;
            }
            TEKey((char)c, B->te);
        }
        return;
    }
    B->pendOpen = -1;
    if (B->list && c == '\t') {
        ListTab(B->sel, (mods & shiftKey) != 0);
        return;
    }
    switch (c) {
    case 0x1C: Step(-1); break;                     /* left */
    case 0x1D: Step(1); break;                      /* right */
    case 0x1E: Step(-B->cols); break;               /* up */
    case 0x1F: Step(B->cols); break;                /* down */
    case CR:
    case 3:
        if ((mods & optionKey) && IsLoose(B->sel))
            NewLoose();
        else if (mods & optionKey)
            NewCardAfter(B->sel, false);
        else if (B->sel >= 0)
            OpenEditor(B->sel);
        break;
    case 8:                                         /* Delete: a loose card */
    case 0x7F:
        if (IsLoose(B->sel))
            LooseDelete(B->sel - LB());
        else
            SysBeep(5);
        break;
    case 0x1B:
        Leave(B->sel);
        break;
    default:
        SysBeep(5);
    }
}

/* Pastes into the note, if the card has room for all of it. */
static void PasteNote(void)
{
    long off, n = GetScrap(NULL, 'TEXT', &off);
    long room = kNoteMax - ((**B->te).teLength - ((**B->te).selEnd - (**B->te).selStart));
    if (n <= 0)
        return;
    if (n > room) {
        ErrorAlert("There isn't room on the card for all of that text: "
                   "a card holds 2,000 characters.", 0);
        return;
    }
    if (TEFromScrap() == noErr)
        TEPaste(B->te);
}

/* Edit menu items while writing on a card: 1 Cut, 2 Copy, 3 Paste,
   4 Clear, 5 Select All. */
void CardsEditCmd(short what)
{
    if (!CardsEditing())
        return;
    switch (what) {
    case 1: TECut(B->te); ZeroScrap(); TEToScrap(); break;
    case 2: TECopy(B->te); ZeroScrap(); TEToScrap(); break;
    case 3: PasteNote(); break;
    case 4: TEDelete(B->te); break;
    case 5: TESetSelect(0, 32767, B->te); break;
    }
}

Boolean CardsHasSelection(void)
{
    return CardsEditing() && (**B->te).selStart != (**B->te).selEnd;
}

Boolean CardsWantsBeam(Point pt)
{
    return CardsEditing() && PtInRect(pt, &(**B->te).viewRect);
}

void CardsActivate(Boolean on)
{
    if (!g.outline || !g.board)
        return;
    if (!on)
        CardsCommit();
}

/* Idle: the caret on a card, the board brought up to date after an edit
   (Undo, a move), and the words counted. */
void CardsIdle(void)
{
    if (!g.outline || !NewBoard())
        return;
    if (B->te) {
        TEIdle(B->te);
        if (B->counted < B->n && CountSome(TickCount() + 2) && B->counted >= B->n)
            Redraw();
        return;
    }
    if (B->pendOpen >= 0 && TickCount() > B->pendWhen + GetDblTime()) {
        long i = B->pendOpen;
        B->pendOpen = -1;
        if (i == B->sel && B->version == g.editCount)
            OpenEditor(i);
        return;
    }
    if (B->version != g.editCount || B->lver != g.editCount ||
        !EqualRect(&B->area, &g.textRect)) {
        long sel = B->sel, k = sel >= LB() ? sel - LB() : -1;
        B->cols = 0;
        Ensure();
        if (k >= 0 && B->nl > 0)
            B->sel = LB() + (k < B->nl ? k : B->nl - 1);
        else
            B->sel = sel >= 0 ? CardAt(g.selStart) : -1;
        Redraw();
        CardsScrollbar();
        return;
    }
    if (B->counted < B->n && CountSome(TickCount() + 3)) {
        if (B->counted >= B->n)
            Redraw();       /* every card's words, drawn at once */
    }
}

void CardsForget(void)
{
    if (!g.board)
        return;
    if (B->te)
        TEDispose(B->te);
    if (B->c)
        free(B->c);
    if (B->lc)
        free(B->lc);
    free(g.board);
    g.board = NULL;
    g.outline = false;
}
