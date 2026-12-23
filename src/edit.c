/*
 * edit.c - changing the text: typing, the Enter rules, smart punctuation,
 * undo/redo, clipboard, mouse selection, find and chapter navigation.
 */
#include "nova.h"


/* ---------------------------------------------------------------- undo */

static unsigned char *RecDel(UndoRec *r)
{
    return r->inl ? r->small : r->del;
}

static unsigned char *RecIns(UndoRec *r)
{
    return r->inl ? r->small + r->delLen : r->ins;
}

static void FreeRec(UndoRec *r)
{
    if (r->del) free(r->del);
    if (r->ins) free(r->ins);
    r->del = r->ins = NULL;
}

static Boolean PushRec(UndoRec **arr, long *n, long *cap, const UndoRec *r)
{
    if (*n >= *cap) {
        long nc = *cap ? *cap * 2 : 64;
        UndoRec *na = (UndoRec *)realloc(*arr, nc * sizeof(UndoRec));
        if (!na)
            return false;
        *arr = na;
        *cap = nc;
    }
    (*arr)[(*n)++] = *r;
    return true;
}

static void ClearRedo(void)
{
    while (g.nRedo > 0)
        FreeRec(&g.redo[--g.nRedo]);
}

void UndoClear(void)
{
    ClearRedo();
    while (g.nUndo > 0)
        FreeRec(&g.undo[--g.nUndo]);
    g.typingOpen = false;
}

void CloseTyping(void)
{
    g.typingOpen = false;
}

Boolean CanUndo(void) { return g.nUndo > 0; }
Boolean CanRedo(void) { return g.nRedo > 0; }

static unsigned char *Dup(const unsigned char *s, long n)
{
    unsigned char *p = (unsigned char *)malloc(n > 0 ? n : 1);
    if (p && n > 0)
        memcpy(p, s, n);
    return p;
}

/* UndoStep(true) ... UndoStep(false): the edits between are one undo step,
   however many there are. If the memory for that runs out, the whole step
   can't be undone (rather than some of it). */
static Boolean oneStep, stepBegun, stepLost;

void UndoStep(Boolean on)
{
    oneStep = on;
    stepBegun = stepLost = false;
    g.typingOpen = false;
}

/* Room on the undo list for more records, so a long step can be kept
   whole. */
static Boolean UndoRoom(long more)
{
    long nc = g.nUndo + more;
    UndoRec *na;
    if (nc <= g.undoCap)
        return true;
    na = (UndoRec *)realloc(g.undo, nc * sizeof(UndoRec));
    if (!na)
        return false;
    g.undo = na;
    g.undoCap = nc;
    return true;
}

static void Record(long pos, long delLen, const unsigned char *ins, long insLen, Boolean typing)
{
    UndoRec r, *top;
    long i;

    Boolean brk = (ins && insLen > 0 && memchr(ins, CR, insLen) != NULL) ||
                  TickCount() - g.lastEditTick > 90;    /* a 1.5 s pause */

    ClearRedo();
    if (oneStep && stepLost)
        return;
    if (oneStep ? !stepBegun : !typing || !g.typingOpen || brk) {
        stepBegun = true;
        g.undoGroup++;
        g.groupSelA = g.selStart;
        g.groupSelB = g.selEnd;
    }
    /* a Return is an undo step of its own */
    g.typingOpen = typing && !(ins && insLen > 0 && memchr(ins, CR, insLen) != NULL);

    top = g.nUndo > 0 ? &g.undo[g.nUndo - 1] : NULL;
    if (typing && top && top->group == g.undoGroup && top->typing) {
        if (delLen == 0 && pos == top->pos + top->insLen) {
            if (top->insLen + insLen > top->insCap) {
                long nc = (top->insLen + insLen) * 2 + 16;
                unsigned char *ni = (unsigned char *)realloc(top->ins, nc);
                if (ni) {
                    top->ins = ni;
                    top->insCap = nc;
                }
            }
            if (top->insLen + insLen <= top->insCap) {
                memcpy(top->ins + top->insLen, ins, insLen);
                top->insLen += insLen;
                return;
            }
        }
        if (insLen == 0 && delLen == 1 && top->insLen > 0 &&
            top->delLen == 0 && pos == top->pos + top->insLen - 1) {
            top->insLen--;
            return;
        }
    }

    /* keep the history bounded: the oldest steps go, each whole, and never
       the one being made */
    if (g.nUndo >= 3000) {
        for (i = 0; i < g.nUndo && g.undo[i].group != g.undoGroup &&
                    (i < 1000 || g.undo[i].group == g.undo[i - 1].group); i++)
            FreeRec(&g.undo[i]);
        if (i > 0) {        /* (nothing goes while one step is that long) */
            MemMove(g.undo, g.undo + i, (g.nUndo - i) * sizeof(UndoRec));
            g.nUndo -= i;
        }
    }

    r.pos = pos;
    r.delLen = delLen;
    r.insLen = insLen;
    r.insCap = insLen;
    r.inl = !typing && delLen + insLen <= kUndoSmall;
    if (r.inl) {
        r.del = r.ins = NULL;
        BufCopy(pos, delLen, r.small);
        if (insLen > 0)
            memcpy(r.small + delLen, ins, insLen);
    } else {
        r.del = (unsigned char *)malloc(delLen > 0 ? delLen : 1);
        if (r.del)
            BufCopy(pos, delLen, r.del);
        r.ins = Dup(ins, insLen);
    }
    r.group = g.undoGroup;
    r.selA = g.groupSelA;
    r.selB = g.groupSelB;
    r.typing = typing;
    r.side = false;
    if ((!r.inl && (!r.del || !r.ins)) || !PushRec(&g.undo, &g.nUndo, &g.undoCap, &r)) {
        /* no memory for history: forget it rather than fail the edit */
        FreeRec(&r);
        UndoClear();
        stepLost = true;
    }
}

/* An undo step for a change to the loose cards (loose.c): with the change
   to the book just recorded (join), or a group of its own. */
void RecordSide(long pos, long delLen, const unsigned char *ins, long insLen, Boolean join)
{
    UndoRec r;

    ClearRedo();
    g.typingOpen = false;
    if (!join || g.nUndo == 0) {
        g.undoGroup++;
        g.groupSelA = g.selStart;
        g.groupSelB = g.selEnd;
    }
    r.pos = pos;
    r.delLen = delLen;
    r.del = (unsigned char *)malloc(delLen > 0 ? delLen : 1);
    if (r.del && delLen > 0)
        memcpy(r.del, g.loose + pos, delLen);
    r.insLen = insLen;
    r.insCap = insLen;
    r.ins = Dup(ins, insLen);
    r.inl = false;
    r.group = g.undoGroup;
    r.selA = g.groupSelA;
    r.selB = g.groupSelB;
    r.typing = false;
    r.side = true;
    if (!r.del || !r.ins || !PushRec(&g.undo, &g.nUndo, &g.undoCap, &r)) {
        FreeRec(&r);
        UndoClear();
    }
}

/* ---------------------------------------------------------------- core edit */

static Boolean IsMarkup(unsigned char c)
{
    return c == '*' || c == '_' || c == '`' || c == '~' || c == '\\' ||
           c == '[' || c == ']';       /* (a script's [[note]] may span lines) */
}

static Boolean SameLine(const TLine *a, const TLine *b, long delta)
{
    return a->start + delta == b->start && a->len == b->len && a->x == b->x &&
           a->height == b->height && a->kind == b->kind && a->flags == b->flags &&
           a->base == b->base;
}

static void NoRoom(void)
{
    ErrorAlert("There isn't enough memory to make that change. "
               "Try giving Nova more memory in its Get Info window.", 0);
}

#define kSnapLines 64
static TLine snap[kSnapLines];

/* Many edits in a row (Replace All, or undoing one): the text changes
   with no layout, and the book is laid out once at the end (BulkEnd).
   Re-wrapping after each of 8,844 replacements took minutes on an SE/30. */
#define kBulk 100
static Boolean bulk;
static long bulkTop;

static void BulkBegin(void)
{
    bulk = true;
    bulkTop = g.nLines > 0 ? LineStart(g.top) : 0;
}

static void BulkEnd(void)
{
    if (!bulk)
        return;
    bulk = false;
    LayoutLazyAt(bulkTop < BufLen() ? bulkTop : BufLen());
    if (g.top > MaxTop())
        g.top = MaxTop();
    g.pendAny = false;
    g.statusCache[0] = 0;
    DrawAll();
    UpdateScrollbar();
}

