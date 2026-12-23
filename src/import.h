/* import.h: what import.c (manuscripts) and neo.c (NEO's books) share: a
   growing buffer of text, in Mac Roman with Markdown's marks. */
typedef struct {
    unsigned char *p;
    long n, cap;
    int err;                    /* out of memory: what follows is lost */
} Buf;

void MdPut(Buf *b, const void *s, long len);
void MdPutC(Buf *b, unsigned char c);
void MdPutS(Buf *b, const char *s);
void MdPutU(Buf *b, unsigned long u);           /* by Unicode */
/* text with a style a letter (1 bold, 2 italic, 4 underlined, 8 struck) */
void MdStyled(Buf *o, const unsigned char *t, unsigned char *st, long n);
