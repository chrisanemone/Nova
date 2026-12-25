/*
 * main.c - start-up, menus, the event loop, Apple events and preferences.
 */
#include "nova.h"
#include <Lists.h>
#include <Balloons.h>

enum { mApple = 128, mFile, mEdit, mBook, mFont, mSize, mWindow, mChapter };
#define mPage 137           /* Book > Page Colour, a submenu (136 is Context) */
#define mExport 138         /* File > Export, a submenu */
#define mVoice 140          /* Edit > Voice, a submenu (speak.c) */

enum { iAbout = 1 };
enum { iNew = 1, iOpen, iNewShelf, iAddLib, iBringIn, iImportCh, iGetInfo, iFileSep1, iClose, iSave, iSaveAs, iFileSep2, iPageSetup, iPrint,
       iPrintMs, iExport, iFileSep3, iQuit };
enum { iUndo = 1, iRedo, iEditSep1, iCut, iCopy, iPaste, iClear, iEditSep2,
       iSelectAll, iEditSep3, iFind, iFindAgain, iReplaceFind, iEditSep4, iReadAloud, iVoice };
enum { iGoal = 1, iSprint, iSmart, iTypewriter, iShowMarks, iDropCaps, iJustify, iPage, iBookSep1, iChapList,
       iNoteList, iOutline, iOutlineList, iBookSep2, iInsertNote, iNextNote, iInsertFoot, iBookSep3, iSendDarling, iDarlings,
       iJournal, iNotes, iBookSep4, iSpelling };
/* the Chapter menu: these, then one item per chapter */
enum { iPrevChap = 1, iNextChap, iChapSep1, iMoveUp, iMoveDown, iChapSep2, iHistory, iKeep };
#define kLastFixedItem    iKeep
#define kFirstChapterItem (kLastFixedItem + 2)
#define kMaxChapterItems  120

static const short kSizes[] = { 9, 10, 12, 14, 18, 24 };
#define kNumSizes 6
/* The Font menu: the fonts used lately (kRecent at most), "-", "Size",
   "More Fonts..." (the Font dialog, with every font: allFonts). The Size
   submenu: Larger, Smaller, "-", then kSizes. */
#define kRecent 5
static Str63 recent[kRecent];
static short nFontItems;
static short helpFirst;         /* Nova Help's item in the system's Help menu; 0: none */
static MenuHandle allFonts;
enum { iLarger = 1, iSmaller, iSizeSep, iFirstSize };

static ControlActionUPP scrollUPP;
static long builtChapterMenu = -1;

/* In a script the Chapter menu is the Scene menu ('MENU' 141, given the
   Chapter menu's ID): the two are swapped in the menu bar as the front
   window changes. */
static MenuHandle chapMenus[2];
static short chapShown;                 /* 1: the Scene menu is in the bar */

static void ChapterMenuFor(Boolean script)
{
    if (!chapMenus[0]) {
        chapMenus[0] = GetMenuHandle(mChapter);
        chapMenus[1] = GetMenu(141);
        if (!chapMenus[1])
            return;
        (**chapMenus[1]).menuID = mChapter;
    }
    if (!chapMenus[1] || chapShown == (script ? 1 : 0))
        return;
    DeleteMenu(mChapter);
    chapShown = script ? 1 : 0;
    InsertMenu(chapMenus[chapShown], mFont);
    builtChapterMenu = -1;              /* its chapter list is made afresh */
    while (CountMenuItems(chapMenus[!chapShown]) > kLastFixedItem)
        DeleteMenuItem(chapMenus[!chapShown], kLastFixedItem + 1);
    DrawMenuBar();
}
static WindowPtr builtChapterWin;
static short builtBook = -1;           /* in an omnibus, the book listed */
static long menuFirst;                  /* the chapter of the first item... */
static short menuItemBase = kFirstChapterItem;     /* ...which is this */
static Boolean cursorIsBeam;

/* ---------------------------------------------------------------- helpers */

void PStrFromC(unsigned char *dst, const char *src)
{
    long n = strlen(src);
    if (n > 255)
        n = 255;
    dst[0] = (unsigned char)n;
    memcpy(dst + 1, src, n);
}

void SetWatch(void)
{
    CursHandle h = GetCursor(watchCursor);
    if (h)
        SetCursor(*h);
    cursorIsBeam = false;
}

/* A message with a note icon and OK. */
void NoteMessage(const char *msg)
{
    Str255 s;
    PStrFromC(s, msg);
    ParamText(s, "\p", "\p", "\p");
    InitCursor();
    NoteAlert(130, NULL);
}

void ErrorAlert(const char *msg, OSErr err)
{
    Str255 s, num;
    PStrFromC(s, msg);
    if (err) {
        const char *pre = " (Error ";
        while (*pre && s[0] < 240)
            s[++s[0]] = (unsigned char)*pre++;
        NumToString(err, num);
        memcpy(s + 1 + s[0], num + 1, num[0]);
        s[0] += num[0];
        s[++s[0]] = ')';
    }
    ParamText(s, "\p", "\p", "\p");
    InitCursor();
    StopAlert(130, NULL);
}

/* The number someone typed: "1500", "1,500" or "1 500", at most 7 digits.
   False for anything else: StringToNum makes numbers even of letters. */
Boolean ReadNumber(ConstStr255Param s, long *v)
{
    short i, n = 0;
    *v = 0;
    for (i = 1; i <= s[0]; i++) {
        if (s[i] == ',' || s[i] == ' ' || s[i] == 0xCA)
            continue;
        if (s[i] < '0' || s[i] > '9' || ++n > 7)
            return false;
        *v = *v * 10 + (s[i] - '0');
    }
    return n > 0;
}

/* ---------------------------------------------------------------- prefs */

typedef struct {
    short   version;
    short   size;
    long    goal;
    Boolean smart, typewriter;
    Str63   fontName;
    Boolean showMarks;      /* added later: older files end before it */
    Boolean hideSide;       /* later still: stored hidden, as older files
                               have a zero pad byte here */
    Boolean noCaps;         /* drop caps off */
    Boolean sideNotes;      /* the sidebar lists placeholders */
    Str63   recent[kRecent];  /* the Font menu's fonts */
    unsigned char theme;    /* Book > Page Colour */
    MsPrefs ms;             /* File > Print Manuscript's details */
    Boolean hasPrint;       /* File > Page Setup's choices follow */
    TPrint  print;
    Boolean hasLib;         /* where the library folder is (library.c) */
    unsigned long libVol;
    long    libDir;
    Boolean spellUS;        /* US spelling, not UK (spell.c) */
    Boolean justify;        /* Book > Justify Text */
    Boolean scriptContd;    /* a script's print options (script.c) */
    Boolean scriptNoTitle;
    Boolean journalMarks;   /* the journal's Show Markdown (journal.c) */
    Boolean libSized;       /* the Library's window, if sized by hand */
    Rect    libRect;
    Boolean hasVoice;       /* Edit > Voice's choice follows (speak.c) */
    unsigned long voiceCreator;
    long    voiceID;
} Prefs;

static Boolean PrefsSpec(FSSpec *spec)
{
    short vRef;
    long dirID;
    if (FindFolder(kOnSystemDisk, kPreferencesFolderType, kCreateFolder, &vRef, &dirID))
        return false;
    FSMakeFSSpec(vRef, dirID, "\pNova Preferences", spec);
    return true;
}

static void LoadPrefs(void)
{
    FSSpec spec;
    short ref;
    long n = sizeof(Prefs);
    Prefs p;

    PStrFromC(g.fontName, "New York");
    g.fontSize = 12;
    g.goal = 1000;
    g.smart = true;
    g.typewriter = false;
    g.showMarks = true;
    g.showSide = true;
    g.dropCaps = true;
    g.revealStart = -1;
    g.fnOpen = -1;
    g.rideStart = g.ridePara = -1;

    if (PrefsSpec(&spec) && FSpOpenDF(&spec, fsRdPerm, &ref) == noErr) {
        FSRead(ref, &n, &p);
        if (n >= (long)offsetof(Prefs, showMarks) && p.version == 1) {
            if (n > (long)offsetof(Prefs, showMarks))
                g.showMarks = p.showMarks;
            if (n > (long)offsetof(Prefs, hideSide))
                g.showSide = !p.hideSide;
            if (n > (long)offsetof(Prefs, noCaps))
                g.dropCaps = !p.noCaps;
            if (n > (long)offsetof(Prefs, sideNotes))
                g.sideNotes = p.sideNotes;
            if (n >= (long)offsetof(Prefs, recent) + (long)sizeof(p.recent))
                memcpy(recent, p.recent, sizeof(recent));
            if (n > (long)offsetof(Prefs, theme) && p.theme < kNumThemes)
                g.theme = p.theme;
            if (n >= (long)offsetof(Prefs, ms) + (long)sizeof(MsPrefs))
                g.ms = p.ms;
            if (n >= (long)offsetof(Prefs, print) + (long)sizeof(TPrint) && p.hasPrint)
                SetPrintPrefs(&p.print);
            if (n >= (long)offsetof(Prefs, libDir) + (long)sizeof(long) && p.hasLib)
                SetLibraryPrefs(p.libVol, p.libDir);
            if (n >= (long)offsetof(Prefs, spellUS) + 1)
                SetSpellUS(p.spellUS);
            if (n >= (long)offsetof(Prefs, justify) + 1)
                g.justify = p.justify;
            if (n >= (long)offsetof(Prefs, scriptNoTitle) + 1) {
                gScriptContd = p.scriptContd;
                gScriptNoTitle = p.scriptNoTitle;
            }
            if (n >= (long)offsetof(Prefs, journalMarks) + 1)
                gJournalMarks = p.journalMarks;
            if (n >= (long)offsetof(Prefs, libRect) + (long)sizeof(Rect)) {
                gLibSized = p.libSized;
                gLibRect = p.libRect;
            }
            if (n >= (long)offsetof(Prefs, voiceID) + (long)sizeof(long) && p.hasVoice)
                SetVoicePref(p.voiceCreator, p.voiceID);
            g.fontSize = p.size;
            g.goal = p.goal;
            g.smart = p.smart;
            g.typewriter = p.typewriter;
            memcpy(g.fontName, p.fontName, sizeof(Str63));
        }
        FSClose(ref);
    }
    GetFNum(g.fontName, &g.fontNum);
    if (g.fontNum == 0 && !EqualString(g.fontName, "\pChicago", false, false)) {
        g.fontNum = kFontIDGeneva;
        PStrFromC(g.fontName, "Geneva");
    }
    if (g.fontSize < 9 || g.fontSize > 24)
        g.fontSize = 12;
}