static Boolean EditRaw(long pos, long delLen, const unsigned char *ins, long insLen, long newCaret)
{
    long L0, L1, paraStart, oldCount, newCount, wa, wEnd, oldWords, i, j, first, last;
    long delta = insLen - delLen;
    long topPos = 0, boneLo = 0, boneHi = 0;
    Boolean haveSnap, markup = false, boneTouch, boneMoved = false;

    if (g.selStart != g.selEnd)
        SetSel(g.selStart, g.selStart);
    HideCaret();

    /* words never cross paragraphs, so recount only the ones touched (in a
       script the lines round them too: a [[note]] may cross those) */
    wa = ParaStart(pos);
    wEnd = ParaEnd(pos + delLen);
    if (g.script) {
        wa = ScriptBlockStart(wa);
        wEnd = ScriptBlockEnd(wEnd);
    }
    oldWords = CountRange(wa, wEnd);
    boneTouch = BoneTouches(pos, delLen, ins, insLen);
    if (bulk) {
        if (!BufReplace(pos, delLen, ins, insLen)) {
            NoRoom();
            return false;
        }
        boneMoved = BoneEdited(pos, delLen, insLen, boneTouch, &boneLo, &boneHi);
        L0 = L1 = paraStart = oldCount = 0;
        haveSnap = false;
    } else {
        topPos = g.nLines > 0 ? LineStart(g.top) : 0;
        LayoutPrepare(pos, delLen, &L0, &L1);
        oldCount = L1 - L0 + 1;
        paraStart = LineStart(L0);

        /* Remember the old lines so only the ones that really change get
           redrawn. Markup characters can restyle a whole paragraph, so with
           those everything in the paragraph is redrawn. */
        haveSnap = oldCount <= kSnapLines && delLen < 256;
        if (haveSnap) {
            MemMove(snap, g.lines + L0, oldCount * sizeof(TLine));
            for (i = 0; i < delLen && !markup; i++)
                markup = IsMarkup(BufAt(pos + i));
            for (i = 0; i < insLen && !markup; i++)
                markup = IsMarkup(ins[i]);
        }

        if (!BufReplace(pos, delLen, ins, insLen)) {
            NoRoom();
            return false;
        }
        boneMoved = BoneEdited(pos, delLen, insLen, boneTouch, &boneLo, &boneHi);
    }
    WordsEdited(wa, wEnd, delta, CountRange(wa, wEnd + delta) - oldWords);
    /* keep the paragraph whose markup is shown pointing at the same text */
    if (g.revealStart > pos) {
        if (g.revealStart >= pos + delLen)
            g.revealStart += delta;
        else
            g.revealStart = ParaStart(pos);
    }
    if (g.dotPara > pos) {
        if (g.dotPara >= pos + delLen)
            g.dotPara += delta;
        else
            g.dotPara = -1;
    }
    /* the open footnote: its "^" moves with the text, or it's gone */
    if (g.fnOpen >= pos) {
        if (g.fnOpen >= pos + delLen)
            g.fnOpen += delta;
        else
            g.fnOpen = -1;
    }
    /* and the paragraph the card's note rides under */
    if (g.rideStart > pos) {
        if (g.rideStart >= pos + delLen)
            g.rideStart += delta;
        else
            g.rideStart = ParaStart(pos);
    }
    if (g.ridePara > pos) {
        if (g.ridePara >= pos + delLen)
            g.ridePara += delta;
        else
            g.ridePara = -2;
    }
    if (boneMoved)
        WordsRecount();                 /* the boneyard changed: words and */
    if (bulk) {
        g.fnRenumber = false;           /* (BulkEnd draws everything) */
        g.selStart = g.selEnd = g.anchor = newCaret;
        g.goalValid = false;
        g.dirty = true;
        g.lastEditTick = TickCount();
        g.wordsDirty = true;
        return true;
    }
    newCount = LayoutCommit(L0, L1, paraStart, pos + insLen, delta);
    if (boneMoved && newCount >= 0) {
        /* ...and the kinds of the lines it took in or let out, which may
           be far from the edit (BulkEnd lays out all) */
        long a, b;
        LayoutPrepare(boneLo, boneHi - boneLo, &a, &b);
        if (LayoutCommit(a, b, LineStart(a), boneHi, 0) < 0)
            newCount = -1;
    }
    g.selStart = g.selEnd = g.anchor = newCaret;
    g.goalValid = false;

    if (newCount < 0 || boneMoved) {
        if (newCount < 0)
            LayoutAll();
        if (boneMoved)                  /* the same text at the top */
            g.top = LineOfPos(topPos >= pos + delLen ? topPos + delta : topPos);
        if (g.top > MaxTop())
            g.top = MaxTop();
        DrawAll();
    } else {
        first = L0;
        last = L0 + newCount - 1;
        if (haveSnap && !markup) {
            /* skip unchanged lines before the edit... */
            i = 0;
            while (i < oldCount && i < newCount &&
                   snap[i].start + snap[i].len < pos &&
                   SameLine(&snap[i], &g.lines[L0 + i], 0))
                i++;
            first = L0 + i;
            /* ...and after it, when the line count didn't change */
            if (newCount == oldCount) {
                j = 0;
                while (j < oldCount - i &&
                       snap[oldCount - 1 - j].start >= pos + delLen &&
                       SameLine(&snap[oldCount - 1 - j], &g.lines[L0 + newCount - 1 - j], delta))
                    j++;
                last = L0 + newCount - 1 - j;
            }
        }
        /* without the old lines, a change of height can't be told */
        Boolean toEnd = newCount != oldCount || !haveSnap || LayoutTouchedChapter();
        short exposeY = g.textRect.bottom;

        if (g.top > MaxTop()) {
            g.top = MaxTop();
            first = g.top;
            toEnd = true;               /* redraw everything below */
        } else if (haveSnap && !LayoutTouchedChapter() && L0 >= g.top) {
            /* The paragraph grew or shrank (more lines or fewer, or the same
               lines with new spacing, as when a quote becomes a scene
               break): the text after it is unchanged, so slide it rather
               than redraw it. */
            short oldH = 0, newH = 0, y0 = LineTopY(L0);
            for (i = 0; i < oldCount; i++)
                oldH += snap[i].height;
            for (i = 0; i < newCount; i++)
                newH += g.lines[L0 + i].height;
            if (oldH != newH && y0 < g.textRect.bottom) {
                exposeY = ShiftBelow(y0 + oldH, newH - oldH);
                first = L0;
                last = L0 + newCount - 1;
                toEnd = false;
            }
        }
        if (g.batch) {
            /* remember what needs drawing; EndBatch draws it once */
            if (!g.pendAny || first < g.pendFrom)
                g.pendFrom = first;
            if (!g.pendAny || last > g.pendTo)
                g.pendTo = last;
            if (!g.pendAny || exposeY < g.pendExposeY)
                g.pendExposeY = exposeY;
            if (toEnd)
                g.pendToEnd = true;
            g.pendAny = true;
        } else if (toEnd)
            DrawLinesFrom(first);
        else {
            DrawLineRange(first, last);
            if (exposeY < g.textRect.bottom)
                DrawBand(exposeY, g.textRect.bottom);
        }
    }
    if (g.fnRenumber) {
        /* a footnote came or went: the numbers after it change (their room
           doesn't, so the lines stay as they are) */
        g.fnRenumber = false;
        first = L0 > g.top ? L0 : g.top;
        if (g.batch) {
            if (!g.pendAny || first < g.pendFrom)
                g.pendFrom = first;
            if (!g.pendAny)
                g.pendTo = first;
            if (!g.pendAny)
                g.pendExposeY = g.textRect.bottom;
            g.pendToEnd = true;
            g.pendAny = true;
        } else
            DrawLinesFrom(first);
    }

    g.dirty = true;
    g.lastEditTick = TickCount();
    g.wordsDirty = true;
    if (!g.batch)
        UpdateScrollbar();
    return true;
}

Boolean EditReplace(long pos, long delLen, const unsigned char *ins, long insLen,
                    long newCaret, Boolean typing)
{
    if (g.readOnly) {               /* Nova Help */
        SysBeep(10);
        return false;
    }
    if (g.omni && OmniProtected(pos, delLen)) {
        if (typing && delLen <= 1)      /* a key in a title: a beep will do */
            SysBeep(10);
        else
            ErrorAlert("In the omnibus, a book's title can't be changed, and a change "
                       "can't reach from one book into the next. Make it in each book, "
                       "or rename a book in the Library.", 0);
        return false;
    }
    /* the room first: once a change is on the undo list it must be made,
       or Undo would take out text that was never put in */
    if (insLen > delLen && !BufReserve(insLen - delLen)) {
        NoRoom();
        return false;
    }
    Record(pos, delLen, ins, insLen, typing);
    return EditRaw(pos, delLen, ins, insLen, newCaret);
}

/* The whole text made t: a book just made being filled. Nothing to undo
   back to, so no copy is kept for Undo (it would be the whole book's). */
Boolean EditFill(const unsigned char *t, long n)
{
    if (!BufReserve(n)) {
        NoRoom();
        return false;
    }
    UndoClear();
    return EditRaw(0, BufLen(), t, n, 0);
}

/* How many text edits the last step of the list makes. */
static long GroupSize(const UndoRec *a, long n)
{
    long k = 0, i = n - 1, grp = a[n - 1].group;
    for (; i >= 0 && a[i].group == grp; i--)
        if (!a[i].side)
            k++;
    return k;
}

void EdUndo(void)
{
    long grp, selA = 0, selB = 0;
    UndoRec r;
    Boolean ok, any = false;

    if (g.nUndo == 0)
        return;
    g.typingOpen = false;
    grp = g.undo[g.nUndo - 1].group;
    if (GroupSize(g.undo, g.nUndo) > kBulk)
        BulkBegin();
    while (g.nUndo > 0 && g.undo[g.nUndo - 1].group == grp) {
        r = g.undo[--g.nUndo];
        if (r.side)
            ok = LooseRaw(r.pos, r.insLen, RecDel(&r), r.delLen);
        else
            ok = EditRaw(r.pos, r.insLen, RecDel(&r), r.delLen, r.pos + r.delLen);
        if (!ok) {              /* no memory: it is still to be undone */
            g.nUndo++;
            if (!any) {
                BulkEnd();
                return;
            }
            break;
        }
        any = true;
        selA = r.selA;
        selB = r.selB;
        if (!PushRec(&g.redo, &g.nRedo, &g.redoCap, &r))
            FreeRec(&r);
    }
    BulkEnd();
    if (selB > BufLen())
        selB = BufLen();
    if (selA > selB)
        selA = selB;
    SetSel(selA, selB);
    g.anchor = selA;
    EnsureVisible(selB);
    DrawStatus(false);
}

void EdRedo(void)
{
    long grp, caret = g.selStart;
    UndoRec r;

    if (g.nRedo == 0)
        return;
    g.typingOpen = false;
    grp = g.redo[g.nRedo - 1].group;
    if (GroupSize(g.redo, g.nRedo) > kBulk)
        BulkBegin();
    while (g.nRedo > 0 && g.redo[g.nRedo - 1].group == grp) {
        r = g.redo[--g.nRedo];
        if (r.side) {
            if (!LooseRaw(r.pos, r.delLen, RecIns(&r), r.insLen)) {
                g.nRedo++;              /* no memory: still to be redone */
                break;
            }
        } else {
            if (!EditRaw(r.pos, r.delLen, RecIns(&r), r.insLen, r.pos + r.insLen)) {
                g.nRedo++;
                break;
            }
            caret = r.pos + r.insLen;
        }
        if (!PushRec(&g.undo, &g.nUndo, &g.undoCap, &r))
            FreeRec(&r);
    }
    BulkEnd();
    SetSel(caret, caret);
    EnsureVisible(caret);
    DrawStatus(false);
}

