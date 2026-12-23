/*
 * pages.h - the shared front and back pages (pages.c): kept once for each
 * pen name, put round every book printed or exported.
 */
#ifndef PAGES_H
#define PAGES_H

#define kPagesFixed 5       /* Copyright, Dedication, Also By; Acknowledgments, About the Author */
#define kPagesMax   40      /* with those the writer adds */

typedef struct {
    unsigned char   name[64];
    unsigned char   back;       /* after the book, else before it */
    unsigned char   fixed;      /* one of Nova's own: stays in the list */
    unsigned char  *t;          /* its text, as typed, CR line ends (malloc'd) */
    long            n;
} SharedPage;

/* Where the pages are in the text while a book is printed or exported
   (matter in g's buffer: PagesIn, PagesOut in library.c). p[] has one
   entry for each page, in order, and one for the book's own start. */
typedef struct {
    long            at;         /* where it starts */
    unsigned char   bare;       /* no heading in the text: label names it */
    unsigned char   centre;     /* a dedication: centred, a third down */
    unsigned char   label[64];
} PageStart;

typedef struct {
    unsigned char   on;
    long            front, back;    /* the book itself: [front, back) */
    short           n;
    PageStart       p[kPagesMax + 1];
} PageMap;

extern PageMap gPages;          /* markdown.c */
int  InPages(long s);           /* is s in one of the pages? */
int  PageStarts(long s);            /* the entry that starts at s, or -1 */
int  PageCentred(long s);       /* is s in a centred page? */

/* pages.c. A file: "# <pen name>", its pages under "## Front: Copyright"
   and so on. first: with one name only, whatever name is there is it. */
long PagesRead(const unsigned char *f, long n, const unsigned char *pen, int first,
               SharedPage *pg);
long PagesWrite(const unsigned char *f, long n, const unsigned char *pen, int first,
                const SharedPage *pg, long npg, unsigned char **out);
long PagesRename(const unsigned char *f, long n, const unsigned char *pen, int first,
                 const unsigned char *now, unsigned char **out);
long PagesLast(const unsigned char *f, long n, const unsigned char *pen, unsigned char **out);
void PagesFree(SharedPage *pg, long npg);
int  PagesMake(const SharedPage *pg, long npg, const unsigned char *title,
               const unsigned char *author, long year, long bookLen, int bookHeaded,
               unsigned char **front, long *nFront, unsigned char **back, long *nBack,
               PageMap *map);
#endif