void SavePrefs(void)
{
    FSSpec spec;
    short ref;
    long n = sizeof(Prefs);
    Prefs p;

    if (!PrefsSpec(&spec))
        return;
    FSpCreate(&spec, kCreator, 'pref', smSystemScript);
    if (FSpOpenDF(&spec, fsRdWrPerm, &ref) != noErr)
        return;
    memset(&p, 0, sizeof(p));
    p.version = 1;
    p.size = g.fontSize;
    p.goal = g.goal;
    p.smart = g.smart;
    p.typewriter = g.typewriter;
    p.showMarks = g.showMarks;
    p.hideSide = !g.showSide;
    p.noCaps = !g.dropCaps;
    p.sideNotes = g.sideNotes;
    p.theme = g.theme;
    p.ms = g.ms;
    p.hasPrint = GetPrintPrefs(&p.print);
    p.hasLib = GetLibraryPrefs(&p.libVol, &p.libDir);
    p.spellUS = GetSpellUS();
    p.justify = g.justify;
    p.scriptContd = gScriptContd;
    p.scriptNoTitle = gScriptNoTitle;
    p.journalMarks = gJournalMarks;
    p.libSized = gLibSized;
    p.libRect = gLibRect;
    p.hasVoice = GetVoicePref(&p.voiceCreator, &p.voiceID);
    memcpy(p.recent, recent, sizeof(recent));
    memcpy(p.fontName, g.fontName, sizeof(Str63));
    SetEOF(ref, 0);
    FSWrite(ref, &n, &p);
    FSClose(ref);
}

/* ---------------------------------------------------------------- menus */

static void Enable(MenuHandle m, short item, Boolean on)
{
    if (on)
        EnableItem(m, item);
    else
        DisableItem(m, item);
}

static void BuildChapterMenu(void)
{
    MenuHandle m = GetMenuHandle(mChapter);
    long i, s, e, k;
    Str255 t, num;
    ParaInfo *pi;

    if (!g.win) {
        while (CountMenuItems(m) > kLastFixedItem)
            DeleteMenuItem(m, kLastFixedItem + 1);
        builtChapterMenu = -1;
        return;
    }
    RebuildChapters();
    /* an omnibus: the chapters of the caret's book, under its title */
    {
        long from = 0, to = g.nChaps, li = LineOfPos(g.selStart);
        short b = -1;
        if (g.omni && g.nBooks > 0) {
            for (k = 0; k < g.nBooks; k++)
                if (g.bookLines[k] <= li)
                    b = (short)k;
            if (b < 0)
                b = 0;
            from = g.bookFirst[b];
            to = b + 1 < g.nBooks ? g.bookFirst[b + 1] : g.nChaps;
        }
        /* each book numbers its own versions: note whose menu it is too */
        if (builtChapterMenu == g.chapMenuVersion && builtChapterWin == g.win && builtBook == b)
            return;
        builtChapterMenu = g.chapMenuVersion;
        builtChapterWin = g.win;
        builtBook = b;
        menuFirst = from;
        menuItemBase = kFirstChapterItem;

        while (CountMenuItems(m) > kLastFixedItem)
            DeleteMenuItem(m, kLastFixedItem + 1);
        if (to <= from && b < 0)
            return;
        AppendMenu(m, "\p(-");
        if (b >= 0) {
            LineParaRange(g.bookLines[b], &s, &e);
            pi = GetPara(s, e);
            t[0] = 0;
            for (k = pi->prefix; k < e - s && t[0] < 60; k++)
                t[++t[0]] = pi->ch[k];
            AppendMenu(m, "\px");
            SetMenuItemText(m, CountMenuItems(m), t);
            SetItemStyle(m, CountMenuItems(m), bold);
            DisableItem(m, CountMenuItems(m));
            menuItemBase++;
        }
        i = from;
        k = to;
        goto list;
    }
list:
    for (; i < g.nChaps && i < k && i - menuFirst < kMaxChapterItems; i++) {
        long k2;
        t[0] = 0;
        if (g.chaps[i].number > 0) {
            PStrFromC(t, g.script ? "Scene " : "Chapter ");
            NumToString(g.chaps[i].number, num);
            memcpy(t + 1 + t[0], num + 1, num[0]);
            t[0] += num[0];
        }
        LineParaRange(g.chaps[i].line, &s, &e);
        pi = GetPara(s, e);
        if (e - s > pi->prefix) {
            if (t[0])
                t[++t[0]] = ':', t[++t[0]] = ' ';
            for (k2 = pi->prefix; k2 < e - s && t[0] < 60; k2++)
                t[++t[0]] = pi->ch[k2];
        }
        if (t[0] == 0)
            PStrFromC(t, g.script ? "Scene" : "Chapter");
        AppendMenu(m, "\px");
        SetMenuItemText(m, CountMenuItems(m), t);
    }
}

/* Mac OS 8.5's Menu Manager can show a shortcut with Shift (SetMenuItem-
   Modifiers, not in Retro68's headers); System 7's shows Command and one
   key only, so there those shortcuts are in the guide alone. The item's
   key is set only where Shift can be shown with it: elsewhere Command-F
   would show as Full Screen's. */
static pascal OSErr SetMenuItemMods(MenuHandle m, short item, unsigned char mods)
    = { 0x303C, 0x0404, 0xA825 };

static Boolean ShiftShortcuts(void)
{
    static short has = -1;
    long r;
    if (has < 0)
        has = Gestalt('menu', &r) == noErr && (r & 1);
    return has;
}

/* item gets Shift-Command-c, where the menus can show it */
static void ShiftKey(MenuHandle m, short item, char c)
{
    if (!ShiftShortcuts())
        return;
    SetItemCmd(m, item, c);
    SetMenuItemMods(m, item, 1);            /* kMenuShiftModifier */
}

/* Library, Full Screen, then one item per open book, in the order they
   were opened, Command-1 on (kFirstBookItem). Full Screen is here and not
   in Book, which would be too long for a 9-inch screen. */
#define kFirstBookItem 4
static void BuildWindowMenu(void)
{
    MenuHandle m = GetMenuHandle(mWindow);
    short i, n = BookCount();
    WindowPtr front = FrontWindow();
    Str255 t;

    while (CountMenuItems(m) > 0)
        DeleteMenuItem(m, 1);
    AppendMenu(m, "\pLibrary");
    SetItemCmd(m, 1, '0');
    CheckItem(m, 1, LibraryFront());
    AppendMenu(m, "\pFull Screen");
    ShiftKey(m, 2, 'F');
    CheckItem(m, 2, FullScreen());
    if (n > 0)
        AppendMenu(m, "\p(-");
    for (i = 0; i < n; i++) {
        AppendMenu(m, "\px");
        GetWTitle(BookWindow(i), t);
        SetMenuItemText(m, i + kFirstBookItem, t);
        if (i < 9)
            SetItemCmd(m, i + kFirstBookItem, '1' + i);
        CheckItem(m, i + kFirstBookItem, BookWindow(i) == front);
    }
}

