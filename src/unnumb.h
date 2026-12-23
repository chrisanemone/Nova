/* unnumb.h: the chapters with no number, by their names, for markdown.c
   and neo.c: Prologue and Epilogue, as in NEO; Preface, Foreword and
   Introduction (Nova's own); and, as NEO has them, the pages at
   the back and a part's page. Any may have a title after a colon:
   "Prologue: The Storm", "Part Two: The Sea". */

/* t[0..n) is w, but for capitals, or w and a colon. -1, or w's length. */
static long NameIs(const unsigned char *t, long n, const char *w)
{
    long i;
    for (i = 0; w[i]; i++) {
        unsigned char c = i < n ? t[i] : 0;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != (unsigned char)w[i])
            return -1;
    }
    return i == n || t[i] == ':' ? i : -1;
}

static int UnnumberedName(const unsigned char *t, long n)
{
    static const char *const names[] = { "prologue", "epilogue", "preface", "foreword",
        "introduction", "acknowledgments", "acknowledgements", "about the author",
        "copyright", "dedication", "epigraph" };
    static const char *const parts[] = { "one", "two", "three", "four", "five", "six", "seven",
        "eight", "nine", "ten", "eleven", "twelve" };
    unsigned k;
    long i;
    while (n > 0 && t[n - 1] == ' ')
        n--;
    for (k = 0; k < sizeof(names) / sizeof(names[0]); k++)
        if (NameIs(t, n, names[k]) >= 0)
            return 1;
    if (n < 6 || (t[0] | 32) != 'p' || (t[1] | 32) != 'a' || (t[2] | 32) != 'r' ||
        (t[3] | 32) != 't' || t[4] != ' ')
        return 0;
    t += 5;
    n -= 5;
    for (k = 0; k < sizeof(parts) / sizeof(parts[0]); k++)
        if (NameIs(t, n, parts[k]) >= 0)
            return 1;
    for (i = 0; i < n && t[i] >= '0' && t[i] <= '9'; i++)
        ;
    if (i == 0)                         /* II, in capitals */
        for (; i < n && (t[i] == 'I' || t[i] == 'V' || t[i] == 'X'); i++)
            ;
    return i > 0 && (i == n || t[i] == ':');
}
