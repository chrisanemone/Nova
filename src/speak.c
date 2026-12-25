/* speak.c: Edit > Read Aloud (Command-Shift-U, as in NEO). The Mac's own
   voice (the Speech Manager, part of PlainTalk) reads the book from the
   sentence the caret is in, a sentence at a time, each one selected as it
   is read, on through the chapters after. With words selected it reads only
   those. Command-Shift-U again, any other key or a click stops it, and the
   caret is left at the start of the sentence it reached, so the next Read
   Aloud carries on from there. Only the words are read: Markdown's marks,
   placeholders, footnotes (unless the words selected are inside one), card
   notes and a script's boneyard are skipped. */

#include <Gestalt.h>
#include <SpeechSynthesis.h>
#include <string.h>
#include "nova.h"

static SpeechChannel chan;
static Boolean reading;
static short rBook;             /* the book being read (BookCurrent) */
static long rEdit;              /* its g.editCount: a change stops it */
static long rEnd;               /* stop here: the selection's end, or the book's */
static long pStart = -1;        /* the paragraph in sp/map, from this offset */
static long paraVer;
static long k;                  /* the next sentence starts at sp[k] */
static long curA = -1;          /* the sentence being read, in the buffer */

/* the paragraph's words as read, and where each one is in the buffer */
#define kParaMax 4096
static unsigned char sp[kParaMax];
static long map[kParaMax];
static long nSp;
static long pMore = -1;         /* a long paragraph: the rest of it, from here */

static unsigned char said[kParaMax + 16];   /* SpeakText reads from it */

/* Edit > Voice: the voice chosen there (kept in Nova's preferences), and
   the voices the menu lists, in its order */
static Boolean hasChosen;
static VoiceSpec chosen;
#define kMaxVoices 48
static VoiceSpec voices[kMaxVoices];
static short nVoices = -1;              /* -1: the menu not built yet */

Boolean SpeechAvailable(void)
{
    long r;
    return Gestalt(gestaltSpeechAttr, &r) == noErr &&
           (r & (1L << gestaltSpeechMgrPresent));
}

Boolean ReadingAloud(void)
{
    return reading;
}

static long SentenceEnd(long from);

/* The footnote [a, b) is all inside, by its "^" in the buffer; -1: none */
static long inFoot = -1;

static long FootAround(long a, long b)
{
    long s = ParaStart(a);
    ParaInfo *pi;
    short f;
    if (b <= a)
        return -1;
    pi = GetPara(s, ParaEnd(s));
    for (f = 0; f < pi->nFoot; f++)
        if (a >= s + pi->footA[f] && b <= s + pi->footB[f] + 1)
            return s + pi->footA[f];
    return -1;
}

/* sp and map for the paragraph that starts at s, from offset from on (s:
   all of it) */
static void Gather(long s, long from)
{
    long e = ParaEnd(s), i, n;
    ParaInfo *pi = GetPara(s, e);
    short note = 0, foot = 0;

    pStart = s;
    paraVer = g.editCount;
    nSp = 0;
    pMore = -1;
    if (pi->kind == PK_EMPTY || pi->kind == PK_BREAK || pi->kind == PK_CARD ||
        (g.script && pi->kind == PK_SYNOPSIS))
        return;                         /* nothing to read, or never printed */
    n = pi->end - pi->start;
    i = from - s > pi->prefix ? from - s : pi->prefix;
    while (note < pi->nNotes && pi->noteB[note] < i)
        note++;
    for (; i < n && nSp < kParaMax; i++) {
        unsigned char c = pi->ch[i], st = pi->st[i];
        while (foot < pi->nFoot && pi->footB[foot] < i)
            foot++;
        if (foot < pi->nFoot && i >= pi->footA[foot] && s + pi->footA[foot] != inFoot) {
            i = pi->footB[foot];        /* nor is a footnote, open or shut, */
            while (note < pi->nNotes && pi->noteB[note] < i)
                note++;                 /* or a placeholder in it */
            continue;
        }
        if (note < pi->nNotes && i >= pi->noteA[note] - ((pi->noteCut[note] & 1) ? 0 : 2)) {
            i = pi->noteB[note] + ((pi->noteCut[note] & 2) ? -1 : 1);
            note++;
            continue;                   /* a placeholder isn't read */
        }
        if (st & (ST_MARK | ST_HIDE))
            continue;
        if (c < ' ' || (c == ' ' && (nSp == 0 || sp[nSp - 1] == ' ')))
            continue;
        sp[nSp] = c;
        map[nSp++] = pi->start + i;
    }
    if (i < n) {                        /* no more room: whole sentences now */
        long a = 0, b;
        while (a < nSp && (b = SentenceEnd(a)) < nSp)
            a = b;
        if (a > 0)
            nSp = a;
        pMore = map[nSp - 1] + 1;
        return;
    }
    while (nSp > 0 && sp[nSp - 1] == ' ')
        nSp--;
    /* a script's " ^" and "<", kept when its marks show */
    if (g.script && nSp > 0 && ((pi->kind == PK_CHAR && sp[nSp - 1] == '^') ||
                                (pi->kind == PK_CENTER && sp[nSp - 1] == '<')))
        for (nSp--; nSp > 0 && sp[nSp - 1] == ' '; nSp--)
            ;
}

