#include "nova.h"
void GetPort(GrafPtr *p) { *p = 0; }
void SetPort(GrafPtr p) { (void)p; }
void GetFNum(ConstStr255Param n, short *f) { (void)n; *f = 4; }
static short curFont, curSize, curFace;
short CharWidth(short c) { return 5 + c % 4 + curFace * 2 + (curFont == 4 ? 3 : 0) + curSize / 6; }
void GetFontInfo(FontInfo *f) { f->ascent = 10; f->descent = 3; f->leading = 1; f->widMax = 9; }
void TextFont(short f) { curFont = f; }
void TextSize(short s) { curSize = s; }
void TextFace(short s) { curFace = s; }
void DrawAll(void) {} void DrawLineRange(long a, long b) { (void)a; (void)b; }
void DrawLinesFrom(long a) { (void)a; } void EnsureVisible(long p) { (void)p; }
Boolean ItalicsSlanted(int sc) { (void)sc; return true; }
void HideCaret(void) {} long MaxTop(void) { return 0; } void UpdateScrollbar(void) {}

/* buffer.c's big blocks: on the Mac, borrowed memory when Nova's runs short */
#include <stdlib.h>
void *BigNew(long size, Handle *temp) { *temp = 0; return malloc(size); }
void BigFree(void *p, Handle temp) { (void)temp; free(p); }
short LetterRows(unsigned char c, short size, Boolean below) { return 70; }  /* (view.c; the capitals of a made-up font) */
