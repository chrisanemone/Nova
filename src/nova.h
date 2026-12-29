/*
 * Nova - a distraction-free Markdown word processor for the classic Mac.
 * Shared declarations.
 */
#ifndef NOVA_H
#define NOVA_H

#include <MacTypes.h>
#include <Quickdraw.h>
#include <Fonts.h>
#include <MacWindows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <ToolUtils.h>
#include <Files.h>
#include <Resources.h>
#include <Scrap.h>
#include <AppleEvents.h>
#include <Folders.h>
#include <Gestalt.h>
#include <StandardFile.h>
#include <Processes.h>
#include <OSUtils.h>
#include <Devices.h>
#include <Sound.h>
#include <MacMemory.h>
#include <LowMem.h>
#include <Script.h>
#include <TextUtils.h>

#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include "pages.h"

#define kCreator    'NOVa'
#define kDocType    'TEXT'
#define kStateType  'FOst'
#define kMsType     'FOms'      /* a book's manuscript details (MsBook) */
#define kRideType   'FOrd'      /* notes dismissed from under the writing */
#define kCountN     5           /* the longs in a 'FOwc': words, goal, colour, no shared pages, design */
#define kMarkType   'FOcm'      /* the files those words were counted in (FileMark) */
#define kCountType  'FOwc'      /* a book's words, word goal and cover colour, for the library */
#define kMaxDismissed 32

#define CR 13

/* ---- paragraph kinds (Markdown block types) ---- */
enum {
    PK_BODY = 0,
    PK_EMPTY,
    PK_H1,          /* "# Title"  -> a chapter */
    PK_H2,          /* "## ..."   */
    PK_H3,          /* "### ..." to "###### ..." */
    PK_BREAK,       /* "***", "---", "* * *" -> scene break */
    PK_QUOTE,       /* "> ..."    */
    PK_LIST,        /* "- ", "* ", "+ ", "1. " */
    PK_CARD,        /* "<!-- note -->": an outline card's note (cards.c) */
    PK_BOOK,        /* kBookMark + title: a book's title in an omnibus */
    /* a screenplay's lines (Fountain: markdown.c ScriptKind) */
    PK_ACTION,      /* anything else; "!" forces one */
    PK_SCENE,       /* INT. / EXT. / EST. / I/E, or ".HEADING" */
    PK_CHAR,        /* a speaker, in capitals, with lines under it; "@" forces one */
    PK_PAREN,       /* "(beat)" under a speaker */
    PK_DIALOG,      /* what they say */
    PK_TRANS,       /* "CUT TO:", or "> FADE OUT" */
    PK_CENTER,      /* "> THE END <" */
    PK_PGBRK,       /* "===": a page break */
    PK_SECTION,     /* "# Act One": for the writer, not printed */
    PK_SYNOPSIS,    /* "= what happens": likewise */
    PK_LYRIC,       /* "~ sung" */
    PK_TITLE,       /* the title page: "Title: ..." lines at the start */
    PK_BONE,        /* a line all in the boneyard (slash-star to star-slash): none of the script (bone.c) */
    PK_POEM,        /* "| ...": a line of verse (Pandoc's line block); "|" alone, an empty one */
    PK_FLUSH        /* "^ ...": body text with no first-line indent (Nova's own mark) */
};

/* An omnibus (omnibus.c) holds every book of a series in one text, each
   after a paragraph of its own: this character, then the book's title. No
   file can hold it (ImportMarkdown drops control characters), and no key
   types it, so only the omnibus makes these paragraphs. */
#define kBookMark 0x1D

/* ---- size classes: each has its own font size and width tables ---- */
enum { SC_BODY = 0, SC_H1, SC_H2, SC_H3, SC_SCRIPT, NCLASS };    /* SC_SCRIPT: Courier */

/* ---- inline style bits, one byte per character ---- */
#define ST_BOLD   1
#define ST_ITALIC 2
#define ST_CODE   4
#define ST_MARK   8     /* Markdown markup character (drawn plain) */
#define ST_PROT   16    /* inside a code span or escape: no emphasis (while parsing) */
#define ST_UNDER  16    /* _underline_: the same bit, given once parsing is done */
#define ST_STRIKE 32    /* ~~strikethrough~~ */
#define ST_HIDE   64    /* markup hidden (zero width, not drawn) */
#define ST_ITPAD  128   /* last char of an italic run: room for its slant */
/* a closed footnote's "^": drawn as its number (view.c), g.fnW wide; a
   hidden mark never has ST_ITPAD otherwise */
#define ST_FNCALL (ST_HIDE | ST_MARK | ST_ITPAD)
#define ST_BONE   ST_CODE   /* in a script (no code spans): boneyard, with ST_MARK (bone.c) */

/* ---- display line ---- */
#define LF_FIRST 1      /* first line of its paragraph */
#define LF_LAST  2      /* last line of its paragraph  */
#define LF_PEND  4      /* placeholder for a paragraph not wrapped yet */
#define LF_CAP   8      /* beside a drop cap: the cap is drawn on it too */
#define LF_DUAL  16     /* in a script's dual dialogue, side by side (layout.c) */
#define LF_RIGHT 32     /* ...in its right-hand column */
#define LF_PAIR  64     /* in a dual dialogue stacked, for want of room: a bar beside it */

#define kCapLines 2     /* a drop cap is this many lines tall */
#define kMaxNotes 64    /* [[notes]] remembered per paragraph */
#define kMaxFoot 64     /* ^[footnotes] likewise */

/* words, as Pascal strings one after another (spell.c) */
typedef struct {
    unsigned char  *p;
    long            len;
} WordList;

typedef struct {
    long            start;      /* buffer offset of first char */
    unsigned short  len;        /* chars on the line (no CR)   */
    short           height;     /* pixels, including spacing   */
    short           base;       /* baseline, from line top     */
    short           x;          /* left offset within column   */
    unsigned char   flags;
    unsigned char   kind;       /* paragraph kind              */
} TLine;