static Boolean Closer(unsigned char c)
{
    return c == '"' || c == '\'' || c == ')' || c == ']' || c == 0xD3 || c == 0xD5;
}

/* "Mr.", "J." and a scene heading's "INT." don't end a sentence */
static Boolean Abbrev(long j)
{
    static const char *const w[] = { "Mr", "Mrs", "Ms", "Dr", "St", "Mt", "Jr", "Sr", "vs", "etc",
                                     "INT", "EXT", "EST", "I/E", "INT./EXT", "EXT./INT" };
    long a = j, i;
    while (a > 0 && sp[a - 1] != ' ' && sp[a - 1] != '(' && sp[a - 1] != '"' && sp[a - 1] != 0xD2)
        a--;
    if (j - a == 1 && sp[a] >= 'A' && sp[a] <= 'Z')
        return true;                    /* an initial */
    for (i = 0; i < (long)(sizeof w / sizeof w[0]); i++)
        if ((long)strlen(w[i]) == j - a && !memcmp(sp + a, w[i], j - a))
            return true;
    return false;
}

/* the sentence starting at sp[from]: where it ends (past its closers) */
static long SentenceEnd(long from)
{
    long j;
    for (j = from; j < nSp; j++) {
        unsigned char c = sp[j];
        if (c == '.' || c == '!' || c == '?') {
            long e = j + 1;
            while (e < nSp && (sp[e] == '.' || sp[e] == '!' || sp[e] == '?'))
                e++;
            while (e < nSp && Closer(sp[e]))
                e++;
            if (e >= nSp)
                return nSp;
            if (sp[e] == ' ' && !(c == '.' && e == j + 1 && Abbrev(j)))
                return e;
            j = e - 1;
        }
    }
    return nSp;
}