/* ---------------------------------------------------------------- words */

static Boolean IsWordCh(unsigned char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return true;
    if (c == '\'' || c == 0xD5)
        return true;
    if (c >= 0x80) {
        switch (c) {
        case 0xA5: case 0xC7: case 0xC8: case 0xC9: case 0xCA:
        case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xD4: case 0xE1:
            return false;
        }
        return true;
    }
    return false;
}

static long WordLeft(long p)
{
    while (p > 0 && !IsWordCh(BufAt(p - 1)))
        p--;
    while (p > 0 && IsWordCh(BufAt(p - 1)))
        p--;
    return p;
}

static long WordRight(long p)
{
    long len = BufLen();
    while (p < len && !IsWordCh(BufAt(p)))
        p++;
    while (p < len && IsWordCh(BufAt(p)))
        p++;
    return p;
}

/* ---------------------------------------------------------------- keys */

static void Collapse(long p)
{
    SetSel(p, p);
    g.anchor = p;
}

/* ---------------------------------------------------------------- batching */

/* Keys that only edit text (no scrolling or selection moves), which can be
   applied in a batch before the screen is brought up to date. */
Boolean IsTextKey(unsigned char c)
{
    return c >= 0x20 || c == 0x08 || c == CR || c == 0x03;
}

void BeginBatch(void)
{
    g.batch = true;
    g.pendAny = g.pendToEnd = false;
}

void EndBatch(void)
{
    g.batch = false;
    if (g.pendAny) {
        if (g.pendFrom < g.top)
            g.pendFrom = g.top;
        if (g.pendToEnd)
            DrawLinesFrom(g.pendFrom);
        else {
            DrawLineRange(g.pendFrom, g.pendTo);
            if (g.pendExposeY < g.textRect.bottom)
                DrawBand(g.pendExposeY, g.textRect.bottom);
        }
        g.pendAny = false;
    }
    UpdateScrollbar();
    EnsureVisible(g.selEnd);
    ResetBlink();
    DrawStatus(false);
}

static void AfterEdit(void)
{
    if (g.batch)
        return;                     /* EndBatch catches up */
    EnsureVisible(g.selEnd);
    ResetBlink();
    DrawStatus(false);
}

static Boolean Opening(unsigned char prev)
{
    switch (prev) {
    case CR: case ' ': case '\t': case 0xCA: case '(': case '[': case '{':
    case '<': case 0xD0: case 0xD1: case 0xD2: case 0xD4:
        return true;
    }
    return false;
}

/* The text just before the insertion point as it will read once the run is
   in: the document up to `start`, then out[0..k). d = 1 is the last char. */
static int BackCh(long start, const unsigned char *out, long k, long d)
{
    if (d <= k)
        return out[k - d];
    if (start - (d - k) < 0)
        return -1;
    return BufAt(start - (d - k));
}

/* Drop the last d chars of that text, reaching into the document if needed. */
static void BackDrop(long *start, long *del, long *k, long d)
{
    if (d <= *k) {
        *k -= d;
    } else {
        d -= *k;
        *k = 0;
        *start -= d;
        *del += d;
    }
}

/* Whether that text is inside a card's note, "<!-- ... -->", or just
   starting or ending one: its hyphens stay hyphens. */
static Boolean InNote(long start, const unsigned char *out, long k)
{
    long d;
    int c;
    for (d = 1; (c = BackCh(start, out, k, d)) >= 0 && c != CR; d++) {
        if (c == '>' && BackCh(start, out, k, d + 1) == '-' && BackCh(start, out, k, d + 2) == '-')
            return false;               /* that one has ended */
        if (c == '<' && d >= 3 && BackCh(start, out, k, d - 1) == '!' &&
            BackCh(start, out, k, d - 2) == '-')
            return true;
    }
    return false;
}

/* The curly quote for a straight one typed there. Past the marks of bold
   and italics, it's the character before that counts: *"Stop!"* */
static unsigned char Quote(long start, const unsigned char *out, long k, Boolean dbl)
{
    unsigned char open = dbl ? 0xD2 : 0xD4, close = open + 1;
    long d = 1;
    int c, after;
    Boolean letter;

    while ((c = BackCh(start, out, k, d)) == '*' || c == '_')
        d++;
    if (c == 0xD0 || c == 0xD1) {
        /* after a dash: the end of "But--" if one is open in the paragraph */
        after = 0;
        for (d++; (c = BackCh(start, out, k, d)) >= 0 && c != CR; d++) {
            if (c == open)
                return close;
            letter = ((after | 0x20) >= 'a' && (after | 0x20) <= 'z') ||
                     (after >= 0x80 && after <= 0x9F);
            if (c == close && (dbl || !letter))     /* not "don't" */
                return open;
            after = c;
        }
        return open;
    }
    return Opening(c < 0 ? CR : c) ? open : close;
}

static Boolean CaseLetter(unsigned char c);

/* A space typed after "word ": does the first become a full stop? After a
   letter or digit, past any closing quote, bracket or mark of bold and
   italics; not in a title, nor where a sentence has ended already. */
static Boolean SpaceStop(long start, const unsigned char *out, long k)
{
    long d = 2, s = ParaStart(start);
    short pre;
    int c, kind;

    while ((c = BackCh(start, out, k, d)) == '*' || c == '_' || c == ')' || c == ']' ||
           c == 0xD3 || c == 0xD5)
        d++;
    if (!((c >= '0' && c <= '9') || (c > 0 && CaseLetter((unsigned char)c))))
        return false;
    kind = ParaKind(s, ParaEnd(start), &pre);
    return kind != PK_H1 && kind != PK_H2 && kind != PK_H3 && kind != PK_BOOK;
}

static void ScriptReturn(Boolean plain);
static Boolean FootLeave(void);
static void ScriptTab(int dir);
static unsigned char CaseOf(unsigned char c, Boolean up);

#define RUN_MAX 256

/* A script: offer the rest of a speaker's name being typed (ScriptGhost) */
static void GhostUpdate(void)
{
    Str255 r;
    if (g.script && !g.readOnly && g.selStart == g.selEnd && ScriptGhost(g.selStart, r))
        ViewSetGhost(g.selStart, r);
}

/* Type a run of plain characters as one edit, applying the smart quote,
   dash, ellipsis and full stop rules as if each had been typed in turn. */
void EdTypeRun(const unsigned char *s, short n)
{
    unsigned char out[RUN_MAX + 4];
    long start, del, k;
    short i;
    int p1;
    Boolean caps;

    while (n > RUN_MAX) {
        EdTypeRun(s, RUN_MAX);
        s += RUN_MAX;
        n -= RUN_MAX;
    }
    if (n <= 0)
        return;
    ViewDropGhost();                    /* (its line is drawn again) */
    start = g.selStart;
    del = g.selEnd - g.selStart;
    k = 0;
    /* a script's speaker, scene heading or transition: in capitals */
    caps = g.script && ScriptCaps(ParaStart(start), ParaEnd(start + del));
    for (i = 0; i < n; i++) {
        unsigned char c = s[i];
        if (caps)
            c = CaseOf(c, true);
        /* dashes and ellipses don't join onto a replaced selection */
        Boolean join = k > 0 || del == 0;
        if (g.smart && !g.script) {     /* scripts are typed plain */
            p1 = BackCh(start, out, k, 1);
            if (c == '"') {
                c = Quote(start, out, k, true);
            } else if (c == '\'') {
                c = Quote(start, out, k, false);
            } else if (join && c == '-' && p1 == '-') {
                if (BackCh(start, out, k, 2) != '-' && !InNote(start, out, k)) {
                    BackDrop(&start, &del, &k, 1);
                    c = 0xD1;
                }
            } else if (join && c == '-' && p1 == 0xD1 && ParaEnd(start + del) == start + del &&
                       ((p1 = BackCh(start, out, k, 2)) == CR || p1 < 0)) {
                /* a third hyphen alone on its line: "---", a scene break */
                BackDrop(&start, &del, &k, 1);
                out[k++] = '-';
                out[k++] = '-';
            } else if (join && c == '.' && p1 == '.' && BackCh(start, out, k, 2) == '.') {
                BackDrop(&start, &del, &k, 2);
                c = 0xC9;
            } else if (join && c == ' ' && p1 == ' ' && SpaceStop(start, out, k)) {
                BackDrop(&start, &del, &k, 1);
                out[k++] = '.';
            }
        }
        out[k++] = c;
    }
    EditReplace(start, del, out, k, start + k, true);
    GhostUpdate();
    ObscureCursor();
    AfterEdit();
}

/* One Enter: new paragraph. Two: scene break (***). Three: new chapter (#).
   In a list, quote or verse, Enter continues it; Enter on an empty item
   ends it (in verse: the first ends the stanza and starts another, the
   second ends the verse). Shift-Enter starts a flush paragraph ("^ "), or in verse goes
   on with it as Enter does. */