/* ---- a parsed paragraph (cached) ---- */
typedef struct {
    long            start, end;     /* buffer range, end = CR or EOF */
    long            version;        /* g.editCount when parsed       */
    int             kind;
    short           prefix;         /* chars of block markup         */
    unsigned char  *ch;             /* copy of the paragraph's text  */
    unsigned char  *st;             /* style per char                */
    long            cap;
    Boolean         hidden;         /* markup hidden when parsed     */
    Boolean         plain;          /* every style byte is zero      */
    short           capN;           /* drop cap: 0, or 1-2 characters */
    long            capAt[2];       /* ...at these offsets (hidden)  */
    short           nNotes;         /* [[notes]]: their text, without */
    long            noteA[kMaxNotes], noteB[kMaxNotes];  /* brackets */
    unsigned char   noteCut[kMaxNotes]; /* 1: begun on a line before, 2: ends on one after */
    short           nFoot;          /* ^[footnotes]: the "^" and the "]" */
    short           footA[kMaxFoot], footB[kMaxFoot];
    long            footNum[kMaxFoot];  /* numbered through the book */
} ParaInfo;

/* ---- undo record ----
   A short change that won't grow keeps its text in the record itself
   (inl: the deleted text, then the inserted, in small; del and ins NULL).
   Thousands of tiny blocks from the Memory Manager made Replace All of a
   common word take an hour on an SE/30. Read the text with RecDel and
   RecIns (edit.c). */
#define kUndoSmall 16
typedef struct {
    long            pos;
    unsigned char  *del;  long delLen;
    unsigned char  *ins;  long insLen, insCap;
    Boolean         inl;
    unsigned char   small[kUndoSmall];
    long            group;
    long            selA, selB;     /* selection before the group */
    Boolean         typing;
    Boolean         side;           /* a change to the loose cards (loose.c) */
} UndoRec;

/* A text file as Nova last read or wrote it, to know whether another program
   has changed it since (KeepOutside, backup.c) */
typedef struct {
    long            size;
    unsigned long   date, sum;      /* (sum: SumBytes) */
} FileKnown;

/* a chapter file of a book folder, as last saved or opened */
typedef struct {
    long    start, end;     /* its text: [start, end), end after its last CR */
    Str31   name;
    FileKnown known;
} SegRec;

/* one book of an omnibus: its files as last saved, as g keeps them for a
   book of its own (chapters.c swaps them into g to save the book) */
typedef struct {
    FSSpec  spec;           /* its book file, or its single file */
    Boolean folder;         /* a book folder (else a single Markdown file) */
    Str63   title;
    SegRec *segs;  long nSegs;
    long    savedLen;       /* its text's length then */
    Boolean rewriteAll;
    Boolean skipFront;      /* its front matter stays out (the omnibus has its own) */
    long    words;          /* written to its 'FOwc' then, or -1 */
    long    goal;           /* its word goal ('FOwc') */
    Handle  history;        /* its statistics (progress.c), and today's */
    long    base;           /* words at the start of the day */
    unsigned long baseDay;
    Boolean histDirty;
    unsigned long backupDay;  /* its daily copy made (backup.c) */
} BookVol;

/* a chapter's name for its notes page (notes.c): now, and its section's
   in Notes.md, which follows after a pause */
typedef struct {
    short           book;           /* an omnibus' book, else 0 */
    Boolean         untitled;       /* named "Chapter 3" */
    unsigned char   cur[48];        /* Str47 */
    unsigned char   file[48];       /* empty: none of its own yet */
} NoteKey;

/* a [[note]] in the book, for the sidebar */
typedef struct {
    long    pos, len;   /* "[[" ... "]]" */
    long    chap;       /* index into g.chaps, or -1 */
} NoteRec;

typedef struct {
    long    line;       /* first line of the heading */
    short   number;     /* 0 = unnumbered (Prologue, Preface...) */
    short   eighths;    /* a script's scene: its length in eighths of a page */
    long    linesBefore;    /* ...and the printed lines before it (script.c) */
} Chapter;

/* File > Print Manuscript's details, kept in Nova Preferences: the
   writer's, and the byline last used (for a book without its own) */
typedef struct {
    Str63   name, addr1, addr2, phone, email;
    Str63   byline;
    Str63   unused[3];              /* kept so older files still read */
    Boolean courier, noEnd;
} MsPrefs;

/* ...and a book's own, kept in its file's resource fork with its other
   state (doc.c): empty where Nova chooses (the header's name from the
   byline, its title from the book's) */
typedef struct {
    Str63   byline, headName, headTitle;
} MsBook;

#include "settings.h"

/* A book's text files as they were when its words were counted:
   another program may have changed them since (count: library.c) */
typedef struct {
    long    n, size, date;  /* how many, their sizes and their dates added up;
                               n is -1: not known. A single file's date is 0:
                               writing its words into it changes that */
} FileMark;

/* ---- application state ----

   Everything before fontNum belongs to one book: g holds the book whose
   window is in front, and books.c keeps a copy of the others and swaps
   them in (BookUse) when their window comes to the front, or for a short
   slice of background work. Everything from fontNum on is shared. */
