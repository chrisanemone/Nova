/*
 * progress.c - Book > Progress...: the book's words, today's, how far to
 * its goal, a few figures (streak, best day, pace, time) and a chart of
 * the last 30 days, as NEO's; the daily goal and the book's goal are set
 * there too.
 *
 * Each book keeps a day-by-day record in a plain file any spreadsheet
 * opens: "Statistics.csv" in a book folder, "<name> Statistics.csv" beside
 * a single file. A row a day the book was open: the date, its words at the
 * start of the day and at the last save, the words written, and the
 * minutes spent writing (a minute with an edit in it) and open (a minute
 * with the book the front window while Nova is in front). It is held in
 * memory with the book (g.history) and written whenever its state is
 * (WriteState). Before it, the record was kept in the resource fork
 * ('FOdy' 128, without the minutes), for one evening: it is read from
 * there if there is no file yet, and taken out once the file is written.
 */
#include "nova.h"

#define kDayType  'FOdy'
#define kChartDays 30
#define kMaxFile  262144L

typedef struct {
    unsigned long day;          /* Today()'s number */
    long          start, end;   /* words at the start of the day, at the last save; -1 not known */
    long          writeMin, openMin;
} DayWords;

static const char kHeader[] =
    "Date,Words at start,Words at end,Words written,Minutes writing,Minutes open\n";

/* the record worked on: the open book's, or (target) a closed book's,
   read for the Progress window from the Library */
static Handle *target;
#define HIST (*(target ? target : &g.history))

static long NDays(void)
{
    return HIST ? GetHandleSize(HIST) / (long)sizeof(DayWords) : 0;
}

static DayWords *Days(void)
{
    return HIST ? (DayWords *)*HIST : NULL;
}

void HistoryForget(void)
{
    if (g.history)
        DisposeHandle(g.history);
    g.history = NULL;
}

/* the entry for day, made if there is none (days stay in order) */
static long DayEntry(unsigned long day)
{
    DayWords now, *d;
    long n, i;

    if (!HIST && !(HIST = NewHandle(0)))
        return -1;
    n = NDays();
    d = Days();
    for (i = n; i > 0 && d[i - 1].day >= day; i--)
        if (d[i - 1].day == day)
            return i - 1;
    now.day = day;
    now.start = now.end = -1;
    now.writeMin = now.openMin = 0;
    if (PtrAndHand(&now, HIST, sizeof(DayWords)) != noErr)
        return -1;
    d = Days();
    if (i < n) {
        BlockMoveData(&d[i], &d[i + 1], (n - i) * sizeof(DayWords));
        d[i] = now;
    }
    return i;
}

/* the old record in the resource fork, with the book's resource file
   current (ReadState) */
void HistoryRead(void)
{
    Handle h;
    long n, i, k;

    HistoryForget();
    if (g.omni)                         /* an omnibus keeps no statistics */
        return;
    h = Get1Resource(kDayType, 128);
    if (!h || GetHandleSize(h) % 12 != 0)
        return;
    n = GetHandleSize(h) / 12;
    for (i = 0; i < n; i++) {
        long *v = (long *)(*h + i * 12);
        unsigned long day = (unsigned long)v[0];
        long start = v[1], end = v[2];
        if ((k = DayEntry(day)) < 0)
            break;
        Days()[k].start = start;
        Days()[k].end = end;
    }
}

/* today's start and words now into the record (if they're counted yet) */
static void NoteToday(void)
{
    long k;
    DayWords *d;
    if (g.wordsPending)
        return;
    (void)TodayWords();                 /* a new day: start it */
    k = DayEntry(g.baseDay);
    if (k < 0)
        return;
    d = &Days()[k];
    if (d->start != g.baseWords || d->end != g.words) {
        d->start = g.baseWords;
        d->end = g.words;
        g.histDirty = true;
    }
}

/* ---- the file ---- */

static Boolean StatsSpecOf(FSSpec *book, Boolean folder, FSSpec *f, OSErr *err)
{
    if (folder)
        *err = FSMakeFSSpec(book->vRefNum, book->parID, "\pStatistics.csv", f);
    else
        *err = Companion(book, " Statistics.csv", f);
    return *err == noErr || *err == fnfErr;
}

static Boolean StatsSpec(FSSpec *f, OSErr *err)
{
    return g.hasFile && StatsSpecOf(&g.spec, g.folderBook, f, err);
}

/* a number, or -1 for none, or one too long for a long; s up to e */
static long Number(const char *s, const char *e)
{
    long v = 0;
    Boolean any = false;
    for (; s < e; s++)
        if (*s >= '0' && *s <= '9') {
            if (v > (2147483647L - (*s - '0')) / 10)
                return -1;
            v = v * 10 + (*s - '0');
            any = true;
        }
    return any ? v : -1;
}

/* "2026-12-15", or as a spreadsheet may write it back, "12/15/2026" or
   "12/15/26": the day's number, or 0 */