static void DoReturn(Boolean plain)
{
    long pos, ps, pe, pps, n, i;
    short pre, ppre;
    int kind, pk;
    unsigned char mk[64];

    if (g.script) {                     /* (it may keep the selection) */
        ScriptReturn(plain);
        return;
    }
    if (FootLeave())                    /* Return in a footnote shuts it */
        return;
    if (g.selStart != g.selEnd)
        EditReplace(g.selStart, g.selEnd - g.selStart, NULL, 0, g.selStart, true);
    pos = g.selStart;
    ps = ParaStart(pos);
    pe = ParaEnd(pos);
    kind = ParaKind(ps, pe, &pre);

    if (plain && (kind == PK_BODY || kind == PK_FLUSH || kind == PK_EMPTY) && pos >= ps + pre) {
        if (ps == pe) {                 /* an empty paragraph becomes the flush one */
            EditReplace(pos, 0, (const unsigned char *)"^ ", 2, pos + 2, true);
            return;
        }
        mk[0] = CR;
        mk[1] = '^';
        mk[2] = ' ';
        EditReplace(pos, 0, mk, 3, pos + 3, true);
        return;
    }

    if (ps == pe) {
        if (ps > 0) {
            pps = ParaStart(ps - 1);
            pk = ParaKind(pps, ps - 1, &ppre);
            if (pk == PK_BREAK) {
                /* third Return: the scene break becomes a chapter heading,
                   with the caret ready for its title */
                EditReplace(pps, ps - pps, (const unsigned char *)"# ", 2, pps + 2, true);
                return;
            }
            if (pk == PK_H1 || pk == PK_H2 || pk == PK_H3)
                return;
        }
        EditReplace(pos, 0, (const unsigned char *)"***\r", 4, pos + 4, true);
        return;
    }

    if ((kind == PK_LIST || kind == PK_QUOTE || kind == PK_POEM || kind == PK_FLUSH) &&
        pos >= ps + pre) {
        if (pe - ps == pre) {
            if (kind == PK_POEM && ps > 0) {
                pk = ParaKind(ParaStart(ps - 1), ps - 1, &ppre);
                if (pk == PK_POEM) {
                    /* an empty line of verse: a stanza's end, and a new
                       line of verse after it */
                    mk[0] = CR;
                    mk[1] = '|';
                    mk[2] = ' ';
                    EditReplace(ps, pre, mk, 3, ps + 3, true);
                    return;
                }
                if (pk == PK_EMPTY) {
                    /* again, straight after: the verse ends, the caret
                       back in the line between, for what comes next */
                    EditReplace(ps - 1, pre + 1, NULL, 0, ps - 1, true);
                    return;
                }
            }
            EditReplace(ps, pre, NULL, 0, ps, true);    /* empty item ends the list */
            return;
        }
        if (kind == PK_FLUSH) {         /* ordinary text after it */
            mk[0] = CR;
            EditReplace(pos, 0, mk, 1, pos + 1, true);
            return;
        }
        if (kind == PK_POEM) {          /* the next line of verse */
            mk[0] = CR;
            mk[1] = '|';
            mk[2] = ' ';
            EditReplace(pos, 0, mk, 3, pos + 3, true);
            return;
        }
        n = 0;
        mk[n++] = CR;
        for (i = ps; kind == PK_LIST && BufAt(i) == ' '; i++)
            mk[n++] = ' ';              /* a list inside a list */
        if (kind == PK_LIST && BufAt(i) >= '0' && BufAt(i) <= '9') {
            long num = 0;
            Str255 ns;
            for (; i < pe && BufAt(i) >= '0' && BufAt(i) <= '9'; i++)
                num = num * 10 + (BufAt(i) - '0');
            NumToString(num + 1, ns);
            memcpy(mk + n, ns + 1, ns[0]);
            n += ns[0];
            mk[n++] = BufAt(i);         /* '.' or ')' */
            mk[n++] = ' ';
        } else {
            for (; i < ps + pre && n < (long)sizeof(mk); i++)
                mk[n++] = BufAt(i);
        }
        EditReplace(pos, 0, mk, n, pos + n, true);
        return;
    }

    mk[0] = CR;
    EditReplace(pos, 0, mk, 1, pos + 1, true);
}

static void Backspace(Boolean word)
{
    long p = g.selStart, a;
    if (g.selStart != g.selEnd) {
        EditReplace(g.selStart, g.selEnd - g.selStart, NULL, 0, g.selStart, true);
        return;
    }
    if (p == 0)
        return;
    a = word ? WordLeft(p) : p - 1;
    EditReplace(a, p - a, NULL, 0, a, true);
}

static void ForwardDelete(Boolean word)
{
    long p = g.selStart, b;
    if (g.selStart != g.selEnd) {
        EditReplace(g.selStart, g.selEnd - g.selStart, NULL, 0, g.selStart, true);
        return;
    }
    if (p >= BufLen())
        return;
    b = word ? WordRight(p) : p + 1;
    EditReplace(p, b - p, NULL, 0, p, true);
}

static long LineEndPos(long li)
{
    TLine *L = &g.lines[li];
    long e = LineStart(li) + L->len;
    if (!(L->flags & LF_LAST) && L->len > 0 && BufAt(e - 1) == ' ')
        e--;
    return e;
}

/* Whether the character at p is a mark that is hidden, and takes no room */
static Boolean HiddenAt(long p)
{
    long s = ParaStart(p), e = ParaEnd(p);
    ParaInfo *pi;
    if (p < 0 || p >= e)
        return false;
    pi = GetPara(s, e);
    return p < pi->end && (pi->st[p - s] & ST_HIDE) && pi->st[p - s] != ST_FNCALL;
}

/* Left or Right: past one character that shows, and the hidden marks on the
   way to it, where the caret would seem to stand still. */
static long StepBy(long p, short d)
{
    long len = BufLen();
    if (d > 0) {
        while (p < len && HiddenAt(p))
            p++;
        return p < len ? p + 1 : len;
    }
    while (p > 0 && HiddenAt(p - 1))
        p--;
    return p > 0 ? p - 1 : 0;
}

static void Arrow(unsigned char c, short mods)
{
    Boolean shift = (mods & shiftKey) != 0;
    Boolean opt = (mods & optionKey) != 0;
    Boolean cmd = (mods & cmdKey) != 0;
    long len = BufLen(), p, np, li;

    CloseTyping();
    if (shift)
        p = (g.anchor == g.selStart) ? g.selEnd : g.selStart;
    else if (c == 0x1C || c == 0x1E)
        p = g.selStart;
    else
        p = g.selEnd;

    if (!shift && g.selStart != g.selEnd && (c == 0x1C || c == 0x1D)) {
        Collapse(p);
        EnsureVisible(p);
        return;
    }

    /* the lines next to the caret's may still be placeholders */
    LayoutAround(p, g.textRect.bottom - g.textRect.top);
    li = LineOfPos(p);
    switch (c) {
    case 0x1C:
        np = cmd ? LineStart(li) : opt ? WordLeft(p) : StepBy(p, -1);
        g.goalValid = false;
        break;
    case 0x1D:
        np = cmd ? LineEndPos(li) : opt ? WordRight(p) : StepBy(p, 1);
        g.goalValid = false;
        break;
    case 0x1E:
        if (cmd || li == 0) {
            np = 0;
            g.goalValid = false;
            break;
        }
        if (!g.goalValid) {
            g.goalX = XOfPos(li, p);
            g.goalValid = true;
        }
        np = PosAtX(li - 1, g.goalX);
        break;
    default:
        if (cmd || li >= g.nLines - 1) {
            np = len;
            g.goalValid = false;
            break;
        }
        if (!g.goalValid) {
            g.goalX = XOfPos(li, p);
            g.goalValid = true;
        }
        np = PosAtX(li + 1, g.goalX);
        break;
    }

    if (shift) {
        Boolean keep = g.goalValid;
        long anchor = g.anchor;
        SetSel(anchor < np ? anchor : np, anchor < np ? np : anchor);
        g.anchor = anchor;
        g.goalValid = keep;
    } else {
        Boolean keep = g.goalValid;
        Collapse(np);
        g.goalValid = keep;
    }
    EnsureVisible(np);
    DrawStatus(false);
}

void EdKey(unsigned char c, unsigned char code, short mods)
{
    (void)code;
    if (!g.win)
        return;
    if (g.script) {
        long gp;
        Str255 gr;
        /* the name offered: Return, Tab or Right Arrow takes it (Return
           then goes on to the speech); any other key leaves it, Esc too */
        if ((c == CR || c == 0x03 || c == '\t' || c == 0x1D) &&
            !(mods & (shiftKey | optionKey)) && ViewGhost(&gp, gr)) {
            ViewDropGhost();
            EditReplace(gp, 0, gr + 1, gr[0], gp + gr[0], true);
            if (c == CR || c == 0x03)
                DoReturn(false);
            ObscureCursor();
            AfterEdit();
            return;
        }
        ViewClearGhost();
    }
    switch (c) {
    case 0x1C: case 0x1D: case 0x1E: case 0x1F:
        Arrow(c, mods);
        return;
    case 0x01:  ScrollTo(0);                    return;   /* home */
    case 0x04:  ScrollTo(MaxTop());             return;   /* end */
    case 0x0B:  ScrollBy(-PageLines());         return;   /* page up */
    case 0x0C:  ScrollBy(PageLines());          return;   /* page down */
    case 0x08:
        Backspace((mods & optionKey) != 0);
        GhostUpdate();
        break;
    case 0x7F:
        ForwardDelete((mods & optionKey) != 0);
        break;
    case CR:
    case 0x03:
        DoReturn((mods & shiftKey) != 0);
        break;
    case '\t':                          /* a script: the line's kind */
        if (!g.script || g.readOnly)
            return;
        ScriptTab((mods & shiftKey) ? -1 : 1);
        break;
    default:
        if (c < 0x20)
            return;                 /* tab, escape, function keys */
        EdTypeRun(&c, 1);
        return;
    }
    ObscureCursor();
    AfterEdit();
}

/* ---------------------------------------------------------------- mouse */

static void UnitRange(long p, int unit, long *a, long *b)
{
    long len = BufLen();
    *a = *b = p;
    if (unit == 2) {
        while (*a > 0 && IsWordCh(BufAt(*a - 1)))
            (*a)--;
        while (*b < len && IsWordCh(BufAt(*b)))
            (*b)++;
        if (*a == *b && *b < len && BufAt(*b) != CR)
            (*b)++;
    } else if (unit >= 3) {
        *a = ParaStart(p);
        *b = ParaEnd(p);
        if (*b < len)
            (*b)++;
    }
}