typedef struct {
    /* ======== per book ======== */

    /* text buffer (gap buffer) */
    unsigned char  *buf;
    Handle          bufTemp;            /* buf is borrowed system memory (BigNew) */
    long            bufSize, gapStart, gapEnd;
    long            editCount;

    /* layout */
    TLine           *lines;
    long            nLines, linesCap;
    /* A shift not yet applied: lines from shiftFrom on really start
       shiftDelta later than stored. Read starts with LineStart(). */
    long            shiftFrom, shiftDelta;
    long            nPend;          /* placeholder entries left (layout.c) */
    long            pendScan;       /* where LayoutIdle looks for them next */

    /* view */
    WindowPtr       win;
    ControlHandle   vbar;
    Rect            textRect, statusRect;
    short           colLeft, colWidth;
    long            top;
    unsigned long   viewTick;       /* when the whole page was last replaced */
    Rect            sideRect;       /* the chapter list (sidebar.c), if shown */
    ControlHandle   sideBar;        /* its scroll bar */
    Boolean         statusOut;      /* full screen: the status line showing */
    Boolean         placed;         /* the window has been put where it goes */
    Boolean         sized;          /* sized or moved by hand: normRect */
    Rect            normRect;       /* its content (global) out of full screen */
    long            sideTop;        /* first chapter shown in it */
    long            sideVersion, sideCur;   /* what it shows now */
    long            sideNoteVer;
    NoteRec        *noteList;               /* every [[note]] (sidebar.c) */
    long            nNoteList, noteListCap;
    long            noteListEdit;           /* g.editCount + 1 when found */
    long            noteListVersion;        /* counts changes to the list */
    unsigned long   noteListSum;            /* of their text, to spot changes */
    Boolean         active;
    Str255          statusCache;

    /* selection & caret */
    long            selStart, selEnd, anchor;
    short           goalX;
    Boolean         goalValid;
    Boolean         caretOn;
    unsigned long   nextBlink;
    long            revealStart;    /* paragraph whose markup is shown */
    long           *bone;           /* a script's boneyard: from, to pairs (bone.c) */
    long            nBone, boneCap, boneEdit;
    long            dotPara;        /* a script line Tab made a lone ".": a scene till left */
    long           *fnPos;          /* every "^[" in the book, in order (buffer.c) */
    long            fnN, fnCap;
    Boolean         fnReady;        /* fnPos made (after the first look) */
    Boolean         fnRenumber;     /* an edit added or took away one */
    long            fnOpen;         /* the "^" of the footnote shown open, or -1 */
    NoteKey        *nk;             /* each chapter's notes name (notes.c) */
    long            nkN, nkCap, nkVersion;
    Boolean         nkReady, nkPending;
    long            rideStart;      /* paragraph the card's note rides under, or -1 (ride.c) */
    long            ridePara;       /* the caret's paragraph when last looked */
    short           rideH;          /* the room it takes */
    Str255          rideText;       /* the note */

    /* undo */
    UndoRec        *undo;  long nUndo, undoCap;
    UndoRec        *redo;  long nRedo, redoCap;
    long            undoGroup;
    long            groupSelA, groupSelB;
    Boolean         typingOpen;

    /* document */
    Boolean         hasFile;
    Boolean         readOnly;       /* Nova Help: read, never changed or saved */
    FSSpec          spec;
    Boolean         dirty;
    unsigned long   lastEditTick, lastSaveTick;
    Boolean         backupDone;
    unsigned long   backupDay;      /* of its last daily copy (backup.c) */
    MsBook          msBook;         /* its manuscript byline and header */
    long            bookGoal;       /* words the finished book should have (library.c) */
    Handle          history;        /* its words day by day (progress.c) */
    Boolean         histDirty;      /* changed since its file was written */
    unsigned long   seenEdit;       /* lastEditTick when last looked at */
    unsigned long   openMin, writeMin;  /* the minutes last counted */
    long            bookColour;     /* its cover's colour: 0 by its title, 1-12 chosen */
    long            bookDesign;     /* its cover's design (covers.c), 0: plain */
    long            bookNoPages;    /* goes out without the shared pages (pages.c) */
    unsigned long   dismissed[kMaxDismissed];   /* notes put away (ride.c) */
    short           nDismissed;
    BookSet         setWas;         /* its settings as read or last stored (setfile.c) */
    FileMark        mark;           /* its files as last read or saved */
    Boolean         setKept;        /* its settings file has them */
    Boolean         setWarned;      /* said that they couldn't be stored */
    Boolean         autosaveWarned;
    long            words;
    Boolean         wordsDirty;
    Boolean         wordsPending;   /* still being counted after opening */
    long            wcPos, wcCount, wcTyped;    /* counting so far (doc.c) */
    Boolean         wcBase;
    unsigned long   baseDay;
    long            baseWords;

    /* chapters */
    Chapter        *chaps;  long nChaps, chapCap;
    Boolean         chapDirty;
    long            chapMenuVersion;

    /* chapter files (chapters.c): spec is then the book file */
    Boolean         folderBook;
    Boolean         script;             /* a screenplay: a .fountain file */
    long            scriptVer;          /* editCount when its pages were counted, or -1 */
    long            scriptLines;        /* its printed lines then (script.c) */
    long            scriptPages;        /* ...and pages */
    Boolean         scriptA4;           /* ...on A4 (58 lines a page) */
    long           *pagePos;  long nPagePos, pagePosCap;     /* where each page starts */
    long           *sceneRow; long nSceneRow, sceneRowCap;   /* each scene's first row */
    SegRec         *segs;  long nSegs;  /* the files as last saved */
    FileKnown       known;              /* a single file, as last saved */
    long            savedLen;           /* BufLen() then */
    Boolean         chgAny;             /* edited since: [chgLo, chgHi) */
    long            chgLo, chgHi;
    Boolean         rewriteAll;         /* files don't match: write all */

    /* an omnibus (omnibus.c): spec is the series' file */
    Boolean         omni;
    BookVol        *vols;  short nVols;
    Boolean         hasLead;            /* the omnibus' own front matter... */
    BookVol         lead;               /* ...before the first book */
    long           *bookLines;  short nBooks, bookCap; /* the title lines... */
    long           *bookFirst;          /* ...and the first chapter after each */
    unsigned long   bookShut[2];        /* books whose chapters the list hides */

    /* Book > Outline (cards.c) */
    Boolean         outline;            /* the cards show, not the page */
    unsigned char  *loose;              /* loose cards (loose.c) */
    long            looseLen, looseCap;
    Boolean         looseRead, looseDirty;
    OSErr           looseErr;           /* why their file couldn't be read */
    void           *board;
    WordList        ignored;            /* Ignore All's words (spell.c) */

    /* ======== shared by all books ======== */

    /* fonts */
    short           fontNum, fontSize, codeFont, courier;
    unsigned char   widths[NCLASS][4][256];
    unsigned char   codeWidths[256];
    short           lineH[NCLASS], ascent[NCLASS], descent[NCLASS];
    short           em;
    short           italicPad[NCLASS], italicShift[NCLASS];
    short           fnW[NCLASS], fnSize[NCLASS];  /* a footnote's number: room, size */
    Boolean         fontsMeasured;
    short           capSize, capGap;        /* drop caps */
    short           capAccent;              /* room above one with an accent */
    unsigned char   capWidths[256];
    unsigned char   capDepth[256];          /* how far each hangs below its line, + 1; 0: not measured */

    /* preferences */
    Str63           fontName;
    long            goal;
    Boolean         smart, typewriter, showMarks;
    Boolean         showSide;       /* the chapter list */
    Boolean         dropCaps;
    Boolean         justify;        /* Book > Justify Text */
    unsigned char   theme;          /* page colour: 0 White, see view.c */
    Boolean         sideNotes;      /* the sidebar lists placeholders */
    MsPrefs         ms;             /* manuscript details (manuscript.c) */

    /* typing batch: keys waiting in the queue are applied before redrawing */
    Boolean         batch, pendAny, pendToEnd;
    long            pendFrom, pendTo;
    short           pendExposeY;    /* uncovered strip at the bottom */

    /* misc */
    Str255          findStr, replStr;   /* Edit > Find... */
    Boolean         findWhole, findCase;
    Boolean         inForeground, quitting;
    short           appResFile;
} Globals;