void AdjustMenus(void)
{
    MenuHandle file = GetMenuHandle(mFile), edit = GetMenuHandle(mEdit);
    MenuHandle book = GetMenuHandle(mBook), font = GetMenuHandle(mFont);
    MenuHandle chap = GetMenuHandle(mChapter);
    MenuHandle size = GetMenuHandle(mSize);
    Boolean doc = g.win != NULL && FrontWindow() == g.win;
    Boolean outl = doc && g.outline;            /* the cards show */
    Boolean card = outl && CardsEditing();      /* writing on one */
    Boolean sel = outl ? CardsHasSelection() : doc && g.selStart != g.selEnd;
    Boolean ro = doc && g.readOnly;             /* Nova Help: reading only */
    short i, n;
    Str255 name;
    long off;

    {
        Boolean bk = g.win != NULL && !LibraryFront();
        Enable(file, iClose, bk || LibraryFront());
        Enable(file, iSave, bk && !g.readOnly);
        Enable(file, iGetInfo, LibraryFront() && LibraryHasSelection());
        Enable(file, iSaveAs, bk && !g.readOnly && !g.omni);
        Enable(file, iPrint, bk);
        Enable(file, iPrintMs, bk && !g.script);
        Enable(file, iImportCh, bk && !g.script && !g.readOnly && !g.omni);
        Enable(file, iExport, bk);
        {   /* a script: RTF and plain text only */
            MenuHandle exm = GetMenuHandle(mExport);
            if (exm)
                for (i = kExRTF; i <= kExNEO; i++)
                    Enable(exm, i, i == kExNEO ? bk && !g.script && !g.omni
                                   : i == kExFDX ? bk && g.script
                                   : !bk || !g.script || i == kExRTF || i == kExText ||
                                     i == kExWord);
        }
    }

    Enable(edit, iUndo, doc && !card && !ro && CanUndo());
    Enable(edit, iRedo, doc && !card && !ro && CanRedo());
    Enable(edit, iCut, sel && !ro);
    Enable(edit, iCopy, sel);
    Enable(edit, iClear, sel && !ro);
    Enable(edit, iPaste, doc && !ro && (!outl || card) && GetScrap(NULL, 'TEXT', &off) > 0);
    Enable(edit, iSelectAll, doc && (!outl || card));
    Enable(edit, iFind, doc && !outl);
    Enable(edit, iFindAgain, doc && !outl && g.findStr[0] > 0);
    Enable(edit, iReplaceFind, doc && !outl && !ro && g.findStr[0] > 0);
    SetMenuItemText(edit, iReadAloud, ReadingAloud() ? "\pStop Reading" : "\pRead Aloud");
    Enable(edit, iReadAloud, ReadingAloud() || (doc && !outl));
    VoiceMenuAdjust();
    Enable(edit, iVoice, VoiceMenuHasItems());

    ChapterMenuFor(doc && g.script);
    chap = GetMenuHandle(mChapter);
    SetMenuItemText(book, iChapList, doc && g.script ? "\pScene List" : "\pChapter List");
    Enable(chap, iPrevChap, doc);
    Enable(chap, iNextChap, doc);
    Enable(chap, iHistory, doc && !ro && g.hasFile);
    Enable(chap, iKeep, doc && !ro && g.hasFile);
    SetMenuItemText(book, iSprint, SprintRunning() ? "\pEnd Sprint" : "\pSprint\xC9");
    Enable(book, iSprint, SprintRunning() || (doc && !g.wordsPending));
    CheckItem(book, iSmart, g.smart);
    Enable(book, iSmart, !(doc && g.script));     /* a script is typed plain */
    CheckItem(book, iTypewriter, g.typewriter);
    CheckItem(book, iShowMarks, g.showMarks && !ro);
    Enable(book, iShowMarks, !ro);
    CheckItem(book, iDropCaps, g.dropCaps);
    CheckItem(book, iJustify, g.justify);
    /* a colour screen gets the Page Colour submenu; a black-and-white
       one, where the themes can only be black or white, Dark Page */
    if (ColourScreen()) {
        MenuHandle page = GetMenuHandle(mPage);
        SetMenuItemText(book, iPage, "\pPage Colour");
        SetItemCmd(book, iPage, hMenuCmd);
        SetItemMark(book, iPage, mPage);
        /* a theme the screen can't show is greyed (a chosen one keeps its
           check, and comes back on a screen that can) */
        for (i = 1; i <= kNumThemes; i++) {
            CheckItem(page, i, ThemeOfItem(i) == g.theme);
            Enable(page, i, ThemeShows(ThemeOfItem(i)));
        }
    } else {
        SetMenuItemText(book, iPage, "\pDark Page");
        SetItemCmd(book, iPage, 0);
        SetItemMark(book, iPage, ThemeIsDark(g.theme) ? checkMark : noMark);
    }
    CheckItem(book, iChapList, g.showSide && !g.sideNotes);
    CheckItem(book, iNoteList, g.showSide && g.sideNotes);
    CheckItem(book, iOutline, outl);
    Enable(book, iOutline, doc);
    CheckItem(book, iOutlineList, CardsListing());
    Enable(book, iOutlineList, doc);
    Enable(book, iInsertNote, doc && !outl && !ro);
    Enable(book, iInsertFoot, doc && !outl && !ro && !g.script);
    Enable(book, iNextNote, doc && !outl);
    Enable(book, iSendDarling, sel && !outl && !ro);
    Enable(book, iDarlings, doc && !ro);
    Enable(book, iJournal, doc);
    Enable(book, iNotes, doc);
    Enable(book, iSpelling, doc && !outl && !ro);
    Enable(chap, iMoveUp, doc && !ro);
    Enable(chap, iMoveDown, doc && !ro);
    BuildChapterMenu();

    n = nFontItems;
    {   /* a script is always in Courier (its size is the window's): the
           fonts are for books, so they are dimmed, Courier ticked */
        Boolean scr = doc && g.script;
        for (i = 1; i <= n; i++) {
            GetMenuItemText(font, i, name);
            CheckItem(font, i, EqualString(name, scr ? (ConstStr255Param)"\pCourier"
                                                     : (ConstStr255Param)g.fontName, false, false));
            Enable(font, i, !scr);
        }
        Enable(font, n + 3, !scr);              /* More Fonts... */
        if (scr && CountMenuItems(font) == n + 3)
            AppendMenu(font, "\p(-;(Scripts are always in Courier");
        else if (!scr)
            while (CountMenuItems(font) > n + 3)
                DeleteMenuItem(font, n + 4);
    }
    for (i = 0; i < kNumSizes; i++)
        CheckItem(size, iFirstSize + i, kSizes[i] == g.fontSize);
    if (g.win && g.outline) {
        short z = CardsZoomLevel();
        Enable(size, iLarger, z >= 0 && z < 2);
        Enable(size, iSmaller, z > 0);
    } else {
        Enable(size, iLarger, g.fontSize < kSizes[kNumSizes - 1]);
        Enable(size, iSmaller, g.fontSize > kSizes[0]);
    }
    BuildWindowMenu();
}

/* Lays out the book in g again with the current font and settings. */
void Relayout(void)
{
    long topPos = g.nLines > 0 ? LineStart(g.top) : 0;
    HideCaret();
    ViewSetup();
    LayoutLazyAt(topPos);
    if (g.top > MaxTop())
        g.top = MaxTop();
    g.statusCache[0] = 0;
    InvalRect(&g.win->portRect);
    UpdateScrollbar();
    EnsureVisible(g.selStart);
    g.viewTick = TickCount();
}

/* Window > Full Screen, Command-Shift-F, Command-Return, or Escape to
   leave: every window fitted to the screen (full.c) and laid out again. */
static void ToggleFull(void)
{
    short i, front = BookCurrent();
    GrafPtr save;
    GetPort(&save);
    FullSet(!FullScreen());
    for (i = 0; i < BookCount(); i++) {
        BookUse(i);
        g.statusOut = false;
        if (FullScreen())
            FullFit(g.win);
        else
            DocPlace();                 /* its own size again */
        SetPort(g.win);
        Relayout();
    }
    if (front >= 0)
        BookUse(front);
    if (LibraryWindow()) {
        if (FullScreen() || !gLibSized)
            FullFit(LibraryWindow());
        else {
            Rect r = gLibRect;
            FitRect(&r);
            WindowTo(LibraryWindow(), &r);
        }
        LibraryResized();
    }
    SetPort(save);
}

/* Full screen: the status line shows while the pointer is at the foot of
   the screen (the last few pixels, as the menu bar at the top) and goes
   when it moves up past the line. The page doesn't move: only its foot is
   covered, and uncovered again. */
static void StatusIdle(void)
{
    Point pt;
    short bottom;
    Boolean want;
    Rect strip;
    if (!FullScreen() || !g.win || !g.active || FrontWindow() != g.win)
        return;
    SetPort(g.win);
    GetMouse(&pt);
    bottom = g.win->portRect.bottom;
    want = g.statusOut ? pt.v >= bottom - 15 : pt.v >= bottom - 3;
    if (want == g.statusOut)
        return;
    HideCaret();
    g.statusOut = want;
    ViewSetup();
    if (g.outline)
        CardsScrollbar();
    strip = g.win->portRect;
    strip.top = bottom - 16;
    InvalRect(&strip);
    g.statusCache[0] = 0;
}

static void ApplyFont(void)
{
    short i, front = BookCurrent();
    if (BookCount() == 0) {
        g.fontsMeasured = false;
        SavePrefs();
        return;
    }
    SetWatch();
    if (front < 0)
        BookUse(front = 0);
    MeasureFonts();
    g.fontsMeasured = true;
    for (i = 0; i < BookCount(); i++) {
        BookUse(i);
        if (i != front)
            g.revealStart = -1;
        Relayout();
    }
    BookUse(front);
    InitCursor();
    SavePrefs();
}

/* Every book's window drawn again (its lines stay as they are), and the
   setting saved */
static void RedrawAllBooks(void)
{
    short i, front = BookCurrent();
    GrafPtr port;
    GetPort(&port);
    for (i = 0; i < BookCount(); i++) {
        BookUse(i);
        if (g.win) {
            SetPort(g.win);
            InvalRect(&g.win->portRect);
        }
    }
    if (front >= 0)
        BookUse(front);
    SetPort(port);
    SavePrefs();
}

/* ---------------------------------------------------------------- Font menu */

static Boolean Installed(ConstStr255Param name)
{
    short num;
    if (name[0] == 0)
        return false;
    GetFNum(name, &num);
    return num != 0 || EqualString(name, "\pChicago", false, false);
}