/* what the voice is given: curly quotes straight, dashes a pause */
/* a letter or digit, for telling an apostrophe from a quote mark */
static Boolean WordChar(long i)
{
    unsigned char c;
    if (i < 0 || i >= nSp)
        return false;
    c = sp[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return true;
    return c >= 0x80 && !(c >= 0xC7 && c <= 0xD5) && c != 0xA5;
}

static long Said(long a, long b)
{
    long n = 0, i;
    for (i = a; i < b && n < (long)sizeof(said) - 3; i++) {
        unsigned char c = sp[i];
        /* Quote marks are left out: some voices (MacinTalk 2) say "quote"
           for one. An apostrophe inside a word stays, as it changes how
           the word is said (don't, we'll); a single quote that opens or
           closes speech goes. */
        if (c == 0xD2 || c == 0xD3 || c == '"')
            c = ' ';
        else if (c == 0xD4 || c == 0xD5 || c == '\'')
            c = (WordChar(i - 1) && WordChar(i + 1)) ? '\'' : ' ';
        else if (c == 0xC9) {
            said[n++] = '.';
            said[n++] = '.';
            c = '.';
        } else if (c == 0xD0 || c == 0xD1) {
            said[n++] = ',';
            c = ' ';
        } else if (c == 0xA5)
            c = ' ';
        said[n++] = c;
    }
    return n;
}

static void Finish(Boolean leaveCaret)
{
    if (chan)
        StopSpeech(chan);
    reading = false;
    if (leaveCaret && curA >= 0 && BookCurrent() == rBook && g.win && g.editCount == rEdit) {
        SetPort(g.win);
        SetSel(curA, curA);
        g.anchor = curA;
        EnsureVisible(curA);
        DrawStatus(false);
    }
    curA = -1;
}

void ReadAloudStop(void)
{
    if (reading)
        Finish(true);
}

/* the next sentence to the voice, or the end */
static void Next(void)
{
    long len = BufLen();
    for (;;) {
        long a, b, n;
        if (pStart < 0 || paraVer != g.editCount)
            Gather(pStart < 0 ? 0 : pStart, 0);
        while (k < nSp && sp[k] == ' ')
            k++;
        if (k >= nSp || map[k] >= rEnd) {
            long e = ParaEnd(pStart);
            if (pMore >= 0 && pMore < rEnd) {
                Gather(pStart, pMore);
                k = 0;
                continue;
            }
            if (e >= len || e + 1 >= rEnd) {
                Finish(true);
                return;
            }
            Gather(e + 1, 0);
            k = 0;
            continue;
        }
        a = k;
        b = SentenceEnd(a);
        while (b > a && map[b - 1] >= rEnd)
            b--;
        k = b;
        if (b <= a)
            continue;
        curA = map[a];
        SetPort(g.win);
        CloseTyping();
        SetSel(map[a], map[b - 1] + 1);
        g.anchor = map[a];
        EnsureVisible(map[b - 1] + 1);
        EnsureVisible(map[a]);
        n = Said(a, b);
        if (SpeakText(chan, said, n) != noErr) {
            Finish(true);
            return;
        }
        return;
    }
}

/* The default voice, or else the first that works: the default may be
   one whose synthesizer has been taken out (MacinTalk 3's Fred, say, with
   only MacinTalk 2 left), and then only another voice can speak. */
static Boolean OpenChannel(void)
{
    short n = 0, i;
    VoiceSpec v;
    if (hasChosen && NewSpeechChannel(&chosen, &chan) == noErr)
        return true;
    chan = NULL;
    if (NewSpeechChannel(NULL, &chan) == noErr)
        return true;
    chan = NULL;
    if (CountVoices(&n) != noErr)
        return false;
    for (i = 1; i <= n; i++)
        if (GetIndVoice(i, &v) == noErr && NewSpeechChannel(&v, &chan) == noErr)
            return true;
    chan = NULL;
    return false;
}

void ReadAloud(void)
{
    long from, to, i;

    if (reading) {
        Finish(true);
        return;
    }
    if (!g.win || g.outline)
        return;
    if (!SpeechAvailable()) {
        NoteMessage("Read Aloud needs the Mac's speech software (PlainTalk, or the Speech Manager "
                    "and a voice), which isn't installed.");
        return;
    }
    if (!chan && !OpenChannel()) {
        NoteMessage("None of the Mac's voices can be used: there may be no voice for its speech "
                    "software, or not enough memory.");
        return;
    }
    from = g.selStart;
    to = g.selEnd > g.selStart ? g.selEnd : BufLen() + 1;
    inFoot = FootAround(from, g.selEnd);
    Gather(ParaStart(from), 0);
    while (pMore >= 0 && from >= pMore)
        Gather(pStart, pMore);
    k = 0;
    if (g.selEnd == g.selStart) {
        /* from the start of the sentence the caret is in */
        long a = 0;
        while (a < nSp) {
            long b;
            while (a < nSp && sp[a] == ' ')
                a++;
            b = SentenceEnd(a);
            if (b >= nSp || map[b] > from)
                break;
            a = b;
        }
        k = a;
    } else {
        for (i = 0; i < nSp && map[i] < from; i++)
            ;
        k = i;
    }
    rBook = BookCurrent();
    rEdit = g.editCount;
    rEnd = to;
    reading = true;
    curA = -1;
    Next();
}

/* each pass of the event loop: the next sentence when one is done */
void ReadAloudIdle(void)
{
    if (!reading)
        return;
    if (BookCurrent() != rBook || !g.win || g.outline || g.editCount != rEdit) {
        Finish(false);
        return;
    }
    if (SpeechBusy() == 0)
        Next();
}

/* Edit > Voice: one item per voice, the one Read Aloud uses ticked (the
   chosen one, or else the Mac's default). Built the first time the menus
   are looked at: the voices don't change while Nova runs. */
void VoiceMenuAdjust(void)
{
    MenuHandle m = GetMenuHandle(140);    /* mVoice in main.c */
    VoiceDescription d;
    VoiceSpec cur;
    Boolean haveCur = false;
    short n = 0, i;
    if (!m)
        return;
    if (nVoices < 0 && SpeechAvailable()) {
        nVoices = 0;
        if (CountVoices(&n) == noErr)
            for (i = 1; i <= n && nVoices < kMaxVoices; i++) {
                VoiceSpec v;
                if (GetIndVoice(i, &v) != noErr ||
                    GetVoiceDescription(&v, &d, sizeof d) != noErr || d.name[0] == 0)
                    continue;
                voices[nVoices++] = v;
                AppendMenu(m, "\px");
                SetMenuItemText(m, nVoices, d.name);    /* no metacharacters */
            }
    }
    if (nVoices <= 0)
        return;
    if (hasChosen)
        cur = chosen, haveCur = true;
    else if (GetVoiceDescription(NULL, &d, sizeof d) == noErr)
        cur = d.voice, haveCur = true;
    for (i = 0; i < nVoices; i++)
        CheckItem(m, i + 1, haveCur && voices[i].creator == cur.creator && voices[i].id == cur.id);
}

/* whether there are voices to choose from */
Boolean VoiceMenuHasItems(void)
{
    return nVoices > 0;
}

void VoiceChoose(short item)
{
    if (item < 1 || item > nVoices)
        return;
    if (reading)
        Finish(true);
    chosen = voices[item - 1];
    hasChosen = true;
    if (chan) {
        DisposeSpeechChannel(chan);     /* the next Read Aloud opens the new voice */
        chan = NULL;
    }
    SavePrefs();
}

/* the preferences' copy of the chosen voice */
Boolean GetVoicePref(unsigned long *creator, long *id)
{
    *creator = chosen.creator;
    *id = chosen.id;
    return hasChosen;
}

void SetVoicePref(unsigned long creator, long id)
{
    chosen.creator = creator;
    chosen.id = id;
    hasChosen = true;
}

/* a book closing: no voice for it after */
void ReadAloudClosing(void)
{
    if (reading && BookCurrent() == rBook)
        Finish(false);
}
