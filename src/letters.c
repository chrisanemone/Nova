/*
 * letters.c - Nova keeps its text in Mac Roman, the only letters classic
 * QuickDraw and its fonts know; its files are UTF-8 with LF line ends, so
 * that modern Macs read them right.
 *
 * Reading, a UTF-8 file becomes Mac Roman. A character Mac Roman lacks (ł,
 * Greek, an emoji) becomes its HTML entity, "&#x142;", which is plain text:
 * it can be seen, copied and deleted like any other, and Markdown itself
 * reads it as the character. A file that isn't UTF-8 is taken as Mac Roman,
 * as Nova's files were before.
 *
 * Writing, the text becomes UTF-8 again, and such an entity becomes its
 * character, so a book read and written by Nova keeps every letter.
 */
#include "nova.h"

/* Mac Roman 0x80-0xFF in Unicode (Apple's table, with the euro at 0xDB) */
const unsigned short kRoman[128] = {
    0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1,
    0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5, 0x00E7, 0x00E9, 0x00E8,
    0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3,
    0x00F2, 0x00F4, 0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC,
    0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6, 0x00DF,
    0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8,
    0x221E, 0x00B1, 0x2264, 0x2265, 0x00A5, 0x00B5, 0x2202, 0x2211,
    0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x03A9, 0x00E6, 0x00F8,
    0x00BF, 0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB,
    0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5, 0x0152, 0x0153,
    0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA,
    0x00FF, 0x0178, 0x2044, 0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02,
    0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1,
    0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4,
    0xF8FF, 0x00D2, 0x00DA, 0x00DB, 0x00D9, 0x0131, 0x02C6, 0x02DC,
    0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7
};

/* the same pairs sorted by Unicode, for RomanOf */
static unsigned short sortU[128];
static unsigned char sortB[128];
static Boolean sorted;

static void Sort(void)
{
    short i, j;
    unsigned short u;
    unsigned char b;

    for (i = 0; i < 128; i++) {
        u = kRoman[i];
        b = (unsigned char)(0x80 + i);
        for (j = i; j > 0 && sortU[j - 1] > u; j--) {
            sortU[j] = sortU[j - 1];
            sortB[j] = sortB[j - 1];
        }
        sortU[j] = u;
        sortB[j] = b;
    }
    sorted = true;
}