/* The recent fonts, the current one first, then Size and More Fonts. */
static void BuildFontMenu(void)
{
    MenuHandle m = GetMenuHandle(mFont);
    short i, j, n;
    Str63 list[kRecent];

    /* the current font first, then the others still installed */
    n = 0;
    memcpy(list[n++], g.fontName, g.fontName[0] + 1);
    for (i = 0; i < kRecent && n < kRecent; i++) {
        if (!Installed(recent[i]))
            continue;
        for (j = 0; j < n && !EqualString(list[j], recent[i], false, false); j++)
            ;
        if (j == n)
            memcpy(list[n++], recent[i], recent[i][0] + 1);
    }
    memset(recent, 0, sizeof(recent));
    for (i = 0; i < n; i++)
        memcpy(recent[i], list[i], list[i][0] + 1);

    while (CountMenuItems(m) > 0)
        DeleteMenuItem(m, 1);
    for (i = 0; i < n; i++) {
        AppendMenu(m, "\px");
        SetMenuItemText(m, i + 1, recent[i]);
    }
    nFontItems = n;
    AppendMenu(m, "\p(-;Size;More Fonts\xC9");
    SetItemCmd(m, n + 2, hMenuCmd);
    SetItemMark(m, n + 2, mSize);
}

/* Switches every book to font name, which goes to the top of the menu. */
static void UseFont(ConstStr255Param name)
{
    GetFNum(name, &g.fontNum);
    memcpy(g.fontName, name, name[0] + 1);
    if (g.fontName[0] > 63)
        g.fontName[0] = 63;
    BuildFontMenu();
    ApplyFont();
}

/* Command-+ and Command-minus: the next size up or down. */
static void StepSize(int dir)
{
    short i;

    if (g.win && g.outline) {               /* the cards, not the type */
        CardsZoom(dir);
        return;
    }
    for (i = 0; i < kNumSizes && kSizes[i] != g.fontSize; i++)
        ;
    if (i == kNumSizes) {                   /* not one of ours: the nearest */
        for (i = 0; i < kNumSizes - 1 && kSizes[i] < g.fontSize; i++)
            ;
        if (dir > 0 && kSizes[i] > g.fontSize)
            dir = 0;
    }
    i += dir;
    if (i < 0 || i >= kNumSizes) {
        SysBeep(10);
        return;
    }
    if (kSizes[i] == g.fontSize)
        return;
    g.fontSize = kSizes[i];
    ApplyFont();
}

/* ---------------------------------------------------------------- Font dialog

   Font > More Fonts...: every font and size side by side, with a sample
   of text in the chosen ones. */

enum { fOK = 1, fCancel, fFonts, fSizes, fSample };

static DialogPtr fdlg;
static ListHandle fontList, sizeList;

static void FItemRect(short item, Rect *r)
{
    short type;
    Handle h;
    GetDialogItem(fdlg, item, &type, &h, r);
}

static short FSelected(ListHandle l)
{
    Cell c;
    SetPt(&c, 0, 0);
    return LGetSelect(true, &c, l) ? c.v : -1;
}

static void FDrawSample(void)
{
    static const char text[] =
        "\xD2It was here yesterday,\xD3 Elin said. The rain came sideways off "
        "the water, and nobody had mentioned the compass\xD1not once.";
    Rect r, in;
    short f = FSelected(fontList), s = FSelected(sizeList), num = 0;
    Str255 name;
    RgnHandle old = NewRgn();

    FItemRect(fSample, &r);
    EraseRect(&r);
    FrameRect(&r);
    in = r;
    InsetRect(&in, 6, 4);
    if (f >= 0) {
        GetMenuItemText(allFonts, f + 1, name);
        GetFNum(name, &num);
    }
    GetClip(old);
    ClipRect(&in);
    TextFont(num);
    TextSize(s >= 0 ? kSizes[s] : 12);
    TETextBox(text, sizeof(text) - 1, &in, teFlushLeft);
    SetClip(old);
    DisposeRgn(old);
    TextFont(kFontIDGeneva);
    TextSize(10);
}

static pascal void FDrawItem(DialogPtr d, short item)
{
    Rect r;
    (void)d;
    if (item == fSample) {
        FDrawSample();
        return;
    }
    FItemRect(item, &r);
    LUpdate(((GrafPtr)fdlg)->visRgn, item == fFonts ? fontList : sizeList);
    InsetRect(&r, -1, -1);
    FrameRect(&r);
}

static pascal Boolean FFilter(DialogPtr d, EventRecord *ev, short *item)
{
    ModalFilterUPP std;
    Rect r;
    Point p;
    short k;
    ListHandle l = NULL;

    if (ev->what == mouseDown && FrontWindow() == d) {
        p = ev->where;
        SetPort(d);
        GlobalToLocal(&p);
        FItemRect(fFonts, &r);
        if (PtInRect(p, &r))
            l = fontList;
        FItemRect(fSizes, &r);
        if (PtInRect(p, &r))
            l = sizeList;
        if (l) {
            k = FSelected(l);
            if (LClick(p, ev->modifiers, l) && FSelected(l) >= 0) {
                *item = fOK;            /* a double click */
                return true;
            }
            if (FSelected(l) < 0) {     /* keep one chosen */
                Cell c;
                SetPt(&c, 0, k);
                LSetSelect(true, c, l);
            }
            if (FSelected(l) != k)
                FDrawSample();
            *item = 0;
            return true;
        }
    }
    if (GetStdFilterProc(&std) == noErr)
        return InvokeModalFilterUPP(d, ev, item, std);
    return false;
}

static ListHandle FNewList(short item, short rows, Boolean scroll)
{
    Rect view, bounds;
    Point cell;
    FItemRect(item, &view);
    if (scroll)
        view.right -= 15;
    SetRect(&bounds, 0, 0, 1, rows);
    SetPt(&cell, view.right - view.left, 16);
    return LNew(&view, &bounds, cell, 0, fdlg, true, false, false, scroll);
}

static void FontDialog(void)
{
    short item, type, i, n = allFonts ? CountMenuItems(allFonts) : 0, f = -1, s = -1;
    Handle h;
    Rect r;
    Cell c;
    Str255 name, t;
    UserItemUPP drawUPP;
    ModalFilterUPP filterUPP;

    fdlg = GetNewDialog(160, NULL, (WindowPtr)-1);
    if (!fdlg)
        return;
    SetPort(fdlg);
    TextFont(kFontIDGeneva);
    TextSize(10);
    drawUPP = NewUserItemUPP(FDrawItem);
    filterUPP = NewModalFilterUPP(FFilter);
    for (i = fFonts; i <= fSample; i++) {
        GetDialogItem(fdlg, i, &type, &h, &r);
        SetDialogItem(fdlg, i, type, (Handle)drawUPP, &r);
    }
    fontList = FNewList(fFonts, n, true);
    sizeList = FNewList(fSizes, kNumSizes, false);   /* all six fit */
    if (!fontList || !sizeList) {
        if (fontList) LDispose(fontList);
        if (sizeList) LDispose(sizeList);
        LeavePort(fdlg);
        DisposeDialog(fdlg);
        return;
    }
    (**fontList).selFlags = lOnlyOne;
    (**sizeList).selFlags = lOnlyOne;
    LSetDrawingMode(false, fontList);
    for (i = 0; i < n; i++) {
        GetMenuItemText(allFonts, i + 1, name);
        SetPt(&c, 0, i);
        LSetCell(name + 1, name[0], c, fontList);
        if (EqualString(name, g.fontName, false, false))
            f = i;
    }
    LSetDrawingMode(true, fontList);
    for (i = 0; i < kNumSizes; i++) {
        NumToString(kSizes[i], t);
        memcpy(t + 1 + t[0], " point", 6);
        t[0] += 6;
        SetPt(&c, 0, i);
        LSetCell(t + 1, t[0], c, sizeList);
        if (kSizes[i] == g.fontSize)
            s = i;
    }
    SetPt(&c, 0, f >= 0 ? f : 0);
    LSetSelect(true, c, fontList);
    LAutoScroll(fontList);
    SetPt(&c, 0, s >= 0 ? s : 2);
    LSetSelect(true, c, sizeList);
    SetDialogDefaultItem(fdlg, fOK);
    SetDialogCancelItem(fdlg, fCancel);
    ShowWindow(fdlg);
    InitCursor();

    do
        ModalDialog(filterUPP, &item);
    while (item != fOK && item != fCancel);

    f = FSelected(fontList);
    s = FSelected(sizeList);
    LDispose(fontList);
    LDispose(sizeList);
    LeavePort(fdlg);
    DisposeDialog(fdlg);
    fdlg = NULL;
    DisposeUserItemUPP(drawUPP);
    DisposeModalFilterUPP(filterUPP);
    if (g.win)
        SetPort(g.win);
    if (item != fOK || f < 0 || s < 0)
        return;
    GetMenuItemText(allFonts, f + 1, name);
    if (EqualString(name, g.fontName, false, false) && kSizes[s] == g.fontSize)
        return;
    g.fontSize = kSizes[s];
    UseFont(name);
}

