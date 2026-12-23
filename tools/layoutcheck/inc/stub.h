/* host stand-ins for the Toolbox types and calls the core files use */
#include <stdint.h>
#include <string.h>
typedef unsigned char Boolean;
enum { false = 0, true = 1 };
typedef unsigned char Str255[256], Str63[64], Str32[33], Str31[32];
typedef struct EventRecord EventRecord;
typedef const unsigned char *ConstStr255Param;
typedef void *WindowPtr, *ControlHandle, *GrafPtr, *Handle;
typedef short OSErr;
typedef unsigned char Style;
typedef struct { short top, left, bottom, right; } Rect;
typedef struct { unsigned short red, green, blue; } RGBColor;
typedef struct { unsigned char pat[8]; } Pattern;
typedef struct { short v, h; } Point;
typedef struct { short vRefNum; long parID; Str63 name; } FSSpec;
typedef struct { short ascent, descent, widMax, leading; } FontInfo;
typedef struct { uint32_t hi, lo; } UnsignedWide;
#define pascal
enum { bold = 1, italic = 2 };
static inline void BlockMove(const void *s, void *d, long n) { memmove(d, s, n); }
/* every call is a new tick, so time-limited loops stop after a few steps */
static unsigned long stubTicks;
static inline unsigned long TickCount(void) { return ++stubTicks; }
static inline void Microseconds(UnsignedWide *u) { u->hi = u->lo = 0; }
void GetPort(GrafPtr *p); void SetPort(GrafPtr p);
void GetFNum(ConstStr255Param n, short *f); short CharWidth(short c);
void GetFontInfo(FontInfo *f); void TextFont(short f); void TextSize(short s); void TextFace(short s);