static unsigned long DateDay(const char *s, const char *e)
{
    long p[3];
    short n = 0;
    DateTimeRec dt;
    unsigned long secs;

    p[0] = p[1] = p[2] = 0;
    for (; s < e && n < 3; s++) {
        if (*s >= '0' && *s <= '9') {
            if ((p[n] = p[n] * 10 + (*s - '0')) > 9999)
                return 0;
        }
        else if ((*s == '-' || *s == '/' || *s == '.') && p[n] > 0)
            n++;
    }
    if (n < 2)
        return 0;
    memset(&dt, 0, sizeof(dt));
    if (p[0] > 31) {                    /* year first */
        dt.year = p[0]; dt.month = p[1]; dt.day = p[2];
    } else {
        dt.month = p[0]; dt.day = p[1]; dt.year = p[2] < 100 ? 2000 + p[2] : p[2];
    }
    if (dt.year < 1904 || dt.year > 2039 || dt.month < 1 || dt.month > 12 ||
        dt.day < 1 || dt.day > 31)
        return 0;
    dt.hour = 12;
    DateToSeconds(&dt, &secs);
    return secs / 86400UL;
}

static void ParseLine(const char *s, const char *e)
{
    const char *f[6], *fe[6];
    short n = 0;
    Boolean quoted = false;
    unsigned long day;
    long k;

    f[0] = s;
    for (; s < e; s++) {
        if (*s == '"')
            quoted = !quoted;
        else if (*s == ',' && !quoted) {
            fe[n] = s;
            if (++n == 6)
                break;
            f[n] = s + 1;
        }
    }
    if (n < 6)
        fe[n++] = e;
    if (n < 3 || !(day = DateDay(f[0], fe[0])))
        return;                         /* the heading, or not a day */
    if ((k = DayEntry(day)) < 0)
        return;
    Days()[k].start = Number(f[1], fe[1]);
    Days()[k].end = Number(f[2], fe[2]);
    Days()[k].writeMin = n > 4 && Number(f[4], fe[4]) > 0 ? Number(f[4], fe[4]) : 0;
    Days()[k].openMin = n > 5 && Number(f[5], fe[5]) > 0 ? Number(f[5], fe[5]) : 0;
}

/* After opening a book (g.spec known): its file, if it has one, in place
   of what ReadState found. */
static void ReadStats(FSSpec *f)
{
    short ref;
    long len;
    char *buf, *s, *e, *p;

    if (FSpOpenDF(f, fsRdPerm, &ref) != noErr)
        return;
    if (GetEOF(ref, &len) == noErr && len > 0 && len <= kMaxFile &&
        (buf = (char *)malloc(len)) != NULL) {
        if (FSRead(ref, &len, buf) == noErr) {
            if (HIST)
                DisposeHandle(HIST);
            HIST = NULL;
            s = buf;
            e = buf + len;
            while (s < e) {
                for (p = s; p < e && *p != 13 && *p != 10; p++)
                    ;
                ParseLine(s, p);
                s = p + 1;
            }
        }
        free(buf);
    }
    FSClose(ref);
}

static void OmniStatsLoad(void);

void HistoryLoad(void)
{
    FSSpec f;
    OSErr err;

    if (g.omni) {
        OmniStatsLoad();
        return;
    }
    g.seenEdit = g.lastEditTick;
    g.histDirty = false;
    if (StatsSpec(&f, &err) && err == noErr)
        ReadStats(&f);
}

static OSErr putErr;                    /* the first Put that found no memory */

static void Put(Handle h, const char *s)
{
    if (!putErr)
        putErr = PtrAndHand(s, h, strlen(s));
}