/* Book > Sprint...: how many words to write now (sprint.c). */
static void AskSprint(void)
{
    DialogPtr dlg = GetNewDialog(133, NULL, (WindowPtr)-1);
    short item, type;
    Handle ih;
    Rect box;
    Str255 s;
    long v = 0;

    if (!dlg)
        return;
    GetDialogItem(dlg, 4, &type, &ih, &box);
    NumToString(SprintTarget(), s);
    SetDialogItemText(ih, s);
    SelectDialogItemText(dlg, 4, 0, 32767);
    SetDialogDefaultItem(dlg, 1);
    SetDialogCancelItem(dlg, 2);
    ShowWindow(dlg);
    for (;;) {
        ModalDialog(NULL, &item);
        if (item == 2)
            break;
        if (item == 1) {
            GetDialogItemText(ih, s);
            if (ReadNumber(s, &v) && v > 0)
                break;
            v = 0;
            SysBeep(10);
            SelectDialogItemText(dlg, 4, 0, 32767);
        }
    }
    LeavePort(dlg);
    DisposeDialog(dlg);
    if (g.win)
        SetPort(g.win);
    if (v > 0)
        SprintStart(v);
}

/* The Open dialog's "Open Book Folder" button: open the folder selected
   in the list as a book, instead of going into it. */
enum { kOpenDlg = 140, iOpenBook = 10 };

typedef struct {
    StandardFileReply  *reply;
    Boolean             book;
    FSSpec              folder;
} OpenHookData;

static pascal short OpenHook(short item, DialogPtr dlg, void *data)
{
    OpenHookData *d = (OpenHookData *)data;
    if (GetWRefCon(dlg) != sfMainDialogRefCon)
        return item;
    if (item == iOpenBook) {
        if (!d->reply->sfIsFolder) {
            SysBeep(10);
            return sfHookNullEvent;
        }
        d->book = true;
        d->folder = d->reply->sfFile;
        return sfItemCancelButton;
    }
    return item;
}

/* What the Open dialog lists: folders, text and book files, and any file
   whose name says it is one (".md", ".txt", ".nova"...) whatever its
   type, for books copied from another computer, whose files have none.
   True hides the file. */
static Boolean HasTextName(const unsigned char *n)
{
    static const char *ext[] = { ".md", ".markdown", ".txt", ".text", ".nova", ".fountain",
                                 ".fdx", NULL };
    short k, i;
    for (k = 0; ext[k]; k++) {
        short m = (short)strlen(ext[k]);
        if (n[0] <= m)
            continue;
        for (i = 0; i < m; i++) {
            unsigned char c = n[1 + n[0] - m + i];
            if (c >= 'A' && c <= 'Z')
                c += 32;
            if (c != (unsigned char)ext[k][i])
                break;
        }
        if (i == m)
            return true;
    }
    return false;
}

static pascal Boolean OpenFilter(CInfoPBPtr pb, void *data)
{
    OSType t;
    (void)data;
    if (pb->hFileInfo.ioFlAttrib & ioDirMask)
        return false;
    {                                   /* a book's Statistics.csv or Settings.txt: not a book */
        const unsigned char *n = pb->hFileInfo.ioNamePtr;
        static const unsigned char set[] = "\p Settings.txt";
        if (EqualString(n, "\pSettings.txt", false, true))
            return true;
        if (n[0] > set[0]) {            /* one beside its book */
            Str31 end;
            memcpy(end + 1, n + 1 + n[0] - set[0], set[0]);
            end[0] = set[0];
            if (EqualString(end, set, false, true) &&
                IsCompanion(pb->hFileInfo.ioVRefNum, pb->hFileInfo.ioFlParID, n))
                return true;
        }
        if (n[0] > 4 && n[n[0] - 3] == '.' && (n[n[0] - 2] | 0x20) == 'c' &&
            (n[n[0] - 1] | 0x20) == 's' && (n[n[0]] | 0x20) == 'v')
            return true;
    }
    t = pb->hFileInfo.ioFlFndrInfo.fdType;
    if (t == 'TEXT' || t == kBookType)
        return false;
    return !HasTextName(pb->hFileInfo.ioNamePtr);
}

/* The Open dialog: a file, or (Open Book) a book's folder. */
Boolean ChooseBook(FSSpec *out)
{
    static DlgHookYDUPP hook;
    static FileFilterYDUPP filter;
    StandardFileReply reply;
    OpenHookData d;
    Point where = { -1, -1 };      /* centred */

    if (!hook)
        hook = NewDlgHookYDUPP(OpenHook);
    if (!filter)
        filter = NewFileFilterYDUPP(OpenFilter);
    d.reply = &reply;
    d.book = false;
    CustomGetFile(filter, -1, NULL, &reply, kOpenDlg, where, hook, NULL, NULL, NULL, &d);
    if (d.book)
        *out = d.folder;
    else if (reply.sfGood)
        *out = reply.sfFile;
    return d.book || reply.sfGood;
}

static void DoOpenDialog(void)
{
    FSSpec f;
    if (ChooseBook(&f))
        DocOpen(&f);
}

static void DoQuit(void)
{
    if (DocCloseAll())
        g.quitting = true;
}

/* every book's page redrawn in the current theme (or, if the screen can't
   show it, its fallback) */
static void RedrawPages(void)
{
    short i, front = BookCurrent();
    for (i = 0; i < BookCount(); i++) {
        BookUse(i);
        PageWinColor();
        SetPort(g.win);
        ViewRemakeBars();               /* Nova's dark ones, or the Mac's */
        InvalRect(&g.win->portRect);
    }
    BookUse(front);
}

/* Book > Page Colour (or Dark Page): every book's page in theme t. */
static void UseTheme(short t)
{
    if (t == g.theme)
        return;
    g.theme = t;
    SavePrefs();
    RedrawPages();
}

/* The About box's small type: who made Nova (5) and the spelling words'
   credit (3) */
static pascal void DrawAboutSmall(DialogPtr dlg, short item)
{
    static const char made[] = "Created by Chris Anemone and Claude.";
    static const char foot[] = "Spelling words: SCOWL, \xA9 2000-2018 Kevin Atkinson "
        "(wordlist.aspell.net), used under its licence.";
    short type;
    Handle h;
    Rect r;

    GetDialogItem(dlg, item, &type, &h, &r);
    TextFont(kFontIDGeneva);
    TextSize(9);
    if (item == 5)
        TETextBox(made, sizeof made - 1, &r, teFlushLeft);
    else
        TETextBox(foot, sizeof foot - 1, &r, teFlushLeft);
    TextFont(systemFont);
    TextSize(0);
}

static void ShowAbout(void)
{
    DialogPtr dlg = GetNewDialog(128, NULL, (WindowPtr)-1);
    UserItemUPP drawUPP;
    short item, type;
    Handle h;
    Rect r;

    if (!dlg)
        return;
    drawUPP = NewUserItemUPP(DrawAboutSmall);
    GetDialogItem(dlg, 3, &type, &h, &r);
    SetDialogItem(dlg, 3, type, (Handle)drawUPP, &r);
    GetDialogItem(dlg, 5, &type, &h, &r);
    SetDialogItem(dlg, 5, type, (Handle)drawUPP, &r);
    SetDialogDefaultItem(dlg, 1);
    ShowWindow(dlg);
    InitCursor();
    do
        ModalDialog(NULL, &item);
    while (item != 1);
    LeavePort(dlg);
    LeavePort(dlg);
    DisposeDialog(dlg);
    DisposeUserItemUPP(drawUPP);
}

