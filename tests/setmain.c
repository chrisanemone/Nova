/* setmain.c - runs one case of settings/cases.json through src/settings.c,
   for run.py. On stdin, a line each:
     series 0|1
     file <hex> | file -          the settings file, or none
     old <key> <value>            as the resource fork has it
     change <key> <value>         then
   Text is hex (Mac Roman). Out: what is read, then the file after a save. */
#include <stdio.h>
#include <stdlib.h>
#include "nova.h"
#include "settings.h"

static long Hex(const char *s, unsigned char *o)
{
    long n = 0;
    unsigned v;
    while (sscanf(s, "%2x", &v) == 1) {
        o[n++] = v;
        s += 2;
    }
    return n;
}

static void Put(BookSet *s, const char *k, const char *v)
{
    unsigned char *p = !strcmp(k, "byline") ? s->byline : !strcmp(k, "headName") ? s->headName :
                       !strcmp(k, "headTitle") ? s->headTitle : NULL;
    if (p)
        p[0] = Hex(v, p + 1);
    else if (!strcmp(k, "goal")) s->goal = atol(v);
    else if (!strcmp(k, "colour")) s->colour = atol(v);
    else if (!strcmp(k, "design")) s->design = atol(v);
    else if (!strcmp(k, "noPages")) s->noPages = atol(v);
    else if (!strcmp(k, "oneFront")) s->oneFront = atol(v);
    else if (!strcmp(k, "note")) {              /* as ride.c's Dismiss */
        if (s->nNotes == kSetNotes)
            memmove(s->notes, s->notes + 1, --s->nNotes * sizeof(s->notes[0]));
        s->notes[s->nNotes++] = strtoul(v, NULL, 16);
    } else
        exit(2);
}

static void Str(const char *k, const unsigned char *p)
{
    short i;
    printf("%s ", k);
    for (i = 1; i <= p[0]; i++)
        printf("%02x", p[i]);
    printf("\n");
}

int main(void)
{
    static char line[70000], k[32], v[70000];
    unsigned char *file = NULL, *o;
    long n = 0, m;
    int series = 0, err, i, read = 0;
    BookSet s, was;

    memset(&s, 0, sizeof(s));
    while (fgets(line, sizeof(line), stdin)) {
        v[0] = 0;
        if (sscanf(line, "series %d", &series) == 1)
            continue;
        if (!strncmp(line, "file ", 5)) {
            if (line[5] != '-') {
                file = malloc(strlen(line));
                n = Hex(line + 5, file);
            }
        } else if (sscanf(line, "old %31s %69999s", k, v) >= 1)
            Put(&s, k, v);
        else if (sscanf(line, "change %31s %69999s", k, v) >= 1) {
            if (!read && file && !SetRead(file, n, series, &s))
                return 3;
            if (!read)
                was = s;
            read = 1;
            Put(&s, k, v);
        } else if (!strncmp(line, "read", 4)) {
            if (file && !SetRead(file, n, series, &s))
                return 3;
            was = s;
            read = 1;
            printf("goal %ld\ncolour %ld\ndesign %ld\nnoPages %d\noneFront %d\n", s.goal, s.colour,
                   s.design, s.noPages, s.oneFront);
            Str("byline", s.byline);
            Str("headName", s.headName);
            Str("headTitle", s.headTitle);
            for (i = 0; i < s.nNotes; i++)
                printf("note %08lX\n", s.notes[i]);
        }
    }
    o = SetWrite(file, n, series, &was, &s, &m, &err);
    if (err)
        return 4;
    if (o) {
        printf("written ");
        fwrite(o, 1, m, stdout);
    } else
        printf("same");
    return 0;
}
