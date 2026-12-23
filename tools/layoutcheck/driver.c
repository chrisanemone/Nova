#include "nova.h"
#include <stdio.h>
#include <time.h>
/* load a CR-paragraph book, lay it out, dump every line record */
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    static unsigned char raw[4 << 20], out[4 << 20];
    long n = fread(raw, 1, sizeof raw, f), m = 0, i = 0;
    int reps = argc > 3 ? atoi(argv[3]) : 1, r;
    fclose(f);
    /* Markdown to Nova's form: blank-line-separated blocks become CR paragraphs */
    while (i < n) {
        long ls = i, le;
        while (i < n && raw[i] != 13 && raw[i] != 10) i++;
        le = i;
        if (i < n) i++;
        if (le == ls) { if (m && out[m-1] != 13) out[m++] = 13; continue; }
        if (m && out[m-1] != 13) out[m++] = ' ';
        memcpy(out + m, raw + ls, le - ls); m += le - ls;
    }
    while (m && out[m-1] == 13) m--;
    BufInit(m + 32768);
    BufReplace(0, 0, out, m);
    if (argc > 5)
        BufReplace(m / 2 + atol(argv[5]), 0, NULL, 0);   /* move the gap */
    g.colWidth = 480;
    g.fontSize = 12;
    g.showMarks = argc > 2 && argv[2][0] == '1';
    g.revealStart = -1;
    MeasureFonts();