static void DoMenu(long mr)
{
    short menu = HiWord(mr), item = LoWord(mr);
    Str255 name;
    static const short sysEditMap[] = { 0, 0, -1, -1, 2, 3, 4, 5 };

    if (menu == kHMHelpMenuID && helpFirst && item >= helpFirst) {
        HelpOpen(item > helpFirst);         /* Nova Help, Keyboard Shortcuts */
        HiliteMenu(0);
        return;
    }
    switch (menu) {
    case mApple:
        if (item == iAbout) {
            ShowAbout();
        } else {
            GetMenuItemText(GetMenuHandle(mApple), item, name);
            OpenDeskAcc(name);
            if (g.win)
                SetPort(g.win);
        }
        break;

    case mFile:
        if (g.win)
            CardsCommit();      /* a note being written goes into the book first */
        switch (item) {
        case iNew:    LibraryNewBook(); break;
        case iOpen:   DoOpenDialog(); break;
        case iNewShelf: LibraryNewShelf(); break;
        case iAddLib: LibraryAdd();   break;
        case iBringIn: LibraryBringIn(); break;
        case iImportCh: ImportChapters(); break;
        case iGetInfo: LibraryGetInfo(); break;
        case iClose:
            if (LibraryFront())
                LibraryClose();
            else if (DocClose() && BookCount() == 0 && !g.quitting)
                LibraryShow();      /* the last book closed: back to the shelves */
            break;
        case iSave:   DocSave();      break;
        case iSaveAs: DocSaveAs();    break;
        case iPageSetup: DoPageSetup(); break;
        case iPrint:  if (g.script) ScriptPrint(); else DoPrint(); break;
        case iPrintMs: DoPrintManuscript(); break;
        case iQuit:   DoQuit();       break;
        }
        break;

    case mEdit:
        if (item < 8 && sysEditMap[item] >= 0 && SystemEdit(sysEditMap[item]))
            break;
        if (!g.win)
            break;
        if (g.outline && CardsEditing()) {      /* writing on a card */
            switch (item) {
            case iCut:       CardsEditCmd(1); break;
            case iCopy:      CardsEditCmd(2); break;
            case iPaste:     CardsEditCmd(3); break;
            case iClear:     CardsEditCmd(4); break;
            case iSelectAll: CardsEditCmd(5); break;
            }
            break;
        }
        switch (item) {
        case iUndo:      EdUndo();       break;
        case iRedo:      EdRedo();       break;
        case iCut:       EdCut();        break;
        case iCopy:      EdCopy();       break;
        case iPaste:     EdPaste();      break;
        case iClear:     EdClear();      break;
        case iSelectAll: EdSelectAll();  break;
        case iFind:      EdFind(false);  break;
        case iFindAgain: EdFind(true);   break;
        case iReplaceFind: EdReplaceFind(); break;
        case iReadAloud: ReadAloud();   break;
        }
        break;

    case mBook:
        if (g.win)
            CardsCommit();      /* before the text changes under its card */
        switch (item) {
        case iGoal:
            if (LibraryFront() && LibraryHasSelection())
                LibraryProgress();     /* the chosen book's */
            else
                AskProgress();
            break;
        case iSprint:
            if (SprintRunning())
                SprintEnd();
            else
                AskSprint();
            break;
        case iSmart:
            g.smart = !g.smart;
            SavePrefs();
            break;
        case iTypewriter:
            g.typewriter = !g.typewriter;
            SavePrefs();
            {
                short i, front = BookCurrent();
                for (i = 0; i < BookCount(); i++) {
                    BookUse(i);
                    if (g.top > MaxTop())
                        ScrollTo(MaxTop());
                    EnsureVisible(g.selStart);
                    UpdateScrollbar();
                }
                BookUse(front);
            }
            break;
        case iShowMarks:
            g.showMarks = !g.showMarks;
            g.revealStart = g.win && !g.readOnly ? ParaStart(g.selStart) : -1;
            ApplyFont();            /* re-wrap everything and redraw */
            break;
        case iDropCaps:
            g.dropCaps = !g.dropCaps;
            ParaCacheFlush();       /* the cache holds which letters are caps */
            ApplyFont();
            break;
        case iJustify:              /* the lines stay as they are: redraw */
            g.justify = !g.justify;
            RedrawAllBooks();
            break;
        case iPage:     /* Dark Page, on a black-and-white screen */
            UseTheme(ThemeIsDark(g.theme) ? 0 : 1);
            break;
        case iOutline:    if (g.win) CardsToggle(); break;
        case iOutlineList: if (g.win) CardsListToggle(); break;
        case iInsertNote: if (g.win) InsertNote(); break;
        case iInsertFoot: if (g.win) InsertFootnote(); break;
        case iNextNote:   if (g.win) NextNote();   break;
        case iSendDarling: if (g.win) SendToDarlings(); break;
        case iSpelling: if (g.win) SpellCheck(); break;
        case iDarlings:   if (g.win) ShowDarlings(); break;
        case iJournal:    if (g.win) ShowJournal(); break;
        case iNotes:      if (g.win) ShowNotes(); break;
        case iChapList:
        case iNoteList:
            {
                Boolean notes = item == iNoteList;
                if (g.showSide && g.sideNotes == notes) {
                    g.showSide = false;
                    ApplyFont();    /* the text column changes width */
                } else if (!g.showSide) {
                    g.showSide = true;
                    g.sideNotes = notes;
                    ApplyFont();
                } else
                    SideShow(notes);
            }
            break;
        }
        break;

    case mChapter:
        if (g.win) {            /* the note being written goes to its own card */
            if (item >= menuItemBase)       /* as a chapter's number */
                item = kFirstChapterItem +
                       (short)CardsCommitChapter(menuFirst + item - menuItemBase);
            else if (item < kFirstChapterItem)
                CardsCommit();
            else
                item = 0;                   /* the book's title */
        }
        switch (item) {
        case iPrevChap: if (g.win) GotoRelativeChapter(-1); break;
        case iNextChap: if (g.win) GotoRelativeChapter(1);  break;
        case iMoveUp:   if (g.win) MoveCurrentChapter(-1); break;
        case iMoveDown: if (g.win) MoveCurrentChapter(1);  break;
        case iHistory:  if (g.win) ShowHistory(); break;
        case iKeep:     if (g.win) KeepVersion(); break;
        default:
            if (item >= kFirstChapterItem && g.win)
                GotoChapter(item - kFirstChapterItem);
            break;
        }
        break;

    case mFont:
        if (item >= 1 && item <= nFontItems) {
            GetMenuItemText(GetMenuHandle(mFont), item, name);
            if (!EqualString(name, g.fontName, false, false))
                UseFont(name);
        } else if (item == nFontItems + 3)
            FontDialog();
        break;

    case mExport:
        if (g.win)
            CardsCommit();
        DoExport(item);
        break;

    case mVoice:
        VoiceChoose(item);
        break;

    case mPage:
        if (item >= 1 && item <= kNumThemes)
            UseTheme(ThemeOfItem(item));
        break;

    case mSize:
        if (item == iLarger || item == iSmaller)
            StepSize(item == iLarger ? 1 : -1);
        else if (item >= iFirstSize && item < iFirstSize + kNumSizes) {
            g.fontSize = kSizes[item - iFirstSize];
            ApplyFont();
        }
        break;

    case mWindow:
        if (item == 1)
            LibraryShow();
        else if (item == 2)
            ToggleFull();
        else if (item >= kFirstBookItem && item - kFirstBookItem < BookCount())
            SelectWindow(BookWindow(item - kFirstBookItem));
        break;
    }
    HiliteMenu(0);
}

/* ---------------------------------------------------------------- events */

static void Activate(Boolean on)
{
    if (!g.win)
        return;
    SetPort(g.win);
    g.active = on;
    CardsActivate(on);
    if (on) {
        HiliteControl(g.vbar, 0);
        if (g.sideBar)
            HiliteControl(g.sideBar, 0);
        ResetBlink();
    } else {
        HideCaret();
        HiliteControl(g.vbar, 255);
        if (g.sideBar)
            HiliteControl(g.sideBar, 255);
    }
    DrawGrow(g.win);
}

/* ---------------------------------------------------------------- context menu

   Control-click (or a right click, on Mac OS 8 and later) in the text.
   With the Contextual Menu Manager the system shows the menu, adding
   its own items; without it (plain System 7) Nova pops it up itself. */

enum { cCut = 1, cCopy, cPaste, cSep1, cBold, cItalic, cBoldItalic, cUnderline, cCase, cSep2, cNote,
       cDarling };
#define kCaseMenu 139
static Boolean hasCMM;

static Boolean IsContextClick(const EventRecord *ev)
{
    if (hasCMM)
        return IsShowContextualMenuClick(ev);
    return (ev->modifiers & controlKey) != 0;
}

static void ContextMenu(Point local, Point global)
{
    MenuHandle m = GetMenu(136), cm = GetMenu(kCaseMenu);
    Boolean sel;
    long off, r = 0;
    UInt32 type;
    SInt16 id, item = 0;
    OSStatus err;

    if (!m)
        return;
    EdPointAt(local);
    sel = g.selStart != g.selEnd;

    Enable(m, cCut, sel && !g.readOnly);
    Enable(m, cCopy, sel);
    Enable(m, cPaste, !g.readOnly && GetScrap(NULL, 'TEXT', &off) > 0);
    Enable(m, cBold, sel && !g.readOnly);
    Enable(m, cItalic, sel && !g.readOnly);
    Enable(m, cBoldItalic, sel && !g.readOnly);
    Enable(m, cUnderline, sel && !g.readOnly);
    Enable(m, cCase, sel && !g.readOnly && cm);
    SetMenuItemText(m, cNote, sel ? "\pMake Placeholder" : "\pInsert Placeholder");
    Enable(m, cNote, !g.readOnly);
    Enable(m, cDarling, sel && !g.readOnly);

    /* Both ways want the menu in the menu list (as a submenu would be)
       while it is up. If the system's way fails, Nova's own still shows. */
    InsertMenu(m, hierMenu);
    if (cm)
        InsertMenu(cm, hierMenu);
    err = hasCMM ? ContextualMenuSelect(m, global, false, kCMHelpItemNoHelp, NULL,
                                        NULL, &type, &id, (MenuItemIndex *)&item)
                 : -1;
    if (err == noErr) {
        if (type != kCMMenuItemSelected || (id != 136 && id != kCaseMenu))
            item = 0;
        else if (id == kCaseMenu)
            item += 100;
    } else if (err == userCanceledErr) {
        item = 0;
    } else {
        r = PopUpMenuSelect(m, global.v, global.h, 0);
        item = HiWord(r) == 136 ? LoWord(r) : HiWord(r) == kCaseMenu ? 100 + LoWord(r) : 0;
    }
    DeleteMenu(136);
    if (cm)
        DeleteMenu(kCaseMenu);
    SetPort(g.win);
    switch (item) {
    case cCut:     EdCut();          break;
    case cCopy:    EdCopy();         break;
    case cPaste:   EdPaste();        break;
    case cBold:    EdEmphasis(kEmBold);   break;
    case cItalic:  EdEmphasis(kEmItalic); break;
    case cBoldItalic: EdEmphasis(kEmBold | kEmItalic); break;
    case cUnderline: EdUnderline();  break;
    case 100 + kCaseSentence: EdCase(kCaseSentence); break;
    case 100 + kCaseLower:    EdCase(kCaseLower);    break;
    case 100 + kCaseUpper:    EdCase(kCaseUpper);    break;
    case cNote:    InsertNote();     break;
    case cDarling: SendToDarlings(); break;
    }
}

/* A book's or the Library's window sized, zoomed or moved by hand: laid
   out again and remembered. */