#define kBookBytes  offsetof(Globals, fontNum)

extern Globals g;

/* The C library copies byte by byte unless both ends are 4-byte aligned;
   the Toolbox's BlockMove is far faster for big blocks (and handles overlap). */
static inline void MemMove(void *dst, const void *src, long n)
{
    if (n > 0)
        BlockMove(src, dst, n);
}

/* ================= buffer.c ================= */
static inline long BufLen(void) { return g.bufSize - (g.gapEnd - g.gapStart); }
static inline unsigned char BufAt(long i)
{
    return i < g.gapStart ? g.buf[i] : g.buf[i + (g.gapEnd - g.gapStart)];
}
Boolean BufInit(long capacity);
void    BufFree(void);
long    FootNumber(long pos);
void    FootFree(void);
void   *BigNew(long size, Handle *temp);  /* Nova's memory, or borrowed */
void    BigFree(void *p, Handle temp);
void   *BigRoom(void *p, long n);          /* realloc, or free (n 0), for a moment's big block */
void    LeavePort(WindowPtr w);
Boolean BufReserve(long need);
Boolean BufReplace(long pos, long delLen, const unsigned char *ins, long insLen);
void    BufCopy(long pos, long n, unsigned char *dst);
long    ParaStart(long pos);
long    ParaEnd(long pos);

/* ================= markdown.c ================= */
int       ParaKind(long s, long e, short *prefix);
Boolean   ParasTouch(int prev, int kind, Boolean gap);
int       ScriptKind(long s, long e, short *prefix);
Boolean   ScriptCueDual(long s, long e);
int       ScriptKindIf(long s, long e);
short     ScriptSpareMark(long s, long e);
Boolean   ScriptCaps(long s, long e);
Boolean   NoteCloses(unsigned char c);
ParaInfo *GetParaNotes(long s, long e);
long      ScriptBlockStart(long ps);
long      ScriptBlockEnd(long pe);
void      ScriptDualCols(short *half, short *gap);
Boolean   ScriptDualFits(void);
ParaInfo *GetPara(long s, long e);
int       KindClass(int kind);
void      SetRunStyle(int sc, unsigned char st);
static inline short CharW(int sc, unsigned char st, unsigned char c)
{
    if (st & ST_HIDE)
        return st == ST_FNCALL ? g.fnW[sc] : 0;
    if (st & ST_MARK)
        return g.widths[sc][0][c];
    if ((st & ST_CODE) && sc == SC_BODY)
        return g.codeWidths[c];
    return g.widths[sc][st & 3][c] + ((st & ST_ITPAD) ? g.italicPad[sc] : 0);
}
Boolean   TitleIsUnnumbered(ParaInfo *pi);

/* Book > Justify Text: line li of paragraph pi (its characters [off, end))
   spread to the right edge, if it is: the counted spaces before *t get
   *per pixels more each, the first *rem of them one more (layout.c) */
Boolean   LineJustify(long li, ParaInfo *pi, long off, long end, long *t, short *per, short *rem);

/* ================= layout.c ================= */
static inline long LineStart(long i)
{
    return g.lines[i].start + (i >= g.shiftFrom ? g.shiftDelta : 0);
}
Boolean ItalicsSlanted(int sc);          /* view.c */
void    MeasureFonts(void);
Boolean LayoutAll(void);
void    LayoutLazyAt(long topPos);
Boolean LayoutIdle(unsigned long until);
void    LayoutFwd(long i, long pixels);
void    LayoutBack(long i, long pixels);
void    LayoutAround(long pos, long pixels);
void    LayoutPrepare(long pos, long delLen, long *L0, long *L1);
long    LayoutCommit(long L0, long L1, long paraStart, long newPos, long delta);
Boolean LayoutTouchedChapter(void);
long    LineOfPos(long pos);
void    LineParaRange(long li, long *s, long *e);
void    RebuildChapters(void);
long    NoteEnd(ParaInfo *pi, short k);
long    NoteStart(ParaInfo *pi, short k);
void    BlankBoneyard(unsigned char *t, long len);
/* bone.c */
void    BoneFree(void);
Boolean BoneTouches(long pos, long delLen, const unsigned char *ins, long insLen);
Boolean BoneEdited(long pos, long delLen, long insLen, Boolean touched, long *lo, long *hi);
long    BoneEnd(long pos);
Boolean BoneLine(long s, long e);
Boolean BoneAny(long s, long e);
void    BoneStyle(ParaInfo *pi);
long    CountLetters(unsigned char *t, long n, Boolean script);
void    WordsRecount(void);
void    WordsBroughtIn(void);           /* the book's words now aren't today's work */
void    UpdateReveal(void);
long    ChapterOfLine(long li);   /* index into g.chaps, or -1 */
short   ParaSpaceBefore(int kind, long start, int *topBlank);
short   CapWidth(ParaInfo *pi);     /* the drop cap and the gap after it */

