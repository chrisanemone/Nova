/*
 * word.c - Word's .docx files: Nova's side of docx.c and todocx.c, which do
 * the work. RTF goes between: a .docx is read into it, and made from it.
 */
#include "nova.h"
#include "docx.h"

static long Rd(WordFile *w, long at, void *to, long n)
{
    short ref = (short)(long)w->ref;
    if (SetFPos(ref, fsFromStart, at) != noErr || FSRead(ref, &n, to) != noErr)
        return -1;
    return n;
}

static long Wr(WordFile *w, long at, const void *from, long n)
{
    short ref = (short)(long)w->newRef;
    if (SetFPos(ref, fsFromStart, at) != noErr || FSWrite(ref, &n, from) != noErr)
        return -1;
    return n;
}

/* The RTF in the open file from, made into a .docx in the open file to.
   why: what went wrong (200 letters) */
OSErr WordMake(short from, short to, char *why)
{
    WordFile w;
    memset(&w, 0, sizeof(w));
    w.read = Rd;
    w.write = Wr;
    w.resize = BigRoom;
    w.ref = (void *)(long)from;
    w.newRef = (void *)(long)to;
    GetEOF(from, &w.length);
    if (MakeDocx(&w))
        return noErr;
    strcpy(why, w.why);
    return memFullErr;
}

/* The open .docx, as RTF, *n long (BigRoom(p, 0) frees it). NULL when it
   can't, having said why. */
unsigned char *WordRead(short ref, long *n)
{
    WordFile w;
    long ok;
    SetWatch();
    memset(&w, 0, sizeof(w));
    w.read = Rd;
    w.resize = BigRoom;
    w.ref = (void *)(long)ref;
    GetEOF(ref, &w.length);
    ok = ReadDocx(&w);
    InitCursor();
    if (!ok) {
        ErrorAlert(w.why, 0);
        return NULL;
    }
    *n = w.outLength;
    return w.out;
}