void EdClick(Point pt, short mods, unsigned long when)
{
    static unsigned long lastWhen;
    static Point lastPt;
    static int clicks;
    long li, pos, A, B, a2, b2, sa, sb;
    Point p;

    ViewClearGhost();

    if (when - lastWhen <= GetDblTime() &&
        abs(pt.h - lastPt.h) < 5 && abs(pt.v - lastPt.v) < 5)
        clicks++;
    else
        clicks = 1;
    lastPt = pt;

    CloseTyping();
    g.goalValid = false;

    li = LineAtPoint(pt);
    pos = PosAtX(li, pt.h);
    if ((mods & shiftKey) && clicks == 1) {
        A = B = g.anchor;
    } else {
        UnitRange(pos, clicks, &A, &B);
    }
    UnitRange(pos, clicks, &a2, &b2);
    sa = A < a2 ? A : a2;
    sb = B > b2 ? B : b2;
    SetSel(sa, sb);

    while (StillDown()) {
        GetMouse(&p);
        if (p.v < g.textRect.top)
            ScrollBy(-1);
        else if (p.v > g.textRect.bottom)
            ScrollBy(1);
        if (p.v < g.textRect.top && g.top == 0)
            pos = 0;
        else if (p.v > g.textRect.bottom && g.top >= MaxTop())
            pos = BufLen();
        else
            pos = PosAtX(LineAtPoint(p), p.h);
        UnitRange(pos, clicks, &a2, &b2);
        sa = A < a2 ? A : a2;
        sb = B > b2 ? B : b2;
        if (sa != g.selStart || sb != g.selEnd)
            SetSel(sa, sb);
    }
    g.anchor = (pos >= A) ? A : B;
    lastWhen = TickCount();
    DrawStatus(false);
}

/* ---------------------------------------------------------------- clipboard */

/* Copies the selection; false (after a message) if there's no memory. */
Boolean EdCopy(void)
{
    long n = g.selEnd - g.selStart;
    unsigned char *p;
    Handle temp;
    OSErr err;
    if (n <= 0)
        return false;
    p = (unsigned char *)BigNew(n, &temp);
    if (!p) {
        ErrorAlert("There isn't enough memory to copy that much text.", 0);
        return false;
    }
    BufCopy(g.selStart, n, p);
    if (g.omni) {                   /* a book title's mark stays behind */
        long i, k = 0;
        for (i = 0; i < n; i++)
            if (p[i] != kBookMark)
                p[k++] = p[i];
        n = k;
    }
    err = (OSErr)ZeroScrap();
    if (!err)
        err = (OSErr)PutScrap(n, 'TEXT', (Ptr)p);
    BigFree(p, temp);
    if (err) {
        ErrorAlert(err == memFullErr
                   ? "There isn't enough memory to copy that much text."
                   : "Nova couldn't copy that text.", err == memFullErr ? 0 : err);
        return false;
    }
    return true;
}

void EdClear(void)
{
    if (g.selStart == g.selEnd)
        return;
    CloseTyping();
    EditReplace(g.selStart, g.selEnd - g.selStart, NULL, 0, g.selStart, false);
    CloseTyping();
    AfterEdit();
}

void EdCut(void)
{
    if (g.selStart == g.selEnd)
        return;
    if (EdCopy())               /* if it couldn't be kept, it stays */
        EdClear();
}

void EdPaste(void)
{
    Handle h = NewHandle(0), temp;
    long off, n, i, m = 0;
    unsigned char *src, *dst;
    OSErr err;

    if (!h)
        return;
    n = GetScrap(h, 'TEXT', &off);
    if (n == memFullErr) {              /* too big for Nova's memory: borrow */
        DisposeHandle(h);
        h = TempNewHandle(0, &err);
        if (!h)
            h = NewHandle(0);
        if (!h)
            return;
        n = GetScrap(h, 'TEXT', &off);
    }
    if (n <= 0) {
        DisposeHandle(h);
        if (n < 0 && n != noTypeErr)    /* (memFullErr: too big to fetch) */
            ErrorAlert("There isn't enough memory to paste that much text. "
                       "Try giving Nova more memory in its Get Info window.", 0);
        return;
    }
    dst = (unsigned char *)BigNew(n, &temp);
    if (!dst) {
        DisposeHandle(h);
        ErrorAlert("There isn't enough memory to paste that much text. "
                   "Try giving Nova more memory in its Get Info window.", 0);
        return;
    }
    HLock(h);
    src = (unsigned char *)*h;
    for (i = 0; i < n; i++) {
        unsigned char c = src[i];
        if (c == '\n') {
            if (i > 0 && src[i - 1] == CR)
                continue;
            c = CR;
        } else if (c == '\t')
            c = ' ';
        else if (c < 0x20 && c != CR)
            continue;
        dst[m++] = c;
    }
    HUnlock(h);
    DisposeHandle(h);

    CloseTyping();
    SetWatch();
    EditReplace(g.selStart, g.selEnd - g.selStart, dst, m, g.selStart + m, false);
    CloseTyping();
    BigFree(dst, temp);
    InitCursor();
    AfterEdit();
}

void EdSelectAll(void)
{
    CloseTyping();
    SetSel(0, BufLen());
    g.anchor = 0;
    DrawStatus(false);
}

/* ---------------------------------------------------------------- find */

/* Find takes small and capital letters as the same, accented ones too, and
   curly quotation marks and apostrophes as straight ones. */
static unsigned char fold[256];

static void MakeFold(void)
{
    static const unsigned char caps[] = {   /* a capital, its small letter */
        0x80, 0x8A, 0x81, 0x8C, 0x82, 0x8D, 0x83, 0x8E, 0x84, 0x96,
        0x85, 0x9A, 0x86, 0x9F, 0xAE, 0xBE, 0xAF, 0xBF, 0xCB, 0x88,
        0xCC, 0x8B, 0xCD, 0x9B, 0xCE, 0xCF, 0xD9, 0xD8, 0xE5, 0x89,
        0xE6, 0x90, 0xE7, 0x87, 0xE8, 0x91, 0xE9, 0x8F, 0xEA, 0x92,
        0xEB, 0x94, 0xEC, 0x95, 0xED, 0x93, 0xEE, 0x97, 0xEF, 0x99,
        0xF1, 0x98, 0xF2, 0x9C, 0xF3, 0x9E, 0xF4, 0x9D
    };
    short i;
    if (fold['a'])
        return;
    for (i = 0; i < 256; i++)
        fold[i] = (unsigned char)(i >= 'A' && i <= 'Z' ? i + 32 : i);
    for (i = 0; i < (short)sizeof(caps); i += 2)
        fold[caps[i]] = caps[i + 1];
    fold[0xD2] = fold[0xD3] = '"';
    fold[0xD4] = fold[0xD5] = '\'';
}

static unsigned char CaseOf(unsigned char c, Boolean up);
static Boolean CaseLetter(unsigned char c);

static Boolean WordChar(unsigned char c)
{
    return CaseLetter(c) || (c >= '0' && c <= '9');
}

/* Whether the find text is at p: letters folded unless Match capitals is
   on; with Whole words only, not inside a longer word. */
static Boolean MatchAt(long p)
{
    long i, n = g.findStr[0], len = BufLen();
    if (p + n > len)
        return false;
    for (i = 0; i < n; i++) {
        unsigned char c = BufAt(p + i), f = g.findStr[1 + i];
        if (fold[c] != fold[f])
            return false;
        if (g.findCase && c != f && fold[f] != '"' && fold[f] != '\'')
            return false;           /* (curly quotes still match straight ones) */
    }
    if (g.findWhole && ((p > 0 && WordChar(BufAt(p - 1)) && WordChar(g.findStr[1])) ||
                        (p + n < len && WordChar(BufAt(p + n)) && WordChar(g.findStr[n]))))
        return false;
    if (g.omni && BufAt(ParaStart(p)) == kBookMark)
        return false;               /* an omnibus' book title: not to be changed */
    return true;
}

/* The next match from start, round to it if need be: its place, or -1. */
/* The first place in [p, to) with a letter that folds to f, or to: the
   text in its two runs, either side of the gap */
static long NextLetter(long p, long to, unsigned char f)
{
    while (p < to) {
        long end = p < g.gapStart && g.gapStart < to ? g.gapStart : to;
        const unsigned char *b = g.buf + (p < g.gapStart ? 0 : g.gapEnd - g.gapStart);
        const unsigned char *q = b + p, *e = b + end;
        while (q < e && fold[*q] != f)
            q++;
        if (q < e)
            return q - b;
        p = end;
    }
    return to;
}

static long NextMatch(long start)
{
    long len = BufLen(), n = g.findStr[0], p;
    unsigned char f = fold[g.findStr[1]];
    int pass;

    for (pass = 0; pass < 2; pass++) {
        long from = pass ? 0 : start, to = pass ? start : len;
        if (to > len - n + 1)
            to = len - n + 1;
        for (p = from; (p = NextLetter(p, to, f)) < to; p++)
            if (MatchAt(p))
                return p;
    }
    return -1;
}

enum { fFind = 1, fCancel, fFindLabel, fFindText, fReplLabel, fReplText, fWhole, fCase, fReplAll };

static void SetCheck(DialogPtr d, short item, Boolean on)
{
    short type;
    Handle h;
    Rect box;
    GetDialogItem(d, item, &type, &h, &box);
    SetControlValue((ControlHandle)h, on);
}

/* Returns fFind, fReplAll or fCancel, with the strings and options set. */
static short AskFind(void)
{
    DialogPtr dlg = GetNewDialog(132, NULL, (WindowPtr)-1);
    short item, type;
    Handle fh, rh, ah;
    Rect box;

    if (!dlg)
        return fCancel;
    GetDialogItem(dlg, fFindText, &type, &fh, &box);
    SetDialogItemText(fh, g.findStr);
    GetDialogItem(dlg, fReplText, &type, &rh, &box);
    SetDialogItemText(rh, g.replStr);
    SetCheck(dlg, fWhole, g.findWhole);
    SetCheck(dlg, fCase, g.findCase);
    if (g.readOnly) {
        GetDialogItem(dlg, fReplAll, &type, &ah, &box);
        HiliteControl((ControlHandle)ah, 255);
    }
    SelectDialogItemText(dlg, fFindText, 0, 32767);
    SetDialogDefaultItem(dlg, fFind);
    SetDialogCancelItem(dlg, fCancel);
    ShowWindow(dlg);
    for (;;) {
        ModalDialog(NULL, &item);
        if (item == fWhole)
            SetCheck(dlg, fWhole, g.findWhole = !g.findWhole);
        else if (item == fCase)
            SetCheck(dlg, fCase, g.findCase = !g.findCase);
        else if (item == fFind || item == fCancel || item == fReplAll)
            break;
    }
    if (item != fCancel) {
        GetDialogItemText(fh, g.findStr);
        GetDialogItemText(rh, g.replStr);
    }
    LeavePort(dlg);
    DisposeDialog(dlg);
    return item != fCancel && g.findStr[0] > 0 ? item : fCancel;
}