static void WindowSized(WindowPtr w)
{
    short i = BookOfWindow(w), front = BookCurrent();
    GrafPtr save;
    Rect r;
    GetPort(&save);
    if (w == LibraryWindow()) {
        WindowRectOf(w, &r);
        if (!gLibSized || !EqualRect(&r, &gLibRect)) {
            gLibSized = true;
            gLibRect = r;
            SavePrefs();
        }
        LibraryResized();
    } else if (i >= 0) {
        BookUse(i);
        WindowRectOf(w, &r);
        if (!g.sized || r.right - r.left != g.normRect.right - g.normRect.left ||
            r.bottom - r.top != g.normRect.bottom - g.normRect.top) {
            DocSized();
            SetPort(g.win);
            g.statusOut = false;
            Relayout();
            if (g.outline)
                CardsScrollbar();
        } else
            DocSized();                 /* moved only */
        BookUse(front);
    }
    SetPort(save);
}

static void DoMouseDown(EventRecord *ev)
{
    WindowPtr w;
    short part = FindWindow(ev->where, &w);
    Point pt;
    ControlHandle ctl;
    Rect bounds;

    ViewClearGhost();                   /* a name offered goes */

    /* in full screen nothing sizes: the corner is the scroll bar's */
    if (part == inGrow && FullScreen())
        part = inContent;
    switch (part) {
    case inGrow:
    case inZoomIn:
    case inZoomOut:
        if (w != FrontWindow()) {
            SelectWindow(w);
            break;
        }
        if (part == inGrow ? WindowGrow(w, ev->where) : WindowZoom(w, ev->where, part))
            WindowSized(w);
        break;
    case inMenuBar:
        AdjustMenus();
        DoMenu(MenuSelect(ev->where));
        break;
    case inSysWindow:
        SystemClick(ev, w);
        break;
    case inDrag:
        bounds = qd.screenBits.bounds;
        InsetRect(&bounds, 4, 4);
        DragWindow(w, ev->where, &bounds);
        if (!FullScreen() && (w == LibraryWindow() || BookOfWindow(w) >= 0))
            WindowSized(w);             /* its place remembered */
        break;
    case inGoAway:
        if (!TrackGoAway(w, ev->where))
            break;
        if (w == LibraryWindow())
            LibraryClose();
        else if (BookOfWindow(w) >= 0) {
            BookUse(BookOfWindow(w));
            if (DocClose() && BookCount() == 0 && !g.quitting)
                LibraryShow();
        }
        break;
    case inContent:
        if (w != FrontWindow()) {
            SelectWindow(w);
            break;
        }
        if (w == LibraryWindow()) {
            LibraryClick(ev);
            break;
        }
        if (w != g.win)
            break;
        /* A click made while a book was loading or a font change was
           laying it out again was aimed at what was on screen then (often
           another window), not at the text that is there now. */
        if (ev->when < g.viewTick)
            break;
        SetPort(w);
        pt = ev->where;
        GlobalToLocal(&pt);
        part = FindControl(pt, w, &ctl);
        if (part && ctl == g.vbar && g.outline) {
            if (part == kControlIndicatorPart) {
                TrackControl(ctl, pt, NULL);
                CardsScrollTo(GetControlValue(ctl));
            } else
                TrackControl(ctl, pt, scrollUPP);
        } else if (g.outline && PtInRect(pt, &g.textRect)) {
            CardsClick(pt, ev->modifiers | (IsContextClick(ev) ? controlKey : 0), ev->when);
        } else if (part && ctl == g.sideBar && g.sideBar) {
            SideScrollClick(pt, part);
        } else if (PtInRect(pt, &g.sideRect)) {
            SideClick(pt);
        } else if (part && ctl == g.vbar) {
            if (part == kControlIndicatorPart) {
                long mt, v;
                TrackControl(ctl, pt, NULL);
                mt = MaxTop();
                v = GetControlValue(ctl);
                ScrollTo(mt > 32000 ? (long)((v * (double)mt) / 32000.0) : v);
            } else {
                TrackControl(ctl, pt, scrollUPP);
            }
        } else if (PtInRect(pt, &g.textRect)) {
            if (IsContextClick(ev))
                ContextMenu(pt, ev->where);
            else if (!RideClick(pt))
                EdClick(pt, ev->modifiers, ev->when);
        }
        break;
    }
}

static void DoKey(EventRecord *ev)
{
    unsigned char c = ev->message & charCodeMask;
    unsigned char code = (ev->message & keyCodeMask) >> 8;
    long mr;
    /* these three aren't on the menus as Command-Shift: the same rules */
    Boolean doc = g.win && FrontWindow() == g.win, page = doc && !g.outline;

    if (ev->modifiers & cmdKey) {
        if (g.win)
            ViewClearGhost();
        if ((c == 'z' || c == 'Z') && (ev->modifiers & shiftKey)) {
            if (doc && !CardsEditing())
                EdRedo();
            return;
        }
        if ((c == 'd' || c == 'D') && (ev->modifiers & shiftKey)) {
            if (page)
                SendToDarlings();   /* as in NEO */
            return;
        }
        if (((c == 'f' || c == 'F') && (ev->modifiers & shiftKey)) || c == '\r') {
            ToggleFull();           /* as in NEO */
            return;
        }
        if (c == '+' || c == '=' || c == '-' || c == '_') {
            StepSize(c == '+' || c == '=' ? 1 : -1);
            return;
        }
        if ((c == 'u' || c == 'U') && (ev->modifiers & shiftKey)) {
            if (ReadingAloud() || page)
                ReadAloud();        /* as in NEO */
            return;
        }
        if ((c == 'n' || c == 'N') && (ev->modifiers & shiftKey)) {
            if (page && !g.readOnly && !g.script)
                InsertFootnote();   /* as in NEO */
            return;
        }
        if ((c == 'x' || c == 'X') && (ev->modifiers & shiftKey)) {
            if (page)
                InsertNote();       /* as in NEO */
            return;
        }
        if (c >= 0x20) {
            AdjustMenus();
            mr = MenuKey(c);
            if (HiWord(mr))
                DoMenu(mr);
            return;                     /* never type a Command-key */
        }
    }
    if (c == 0x1B && FullScreen() && !(doc && g.outline)) {
        ToggleFull();               /* Escape: out of full screen */
        return;
    }
    if (LibraryFront()) {
        LibraryKey(c);
        return;
    }
    if (g.win && FrontWindow() == g.win) {
        SetPort(g.win);
        if (g.outline)
            CardsKey(c, code, ev->modifiers);
        else
            EdKey(c, code, ev->modifiers);
    }
}

static void DoUpdate(WindowPtr w);

/* An update for a window behind a dialog. */
void UpdateWindowNow(WindowPtr w)
{
    DoUpdate(w);
}

static void DoUpdate(WindowPtr w)
{
    GrafPtr save;
    short i = BookOfWindow(w), front = BookCurrent();
    GetPort(&save);
    if (w == LibraryWindow() && w) {
        LibraryUpdate();
        SetPort(save);
        return;
    }
    if (i >= 0)
        BookUse(i);
    SetPort(w);
    BeginUpdate(w);
    if (i >= 0) {
        DrawAll();
        DrawControls(w);
        DrawGrow(w);
    }
    EndUpdate(w);
    BookUse(front);
    SetPort(save);
}

/* Draws the windows uncovered by a dialog that has just closed, before
   long work (laying out a book to print) leaves them blank. */
void DrawPendingUpdates(void)
{
    EventRecord ev;
    while (GetNextEvent(updateMask, &ev))
        DoUpdate((WindowPtr)ev.message);
}

static void AdjustCursor(void)
{
    Point pt;
    Boolean beam = false;
    if (g.win && g.inForeground && FrontWindow() == g.win) {
        SetPort(g.win);
        GetMouse(&pt);
        beam = g.outline ? CardsWantsBeam(pt) : PtInRect(pt, &g.textRect);
        /* in full screen the page goes on under the menu bar when it
           shows (full.c): there, the arrow */
        LocalToGlobal(&pt);
        if (pt.v < GetMBarHeight())
            beam = false;
    }
    if (beam != cursorIsBeam) {
        if (beam) {
            CursHandle h = GetCursor(iBeamCursor);
            if (h)
                SetCursor(*h);
        } else {
            InitCursor();
        }
        cursorIsBeam = beam;
    }
}