static void PutNum(Handle h, long v)
{
    char tmp[16];
    short n = 0;
    if (v < 0)
        return;                         /* not known: left empty */
    do {
        tmp[15 - n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0);
    if (!putErr)
        putErr = PtrAndHand(tmp + 16 - n, h, n);
}

static OSErr WriteFile(FSSpec *f, Handle text)
{
    short ref;
    long len = GetHandleSize(text);
    OSErr err;

    err = FSpCreate(f, 'ttxt', 'TEXT', smSystemScript);
    if (err && err != dupFNErr)
        return err;
    err = FSpOpenDF(f, fsRdWrPerm, &ref);
    if (err)
        return err;
    HLock(text);
    err = FSWrite(ref, &len, *text);
    HUnlock(text);
    if (!err)
        err = SetEOF(ref, len);
    FSClose(ref);
    FlushVol(NULL, f->vRefNum);
    return err;
}

static OSErr WriteHist(FSSpec *f);
static void OmniStatsWrite(void);
static void OmniBookWindow(void);
static Handle MergeHist(Handle *hs, short n);

/* the record into its file, if it has changed or isn't there; with the
   book's resource fork open and current (WriteState), whose old record
   then goes */
void HistoryWrite(void)
{
    FSSpec f;
    OSErr err;
    Handle h;
    long n;

    if (g.omni) {
        OmniStatsWrite();
        return;
    }
    if (g.readOnly)
        return;
    NoteToday();
    if (!StatsSpec(&f, &err) || (n = NDays()) == 0)
        return;
    if (err == noErr && !g.histDirty)
        goto written;
    if (WriteHist(&f) != noErr)
        return;
    g.histDirty = false;
written:
    h = Get1Resource(kDayType, 128);    /* the old record, now in the file */
    if (h) {
        RemoveResource(h);
        DisposeHandle(h);
    }
}

/* HIST into its file f */
static OSErr WriteHist(FSSpec *f)
{
    Handle text;
    long i, n = NDays();
    DayWords *d;
    DateTimeRec dt;
    char date[16];
    OSErr err;

    text = NewHandle(0);
    if (!text)
        return memFullErr;
    putErr = noErr;
    Put(text, kHeader);
    for (i = 0; i < n; i++) {
        d = &Days()[i];
        SecondsToDate(d->day * 86400UL + 43200UL, &dt);
        date[0] = (char)('0' + dt.year / 1000);
        date[1] = (char)('0' + dt.year / 100 % 10);
        date[2] = (char)('0' + dt.year / 10 % 10);
        date[3] = (char)('0' + dt.year % 10);
        date[4] = '-';
        date[5] = (char)('0' + dt.month / 10);
        date[6] = (char)('0' + dt.month % 10);
        date[7] = '-';
        date[8] = (char)('0' + dt.day / 10);
        date[9] = (char)('0' + dt.day % 10);
        date[10] = ',';
        date[11] = 0;
        Put(text, date);
        d = &Days()[i];                 /* (Put may move the record) */
        PutNum(text, d->start);
        Put(text, ",");
        d = &Days()[i];
        PutNum(text, d->end);
        Put(text, ",");
        d = &Days()[i];
        PutNum(text, d->start >= 0 && d->end >= 0
                     ? (d->end > d->start ? d->end - d->start : 0) : -1);
        Put(text, ",");
        d = &Days()[i];
        PutNum(text, d->writeMin);
        Put(text, ",");
        d = &Days()[i];
        PutNum(text, d->openMin);
        Put(text, "\n");
    }
    err = putErr ? putErr : WriteFile(f, text);
    DisposeHandle(text);
    return err;
}

/* In the main loop: a minute the front book is open, and one it's written
   in, counted once each. */
void HistoryTick(void)
{
    unsigned long secs, m;
    long k;
    Boolean wrote;

    BookVol *v = NULL;
    Boolean dirty = false;

    if (!g.win || FrontWindow() != g.win || !g.inForeground || g.readOnly)
        return;
    GetDateTime(&secs);
    m = secs / 60;
    wrote = g.lastEditTick != g.seenEdit;
    g.seenEdit = g.lastEditTick;
    if (m == g.openMin && (!wrote || m == g.writeMin))
        return;
    if (g.omni) {                       /* the minute is the caret's book's */
        short b = OmniBookAt(g.selStart);
        if (b < 0 || b >= g.nVols)
            return;
        v = &g.vols[b];
        target = &v->history;
    }
    if ((k = DayEntry(secs / 86400UL)) >= 0) {
        if (m != g.openMin) {
            Days()[k].openMin++;
            dirty = true;
        }
        if (wrote && m != g.writeMin) {
            Days()[k].writeMin++;
            dirty = true;
        }
    }
    g.openMin = m;
    if (wrote)
        g.writeMin = m;
    if (v) {
        if (dirty)
            v->histDirty = true;
        target = NULL;
    } else if (dirty)
        g.histDirty = true;
}

/* ---- an omnibus: each book keeps its own statistics, as when it is open
   on its own. Its words are those it was last saved with ('FOwc', kept
   up to date as the omnibus saves it); a minute open or writing goes to
   the book the caret is in. ---- */

/* today's start for book v: the record's, or its words now */
static void OmniBase(BookVol *v)
{
    if (v->baseDay != Today()) {
        v->baseDay = Today();
        v->base = v->words;
    }
}

static void OmniStatsLoad(void)
{
    short i;
    long n;
    FSSpec f;
    OSErr err;

    for (i = 0; i < g.nVols; i++) {
        BookVol *v = &g.vols[i];
        OmniReadCount(i);
        if (v->words < 0) {             /* never counted: now */
            long base, end;
            OmniRange(i, &base, &end);
            v->words = CountRange(base, end);
        }
        target = &v->history;
        if (StatsSpecOf(&v->spec, v->folder, &f, &err) && err == noErr)
            ReadStats(&f);
        n = NDays();
        v->baseDay = Today();
        v->base = n > 0 && Days()[n - 1].day == Today() && Days()[n - 1].start >= 0
                  ? Days()[n - 1].start : v->words;
        target = NULL;
    }
}

static void OmniStatsWrite(void)
{
    short i;
    long k;
    FSSpec f;
    OSErr err;

    if (g.readOnly)
        return;
    for (i = 0; i < g.nVols; i++) {
        BookVol *v = &g.vols[i];
        if (v->words < 0)
            continue;
        OmniBase(v);
        target = &v->history;
        if ((k = DayEntry(v->baseDay)) >= 0 &&
            (Days()[k].start != v->base || Days()[k].end != v->words)) {
            Days()[k].start = v->base;
            Days()[k].end = v->words;
            v->histDirty = true;
        }
        if (NDays() > 0 && StatsSpecOf(&v->spec, v->folder, &f, &err) &&
            (err == fnfErr || v->histDirty) && WriteHist(&f) == noErr)
            v->histDirty = false;
        target = NULL;
    }
}

/* ---------------------------------------------------------------- the window */

enum { iPOK = 1, iPCancel, iPTitle, iPNumbers, iPChart, iPDailyLabel, iPDaily,
       iPBookLabel, iPBook, iPStats, iPSeries };
#define kProgressDlg 134

static long daily[kChartDays], total[kChartDays];
static Boolean known;                   /* any day in the history */

static void AddNum(Str255 s, long n)
{
    char tmp[16];
    int len = 0, i, digits = 0;
    if (n < 0)
        n = 0;
    do {
        if (digits && digits % 3 == 0)
            tmp[len++] = ',';
        tmp[len++] = (char)('0' + n % 10);
        n /= 10;
        digits++;
    } while (n > 0);
    for (i = len - 1; i >= 0 && s[0] < 255; i--)
        s[++s[0]] = (unsigned char)tmp[i];
}

/* a day's words written, or -1 if not known */
static long Written(DayWords *d)
{
    if (d->start < 0 || d->end < 0)
        return -1;
    return d->end > d->start ? d->end - d->start : 0;
}

static long streak, best, average, pace, perHour, todayWrite, todayOpen;
static long bWords, bGoal, bToday;      /* the book shown: its words, goal, today's */
static Boolean bSeries;                 /* it is a whole series */
/* A series can be shown with its book: setup(all) puts the book's or
   the series' figures in the above, title and target */
static void (*setup)(Boolean all, Str255 title);

/* the 30 days ending today: words written each day, and the book's words
   at the end of each (carried over days it wasn't opened); and the
   figures over them */
static void Gather(void)
{
    unsigned long today = Today(), first = today - (kChartDays - 1), day;
    long n, i, j = 0, last = -1, w, sum = 0, days = 0, mins = 0, minWords = 0, need;
    DayWords *d;

    if (!target)
        NoteToday();
    n = NDays();
    d = Days();
    known = n > 0;
    /* the words before the chart begins: the last day before it */
    for (i = 0; i < n && d[i].day < first; i++)
        if (d[i].end >= 0)
            last = d[i].end;
    j = i;
    if (last < 0 && j < n)
        last = d[j].start;
    if (last < 0)
        last = 0;
    for (i = 0; i < kChartDays; i++) {
        day = first + i;
        daily[i] = 0;
        while (j < n && d[j].day < day)
            j++;
        if (j < n && d[j].day == day) {
            if ((w = Written(&d[j])) > 0)
                daily[i] = w;
            if (d[j].end >= 0)
                last = d[j].end;
            if (d[j].writeMin > 0 && w >= 0) {
                mins += d[j].writeMin;
                minWords += w;
            }
        }
        total[i] = last;
        if (daily[i] > 0) {
            sum += daily[i];
            days++;
        }
    }
    /* best day, ever */
    best = 0;
    for (i = 0; i < n; i++)
        if (Written(&d[i]) > best)
            best = Written(&d[i]);
    /* the streak: days in a row on the goal (any words, with none set),
       to today, or to yesterday while today's is still to come */
    need = g.goal > 0 ? g.goal : 1;
    streak = 0;
    i = n - 1;
    for (day = today; i >= 0; day--) {
        while (i >= 0 && d[i].day > day)
            i--;
        w = i >= 0 && d[i].day == day ? Written(&d[i]) : 0;
        if (w < need) {
            if (day == today)
                continue;
            break;
        }
        streak++;
    }
    average = days ? sum / days : 0;
    /* the pace: words a day over the chart's days, or since the first */
    if (n > 0) {
        long span = (long)(today - d[0].day) + 1;
        pace = sum / (span < kChartDays ? span : kChartDays);
    } else
        pace = 0;
    perHour = mins >= 10 ? minWords * 60 / mins : 0;
    todayWrite = todayOpen = 0;
    if (n > 0 && d[n - 1].day == today) {
        todayWrite = d[n - 1].writeMin;
        todayOpen = d[n - 1].openMin;
    }
}

static void AddStr(Str255 s, const char *t)
{
    while (*t && s[0] < 255)
        s[++s[0]] = (unsigned char)*t++;
}

static void AddTime(Str255 s, long m)
{
    if (m >= 60) {
        AddNum(s, m / 60);
        AddStr(s, " hr ");
        m %= 60;
    }
    AddNum(s, m);
    AddStr(s, " min");
}

static void Centre(Rect *r, short y, Str255 s)
{
    MoveTo(r->left + (r->right - r->left - StringWidth(s)) / 2, y);
    DrawString(s);
}

/* two lines of figures under the big numbers */
static void DrawStats(Rect *r)
{
    Str255 s;

    TextFont(kFontIDGeneva);
    TextSize(9);
    TextFace(0);
    s[0] = 0;
    AddStr(s, "Streak: ");
    AddNum(s, streak);
    AddStr(s, streak == 1 ? " day" : " days");
    AddStr(s, "     Best day: ");
    AddNum(s, best);
    AddStr(s, "     Average: ");
    AddNum(s, average);
    AddStr(s, " a writing day");
    if (perHour > 0) {
        AddStr(s, "     ");
        AddNum(s, perHour);
        AddStr(s, " an hour");
    }
    Centre(r, r->top + 10, s);
    s[0] = 0;
    AddStr(s, "Today: ");
    AddTime(s, todayWrite);
    AddStr(s, " writing, ");
    AddTime(s, todayOpen);
    AddStr(s, " open.");
    if (bGoal > 0 && bWords >= bGoal)
        AddStr(s, "     The book has reached its goal.");
    else if (bGoal > 0 && pace > 0) {
        Str255 date;
        unsigned long left = (bGoal - bWords + pace - 1) / pace;
        if (left < 36500) {
            DateString((long)((Today() + left) * 86400UL + 43200UL), abbrevDate, date, NULL);
            AddStr(s, "     At this pace, its goal around ");
            if (s[0] + date[0] < 255) {
                memcpy(s + 1 + s[0], date + 1, date[0]);
                s[0] += date[0];
            }
            AddStr(s, ".");
        }
    }
    Centre(r, r->top + 23, s);
    TextFont(0);
    TextSize(0);
}

static void DrawNumbers(Rect *r)
{
    Str255 s;
    short w = (r->right - r->left) / 3, i, x;
    long book = bWords, today = bToday;
    for (i = 0; i < 3; i++) {
        s[0] = 0;
        if (i == 0)
            AddNum(s, book);
        else if (i == 1)
            AddNum(s, today);
        else if (bGoal > 0) {
            long pc = book >= bGoal ? 100 : book * 100 / bGoal;
            AddNum(s, pc);
            s[++s[0]] = '%';
        } else {
            s[0] = 1;
            s[1] = 0xD1;                   /* an em dash */
        }
        TextFont(kFontIDGeneva);
        TextSize(18);
        TextFace(bold);
        x = r->left + i * w + (w - StringWidth(s)) / 2;
        MoveTo(x, r->top + 20);
        DrawString(s);
        TextSize(9);
        TextFace(0);
        {
            static const unsigned char *lbl[3] = {
                "\pwords in the book", "\ptoday", "\pof the book\xD5s goal" };
            static const unsigned char *slbl[3] = {
                "\pwords in the series", "\ptoday", "\pof the series\xD5 goal" };
            const unsigned char *l = bSeries ? slbl[i] : lbl[i];
            x = r->left + i * w + (w - StringWidth(l)) / 2;
            MoveTo(x, r->top + 34);
            DrawString(l);
        }
    }
    TextFont(0);
    TextSize(0);
}

/* a dotted line across, for the goal */
static void Dots(short x0, short x1, short y)
{
    short x;
    for (x = x0; x < x1; x += 6) {
        MoveTo(x, y);
        LineTo(x + 2 < x1 ? x + 2 : x1, y);
    }
}

static void DrawChart(Rect *r)
{
    Rect area = *r, bar;
    short legendH = 14, i, bw, x, y, h;
    long maxD = 1, maxC = 1;

    area.bottom -= legendH + 4;
    EraseRect(r);
    TextFont(kFontIDGeneva);
    TextSize(9);
    TextFace(0);
    if (!known && bWords == 0) {
        MoveTo(area.left + 8, area.top + 20);
        DrawString("\pWrite something, and each day\xD5s words show here.");
    }
    for (i = 0; i < kChartDays; i++) {
        if (daily[i] > maxD) maxD = daily[i];
        if (total[i] > maxC) maxC = total[i];
    }
    if (g.goal > maxD)
        maxD = g.goal;
    if (bGoal > maxC)
        maxC = bGoal;
    bw = (area.right - area.left) / kChartDays;
    /* the day's words: bars, up to half the height */
    for (i = 0; i < kChartDays; i++) {
        h = (short)((long)daily[i] * ((area.bottom - area.top) / 2) / maxD);
        if (daily[i] > 0 && h < 1)
            h = 1;
        if (h == 0)
            continue;
        x = area.left + i * bw;
        SetRect(&bar, x + 1, area.bottom - h, x + bw - 1, area.bottom);
        FillRect(&bar, &qd.gray);
        FrameRect(&bar);
    }
    MoveTo(area.left, area.bottom);
    LineTo(area.right - 1, area.bottom);
    /* the book's words: a line; its goal: dots */
#define YOF(v) (area.bottom - 1 - (short)((long)(v) * (area.bottom - area.top - 12) / maxC))
    if (bGoal > 0)
        Dots(area.left, area.right, YOF(bGoal));
    PenSize(2, 2);
    for (i = 0; i < kChartDays; i++) {
        x = area.left + i * bw + bw / 2 - 1;
        y = YOF(total[i]) - 1;
        if (i == 0)
            MoveTo(x, y);
        else
            LineTo(x, y);
    }
    PenNormal();
#undef YOF
    /* the legend */
    y = r->bottom - 3;
    MoveTo(area.left, y);
    DrawString("\p30 days ago");
    MoveTo(area.right - StringWidth("\ptoday"), y);
    DrawString("\ptoday");
    x = area.left + 90;
    SetRect(&bar, x, y - 8, x + 8, y);
    FillRect(&bar, &qd.gray);
    FrameRect(&bar);
    MoveTo(x + 12, y);
    DrawString("\pwords each day");
    x += 12 + StringWidth("\pwords each day") + 14;
    PenSize(2, 2);
    MoveTo(x, y - 5);
    LineTo(x + 14, y - 5);
    PenNormal();
    MoveTo(x + 20, y);
    DrawString(bSeries ? "\pthe series" : "\pthe book");
    if (bGoal > 0) {
        x += 20 + StringWidth(bSeries ? "\pthe series" : "\pthe book") + 14;
        Dots(x, x + 16, y - 4);
        MoveTo(x + 22, y);
        DrawString("\pits goal");
    }
    TextFont(0);
    TextSize(0);
}

static pascal void DrawItem(DialogPtr dlg, short item)
{
    short type;
    Handle h;
    Rect r;
    GetDialogItem(dlg, item, &type, &h, &r);
    if (item == iPNumbers)
        DrawNumbers(&r);
    else if (item == iPStats)
        DrawStats(&r);
    else
        DrawChart(&r);
}

static void SetNum(DialogPtr dlg, short item, long v)
{
    short type;
    Handle h;
    Rect r;
    Str255 s;
    GetDialogItem(dlg, item, &type, &h, &r);
    if (v > 0)
        NumToString(v, s);
    else
        s[0] = 0;
    SetDialogItemText(h, s);
}

static Boolean GetNum(DialogPtr dlg, short item, long *v)
{
    short type;
    Handle h;
    Rect r;
    Str255 s;
    GetDialogItem(dlg, item, &type, &h, &r);
    GetDialogItemText(h, s);
    if (s[0] == 0) {
        *v = 0;
        return true;
    }
    return ReadNumber(s, v) && *v >= 0;
}

/* The Progress window for the book in g (book), or for none (the daily
   goal only); title its name. Its goal changed: true, in *goal. */
static Boolean RunWindow(Boolean book, ConstStr255Param title, long *goal)
{
    static UserItemUPP drawUPP;
    DialogPtr dlg;
    short item, type;
    Handle h;
    Rect r;
    long dg, bg = 0;
    Boolean changed = false;

    if (!drawUPP)
        drawUPP = NewUserItemUPP(DrawItem);
    if (book)
        Gather();
    dlg = GetNewDialog(kProgressDlg, NULL, (WindowPtr)-1);
    if (!dlg)
        return false;
    GetDialogItem(dlg, iPTitle, &type, &h, &r);
    if (book) {
        SetDialogItemText(h, title);
        GetDialogItem(dlg, iPNumbers, &type, &h, &r);
        SetDialogItem(dlg, iPNumbers, type, (Handle)drawUPP, &r);
        GetDialogItem(dlg, iPChart, &type, &h, &r);
        SetDialogItem(dlg, iPChart, type, (Handle)drawUPP, &r);
        GetDialogItem(dlg, iPStats, &type, &h, &r);
        SetDialogItem(dlg, iPStats, type, (Handle)drawUPP, &r);
        SetNum(dlg, iPBook, bGoal);
        if (!setup)
            HideDialogItem(dlg, iPSeries);
        else {
            GetDialogItem(dlg, iPSeries, &type, &h, &r);
            SetControlValue((ControlHandle)h, bSeries);
        }
        GetDialogItem(dlg, iPBookLabel, &type, &h, &r);
        SetDialogItemText(h, bSeries ? "\pSeries goal:" : "\pBook goal:");
    } else {
        HideDialogItem(dlg, iPSeries);
        SetDialogItemText(h, "\pOpen a book, or choose one in the Library, to see its progress.");
        HideDialogItem(dlg, iPNumbers);
        HideDialogItem(dlg, iPChart);
        HideDialogItem(dlg, iPStats);
        HideDialogItem(dlg, iPBookLabel);
        HideDialogItem(dlg, iPBook);
    }
    SetNum(dlg, iPDaily, g.goal);
    SelectDialogItemText(dlg, iPDaily, 0, 32767);
    SetDialogDefaultItem(dlg, iPOK);
    SetDialogCancelItem(dlg, iPCancel);
    ShowWindow(dlg);
    for (;;) {
        ModalDialog(NULL, &item);
        if (item == iPCancel)
            break;
        if (item == iPSeries && setup) {
            /* the book, or the whole series: its figures in the window */
            Str255 t;
            short k;
            static const short redraw[3] = { iPNumbers, iPChart, iPStats };
            bSeries = !bSeries;
            GetDialogItem(dlg, iPSeries, &type, &h, &r);
            SetControlValue((ControlHandle)h, bSeries);
            setup(bSeries, t);
            Gather();
            GetDialogItem(dlg, iPTitle, &type, &h, &r);
            SetDialogItemText(h, t);
            SetNum(dlg, iPBook, bGoal);
            GetDialogItem(dlg, iPBookLabel, &type, &h, &r);
            SetDialogItemText(h, bSeries ? "\pSeries goal:" : "\pBook goal:");
            SetPort(dlg);
            for (k = 0; k < 3; k++) {
                GetDialogItem(dlg, redraw[k], &type, &h, &r);
                EraseRect(&r);
                DrawItem(dlg, redraw[k]);
            }
            continue;
        }
        if (item == iPOK) {
            if (!GetNum(dlg, iPDaily, &dg)) {
                SysBeep(10);
                SelectDialogItemText(dlg, iPDaily, 0, 32767);
                continue;
            }
            if (book && !GetNum(dlg, iPBook, &bg)) {
                SysBeep(10);
                SelectDialogItemText(dlg, iPBook, 0, 32767);
                continue;
            }
            g.goal = dg;
            SavePrefs();
            if (book && bg != bGoal) {
                *goal = bg;
                changed = true;
            }
            break;
        }
    }
    LeavePort(dlg);
    DisposeDialog(dlg);
    return changed;
}

/* the open book in g */
static void OpenBookWindow(void)
{
    Str255 t;
    long goal;

    WordsIdle(0);                       /* the count, if still going */
    bSeries = false;
    bWords = g.words;
    bToday = TodayWords();
    bGoal = g.bookGoal;
    GetWTitle(g.win, t);
    if (RunWindow(true, t, &goal)) {
        g.bookGoal = goal;
        if (g.hasFile)
            WriteState(&g.spec);        /* for the Library's bar too */
    }
}

/* Several books' records as one: each day, their words added up, a book
   with no row that day counting the words it had last. */
static Handle MergeHist(Handle *hs, short n)
{
    Handle out = NewHandle(0), *keep = target;
    long *at, *carry, k;
    short i;
    unsigned long day;

    if (!out)
        return NULL;
    at = (long *)calloc(n, sizeof(long));
    carry = (long *)calloc(n, sizeof(long));
    if (!at || !carry) {
        free(at);
        free(carry);
        return out;
    }
    for (;;) {
        DayWords m;
        Boolean any = false;
        day = 0xFFFFFFFFUL;             /* the earliest day not yet merged */
        for (i = 0; i < n; i++)
            if (hs[i] && at[i] < GetHandleSize(hs[i]) / (long)sizeof(DayWords)) {
                DayWords *d = (DayWords *)*hs[i] + at[i];
                if (d->day < day)
                    day = d->day;
                any = true;
            }
        if (!any)
            break;
        m.day = day;
        m.start = m.end = 0;
        m.writeMin = m.openMin = 0;
        for (i = 0; i < n; i++) {
            DayWords *d = hs[i] && at[i] < GetHandleSize(hs[i]) / (long)sizeof(DayWords)
                          ? (DayWords *)*hs[i] + at[i] : NULL;
            if (d && d->day == day) {
                long st = d->start >= 0 ? d->start : carry[i];
                long en = d->end >= 0 ? d->end : st;
                m.start += st;
                m.end += en;
                m.writeMin += d->writeMin;
                m.openMin += d->openMin;
                carry[i] = en;
                at[i]++;
            } else {
                m.start += carry[i];
                m.end += carry[i];
            }
        }
        if (PtrAndHand(&m, out, sizeof(m)) != noErr)
            break;
    }
    free(at);
    free(carry);
    (void)k;
    target = keep;
    return out;
}

static short omniShown;                 /* the book the window is for */
static Boolean omniAll;                 /* the series was shown last */
static Handle merged;

static void OmniSetup(Boolean all, Str255 title)
{
    if (all) {
        Handle *hs = (Handle *)malloc(g.nVols * sizeof(Handle));
        short i;
        long n;
        if (merged)
            DisposeHandle(merged);
        merged = NULL;
        if (hs) {
            for (i = 0; i < g.nVols; i++) {
                OmniBase(&g.vols[i]);
                hs[i] = g.vols[i].history;
            }
            merged = MergeHist(hs, g.nVols);
            free(hs);
        }
        target = &merged;
        WordsIdle(0);
        bWords = g.words;
        bToday = TodayWords();
        /* today, as the status line has it (the record's is the last save's) */
        n = NDays();
        if (n > 0 && Days()[n - 1].day == Today())
            Days()[n - 1].end = Days()[n - 1].start + bToday;
        bGoal = g.bookGoal;
        GetWTitle(g.win, title);
    } else {
        BookVol *v = &g.vols[omniShown];
        long base, end;
        OmniRange(omniShown, &base, &end);
        SetWatch();
        bWords = CountRange(base, end); /* now, saved or not */
        InitCursor();
        OmniBase(v);
        bToday = bWords > v->base ? bWords - v->base : 0;
        bGoal = v->goal;
        target = &v->history;
        memcpy(title, v->title, v->title[0] + 1);
    }
}

/* In an omnibus: the book the caret is in (its front matter: the first),
   or the whole series */
static void OmniBookWindow(void)
{
    short b = OmniBookAt(g.selStart);
    long goal;
    Str255 t;

    if (b < 0)
        b = 0;
    if (b >= g.nVols)
        return;
    omniShown = b;
    setup = OmniSetup;
    bSeries = omniAll;
    OmniSetup(bSeries, t);
    if (RunWindow(true, t, &goal)) {
        if (bSeries) {
            g.bookGoal = goal;
            WriteState(&g.spec);        /* the series' goal: in its file */
        } else
            OmniSetGoal(b, goal);
    }
    omniAll = bSeries;
    setup = NULL;
    target = NULL;
    if (merged)
        DisposeHandle(merged);
    merged = NULL;
}

/* Book > Progress...: for the front book, or with none, the daily goal */
void AskProgress(void)
{
    long goal;
    if (g.win && FrontWindow() == g.win && !g.readOnly && g.omni)
        OmniBookWindow();
    else if (g.win && FrontWindow() == g.win && !g.readOnly)
        OpenBookWindow();
    else
        RunWindow(false, "\p", &goal);
    if (g.win)
        DrawStatus(true);
}

/* From the Library: a series' progress, its n books' records added up
   (their files: books, folders). If its omnibus is open (open), the
   omnibus' series view. Its goal changed: true, in *goal. */
Boolean SeriesProgress(FSSpec *books, Boolean *folders, short n, ConstStr255Param title,
                       short open, long words, long *goal)
{
    Handle *hs, m = NULL;
    FSSpec f;
    OSErr err;
    short i;
    long k;
    Boolean changed;

    if (open >= 0) {
        BookUse(open);
        omniAll = true;
        OmniBookWindow();
        *goal = g.bookGoal;
        return true;
    }
    hs = (Handle *)calloc(n, sizeof(Handle));
    if (!hs)
        return false;
    for (i = 0; i < n; i++) {
        target = &hs[i];
        if (StatsSpecOf(&books[i], folders[i], &f, &err) && err == noErr)
            ReadStats(&f);
    }
    m = MergeHist(hs, n);
    for (i = 0; i < n; i++)
        if (hs[i])
            DisposeHandle(hs[i]);
    free(hs);
    target = &m;
    k = NDays();
    bToday = k > 0 && Days()[k - 1].day == Today() && Written(&Days()[k - 1]) > 0
             ? Written(&Days()[k - 1]) : 0;
    bWords = words >= 0 ? words : 0;
    bGoal = *goal;
    bSeries = true;
    setup = NULL;
    changed = RunWindow(true, title, goal);
    bSeries = false;
    target = NULL;
    if (m)
        DisposeHandle(m);
    return changed;
}

/* From the Library: a book's progress. If it's open (open, its number in
   books.c), as above; if not, from its Statistics.csv, with the words and
   goal the Library has for it (words -1: not counted yet). Its goal
   changed: true, in *goal, for the Library to save. */
Boolean ProgressOf(FSSpec *spec, Boolean folder, ConstStr255Param title,
                   short open, long words, long *goal)
{
    Handle h = NULL;
    FSSpec f;
    OSErr err;
    long n;
    Boolean changed;

    if (open >= 0) {
        BookUse(open);
        OpenBookWindow();
        *goal = g.bookGoal;
        return true;
    }
    target = &h;
    bSeries = false;
    if (StatsSpecOf(spec, folder, &f, &err) && err == noErr)
        ReadStats(&f);
    n = NDays();
    bToday = 0;
    if (n > 0 && Days()[n - 1].day == Today() && Written(&Days()[n - 1]) > 0)
        bToday = Written(&Days()[n - 1]);
    if (words < 0)
        words = n > 0 && Days()[n - 1].end > 0 ? Days()[n - 1].end : 0;
    bWords = words;
    bGoal = *goal;
    changed = RunWindow(true, title, goal);
    target = NULL;
    if (h)
        DisposeHandle(h);
    return changed;
}