static void Found(long p)
{
    CloseTyping();
    SetSel(p, p + g.findStr[0]);
    g.anchor = p;
    EnsureVisible(p);
    DrawStatus(false);
}

/* What goes in place of the match at p (n letters) into t: the replace
   text, with smart quotes if Smart Punctuation is on, and without
   Match capitals, following the match's capitals (Ada -> Mara, ADA ->
   MARA). Straight quotes curl as they would if typed there. Its length. */
static short Replacement(long p, short n, unsigned char *t)
{
    short m = g.replStr[0], i, letters = 0, caps = 0;
    unsigned char first = 0;

    memcpy(t, g.replStr + 1, m);
    for (i = 0; i < m; i++)         /* curled as if typed there */
        if (g.smart && !g.script && (t[i] == '\'' || t[i] == '"'))
            t[i] = Quote(p, t, i, t[i] == '"');
    if (g.findCase || !m)
        return m;
    for (i = 0; i < n; i++) {
        unsigned char c = BufAt(p + i);
        if (CaseLetter(c)) {
            if (!letters)
                first = c;
            letters++;
            if (CaseOf(c, false) != c)
                caps++;
        }
    }
    if (letters >= 2 && caps == letters) {
        for (i = 0; i < m; i++)
            t[i] = CaseOf(t[i], true);
    } else if (letters && CaseOf(first, false) != first) {
        for (i = 0; i < m && !CaseLetter(t[i]); i++)
            ;
        if (i < m)
            t[i] = CaseOf(t[i], true);
    }
    return m;
}

/* Replace All: every match, from the end so places hold, as one undo
   step. Returns how many, or -1 if there wasn't the memory to start (and
   nothing changed). *lost: the step couldn't be kept for Undo. */
static long ReplaceAll(Boolean *lost)
{
    long *hits = NULL, nHits = 0, cap = 0, p, len = BufLen(), n = g.findStr[0], i, done = 0;
    unsigned char f = fold[g.findStr[1]], t[256];
    short m;

    SetWatch();
    for (p = 0; (p = NextLetter(p, len - n + 1, f)) < len - n + 1; p++) {
        if (!MatchAt(p))
            continue;
        if (nHits == cap) {
            long *h = (long *)realloc(hits, (cap + 64) * sizeof(long));
            if (!h)
                break;
            hits = h;
            cap += 64;
        }
        hits[nHits++] = p;
        p += n - 1;                     /* matches don't overlap */
    }
    *lost = false;
    if (!nHits) {
        InitCursor();
        return 0;
    }
    /* the room first: the text may grow, and each match is an undo record */
    m = g.replStr[0];
    if ((m > n && !BufReserve(nHits * (m - n))) || !UndoRoom(nHits)) {
        free(hits);
        ErrorAlert("There isn't enough memory to replace all the matches. "
                   "Nothing was changed. Try giving Nova more memory in its "
                   "Get Info window.", 0);
        return -1;
    }
    CloseTyping();
    BeginBatch();
    if (nHits > kBulk)
        BulkBegin();
    UndoStep(true);
    for (i = nHits - 1; i >= 0; i--) {
        p = hits[i];
        m = Replacement(p, (short)n, t);
        if (!EditReplace(p, n, t, m, p + m, false))
            break;                      /* no memory for it */
        done++;
    }
    *lost = stepLost;
    UndoStep(false);
    BulkEnd();
    EndBatch();
    free(hits);
    EnsureVisible(g.selStart);          /* after the first one */
    InitCursor();
    return done;
}

void EdFind(Boolean again)
{
    long p;
    short what = fFind;

    if (!again || g.findStr[0] == 0) {
        what = AskFind();
        if (what == fCancel)
            return;
    }
    MakeFold();
    if (what == fReplAll) {
        char msg[200];
        Str255 num;
        Boolean lost = false;
        long k = g.readOnly ? 0 : ReplaceAll(&lost);
        if (k < 0)
            return;
        if (k == 0) {
            SysBeep(10);
            return;
        }
        NumToString(k, num);
        strcpy(msg, "Nova replaced ");
        strncat(msg, (char *)num + 1, num[0]);
        strcat(msg, k == 1 ? " match." : " matches.");
        if (lost)
            strcat(msg, " There wasn't enough memory to keep this for Undo, "
                        "so it can't be undone.");
        DrawPendingUpdates();
        NoteMessage(msg);
        return;
    }
    SetWatch();
    p = NextMatch(again ? g.selEnd : g.selStart);
    InitCursor();
    if (p < 0)
        SysBeep(10);
    else
        Found(p);
}

/* Edit > Replace & Find Again: the selection, if it is a match, becomes the
   replace text; then the next match is selected. */
void EdReplaceFind(void)
{
    long a = g.selStart, p;
    unsigned char t[256];
    short m;

    if (g.findStr[0] == 0 || g.readOnly)
        return;
    MakeFold();
    if (g.selEnd - a == g.findStr[0] && MatchAt(a)) {
        CloseTyping();
        m = Replacement(a, g.findStr[0], t);
        if (!EditReplace(a, g.findStr[0], t, m, a + m, false))
            return;
        SetSel(a + m, a + m);
        g.anchor = a + m;
    }
    SetWatch();
    p = NextMatch(g.selEnd);
    InitCursor();
    if (p < 0)
        SysBeep(10);
    else
        Found(p);
}

/* ---------------------------------------------------------------- chapters */

/* ---------------------------------------------------------------- notes

   A [[note]] marks a place to come back to: Insert Note puts one at the
   caret ("TK" selected, to type over) or wraps the selection in one; with
   the caret in a note's text it steps out past the note instead, back to
   writing. Next Note selects the next one, brackets and all, so typing
   replaces it. */

/* The note whose text holds pos (from its start through its end):
   [*a, *b) is its text, without the brackets. */
static Boolean NoteAt(long pos, long *a, long *b)
{
    long s = ParaStart(pos), e = ParaEnd(pos);
    ParaInfo *pi = GetPara(s, e);
    short k;
    for (k = 0; k < pi->nNotes; k++)
        if (s + pi->noteA[k] <= pos && pos <= s + pi->noteB[k]) {
            *a = s + pi->noteA[k];
            *b = s + pi->noteB[k];
            return true;
        }
    return false;
}

/* Out of the open footnote, just past its "]", so it shuts: true if the
   caret was in one */
static Boolean FootLeave(void)
{
    long ps;
    ParaInfo *pi;
    short k;
    if (g.fnOpen < 0 || g.selStart != g.selEnd)
        return false;
    ps = ParaStart(g.fnOpen);
    pi = GetPara(ps, ParaEnd(ps));
    for (k = 0; k < pi->nFoot; k++)
        if (ps + pi->footA[k] == g.fnOpen && g.selStart > g.fnOpen &&
            g.selStart <= ps + pi->footB[k]) {
            Collapse(ps + pi->footB[k] + 1);
            EnsureVisible(g.selStart);
            return true;
        }
    return false;
}

/* Book > Insert Footnote (Command-Shift-N, as in NEO): "^[]" at the caret,
   or after the words selected, with the caret inside, so it opens for its
   words; in an open footnote, back out past it. */
void InsertFootnote(void)
{
    long p = g.selEnd;
    CloseTyping();
    if (g.script) {
        SysBeep(10);
        return;
    }
    if (FootLeave())
        return;
    while (p > g.selStart && BufAt(p - 1) == CR)
        p--;                            /* (a triple-click takes the CR too) */
    EditReplace(p, 0, (const unsigned char *)"^[]", 3, p + 2, false);
}

void InsertNote(void)
{
    long a, b, i, p = g.selStart, n = g.selEnd - g.selStart;
    unsigned char *t;

    CloseTyping();
    if (n > 0) {
        /* a triple-click takes the paragraph's end too: leave that out. A
           placeholder can't cross paragraphs. */
        while (n > 0 && BufAt(p + n - 1) == CR)
            n--;
        for (i = 0; i < n && BufAt(p + i) != CR; i++)
            ;
        if (n == 0 || i < n) {
            SysBeep(10);
            return;
        }
    }
    if (n == 0 && NoteAt(p, &a, &b)) {
        Collapse(b + 2);
        EnsureVisible(b + 2);
        return;
    }
    if (n == 0) {
        if (!EditReplace(p, 0, (const unsigned char *)"[[TK]]", 6, p + 2, false))
            return;
        SetSel(p + 2, p + 4);
        g.anchor = p + 2;
    } else {
        t = (unsigned char *)malloc(n + 4);
        if (!t) {
            SysBeep(10);
            return;
        }
        t[0] = t[1] = '[';
        BufCopy(p, n, t + 2);
        t[n + 2] = t[n + 3] = ']';
        if (EditReplace(p, n, t, n + 4, p + n + 4, false))
            EnsureVisible(p + n + 4);
        free(t);
        return;
    }
    EnsureVisible(p + 2);
}

/* ---------------------------------------------------------------- emphasis

   Bold, Italic and Bold Italic from the context menu: the stars around
   the selection (or at its own ends) say what it has now: one is italic,
   two bold, three both. Bold Italic sets both, or takes both off if the
   text has both. One replace turns that on or off, so one Undo takes it
   back. Spaces at the ends of the selection stay outside the stars. */

static short StarRun(long pos, int dir, long lo, long hi)
{
    short k = 0;
    while (k < 3) {
        long p = dir < 0 ? pos - 1 - k : pos + k;
        if (p < lo || p >= hi || BufAt(p) != '*')
            break;
        k++;
    }
    return k;
}

