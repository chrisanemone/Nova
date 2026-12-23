/* docx.h: Word's .docx files, read (docx.c) and made (todocx.c).
 *
 * Neither makes any Toolbox call: the file is reached through read and
 * write here, so the shared tests build them on Linux. word.c is Nova's
 * side. */

#ifndef DOCX_H
#define DOCX_H

typedef struct WordFile {
    /* the file to read: the .docx, or the RTF to make one from */
    long length;
    /* n bytes at `at`, into to; how many it got, or -1 */
    long (*read)(struct WordFile *w, long at, void *to, long n);
    /* n bytes into the new .docx at `at`: at its end, or over what is there;
       how many went, or -1 (for MakeDocx) */
    long (*write)(struct WordFile *w, long at, const void *from, long n);
    /* memory: realloc (p may be NULL), or free when n is 0; NULL if none */
    void *(*resize)(void *p, long n);
    void *ref, *newRef;         /* the caller's own: the two files */
    /* what ReadDocx made: RTF, in memory from resize, for the caller to free */
    unsigned char *out;
    long outLength;
    char why[200];              /* when they return 0: a C string */
} WordFile;

/* 1: done, 0: it couldn't (see why) */
long ReadDocx(WordFile *w);     /* .docx to RTF, in out */
long MakeDocx(WordFile *w);     /* RTF, as export.c writes it, to .docx */

#endif