/* ================= view.c ================= */
void    ViewSetup(void);
void    ViewInitBars(void);             /* at launch: the dark scroll bars */
short   BarProc(void);                  /* the scroll bars' kind, for NewControl */
void    ViewRemakeBars(void);           /* after a change of page colour */
void    DrawAll(void);
#define kNumThemes 8                /* Book > Page Colour (view.c) */
void    PageWinColor(void);
Boolean ColourScreen(void);         /* 4 bits or more, Color QuickDraw */
Boolean ThemeIsDark(short theme);
Boolean ThemeShows(short theme);         /* on the main screen now */
short ThemeOfItem(short item);           /* Book > Page Colour item -> theme */
Boolean ScreenChanged(void);             /* depth or colours, since last asked */         /* g.win's background, for the dark page */
void    ViewPageColors(void);           /* the page's colours on (cards.c) */
void    ViewPlainColors(void);
void    DrawLineRange(long a, long b);
void    DrawLinesFrom(long a);
void    DrawBand(short y0, short y1);
short   ShiftBelow(short y0, short dy);
void    DrawStatus(Boolean force);
void    HideCaret(void);
void    BlinkCaret(void);
void    ResetBlink(void);
short   XOfPos(long li, long pos);
long    PosAtX(long li, short x);
long    LineAtPoint(Point pt);
short   LineTopY(long li);
long    MaxTop(void);
void    ScrollTo(long newTop);
void    ScrollBy(long n);
Boolean ChooseBook(FSSpec *out);    /* main.c */
/* spell.c */
void    SpellCheck(void);
void    SpellForget(void);
Boolean GetSpellUS(void);
void    SetSpellUS(Boolean us);
void    NoteMessage(const char *msg);       /* main.c */
void    UpdateWindowNow(WindowPtr w);       /* main.c */
void    ShowNear(long pos, short px);       /* view.c */
OSErr   CopyFile(FSSpec *f, short vRef, long dir, ConstStr255Param name);

void    MarkFiles(FSSpec *book, Boolean folder, FileMark *m);
void    MarkGet(FileMark *m);
void    MarkPut(const FileMark *m);
Boolean MarkSame(const FileMark *a, const FileMark *b);

/* setfile.c: a book's settings file */
void    SetFromCount(BookSet *s);
void    SetFromFork(BookSet *s);
void    SetLoad(FSSpec *book, Boolean plain, Boolean series, BookSet *s);
void    SetAll(FSSpec *book, Boolean plain, Boolean series, BookSet *s);
OSErr   SetStore(FSSpec *book, Boolean plain, Boolean series, const BookSet *was, const BookSet *now);
void    SetFailed(OSErr err);
void    SetOpened(FSSpec *book, BookSet *s);
void    SetKeep(void);
Boolean LibraryFolder(short *vRef, long *dir);
/* library.c */
Boolean GetLibraryPrefs(unsigned long *vol, long *dir);
void    SetLibraryPrefs(unsigned long vol, long dir);
WindowPtr LibraryWindow(void);
Boolean LibraryFront(void);
void    LibraryShow(void);
void    LibraryClose(void);
void    LibraryResized(void);           /* after FullFit */
void    LibraryUpdate(void);
void    LibraryActivate(Boolean on);
void    LibraryClick(EventRecord *ev);
void    LibraryKey(unsigned char c);
void    LibraryNewBook(void);
#define kDesigns    27                  /* covers.c: the covers' designs */
#define kAccents    10
void    CoverArt(const Rect *r, long design, short colour, const RGBColor *base, const Pattern *pat);
short   DesignAccent(long design);
long    WithAccent(long design, short accent);
short   DesignStyle(long design);
void    DesignName(short k, Str255 s);
long    NewDesign(short k);
void    LibraryNewScript(void);
Boolean LibraryImportFdx(FSSpec *src);

/* ================= script.c ================= */
/* where a script's pages go: page(n) starts page n (0 the title page;
   false to stop), line() puts text at a row (-3 the page number's) and a
   column of the 60-character page; st per character as Visible() gives */
typedef struct {
    Boolean (*page)(long n);
    void    (*line)(short row, short col, const unsigned char *c, const unsigned char *st, long n);
} ScriptSink;
void    ScriptSetPages(const ScriptSink *k);
void    ScriptPrint(void);
Boolean PaperA4(void);                 /* print.c: Page Setup's paper */
Boolean ScriptUserWaiting(void);
Boolean ScriptAsk(Boolean forExport);   /* the script's print options */
extern Boolean gScriptContd, gScriptNoTitle;   /* ...kept in the preferences */
void    ScriptIdle(void);
long    ScriptPages(void);
long    ScriptPageAt(long pos, long *of);
void    ScriptTime(Str255 t);
void    ScriptEighths(long c, Str255 t);
Boolean ScriptNextSpeaker(long pos, Str255 name);
Boolean ScriptGhost(long pos, Str255 rest);
void ViewSetGhost(long pos, const unsigned char *rest);  /* Pascal string */
void ViewClearGhost(void);
void ViewDropGhost(void);
Boolean ViewGhost(long *pos, Str255 rest);
void    LibraryNewShelf(void);
void    LibraryAdd(void);
void    LibraryBringIn(void);           /* File > Bring In Manuscript */
void    ImportChapters(void);           /* File > Import Chapters */
/* import.c: a manuscript (text, Markdown, RTF) as a book's Markdown */
typedef struct {
    unsigned char title[256], author[256];  /* from its title page, or empty */
    long chapters;
} MsFound;
long    ManuscriptIn(unsigned char *in, long n, const unsigned char *fileName,
                     unsigned char **out, MsFound *found);
