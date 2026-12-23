/*
 * loose.c - loose cards: ideas for the book that have no place in it yet
 * (NEO's book.looseCards).
 *
 * They wait in a plain Markdown file beside the chapters, "Cards.md" in a
 * book folder ("<name> Cards.md" beside a single file), and on the board
 * (cards.c) in a row of their own under the book's cards. Each is written
 * the way a section is: a *** line, its note as "<!-- note -->", and any
 * writing that came with it (a section moved to the loose cards takes its
 * words along, and gives them back when it's put on the board again):
 *
 *   <!-- Loose cards: ... -->
 *
 *   ***
 *
 *   <!-- Tobias was never on the ferry -->
 *
 *   ***
 *
 *   <!-- A storm the night before -->
 *
 *   Rain on the harbour wall...
 *
 * In memory (g.loose) the text is one paragraph per line, as the book's
 * is, without the first comment. A change to it is an undo record of its
 * own (UndoRec.side, edit.c) in the same group as the change to the book,
 * so Undo takes a card back off the board and puts its section back in
 * one step. The file is written when the book is saved, before the
 * chapters: a crash between the two leaves a card twice, never nowhere.
 */
#include "nova.h"

static const char kIntro[] =
    "<!-- Loose cards: ideas for this book that have no place in it yet. "
    "Nova reads this file back: each card starts with a *** line. -->";

/* noErr: the file is there; fnfErr: not yet, but f says where it goes. */
static OSErr LooseSpec(FSSpec *f)
{
    if (!g.hasFile)
        return nsvErr;
    if (g.folderBook)
        return FSMakeFSSpec(g.spec.vRefNum, g.spec.parID, "\pCards.md", f);
    return Companion(&g.spec, " Cards.md", f);
}

static Boolean Room(long n)
{
    if (n <= g.looseCap)
        return true;
    {
        long cap = n + 1024;
        unsigned char *p = (unsigned char *)realloc(g.loose, cap);
        if (!p)
            return false;
        g.loose = p;
        g.looseCap = cap;
    }
    return true;
}

void LooseForget(void)
{
    if (g.loose)
        free(g.loose);
    g.loose = NULL;
    g.looseLen = g.looseCap = 0;
    g.looseRead = false;
    g.looseDirty = false;
    g.looseErr = noErr;
}

/* After LooseLoad has failed, lets it try the file again. */
void LooseRetry(void)
{
    g.looseErr = noErr;
}

/* Says why there are no loose cards to see or change. */
void LooseAlert(void)
{
    ErrorAlert("Nova couldn't read the book's loose cards, so they can't be "
               "shown or changed. Their file is as it was. To try again, "
               "leave the outline and come back to it.", g.looseErr);
}

/* Reads the file, once per book. False if it's there but can't be read
   (g.looseErr): that isn't the same as having no cards, which would be
   saved over it, so nothing may be changed until it has been read. */
Boolean LooseLoad(void)
{
    FSSpec f;
    short ref;
    long eof = 0, n, s;
    unsigned char *raw;
    OSErr err;

    if (g.looseRead)
        return true;
    if (g.looseErr)
        return false;                   /* until LooseRetry */
    g.looseLen = 0;
    if (!Room(1)) {
        g.looseErr = memFullErr;
        return false;
    }
    err = g.hasFile ? LooseSpec(&f) : fnfErr;
    if (!err)
        err = FSpOpenDF(&f, fsRdPerm, &ref);
    if (err == fnfErr) {
        g.looseRead = true;             /* no file: no cards yet */
        return true;
    }
    if (err) {
        g.looseErr = err;
        return false;
    }
    raw = NULL;
    err = GetEOF(ref, &eof);
    if (!err) {
        raw = (unsigned char *)malloc(eof + 2);
        if (!raw || !Room(eof + 4096))
            err = memFullErr;
    }
    n = eof;
    if (!err)
        err = FSRead(ref, &n, raw);
    if (!err && n != eof)
        err = ioErr;                    /* only part of it */
    FSClose(ref);
    if (err) {
        if (raw)
            free(raw);
        g.looseErr = err;
        return false;
    }
    raw = FileLetters(raw, &n);         /* UTF-8 to Mac Roman */
    if (!raw || !Room(n + 4096)) {
        if (raw)
            free(raw);
        g.looseErr = memFullErr;
        return false;
    }
    g.looseRead = true;
    raw[n] = CR;                        /* sentinel for ImportMarkdown */
    n = ImportMarkdown(raw, n, g.loose, g.looseCap - 16);
    free(raw);
    /* without the comment that heads the file */
    s = 0;
    while (s < n && g.loose[s] == CR)
        s++;
    if (n - s >= 4 && memcmp(g.loose + s, "<!--", 4) == 0) {
        long e = s;
        while (e < n && g.loose[e] != CR)
            e++;
        if (e - s >= 7 && memcmp(g.loose + e - 3, "-->", 3) == 0 &&
            e - s >= 16 && memcmp(g.loose + s, "<!-- Loose cards", 16) == 0)
            s = e;
    }
    while (s < n && g.loose[s] == CR)
        s++;
    while (n > s && g.loose[n - 1] == CR)
        n--;
    memmove(g.loose, g.loose + s, n - s);
    g.looseLen = n - s;
    /* every card starts with *** */
    if (g.looseLen > 0 && !(g.looseLen >= 3 && memcmp(g.loose, "***", 3) == 0 &&
                            (g.looseLen == 3 || g.loose[3] == CR))) {
        if (Room(g.looseLen + 4)) {
            memmove(g.loose + 4, g.loose, g.looseLen);
            memcpy(g.loose, "***\r", 4);
            g.looseLen += 4;
        }
    }
    return true;
}

