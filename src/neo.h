/* neo.h: a book of NEO's, read (neo.c) */
#define kNeoRoom    -1          /* out of memory */
#define kNeoNot     -2          /* not a NEO book's book.json */
#define kNeoMissing -3          /* a chapter's file isn't there (missing) */
#define kNeoScript  -4          /* a screenplay */

/* Reads file name in the book's folder ("chapters/x.html": in the folder
   inside), as it is, into a block from BigRoom; NULL if it isn't there. */
typedef unsigned char *(*NeoFile)(const char *name, long *n);

typedef struct {
    unsigned char title[256], author[256];      /* Pascal strings */
    long chapters, goal;
    long darlings;
    char missing[64];
    /* blocks from BigRoom, Mac Roman with LF line ends; NULL: none */
    unsigned char *md, *notes, *darl, *cards, *stats;
    long mdN, notesN, darlN, cardsN, statsN;    /* md has a sentinel after it */
} NeoBook;

/* The book whose book.json is json (n long, let go): 0, or an error. zone:
   minutes east of Greenwich here (NEO keeps some times as Greenwich's). */
short NeoRead(unsigned char *json, long n, NeoFile get, short zone, NeoBook *b);
void NeoFree(NeoBook *b);
