/* neoout.h: a book written as NEO keeps its own (neoout.c) */

typedef struct {
    const unsigned char *title, *author, *series;   /* Pascal strings, Mac Roman */
    const unsigned char *folder;    /* the folder's name: the book's id in NEO */
    const char     *stamp;          /* a few letters, unlike any other export's: for the ids */
    const char     *now;            /* "2026-12-21T18:04:00.000Z" */
    short           zone;           /* minutes east of Greenwich here */
    long            goal, words;
    /* its companion files' text, Mac Roman with CR line ends; NULL: none */
    unsigned char  *notes, *darl, *cards, *stats;
    long            notesN, darlN, cardsN, statsN;
    /* the files, one at a time, "chapters/x.html" in the folder inside */
    void          (*open)(const char *name);
    void          (*put)(unsigned char b);
    void          (*close)(void);
} NeoSave;

/* The book in g's buffer (with the shared pages, if PagesIn put them
   there): 0, or 1 if memory ran out. */
int  NeoWrite(NeoSave *n);

/* "book-salt-road-<stamp>", at most 31 letters: a folder NEO will list */
void NeoFolder(const unsigned char *title, const char *stamp, unsigned char *out);