static void DoEvent(EventRecord *ev)
{
    if (ReadingAloud() && (ev->what == mouseDown || ev->what == keyDown)) {
        unsigned char c = ev->message & charCodeMask;
        WindowPtr w;
        if (ev->what == mouseDown && FindWindow(ev->where, &w) == inMenuBar)
            ;                       /* the menus: Stop Reading is there */
        else if (ev->what == keyDown && (ev->modifiers & cmdKey) && (ev->modifiers & shiftKey) &&
            (c == 'u' || c == 'U'))
            ;                       /* Command-Shift-U stops it itself */
        else {
            ReadAloudStop();        /* any other key stops it: a typed one is used up */
            if (ev->what == keyDown && !(ev->modifiers & cmdKey))
                return;
        }
    }
    switch (ev->what) {
    case mouseDown:
        DoMouseDown(ev);
        break;
    case keyDown:
    case autoKey:
        if (g.win && FrontWindow() == g.win && !(ev->modifiers & cmdKey) && !g.outline &&
            IsTextKey(ev->message & charCodeMask)) {
            /* Apply every typing key already waiting, then draw once, and
               insert runs of plain characters as a single edit (each edit
               costs about as much as the next in a long book). Otherwise the
               event queue overflows on a slow Mac and keystrokes are lost.
               Backspace and Return flush the run first. */
            EventRecord next;
            unsigned char run[64];
            short nRun = 0;
            unsigned char c;
            SetPort(g.win);
            BeginBatch();
            next = *ev;
            for (;;) {
                c = next.message & charCodeMask;
                if (c >= 0x20 && c != 0x7F) {
                    run[nRun++] = c;
                    if (nRun == sizeof run) {
                        EdTypeRun(run, nRun);
                        nRun = 0;
                    }
                } else {
                    if (nRun) {
                        EdTypeRun(run, nRun);
                        nRun = 0;
                    }
                    DoKey(&next);
                }
                if (!(EventAvail(everyEvent, &next) &&
                      (next.what == keyDown || next.what == autoKey) &&
                      !(next.modifiers & cmdKey) &&
                      IsTextKey(next.message & charCodeMask)))
                    break;
                GetNextEvent(keyDownMask | autoKeyMask, &next);
            }
            if (nRun)
                EdTypeRun(run, nRun);
            EndBatch();
        } else
            DoKey(ev);
        break;
    case updateEvt:
        DoUpdate((WindowPtr)ev->message);
        break;
    case activateEvt:
        if ((WindowPtr)ev->message == LibraryWindow() && LibraryWindow())
            LibraryActivate((ev->modifiers & activeFlag) != 0);
        else if (BookOfWindow((WindowPtr)ev->message) >= 0) {
            BookUse(BookOfWindow((WindowPtr)ev->message));
            Activate((ev->modifiers & activeFlag) != 0);
            BookUseFront();
        }
        /* Chapter or Scene, as soon as the front window changes */
        ChapterMenuFor(g.win && FrontWindow() == g.win && g.script);
        break;
    case osEvt:
        if (((ev->message >> 24) & 0xFF) == suspendResumeMessage) {
            g.inForeground = (ev->message & resumeFlag) != 0;
            /* the menu bar is every program's: back for the others */
            if (g.inForeground)
                FullHideBar();
            else
                FullShowBar();
            if (g.win && FrontWindow() == g.win)
                Activate(g.inForeground);
            cursorIsBeam = !cursorIsBeam;   /* force a cursor refresh */
        }
        break;
    case kHighLevelEvent:
        AEProcessAppleEvent(ev);
        break;
    }
}

/* ---------------------------------------------------------------- Apple events */

static pascal OSErr AEOpenApp(const AppleEvent *ae, AppleEvent *reply, long refcon)
{
    (void)ae; (void)reply; (void)refcon;
    if (BookCount() == 0)
        LibraryShow();          /* as NEO: the shelves first */
    return noErr;
}

static pascal OSErr AEOpenDocs(const AppleEvent *ae, AppleEvent *reply, long refcon)
{
    AEDescList list;
    long count, i;
    OSErr err;
    (void)reply; (void)refcon;

    err = AEGetParamDesc(ae, keyDirectObject, typeAEList, &list);
    if (err)
        return err;
    err = AECountItems(&list, &count);
    for (i = 1; err == noErr && i <= count; i++) {
        FSSpec spec;
        AEKeyword kw;
        DescType type;
        Size size;
        err = AEGetNthPtr(&list, i, typeFSS, &kw, &type, &spec, sizeof(spec), &size);
        if (err == noErr)
            DocOpen(&spec);
    }
    AEDisposeDesc(&list);
    return err;
}

static pascal OSErr AEPrintDocs(const AppleEvent *ae, AppleEvent *reply, long refcon)
{
    (void)ae; (void)reply; (void)refcon;
    return errAEEventNotHandled;
}

static pascal OSErr AEQuit(const AppleEvent *ae, AppleEvent *reply, long refcon)
{
    (void)ae; (void)reply; (void)refcon;
    DoQuit();
    return g.quitting ? noErr : userCanceledErr;
}

static Boolean InstallAppleEvents(void)
{
    long resp;
    if (Gestalt(gestaltAppleEventsAttr, &resp) != noErr ||
        !(resp & (1L << gestaltAppleEventsPresent)))
        return false;
    AEInstallEventHandler(kCoreEventClass, kAEOpenApplication,
                          NewAEEventHandlerUPP(AEOpenApp), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEOpenDocuments,
                          NewAEEventHandlerUPP(AEOpenDocs), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEPrintDocuments,
                          NewAEEventHandlerUPP(AEPrintDocs), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication,
                          NewAEEventHandlerUPP(AEQuit), 0, false);
    return true;
}

/* ---------------------------------------------------------------- idle */

static Boolean AnyWork(void)
{
    short i;
    if (AutosaveBusy() || LibraryBusy())
        return true;
    for (i = 0; i < BookCount(); i++)
        if (BookPeek(i)->nPend || BookPeek(i)->wordsPending)
            return true;
    return false;
}

/* A slice of the work left in the book in g: counting its words or laying
   it out after opening, and autosaving. */
static void BookSlice(void)
{
    if (g.wordsPending)
        WordsIdle(TickCount() + 2);
    else if (g.nPend) {
        long top = g.top;
        LayoutIdle(TickCount() + 2);
        if (g.top != top || !g.nPend)
            UpdateScrollbar();
    }
    DocIdle();
}

/* The front book gets a slice each time round the event loop, and so does
   one of the others that has work left, taking turns. */
static void IdleWork(void)
{
    static short turn;
    short front = BookCurrent(), n = BookCount(), k, i;
    Globals *b;

    if (front >= 0)
        BookSlice();
    for (k = 0; k < n; k++) {
        i = (turn + k) % n;
        if (i == front)
            continue;
        b = BookPeek(i);
        if (b->dirty || b->nPend || b->wordsPending || BackupDue(b)) {
            BookUse(i);
            BookSlice();
            BookUse(front);
            turn = i + 1;
            break;
        }
    }
}

/* ---------------------------------------------------------------- main */

int main(void)
{
    EventRecord ev;
    Handle mbar;
    long sysv;
    short i;

    MaxApplZone();
    for (i = 0; i < 8; i++)
        MoreMasters();
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();
    FlushEvents(everyEvent, 0);

    g.appResFile = CurResFile();
    g.inForeground = true;

    if (Gestalt(gestaltSystemVersion, &sysv) != noErr || sysv < 0x0700) {
        ErrorAlert("Nova needs System 7 or later.", 0);
        return 0;
    }

    {
        long cm;
        hasCMM = Gestalt(gestaltContextualMenuAttr, &cm) == noErr &&
                 (cm & (1L << gestaltContextualMenuTrapAvailable)) != 0;
        if (hasCMM)
            InitContextualMenus();
    }
    mbar = GetNewMBar(128);
    SetMenuBar(mbar);
    AppendResMenu(GetMenuHandle(mApple), 'DRVR');
    {
        MenuHandle size = GetMenu(mSize), page = GetMenu(mPage);
        MenuHandle exp = GetMenu(mExport), voice = GetMenu(mVoice);
        if (voice)
            InsertMenu(voice, hierMenu);
        if (size)
            InsertMenu(size, hierMenu);
        if (exp)
            InsertMenu(exp, hierMenu);
        if (page) {
            InsertMenu(page, hierMenu);     /* attached in AdjustMenus */
        }
        allFonts = NewMenu(200, "\p");
        if (allFonts)
            AppendResMenu(allFonts, 'FONT');
    }

    {   /* Nova's help, in the system's Help menu (System 7 on) */
        MenuHandle hm = NULL;
        if (HMGetHelpMenuHandle(&hm) == noErr && hm) {
            AppendMenu(hm, "\pNova Help;Keyboard Shortcuts");
            helpFirst = CountMenuItems(hm) - 1;
        }
    }
    ViewInitBars();
    ShiftKey(GetMenuHandle(mEdit), iRedo, 'Z');
    ShiftKey(GetMenuHandle(mEdit), iReadAloud, 'U');
    ShiftKey(GetMenuHandle(mBook), iInsertFoot, 'N');
    LoadPrefs();
    BuildFontMenu();
    DrawMenuBar();
    scrollUPP = NewControlActionUPP(ScrollAction);

    if (!InstallAppleEvents())
        LibraryShow();

    while (!g.quitting) {
        /* no sleeping while there is work to do in slices: an autosave, or
           laying out the rest of a book just opened */
        if (WaitNextEvent(everyEvent, &ev, AnyWork() ? 0 : 10, NULL))
            DoEvent(&ev);
        BookUseFront();
        IdleWork();
        LibraryIdle();
        if (g.inForeground) {
            HistoryTick();      /* minutes open and writing (progress.c) */
            FullIdle();         /* the menu bar first: AdjustCursor asks */
            StatusIdle();
        }
        AdjustCursor();
        if (g.win && g.active && FrontWindow() == g.win) {
            SetPort(g.win);
            UpdateReveal();
            UpdateRide();
            SideIdle();
            ScriptIdle();       /* a script's pages, once typing pauses */
            if (g.outline)
                CardsIdle();
            else if (g.selStart == g.selEnd)
                BlinkCaret();
        }
        if (ScreenChanged())    /* Monitors: the theme may now show, or not */
            RedrawPages();
        SprintIdle();
        ReadAloudIdle();
        NotesIdle();
        DocIdle();
    }
    FullShowBar();
    SavePrefs();
    return 0;
}