Boolean EditFill(const unsigned char *t, long n);
unsigned char *WordRead(short ref, long *n);                    /* word.c */
OSErr   WordMake(short from, short to, char *why);
void    LibraryGetInfo(void);
void    LibraryProgress(void);
Boolean OmnibusOpen(FSSpec *series);     /* a series' .omnibus file */
short   SeriesBooks(FSSpec *f, BookVol **out);
Boolean IsSeriesFile(FSSpec *f);
short   SeriesFront(FSSpec *f);         /* 1: one front matter for the omnibus */
void    OmniRange(short i, long *base, long *end);
short   OmniBookAt(long pos);
Boolean OmniProtected(long pos, long delLen);
void    OmniReadCount(short i);
void    OmniSetGoal(short i, long goal);
void    OmniCounted(short i, long words);
void    OmniForget(void);
short   OmniHolding(const FSSpec *f, short *which);
void    OmniShowBook(short k);
Boolean OmniRead(BookVol *v, short n, BookVol *lead);
Boolean DocOpenOmnibus(FSSpec *series, BookVol *v, short n, BookVol *lead);
Boolean LibraryHasSelection(void);
void    LibraryIdle(void);
Boolean LibraryBusy(void);
Boolean IsChapterName(ConstStr255Param s, long *num);
Boolean IsChapterFile(short vRef, long dir, ConstStr255Param s, long *num);
OSErr   NewBookFile(FSSpec *book);
Boolean BookFileGone(FSSpec *book);
void    BookFileBack(FSSpec *book);                        /* backup.c */
short   OpenState(FSSpec *book);
/* loose.c */
void    LooseForget(void);
Boolean LooseLoad(void);
void    LooseRetry(void);
void    LooseAlert(void);
Boolean LooseRoom(long n);
Boolean LooseRaw(long pos, long del, const unsigned char *ins, long n);
Boolean LooseEdit(long pos, long del, const unsigned char *ins, long n, Boolean join);
OSErr   LooseSave(void);
void    RecordSide(long pos, long delLen, const unsigned char *ins, long insLen, Boolean join);
/* ride.c */
void    UpdateRide(void);
void    RideAgain(void);
void    DrawRide(long li, short y);
Boolean RideClick(Point pt);
void    RelayoutPara(long pos);
void    EnsureVisible(long pos);
void    UpdateScrollbar(void);
void    SetSel(long a, long b);
long    PageLines(void);
pascal void ScrollAction(ControlHandle c, short part);

/* ================= edit.c ================= */
void    BeginBatch(void);
void    EndBatch(void);
Boolean IsTextKey(unsigned char c);
void    UndoStep(Boolean on);
Boolean EditReplace(long pos, long delLen, const unsigned char *ins, long insLen,
                    long newCaret, Boolean typing);
void    EdKey(unsigned char c, unsigned char code, short mods);
void    EdTypeRun(const unsigned char *s, short n);
void    EdClick(Point pt, short mods, unsigned long when);
void    EdUndo(void);
void    EdRedo(void);
void    EdCut(void);
Boolean EdCopy(void);          /* false if it couldn't */
void    EdPaste(void);
void    EdClear(void);
void    EdSelectAll(void);
void    EdFind(Boolean again);
void    UndoClear(void);
void    CloseTyping(void);
Boolean CanUndo(void);
Boolean CanRedo(void);
void    GotoChapter(long idx);
void    GotoRelativeChapter(int dir);
void    GotoChapter(long idx);
void    HelpOpen(Boolean shortcuts);
long    FindNoteOpen(long pos, long len);
void    InsertNote(void);
void    InsertFootnote(void);
enum { kEmItalic = 1, kEmBold = 2 };
void    EdUnderline(void);
void    EdEmphasis(short which);
enum { kCaseSentence = 1, kCaseLower, kCaseUpper };
void    EdCase(short how);
void    EdReplaceFind(void);
void    BookNames(void);
Boolean NameInBook(unsigned char *w, short n);
void    EdPointAt(Point pt);
void    NextNote(void);

/* ================= doc.c ================= */
Boolean DocNew(void);
Boolean DocOpen(FSSpec *spec);
Boolean DocSave(void);
Boolean DocSaveAs(void);
Boolean AutosaveBusy(void);
Boolean DocClose(void);         /* false if the user cancelled */
Boolean DocCloseAll(void);
long    ImportMarkdown(const unsigned char *in, long n, unsigned char *out, long max);
long    ImportScript(const unsigned char *in, long n, unsigned char *out, long max);
Boolean IsScriptName(ConstStr255Param name);
Boolean IsFdxName(ConstStr255Param name);
/* speak.c: Edit > Read Aloud */
Boolean SpeechAvailable(void);
Boolean ReadingAloud(void);
void    ReadAloud(void);
void    ReadAloudStop(void);
void    ReadAloudIdle(void);
void    ReadAloudClosing(void);
void    VoiceMenuAdjust(void);
Boolean VoiceMenuHasItems(void);
void    VoiceChoose(short item);
Boolean GetVoicePref(unsigned long *creator, long *id);
void    SetVoicePref(unsigned long creator, long id);
long    FdxToFountain(const unsigned char *in, long n, unsigned char **out);   /* fdx.c */
short   BookExt(ConstStr255Param name);