#ifdef EDITS
    g.textRect.top = 0;
    g.textRect.bottom = 400;
    if (argc > 4 && argv[4][0] == 'z') {
        /* lazy layout: placeholders, the screen at a third of the way,
           some random wrapping on demand, the rest in idle slices; the
           result must be what LayoutAll gives (compared with ref/ 'l') */
        long k;
        srand(7);
        LayoutLazyAt(BufLen() / 3);
        for (k = 0; k < 50 && g.nPend; k++) {
            long pos = rand() % (BufLen() + 1);
            switch (rand() % 4) {
            case 0: LayoutAround(pos, rand() % 900); break;
            case 1: LayoutFwd(rand() % g.nLines, rand() % 900); break;
            case 2: LayoutBack(rand() % (g.nLines + 1), rand() % 900); break;
            case 3: LayoutIdle(TickCount() + 1 + rand() % 5); break;
            }
        }
        LayoutIdle(0);
        for (i = 0; i < g.nLines; i++) {
            TLine *L = &g.lines[i];
            printf("%ld %u %d %d %d %u %u\n", LineStart(i), L->len, L->height, L->base, L->x, L->flags, L->kind);
        }
        return 0;
    }
    if (argc > 4 && argv[4][0] == 'e') {
        /* random edits through the editor's path, each checked against a
           fresh layout of the resulting text */
        static const char alpha[] = "abcdefgh ijk lmn  opq*_-#>.\x0d";
        long k, pos = 0, checks = 0, L0, L1, ps, every = argc > 6 ? atol(argv[6]) : 1;
        srand(atoi(argv[5]));
        if (argc > 7 && argv[7][0] == 'z')
            LayoutLazyAt(rand() % (BufLen() + 1));     /* start with placeholders */
        else
            LayoutAll();
        for (k = 0; k < 20000; k++) {
            if (g.nPend && rand() % 3 == 0) {
                /* wrap some placeholders on demand; the text at the top of
                   the window must not move */
                long top = rand() % g.nLines, tp, a = rand() % (BufLen() + 1);
                Boolean mid;
                g.top = top;
                tp = LineStart(top);
                mid = (g.lines[top].flags & (LF_PEND | LF_FIRST)) == LF_PEND;
                switch (rand() % 5) {
                case 0: LayoutAround(a, rand() % 900); break;
                case 1: LayoutFwd(rand() % g.nLines, rand() % 900); break;
                case 2: LayoutBack(rand() % (g.nLines + 1), rand() % 900); break;
                case 3: LayoutBack(g.top, rand() % 900); break;
                case 4: LayoutIdle(TickCount() + 1 + rand() % 4); break;
                }
                if (!mid && LineStart(g.top) != tp) {
                    printf("edit %ld: top line moved from %ld to %ld\n", k, tp, LineStart(g.top));
                    return 1;
                }
            }
            if (rand() % 50 == 0)
                RebuildChapters();      /* so later edits shift the index */
            long len = BufLen(), del = 0, insLen, j, r;
            unsigned char ins[16];
            if (rand() % 10 < 8)                    /* typing near the last edit */
                pos += rand() % 41 - 20;
            else
                pos = rand() % (len + 1);           /* a jump */
            if (pos < 0) pos = 0;
            if (pos > len) pos = len;
            if (rand() % 4 == 0) {
                del = rand() % 12;
                if (del > len - pos) del = len - pos;
            }
            insLen = rand() % 3 == 0 ? 0 : rand() % 8;
            for (j = 0; j < insLen; j++)
                ins[j] = rand() % 30 ? alpha[rand() % (sizeof alpha - 2)] : 13;
            if (del == 0 && insLen == 0)
                continue;
            LayoutPrepare(pos, del, &L0, &L1);
            ps = LineStart(L0);
            BufReplace(pos, del, ins, insLen);
            r = LayoutCommit(L0, L1, ps, pos + insLen, insLen - del);
            if (r < 0)
                LayoutAll();
            pos += insLen;
            if (k % every == 0) {
                static TLine save[400000], fresh[400000];
                static Chapter chs[4000];
                long n = g.nLines, sf = g.shiftFrom, sd = g.shiftDelta, np = g.nPend, nc = g.nChaps, nSaved;
                Boolean cd = g.chapDirty;
                /* the chapter index, if kept up to date, must match a rebuild */
                if (!g.chapDirty) {
                    for (j = 0; j < nc; j++) chs[j] = g.chaps[j];
                    g.chapDirty = true;
                    RebuildChapters();
                    for (j = 0; j < nc || j < g.nChaps; j++)
                        if (j >= nc || j >= g.nChaps || chs[j].line != g.chaps[j].line) {
                            printf("edit %ld: chapter %ld at line %ld, rebuilt %ld\n", k, j,
                                   j < nc ? chs[j].line : -1, j < g.nChaps ? g.chaps[j].line : -1);
                            return 1;
                        }
                }
                /* keep the index too: wrapping placeholders below shifts it */
                nc = g.nChaps;
                for (j = 0; j < nc; j++) chs[j] = g.chaps[j];
                cd = g.chapDirty;
                for (j = 0; j < n; j++) save[j] = g.lines[j];
                nSaved = n;
                LayoutIdle(0);          /* wrap what's left, then compare */
                n = g.nLines;
                for (j = 0; j < n; j++) { fresh[j] = g.lines[j]; fresh[j].start = LineStart(j); }
                LayoutAll();
                if (g.nLines != n) { printf("edit %ld: %ld lines, fresh layout has %ld\n", k, n, g.nLines); return 1; }
                for (j = 0; j < n; j++) {
                    TLine *a = &fresh[j], *b = &g.lines[j];
                    if (a->start != b->start || a->len != b->len || a->height != b->height ||
                        a->base != b->base || a->x != b->x || a->flags != b->flags || a->kind != b->kind) {
                        printf("edit %ld: line %ld differs (start %ld vs %ld)\n", k, j, a->start, b->start);
                        return 1;
                    }
                }
                /* back to the state before the check, placeholders and all */
                n = nSaved;
                for (j = 0; j < n; j++) g.lines[j] = save[j];
                g.nLines = n; g.shiftFrom = sf; g.shiftDelta = sd; g.nPend = np;
                for (j = 0; j < nc; j++) g.chaps[j] = chs[j];
                g.nChaps = nc;
                g.chapDirty = cd;
                checks++;
            }
        }
        printf("edits ok: %ld checks, %ld lines, %ld chars\n", checks, g.nLines, BufLen());
        return 0;
    }
#endif
    clock_t t = clock();
    for (r = 0; r < reps; r++) { g.editCount++; LayoutAll(); }
    fprintf(stderr, "%ld chars, %ld lines, %.1f ms per layout\n", m, g.nLines,
            1000.0 * (clock() - t) / CLOCKS_PER_SEC / reps);
    if (argc > 4 && argv[4][0] == 'p') {       /* dump each paragraph's parse */
        long p = 0, len = BufLen();
        for (;;) {
            long pe = ParaEnd(p), k;
            ParaInfo *pi = GetPara(p, pe);
            unsigned long h = 2166136261u;
            for (k = 0; k < pi->end - pi->start; k++)
                h = (h ^ pi->st[k]) * 16777619u;
            printf("%ld %ld %d %d %lx\n", pi->start, pi->end, pi->kind, pi->prefix, h);
            if (pe >= len) break;
            p = pe + 1;
        }
        return 0;
    }
    for (i = 0; i < g.nLines; i++) {
        TLine *L = &g.lines[i];
        printf("%ld %u %d %d %d %u %u\n", L->start, L->len, L->height, L->base, L->x, L->flags, L->kind);
    }
    return 0;
}