/* Room for n more characters, so that a card on its way here (its text
   already gone from where it was) is sure to fit. */
Boolean LooseRoom(long n)
{
    if (LooseLoad() && Room(g.looseLen + n + 2))
        return true;
    ErrorAlert("There isn't enough memory to move that card.", 0);
    return false;
}

/* Changes the text without undo (edit.c's Undo and Redo, and LooseEdit).
   False, after a message, if it couldn't. */
Boolean LooseRaw(long pos, long del, const unsigned char *ins, long n)
{
    if (!LooseLoad() || pos < 0 || pos + del > g.looseLen ||
        !Room(g.looseLen - del + n + 1)) {
        ErrorAlert("There isn't enough memory to change the loose cards.", 0);
        return false;
    }
    memmove(g.loose + pos + n, g.loose + pos + del, g.looseLen - pos - del);
    if (n > 0)
        memcpy(g.loose + pos, ins, n);
    g.looseLen += n - del;
    g.looseDirty = true;
    g.dirty = true;
    g.lastEditTick = TickCount();
    g.editCount++;                      /* the board is drawn again */
    return true;
}

/* Changes the text, as an undo step: with the change to the book just
   made (join), or on its own. */
Boolean LooseEdit(long pos, long del, const unsigned char *ins, long n, Boolean join)
{
    if (g.readOnly) {
        SysBeep(10);
        return false;
    }
    if (!LooseLoad() || !Room(g.looseLen - del + n + 1)) {
        ErrorAlert("There isn't enough memory to change the loose cards.", 0);
        return false;
    }
    RecordSide(pos, del, ins, n, join);
    return LooseRaw(pos, del, ins, n);
}

/* Writes the file if the cards have changed (before the book is saved).
   After an error the old file is as it was and the cards still count as
   changed; the caller must then leave the chapters' files alone too. */
OSErr LooseSave(void)
{
    FSSpec f;
    long i, k;
    unsigned char *out;
    OSErr err;

    if (!g.looseRead || !g.looseDirty)
        return noErr;
    err = LooseSpec(&f);
    if (err && err != fnfErr)
        return err;
    if (g.looseLen == 0) {
        if (err == noErr)
            err = FSpDelete(&f);        /* no cards: no file */
        if (err && err != fnfErr)
            return err;
        g.looseDirty = false;
        return noErr;
    }
    out = (unsigned char *)malloc(sizeof(kIntro) + 2 * g.looseLen + 8);
    if (!out)
        return memFullErr;
    k = sizeof(kIntro) - 1;
    memcpy(out, kIntro, k);
    out[k++] = CR;
    out[k++] = CR;
    for (i = 0; i < g.looseLen; i++) {
        out[k++] = g.loose[i];
        if (g.loose[i] == CR)
            out[k++] = CR;              /* a blank line between paragraphs */
    }
    out[k++] = CR;
    err = StoreFile(&f, out, k);
    free(out);
    if (!err)
        g.looseDirty = false;
    return err;
}