/* letters.c: Mac Roman inside, UTF-8 in the files */
extern const unsigned short kRoman[128];
short   RomanOf(unsigned long u);
unsigned char *FileLetters(unsigned char *raw, long *n);
short   EntityAt(const unsigned char *s, long n, unsigned long *u);
short   PutEntity(unsigned long u, unsigned char *o);
short   PutUTF8(unsigned long u, unsigned char *o);
long    ToUTF8(const unsigned char *s, long n, unsigned char *o);
typedef struct {            /* blocks of code, as the text is written (doc.c) */
    unsigned char mark;     /* in one: what its marks are */
    short   len;            /* and how many */
    short   no[2];          /* a line of this many ` or ~ starts none */
} Fence;
int     FenceStep(Fence *f, long s, long e, long end);
OSErr   WrBegin(short ref, long from, long to);
Boolean WrSome(unsigned long until);
OSErr   WrErr(void);
void    WrKnown(FileKnown *k);
unsigned long SumBytes(unsigned long h, const unsigned char *p, long n);
#define kOutsideErr 29001       /* KeepOutside couldn't: keepErr says why */
extern OSErr keepErr;
unsigned long FileDate(FSSpec *f);
OSErr   KeepOutside(FSSpec *f, Boolean folder, FileKnown *k);
OSErr   MakeTemp(FSSpec *target, FSSpec *tmp);
OSErr   SwapFile(FSSpec *tmp, FSSpec *f);
OSErr   StoreFile(FSSpec *f, const unsigned char *data, long n);
OSErr   StoreBytes(FSSpec *f, const unsigned char *u, long k);
void    CutName(Str63 dst, ConstStr255Param base, short keep, const char *suffix);
void    CompanionName(ConstStr255Param book, const char *tail, Boolean old, Str63 out);
OSErr   Companion(FSSpec *book, const char *tail, FSSpec *f);
Boolean InScriptFolder(const FSSpec *s);
Boolean SceneLine(const unsigned char *p, long i, long le);
Boolean FindScriptIn(short vRef, long dirID, ConstStr255Param folder, FSSpec *script);
void    BackupsFollow(FSSpec *book, long toDir, Boolean own);
void    BackupsRename(FSSpec *book, ConstStr255Param now);
Boolean IsCompanion(short vRef, long dir, ConstStr255Param name);
void    MakeName(Str63 dst, ConstStr255Param base, short keep, const char *suffix);
void    WriteState(FSSpec *spec);
void    DocIdle(void);
long    CountRange(long a, long b);
long    TodayWords(void);
void    WordsIdle(unsigned long until);
void    WordsEdited(long wa, long oldEnd, long dChars, long dWords);
unsigned long Today(void);

/* ================= sprint.c ================= */
Boolean SprintRunning(void);
long    SprintTarget(void);         /* the last sprint's, or 500 */
void    SprintStart(long n);        /* in the book in g */
void    SprintEnd(void);
void    SprintForget(WindowPtr w);  /* its book is closing */
Boolean SprintHere(long *done, long *of);
const unsigned char *SprintNote(void);
void    SprintIdle(void);

/* ================= books.c ================= */
#define kMaxBooks 9                 /* Command-1 to Command-9 */
short   BookCount(void);
short   BookCurrent(void);          /* the book in g, or -1 */
short   BookOfWindow(WindowPtr w);  /* -1 if not a book window */
WindowPtr BookWindow(short i);
Globals *BookPeek(short i);         /* its per-book fields, read only */
void    BookUse(short i);
Boolean BookAdd(void);              /* a new, empty book in g */
void    BookRemove(void);           /* forget the book in g (already freed) */
void    BookUseFront(void);
void    ParaCacheFlush(void);

/* ================= chapters.c ================= */
#define kBookType   'NOVb'
Boolean IsBookFile(FSSpec *spec);
void    BookName(FSSpec *book, Str255 out);
Boolean FindBookIn(short vRef, long dirID, FSSpec *book);
short   ResolveBook(FSSpec *spec);  /* 1 book file, 0 single file, -1 folder without a book */
Boolean BookRead(FSSpec *book);
OSErr   BookCreate(FSSpec *where, FSSpec *book);
OSErr   BookSaveBegin(void);
Boolean BookSaveStep(unsigned long until);
OSErr   BookSaveEnd(void);
void    BookSaveCancel(void);
void    BookForget(void);           /* frees g.segs */

/* ================= sidebar.c ================= */
short   SideWidth(void);            /* 0 when hidden */
void    SideSetup(void);            /* from ViewSetup */
void    SideDraw(Boolean force);
void    SideIdle(void);
void    SideClick(Point pt);
void    SideScrollClick(Point pt, short part);
void    MoveChapter(long from, long to);    /* to: the chapter it goes before */
void    MoveCurrentChapter(int dir);
void    SideShow(Boolean notes);    /* chapters or placeholders, every book */
void    SideForget(void);           /* frees the note list */
void    ChapterLabel(long i, Str255 t); /* "3. The Harbour" */

/* ================= cards.c ================= */
void    CardsToggle(void);
void    CardsZoom(short d);
short   CardsZoomLevel(void);
void    CardsListToggle(void);
Boolean CardsListing(void);          /* Book > Outline */
void    CardsLeave(void);           /* back to the page */
void    CardsDraw(void);
void    CardsIdle(void);
void    CardsClick(Point pt, short mods, unsigned long when);
void    CardsKey(unsigned char c, unsigned char code, short mods);
void    CardsScrollbar(void);
void    CardsScrollTo(short value);
void    CardsScrollPart(short part);
void    CardsFollowCaret(void);     /* the card holding the caret */
void    CardsCommit(void);          /* saves a note being written */
long    CardsCommitChapter(long i); /* ...and where chapter i is after it */
Boolean CardsEditing(void);
Boolean CardsHasSelection(void);
Boolean CardsWantsBeam(Point pt);
void    CardsEditCmd(short what);   /* 1 Cut 2 Copy 3 Paste 4 Clear 5 Select All */
void    CardsActivate(Boolean on);
void    CardsForget(void);          /* the book in g is closing */