void EdEmphasis(short which)
{
    long a = g.selStart, b = g.selEnd, len = BufLen(), i, n;
    short in, k, want;
    Boolean isBold, isItal;
    unsigned char *t;

    CloseTyping();
    while (a < b && (BufAt(a) == ' ' || BufAt(a) == CR))
        a++;
    while (b > a && (BufAt(b - 1) == ' ' || BufAt(b - 1) == CR))
        b--;
    for (i = a; i < b; i++)
        if (BufAt(i) == CR) {               /* stars don't cross paragraphs */
            SysBeep(10);
            return;
        }
    if (a == b) {
        SysBeep(10);
        return;
    }
    /* stars selected along with the text: look inside them */
    in = StarRun(a, 1, a, b);
    k = StarRun(b, -1, a, b);
    if (k < in)
        in = k;
    if (in > 0 && b - a > 2 * in) {
        a += in;
        b -= in;
    }
    k = StarRun(a, -1, 0, len);
    i = StarRun(b, 1, 0, len);
    if (i < k)
        k = i;
    isBold = k >= 2;
    isItal = k == 1 || k == 3;
    if (which == (kEmBold | kEmItalic))
        isBold = isItal = !(isBold && isItal);
    else if (which == kEmBold)
        isBold = !isBold;
    else
        isItal = !isItal;
    want = (isBold ? 2 : 0) + (isItal ? 1 : 0);

    n = b - a;
    t = (unsigned char *)malloc(n + 6);
    if (!t) {
        SysBeep(10);
        return;
    }
    for (i = 0; i < want; i++)
        t[i] = t[want + n + i] = '*';
    BufCopy(a, n, t + want);
    if (EditReplace(a - k, n + 2 * k, t, n + 2 * want, a - k + want + n, false)) {
        SetSel(a - k + want, a - k + want + n);
        g.anchor = a - k + want;
        EnsureVisible(g.selEnd);
    }
    free(t);
}

/* Underline: _underscores_ around the selection (Fountain's, and Nova's
   in a book),
   or taken away if it has them, as one undo step */
void EdUnderline(void)
{
    long a = g.selStart, b = g.selEnd, i, n;
    Boolean on;
    unsigned char *t;

    CloseTyping();
    while (a < b && (BufAt(a) == ' ' || BufAt(a) == CR))
        a++;
    while (b > a && (BufAt(b - 1) == ' ' || BufAt(b - 1) == CR))
        b--;
    for (i = a; i < b; i++)
        if (BufAt(i) == CR) {               /* underscores don't cross lines */
            SysBeep(10);
            return;
        }
    if (b - a > 2 && BufAt(a) == '_' && BufAt(b - 1) == '_') {
        a++;                                /* selected with its underscores */
        b--;
    }
    if (a == b) {
        SysBeep(10);
        return;
    }
    on = a > 0 && b < BufLen() && BufAt(a - 1) == '_' && BufAt(b) == '_';
    n = b - a;
    t = (unsigned char *)malloc(n + 2);
    if (!t) {
        SysBeep(10);
        return;
    }
    if (on) {
        BufCopy(a, n, t);
        if (EditReplace(a - 1, n + 2, t, n, a - 1 + n, false)) {
            SetSel(a - 1, a - 1 + n);
            g.anchor = a - 1;
        }
    } else {
        t[0] = t[n + 1] = '_';
        BufCopy(a, n, t + 1);
        if (EditReplace(a, n, t, n + 2, a + n + 1, false)) {
            SetSel(a + 1, a + 1 + n);
            g.anchor = a + 1;
        }
    }
    EnsureVisible(g.selEnd);
    free(t);
}

/* ---------------------------------------------------------------- case

   Case > Sentence case, lowercase, UPPERCASE from the context menu, on
   the selection, as one undo step. Letters beyond Mac Roman (shown as
   &#x142; codes) are left as they are. Sentence case keeps I (I'm, I'd)
   and the book's names (NameInBook, from Check Spelling's list) with their
   capitals, and gives one to the first letter of each sentence: at the
   selection's start if a sentence starts there, and after . ! ? and
   paragraph ends. */

static const unsigned char kUp[] = "\x80\x81\x82\x83\x84\x85\x86\xAE\xAF\xCB\xCC\xCD\xCE\xD9"
    "\xE5\xE6\xE7\xE8\xE9\xEA\xEB\xEC\xED\xEE\xEF\xF1\xF2\xF3\xF4";
static const unsigned char kLow[] = "\x8A\x8C\x8D\x8E\x96\x9A\x9F\xBE\xBF\x88\x8B\x9B\xCF\xD8"
    "\x89\x90\x87\x91\x8F\x92\x94\x95\x93\x97\x99\x98\x9C\x9E\x9D";

static unsigned char CaseOf(unsigned char c, Boolean up)
{
    const unsigned char *from = up ? kLow : kUp, *to = up ? kUp : kLow;
    short i;
    if (up ? (c >= 'a' && c <= 'z') : (c >= 'A' && c <= 'Z'))
        return c ^ 0x20;
    if (c >= 0x80)
        for (i = 0; from[i]; i++)
            if (from[i] == c)
                return to[i];
    return c;
}

static Boolean CaseLetter(unsigned char c)
{
    return CaseOf(c, true) != c || CaseOf(c, false) != c || c == 0xA7;   /* ß */
}

/* A letter beyond Mac Roman, up or down: Latin Extended-A (Polish,
   Czech, Turkish...), Greek and Cyrillic; others as they are. */
static unsigned long CaseOfU(unsigned long u, Boolean up)
{
    Boolean upper;
    if ((u >= 0x100 && u <= 0x137 && u != 0x130 && u != 0x131) ||
        (u >= 0x14A && u <= 0x177)) {
        upper = !(u & 1);
        return upper == up ? u : up ? u - 1 : u + 1;
    }
    if ((u >= 0x139 && u <= 0x148) || (u >= 0x179 && u <= 0x17E)) {
        upper = (u & 1) != 0;
        return upper == up ? u : up ? u - 1 : u + 1;
    }
    if (u >= 0x391 && u <= 0x3A9 && u != 0x3A2)
        return up ? u : u + 0x20;
    if (u >= 0x3B1 && u <= 0x3C9 && u != 0x3C2)
        return up ? u - 0x20 : u;
    if (u >= 0x410 && u <= 0x42F)
        return up ? u : u + 0x20;
    if (u >= 0x430 && u <= 0x44F)
        return up ? u - 0x20 : u;
    if (u >= 0x400 && u <= 0x40F)
        return up ? u : u + 0x50;
    if (u >= 0x450 && u <= 0x45F)
        return up ? u - 0x50 : u;
    return u;
}

/* The letter at t[i] (n bytes): its length, 0 if not a letter or digit.
   *u is its code if it is a &#x...; one, else 0. */
static short LetterAt(const unsigned char *t, long i, long n, unsigned long *u)
{
    short k;
    *u = 0;
    if (t[i] == '&' && (k = EntityAt(t + i, n - i, u)) != 0)
        return k;
    *u = 0;
    return CaseLetter(t[i]) || (t[i] >= '0' && t[i] <= '9') ? 1 : 0;
}

/* Whether a sentence starts at pos: only spaces, quotes, brackets and
   Markdown marks between it and a paragraph's start or . ! ? */
static Boolean SentenceAt(long pos)
{
    unsigned char c;
    while (pos > 0) {
        c = BufAt(pos - 1);
        if (c == CR || c == '.' || c == '!' || c == '?')
            return true;
        if (c != ' ' && c != '\t' && c != '"' && c != '\'' && c != '*' && c != '_' &&
            c != '(' && c != '[' && c != '#' && c != '>' && c != '-' && (c < 0xD2 || c > 0xD5))
            return false;
        pos--;
    }
    return true;
}

void EdCase(short how)
{
    long a = g.selStart, b = g.selEnd, n = b - a, m = 0, i, j, p;
    unsigned char *t, *o, w[64];
    unsigned long u;
    short k, wn, nu;
    Boolean cap, plain, up;

    if (a == b || g.readOnly) {
        SysBeep(10);
        return;
    }
    CloseTyping();
    t = (unsigned char *)malloc(n + 1);
    o = (unsigned char *)malloc(2 * n + 16);   /* &#321; comes out as &#x141;, a byte longer */
    if (!t || !o) {
        if (t) free(t);
        if (o) free(o);
        SysBeep(10);
        return;
    }
    BufCopy(a, n, t);
    if (how == kCaseSentence)
        BookNames();
    cap = SentenceAt(a);
    for (i = 0; i < n; ) {
        k = LetterAt(t, i, n, &u);
        if (!k) {
            if (t[i] == CR || t[i] == '.' || t[i] == '!' || t[i] == '?')
                cap = true;
            o[m++] = t[i++];
            continue;
        }
        /* a word: letters (codes too), digits, and ' - inside it */
        plain = true;
        for (j = i; j < n; ) {
            k = LetterAt(t, j, n, &u);
            if (k) {
                if (u)
                    plain = false;
                j += k;
            } else if ((t[j] == '\'' || t[j] == 0xD5 || t[j] == '-') && j + 1 < n &&
                       LetterAt(t, j + 1, n, &u))
                j++;
            else
                break;
        }
        if (how == kCaseSentence && (t[i] == 'I' || t[i] == 'i') &&
            (j - i == 1 || t[i + 1] == '\'' || t[i + 1] == 0xD5)) {
            o[m++] = 'I';                           /* I, I'm, I'd */
            for (p = i + 1; p < j; p++)
                o[m++] = CaseOf(t[p], false);
        } else if (how == kCaseSentence && plain && j - i < 64) {
            wn = (short)(j - i);
            for (k = 0; k < wn; k++)
                w[k] = t[i + k] == 0xD5 ? '\'' : t[i + k];
            if (NameInBook(w, wn)) {
                for (k = 0; k < wn; k++)            /* as the book spells it */
                    o[m++] = t[i + k] == 0xD5 ? 0xD5 : w[k];
            } else
                for (p = i; p < j; p++)
                    o[m++] = CaseOf(t[p], cap && p == i);
        } else {
            for (p = i, nu = 0; p < j; nu++) {
                up = how == kCaseUpper || (how == kCaseSentence && cap && nu == 0);
                k = LetterAt(t, p, n, &u);
                if (k && u) {
                    m += PutEntity(CaseOfU(u, up), o + m);
                    p += k;
                } else
                    o[m++] = CaseOf(t[p++], up);
            }
        }
        cap = false;
        i = j;
    }
    if (EditReplace(a, n, o, m, a + m, false)) {
        SetSel(a, a + m);
        g.anchor = a;
        EnsureVisible(a + m);
    }
    free(t);
    free(o);
}

