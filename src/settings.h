/* settings.h: a book's settings as plain text, in
   "Settings.txt" (settings.c says how). Text is Mac Roman, Pascal strings. */
#ifndef SETTINGS_H
#define SETTINGS_H

#define kSetNotes 32            /* notes dismissed that are held (kMaxDismissed) */

typedef struct {
    long goal, colour, design;
    unsigned char noPages;      /* goes out without the shared pages */
    unsigned char oneFront;     /* a series': one front matter */
    unsigned char byline[64], headName[64], headTitle[64];
    short nNotes;
    unsigned long notes[kSetNotes];     /* ride.c's Hash of each */
} BookSet;

/* Reads the file's n bytes over *s, which comes in as the old place has
   the settings: a line that's missing or makes no sense leaves it. False:
   no memory. */
int SetRead(const unsigned char *t, long n, int series, BookSet *s);

/* The file's new bytes (*out of them, for the caller to free) once the
   settings that were `was` are `now`. t is NULL if there's no file.
   NULL: nothing to write, or no memory (*err). */
unsigned char *SetWrite(const unsigned char *t, long n, int series, const BookSet *was,
                        const BookSet *now, long *out, int *err);

/* Are they all the same? */
int SetSame(const BookSet *a, const BookSet *b);

#endif