/* The Mac Roman byte for Unicode character u, or -1 if it has none. */
short RomanOf(unsigned long u)
{
    short lo = 0, hi = 127, mid;

    if (u < 0x80)
        return (short)u;
    if (u > 0xFFFF)
        return -1;
    if (!sorted)
        Sort();
    while (lo <= hi) {
        mid = (lo + hi) / 2;
        if (sortU[mid] == u)
            return sortB[mid];
        if (sortU[mid] < u)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

/* One UTF-8 character at s, n bytes left: its length (u the character),
   or 0 if it isn't one. */
static short Decode(const unsigned char *s, long n, unsigned long *u)
{
    unsigned char c = s[0];

    if (c < 0x80) {
        *u = c;
        return 1;
    }
    if (c < 0xC2)
        return 0;
    if (c < 0xE0) {
        if (n < 2 || (s[1] & 0xC0) != 0x80)
            return 0;
        *u = ((unsigned long)(c & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if (c < 0xF0) {
        if (n < 3 || (s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80)
            return 0;
        *u = ((unsigned long)(c & 0x0F) << 12) | ((unsigned long)(s[1] & 0x3F) << 6) |
             (s[2] & 0x3F);
        if (*u < 0x800 || (*u >= 0xD800 && *u < 0xE000))
            return 0;
        return 3;
    }
    if (c < 0xF5) {
        if (n < 4 || (s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80 ||
            (s[3] & 0xC0) != 0x80)
            return 0;
        *u = ((unsigned long)(c & 0x07) << 18) | ((unsigned long)(s[1] & 0x3F) << 12) |
             ((unsigned long)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        if (*u < 0x10000 || *u > 0x10FFFF)
            return 0;
        return 4;
    }
    return 0;
}

/* "&#x142;" for u, into o if not NULL: its length */
short PutEntity(unsigned long u, unsigned char *o)
{
    static const char hex[] = "0123456789ABCDEF";
    short d = 1, k, n;
    unsigned long v = u;

    while (v >= 16) {
        v >>= 4;
        d++;
    }
    n = 4 + d;
    if (o) {
        o[0] = '&';
        o[1] = '#';
        o[2] = 'x';
        for (k = 0; k < d; k++)
            o[3 + k] = hex[(u >> (4 * (d - 1 - k))) & 15];
        o[3 + d] = ';';
    }
    return n;
}

static Boolean HasBOM(const unsigned char *s, long n)
{
    return n >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF;
}

/* The length of UTF-8 text s in Mac Roman, or -1 if it isn't UTF-8 or is
   plain ASCII (nothing to change). *inPlace: whether ToRoman can write over
   s as it goes. */
static long RomanLen(const unsigned char *s, long n, Boolean *inPlace)
{
    long i = 0, m = 0;
    short k, r;
    unsigned long u;
    Boolean high = false;

    *inPlace = true;
    if (HasBOM(s, n)) {
        i = 3;
        high = true;
    }
    while (i < n) {
        if (s[i] < 0x80) {
            const unsigned char *p = s + i, *e = s + n;
            while (p < e && *p < 0x80)
                p++;
            m += p - s - i;
            i = p - s;
            continue;
        }
        k = Decode(s + i, n - i, &u);
        if (!k)
            return -1;
        high = true;
        r = RomanOf(u);
        m += r >= 0 ? 1 : PutEntity(u, NULL);
        i += k;
        if (m > i)
            *inPlace = false;
    }
    return high ? m : -1;
}

static long ToRoman(const unsigned char *s, long n, unsigned char *o)
{
    long i = HasBOM(s, n) ? 3 : 0, m = 0;
    short k, r;
    unsigned long u;

    while (i < n) {
        if (s[i] < 0x80) {
            const unsigned char *p = s + i, *e = s + n;
            unsigned char *q = o + m;
            while (p < e && *p < 0x80)
                *q++ = *p++;
            m = q - o;
            i = p - s;
            continue;
        }
        k = Decode(s + i, n - i, &u);
        r = RomanOf(u);
        if (r >= 0)
            o[m++] = (unsigned char)r;
        else
            m += PutEntity(u, o + m);
        i += k;
    }
    return m;
}

/* A file just read, raw (n bytes, in a malloc'd block with room for one
   more): its text in Mac Roman with CR line ends, in raw itself or in a new
   block (raw then freed). NULL if there isn't the memory (raw freed). */
unsigned char *FileLetters(unsigned char *raw, long *n)
{
    Boolean inPlace;
    long m = RomanLen(raw, *n, &inPlace);
    unsigned char *o = raw;

    if (m >= 0) {
        if (!inPlace) {
            o = (unsigned char *)malloc(m + 1);
            if (!o) {
                free(raw);
                return NULL;
            }
        }
        ToRoman(raw, *n, o);
        if (o != raw)
            free(raw);
        *n = m;
    }
    /* LF and CR LF become CR. Done in place, so the character before is
       remembered as it was in the file: p[-1] may already be a CR made
       from an LF, and taking LF LF for CR LF lost the file's first blank
       line (its first two paragraphs ran together). */
    {
        unsigned char was = 0;
        unsigned char *p = o, *q = o, *e = o + *n;
        while (p < e) {
            unsigned char c = *p++;
            if (c != 0x0A)
                *q++ = c;
            else if (was != CR)
                *q++ = CR;
            was = c;
        }
        *n = q - o;
    }
    return o;
}

/* An entity at s (n bytes left) for a character Mac Roman lacks: its length
   (u the character), or 0. "&#233;" (é) is left alone: Nova shows é itself,
   so that entity was typed as it is. */
short EntityAt(const unsigned char *s, long n, unsigned long *u)
{
    long i = 2, d = 0;
    unsigned long v = 0;
    Boolean hex;
    unsigned char c;

    if (n < 4 || s[0] != '&' || s[1] != '#')
        return 0;
    hex = s[2] == 'x' || s[2] == 'X';
    if (hex)
        i++;
    for (; i < n && i < 12; i++, d++) {
        c = s[i];
        if (c >= '0' && c <= '9')
            v = v * (hex ? 16 : 10) + (c - '0');
        else if (hex && c >= 'a' && c <= 'f')
            v = v * 16 + (c - 'a' + 10);
        else if (hex && c >= 'A' && c <= 'F')
            v = v * 16 + (c - 'A' + 10);
        else
            break;
        if (v > 0x10FFFF)
            return 0;
    }
    if (!d || i >= n || s[i] != ';')
        return 0;
    if (v < 0x80 || (v >= 0xD800 && v < 0xE000) || RomanOf(v) >= 0)
        return 0;
    *u = v;
    return (short)(i + 1);
}

/* u in UTF-8 into o: its length (1-4) */
short PutUTF8(unsigned long u, unsigned char *o)
{
    if (u < 0x80) {
        o[0] = (unsigned char)u;
        return 1;
    }
    if (u < 0x800) {
        o[0] = (unsigned char)(0xC0 | (u >> 6));
        o[1] = (unsigned char)(0x80 | (u & 0x3F));
        return 2;
    }
    if (u < 0x10000) {
        o[0] = (unsigned char)(0xE0 | (u >> 12));
        o[1] = (unsigned char)(0x80 | ((u >> 6) & 0x3F));
        o[2] = (unsigned char)(0x80 | (u & 0x3F));
        return 3;
    }
    o[0] = (unsigned char)(0xF0 | (u >> 18));
    o[1] = (unsigned char)(0x80 | ((u >> 12) & 0x3F));
    o[2] = (unsigned char)(0x80 | ((u >> 6) & 0x3F));
    o[3] = (unsigned char)(0x80 | (u & 0x3F));
    return 4;
}

/* Text s in Mac Roman as UTF-8 with LF line ends, into o (at most 3 * n
   bytes; NULL: only count them): its length. An entity cut off at the end of s is left as it is,
   so a caller writing a piece at a time must end each piece before an "&". */
long ToUTF8(const unsigned char *s, long n, unsigned char *o)
{
    long i = 0, m = 0;
    short k;
    unsigned long u;
    unsigned char c, t[4];

    while (i < n) {
        c = s[i];
        if (c == '&' && (k = EntityAt(s + i, n - i, &u)) != 0) {
            m += PutUTF8(u, o ? o + m : t);
            i += k;
            continue;
        }
        if (c == CR)
            c = 0x0A;
        if (c < 0x80) {
            if (o)
                o[m] = c;
            m++;
        } else
            m += PutUTF8(kRoman[c - 0x80], o ? o + m : t);
        i++;
    }
    return m;
}