/* A context click outside the selection puts the insertion point there
   first, as in other Mac programs; inside it, the selection stays. */
void EdPointAt(Point pt)
{
    long pos = PosAtX(LineAtPoint(pt), pt.h);
    if (g.selStart != g.selEnd && pos >= g.selStart && pos <= g.selEnd)
        return;
    CloseTyping();
    SetSel(pos, pos);
    g.anchor = pos;
    DrawStatus(false);
}

/* The first "[[" in [pos, len), or -1. The text is in two runs either
   side of the buffer's gap: memchr looks through each quickly. */
long FindNoteOpen(long pos, long len)
{
    long gap = g.gapEnd - g.gapStart, runA, runB, i;
    const unsigned char *base, *p;

    while (pos + 1 < len) {
        if (pos < g.gapStart) {
            runA = pos;
            runB = g.gapStart < len ? g.gapStart : len;
            base = g.buf;
        } else {
            runA = pos;
            runB = len;
            base = g.buf + gap;
        }
        p = (const unsigned char *)memchr(base + runA, '[', runB - runA);
        if (!p) {
            pos = runB;
            continue;
        }
        i = p - base;
        if (i + 1 < len && BufAt(i + 1) == '[')
            return i;
        pos = i + 1;
    }
    return -1;
}

void NextNote(void)
{
    long len = BufLen(), from = g.selEnd, i, s, e;
    Boolean wrapped = false;
    ParaInfo *pi;
    short k;

    for (;;) {
        i = FindNoteOpen(from, len);
        if (i < 0) {
            if (wrapped || g.selEnd == 0) {
                SysBeep(10);
                return;
            }
            wrapped = true;
            from = 0;
            len = g.selEnd + 1 < BufLen() ? g.selEnd + 1 : BufLen();
            continue;
        }
        s = ParaStart(i);
        e = ParaEnd(i);
        pi = GetParaNotes(s, e);
        for (k = 0; k < pi->nNotes; k++)
            if (s + pi->noteA[k] - 2 == i && !(pi->noteCut[k] & 1)) {
                CloseTyping();
                SetSel(i, NoteEnd(pi, k));
                g.anchor = i;
                EnsureVisible(i);
                DrawStatus(false);
                return;
            }
        from = i + 1;
    }
}

void GotoChapter(long idx)
{
    long li, s, e, p;
    RebuildChapters();
    if (idx < 0 || idx >= g.nChaps)
        return;
    li = g.chaps[idx].line;
    LineParaRange(li, &s, &e);
    p = (e < BufLen()) ? e + 1 : e;
    CloseTyping();
    Collapse(p);
    ScrollTo(li);
    DrawStatus(false);
    if (g.outline)
        CardsFollowCaret();
}

void GotoRelativeChapter(int dir)
{
    long cur, li;
    RebuildChapters();
    if (g.nChaps == 0) {
        SysBeep(10);
        return;
    }
    li = LineOfPos(g.selStart);
    cur = ChapterOfLine(li);
    if (dir < 0) {
        if (cur < 0) {
            CloseTyping();
            Collapse(0);
            ScrollTo(0);
            return;
        }
        /* first go back to the start of this chapter, like NEO's page up */
        if (li > g.chaps[cur].line + 2 || cur == 0)
            GotoChapter(cur);
        else
            GotoChapter(cur - 1);
    } else {
        if (cur + 1 < g.nChaps)
            GotoChapter(cur + 1);
        else
            SysBeep(10);
    }
}

/* ---------------------------------------------------------------- scripts

   Return in a screenplay goes where the next line usually goes: after a
   speaker's name to their dialogue (one line down), after a speech or
   action to a new block (a blank line between). On an empty line after a
   speech it offers the speaker who answers, selected: type over it, or
   Return to take it. Shift-Return is a plain new line. A mark that forced
   the line's kind ("@", ".", ">") goes once its capitals say as much, and
   a scene heading is put in capitals. */

static long sugA = -1, sugB = -1, sugEdit = -1;    /* the name offered */

static void ScriptReturn(Boolean plain)
{
    long pos, ps, pe, t, i, n;
    short m;
    int k;
    Str255 nm;
    unsigned char *buf;
    Boolean up;

    if (g.selStart != g.selEnd) {
        if (g.selStart == sugA && g.selEnd == sugB && g.editCount == sugEdit) {
            SetSel(sugB, sugB);         /* the name offered: taken */
            g.anchor = sugB;
        } else
            EditReplace(g.selStart, g.selEnd - g.selStart, NULL, 0, g.selStart, true);
    }
    sugA = -1;
    pos = g.selStart;
    ps = ParaStart(pos);
    pe = ParaEnd(pos);
    if (!plain && ps == pe && ScriptNextSpeaker(ps, nm)) {
        if (EditReplace(ps, 0, nm + 1, nm[0], ps + nm[0], false)) {
            SetSel(ps, ps + nm[0]);
            g.anchor = ps;
            sugA = ps;
            sugB = ps + nm[0];
            sugEdit = g.editCount;
        }
        return;
    }
    if (plain || pos != pe || ps == pe) {
        unsigned char c = CR;
        EditReplace(pos, 0, &c, 1, pos + 1, true);
        return;
    }
    k = ScriptKindIf(ps, pe);
    n = (k == PK_CHAR || k == PK_PAREN || k == PK_TITLE) ? 1 : 2;
    m = ScriptSpareMark(ps, pe);
    up = k == PK_SCENE || (k == PK_CHAR && m) || (k == PK_TRANS && m);
    if (!m && !up) {
        unsigned char cr[2] = { CR, CR };
        EditReplace(pos, 0, cr, n, pos + n, true);
        return;
    }
    /* the line again from its first letter (past its mark), in
       capitals, and the Returns */
    for (t = ps; t < pe && BufAt(t) == ' '; t++)
        ;
    i = m ? ps + m : t;                 /* the text kept */
    buf = (unsigned char *)malloc(pe - i + 2);
    if (!buf)
        return;
    BufCopy(i, pe - i, buf);
    if (up)
        for (k = 0; k < pe - i; k++)
            buf[k] = CaseOf(buf[k], true);
    buf[pe - i] = buf[pe - i + 1] = CR;
    n += pe - i;
    EditReplace(t, pe - t, buf, n, t + n, false);
    free(buf);
}

/* Tab: the line's kind, round Action, Scene Heading, Speaker, Transition
   (Shift-Tab back); under a speaker, Dialogue and Parenthetical. The text
   is put in capitals, or in brackets, and given a mark if it still needs
   one to be that kind; an empty line gets the mark ("@", ".", ">"), and
   what's typed after it comes in capitals. One undo step. */
static void ScriptTab(int dir)
{
    static const int order[4] = { PK_ACTION, PK_SCENE, PK_CHAR, PK_TRANS };
    long ps, pe, t, u, n, bs;
    int k, want, i;
    short pre;
    unsigned char *buf, c;
    Boolean dual = false;

    CloseTyping();
    ps = ParaStart(g.selStart);
    pe = ParaEnd(g.selStart);
    k = ScriptKindIf(ps, pe);
    bs = ScriptBlockStart(ps);
    if (bs != ps && ScriptKind(bs, ParaEnd(bs), &pre) != PK_CHAR) {
        SysBeep(10);                    /* inside action: a blank line first */
        return;
    }
    buf = (unsigned char *)malloc(pe - ps + 8);
    if (!buf)
        return;
    for (t = ps; t < pe && BufAt(t) == ' '; t++)
        ;
    u = pe;
    while (u > t && BufAt(u - 1) == ' ')
        u--;
    if (bs != ps) {                     /* dialogue <-> parenthetical */
        n = 0;
        if (k == PK_PAREN) {
            if (t < u && BufAt(t) == '(')
                t++;
            if (u > t && BufAt(u - 1) == ')')
                u--;
            BufCopy(t, u - t, buf);
            n = u - t;
        } else {
            buf[n++] = '(';
            BufCopy(t, u - t, buf + n);
            n += u - t;
            buf[n++] = ')';
        }
        UndoStep(true);
        EditReplace(ps, pe - ps, buf, n, ps + n - (k == PK_PAREN ? 0 : 1), false);
        UndoStep(false);
        free(buf);
        return;
    }
    for (i = 0; i < 4 && order[i] != k; i++)
        ;
    if (i == 4)
        i = 0;                          /* centred, a lyric...: as action */
    want = order[(i + 4 + dir) % 4];
    /* the text without its marks */
    if (t < u) {
        c = BufAt(t);
        if (c == '@' || c == '!' || c == '~' || (c == '.' && t + 1 < u && BufAt(t + 1) != '.') ||
            (c == '.' && t + 1 == u))
            t++;
        else if (c == '>' || c == '=' || c == '#') {
            while (t < u && BufAt(t) == c)
                t++;
            if (c == '>' && u > t && BufAt(u - 1) == '<')
                u--;
        }
        while (t < u && BufAt(t) == ' ')
            t++;
        while (u > t && BufAt(u - 1) == ' ')
            u--;
        if (u > t && BufAt(u - 1) == '^') {
            dual = true;
            for (u--; u > t && BufAt(u - 1) == ' '; u--)
                ;
        }
    }
    n = u - t;
    BufCopy(t, n, buf);
    if (want != PK_ACTION)
        for (i = 0; i < n; i++)
            buf[i] = CaseOf(buf[i], true);
    if (dual && want == PK_CHAR) {
        buf[n++] = ' ';
        buf[n++] = '^';
    }
    UndoStep(true);
    EditReplace(ps, pe - ps, buf, n, ps + n, false);
    if (n == 0 || ScriptKindIf(ps, ps + n) != want) {
        const char *mark = want == PK_SCENE ? "." : want == PK_CHAR ? "@" :
                           want == PK_TRANS ? "> " : "!";
        long ml = strlen(mark);
        if (want == PK_SCENE && n == 0)
            g.dotPara = ps;             /* "." alone: a scene while it's typed on */
        if (!(want == PK_ACTION && n == 0))     /* an empty line is action */
            EditReplace(ps, 0, (const unsigned char *)mark, ml, ps + ml + n, false);
    }
    UndoStep(false);
    free(buf);
}

