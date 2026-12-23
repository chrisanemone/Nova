/*
 * sprint.c - word sprints, as in NEO: a number of words to write, now.
 *
 * One sprint at a time. It belongs to the book it was started in (its
 * window): that book's status line shows "Sprint 120 of 500" in place of
 * today's count, and closing the book ends it. Cutting words never takes
 * the sprint below nothing: its starting count drops with them. NEO's
 * passing messages ("Sprint started", "Sprint complete", "Sprint ended")
 * take the place of the counts in the status line for a few seconds.
 * Nothing is saved: quitting ends a sprint.
 */
#include "nova.h"

#define kNoteTicks (6 * 60L)

static Boolean       running;
static WindowPtr     sprintWin;
static long          target = 500, startWords;
static unsigned long startSecs;

static Str255        note;
static WindowPtr     noteWin;
static unsigned long noteUntil;

static void Cat(Str255 s, const char *c)
{
    while (*c && s[0] < 255)
        s[++s[0]] = (unsigned char)*c++;
}

static void CatNum(Str255 s, long n)
{
    char tmp[16];
    int len = 0, i, digits = 0;
    if (n < 0)
        n = 0;
    do {
        if (digits && digits % 3 == 0)
            tmp[len++] = ',';
        tmp[len++] = (char)('0' + n % 10);
        n /= 10;
        digits++;
    } while (n > 0);
    for (i = len - 1; i >= 0 && s[0] < 255; i--)
        s[++s[0]] = (unsigned char)tmp[i];
}

/* note[] is built by the caller; this shows it in w's status line */
static void ShowNote(WindowPtr w)
{
    noteWin = w;
    noteUntil = TickCount() + kNoteTicks;
    if (w && w == g.win)
        DrawStatus(false);
}

Boolean SprintRunning(void)
{
    return running;
}

long SprintTarget(void)
{
    return target;
}

/* Starts a sprint of n words in the book in g. */
void SprintStart(long n)
{
    if (!g.win || g.wordsPending || n <= 0)
        return;
    running = true;
    sprintWin = g.win;
    target = n;
    startWords = g.words;
    GetDateTime(&startSecs);
    note[0] = 0;
    Cat(note, "Sprint started \xD1 ");
    CatNum(note, n);
    Cat(note, n == 1 ? " word. Go." : " words. Go.");
    ShowNote(g.win);
}

/* Ends the sprint early, saying how it went. */
void SprintEnd(void)
{
    unsigned long now;
    long got = 0, mins;
    short i;

    if (!running)
        return;
    i = BookOfWindow(sprintWin);
    if (i >= 0)
        got = BookPeek(i)->words - startWords;
    if (got < 0)
        got = 0;
    GetDateTime(&now);
    mins = (long)((now - startSecs + 30) / 60);
    running = false;
    note[0] = 0;
    Cat(note, "Sprint ended \xD1 ");
    CatNum(note, got);
    Cat(note, got == 1 ? " word in " : " words in ");
    CatNum(note, mins);
    Cat(note, " min");
    ShowNote(g.win ? g.win : sprintWin);
}

/* The book in g is closing. */
void SprintForget(WindowPtr w)
{
    if (running && sprintWin == w)
        running = false;
    if (noteWin == w)
        noteUntil = 0;
}

/* For the status line of the book in g: true, with the words written so
   far and the target, while its sprint runs. Reaching the target ends the
   sprint, with a message. */
Boolean SprintHere(long *done, long *of)
{
    long got;
    if (!running || sprintWin != g.win || g.wordsPending)
        return false;
    if (g.words < startWords)       /* cut: start again from here */
        startWords = g.words;
    got = g.words - startWords;
    if (got >= target) {
        running = false;
        note[0] = 0;
        Cat(note, "Sprint complete \xD1 ");
        CatNum(note, got);
        Cat(note, got == 1 ? " word. Well earned." : " words. Well earned.");
        noteWin = g.win;
        noteUntil = TickCount() + kNoteTicks;
        return false;
    }
    *done = got;
    *of = target;
    return true;
}

/* The message to show in the status line of the book in g, or NULL. */
const unsigned char *SprintNote(void)
{
    if (noteUntil && noteWin == g.win && TickCount() < noteUntil)
        return note;
    return NULL;
}

/* Puts the counts back once a message has had its time. */
void SprintIdle(void)
{
    if (noteUntil && TickCount() >= noteUntil) {
        noteUntil = 0;
        if (g.win && noteWin == g.win)
            DrawStatus(false);
    }
}