/* ================= darlings.c ================= */
void    SendToDarlings(void);
void    ShowDarlings(void);
void    ShowJournal(void);                  /* journal.c */
long    JInline(const unsigned char *m, long n, unsigned char *out, unsigned char *face);
long    JMarked(const unsigned char *t, long n, unsigned char *face, unsigned char *out);
const char *JMark(unsigned char b);
void    ShowNotes(void);                    /* notes.c */
void    ShowPages(ConstStr255Param pen);    /* notes.c: the shared pages of a pen name */
OSErr   PagesLoad(SharedPage *pg, long *npg);        /* library.c: the name written as now */
OSErr   PagesStore(const SharedPage *pg, long npg);
Boolean BookSeries(Str63 name);             /* the series the open book is in */
short   ZoneMinutes(void);                  /* east of Greenwich */
int     PagesIn(ConstStr255Param title, ConstStr255Param by);
void    PagesOut(void);
void    NotesIdle(void);
void    NotesForget(void);
void    NotesMoved(long from, long to);
void    NotesNow(void);                     /* renamed pages written now */
extern Boolean gJournalMarks;               /* its Show Markdown box */

/* ================= main.c ================= */
Boolean ReadNumber(ConstStr255Param s, long *v);
void    ErrorAlert(const char *msg, OSErr err);
void    PStrFromC(unsigned char *dst, const char *src);
void    AdjustMenus(void);
void    SavePrefs(void);
void    SetWatch(void);

/* backup.c */
OSErr DeleteItem(short vRef, long dirID, ConstStr255Param name);
Boolean BackupDue(Globals *b);
void BackupIdle(void);
void BackupForget(WindowPtr w);

/* print.c */
void DoPageSetup(void);
void DoPrint(void);
short LetterRows(unsigned char c, short size, Boolean below);   /* view.c */
void DrawCapTail(long li, short y);
void DrawOneLineAt(long li, short y);       /* view.c */

void MeasureFontsIn(GrafPtr port);       /* layout.c */

void DrawPendingUpdates(void);           /* main.c */

/* print.c, for manuscript.c */
#include <Printing.h>
Boolean PrintJob(short *first, short *last);    /* the Print dialog */
TPPrPort PrintOpen(void);
OSErr   PrintClose(TPPrPort port, OSErr err);
void    PrintPaper(Rect *paper, Rect *page);
Boolean GetPrintPrefs(TPrint *p);
void    SetPrintPrefs(const TPrint *p);

void    DoPrintManuscript(void);
/* ...and what export.c shares with it */
#define S_STRIKE 4              /* Visible's styles: ST_BOLD, ST_ITALIC, this */
#define S_UNDER  8              /* ...and this */
#define S_FOOT   16             /* ...and a footnote's place: kFootMark */
#define kFootMark 1             /* (its words: VisibleNote) */
extern Boolean gFootExport;     /* footnotes left open, for Visible (markdown.c) */
void    BookTitle(Str255 t);
void    Byline(Str255 out);
Boolean CurrentPenName(Str255 out);                     /* library.c */
Boolean BookPenName(const FSSpec *f, Str255 out);
void    HeadName(Str255 out);
void    HeadTitle(Str255 out, const unsigned char *title);
void    WordsText(Str255 s, long words);
Boolean AskDetails(const unsigned char *title, long words, Boolean forExport);
Boolean HasChapters(long len);
long    Visible(ParaInfo *pi);
unsigned char *VisibleText(void);
short   VisiblePins(const long **at, const short **which);
unsigned char *VisibleStyles(void);
short   VisibleNotes(void);
void    VisibleNote(short k, unsigned char **c, unsigned char **s, long *n, long *num);

/* export.c: File > Export */
enum { kExRTF = 1, kExRTFMs, kExWord, kExWordMs, kExText, kExMarkdown, kExHTML, kExEPUB, kExFDX, kExNEO };
void    DoExport(short kind);                /* manuscript.c */

/* ================= history.c: Chapter > History ================= */
typedef struct {
    unsigned long day;
    short   vRef;
    long    dir;        /* a book folder's copy: its folder; 0: file */
    FSSpec  file;       /* a single file's copy */
} BackupRef;
short   BackupDays(BackupRef *out, short max);     /* backup.c */
void    BackupUseBook(FSSpec *spec, Boolean folder);
OSErr   BackupKeptDir(Boolean make, short *vRef, long *dir);
void    ShowHistory(void);
void    KeepVersion(void);
long    CurrentChapter(void);                       /* sidebar.c */
void    ChapterNameTitle(long s, Str63 out);        /* chapters.c */
void    ToTrash(FSSpec *f);                         /* chapters.c */

/* ================= progress.c: Book > Progress ================= */
void    HistoryRead(void);
void    HistoryWrite(void);
void    HistoryForget(void);
void    HistoryLoad(void);
void    HistoryTick(void);
void    AskProgress(void);
Boolean SeriesProgress(FSSpec *books, Boolean *folders, short n, ConstStr255Param title,
                       short open, long words, long *goal);
Boolean ProgressOf(FSSpec *spec, Boolean folder, ConstStr255Param title,
                   short open, long words, long *goal);

/* ================= full.c: full screen ================= */
Boolean FullScreen(void);
void    FullSet(Boolean on);
short   MenuBarHeight(void);                 /* its height even while hidden */
void    FullWindowRect(Rect *r);             /* a window's content, global */
void    FullFit(WindowPtr w);
void    FullHideBar(void);
void    FullShowBar(void);
void    FullIdle(void);                      /* the bar shown at the top */
void    WindowRectOf(WindowPtr w, Rect *r);  /* its content, global */
void    FitRect(Rect *r);                    /* on the screen, and not too small */
void    ZoomStates(WindowPtr w);
void    WindowTo(WindowPtr w, const Rect *r);
Boolean WindowGrow(WindowPtr w, Point where);
Boolean WindowZoom(WindowPtr w, Point where, short part);
void    DrawGrow(WindowPtr w);               /* the size box */
void    DocPlace(void);                      /* doc.c: the book's window out of full screen */
void    DocSized(void);                      /* doc.c: it was sized or moved by hand */
void    Relayout(void);                      /* main.c */
extern Boolean gLibSized;                    /* the Library's size, if chosen (library.c) */
extern Rect gLibRect;

#endif
