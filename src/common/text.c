/* Text from outside (UTF-8, Latin-1, Windows-1252, HTML's &eacute;) to the letters Halcyon's font has,
 * one byte each: 0x20-0x7E ASCII, 0x7F the degree sign, 0x80-0x9F the letters below, 0xA0-0xFF Latin-1.
 * Everything on the screen is in this form; it goes back to UTF-8 on its way out (addresses, files). */
#include "gfx.h"
#include "text.h"

static const u16 ext[32] = { 0x20AC, 0x10C, 0x10D, 0x106, 0x107, 0x105, 0x104, 0x141, 0x142, 0x15A, 0x15B, 0x179, 0x17A, 0x17B, 0x17C, 0x118,
                             0x119, 0x143, 0x144, 0x160, 0x161, 0x17D, 0x17E, 0x158, 0x159, 0x11A, 0x11B, 0x131, 0x152, 0x153, 0x11F, 0x15F };
static const char latA[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
static const u16 w1252[32] = { 0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17D, 0,
                               0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0, 0x17E, 0x178 };

int font_put(u32 cp, char *o) {                              /* a code point: 0 to 3 bytes for the font */
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp >= 0xF080 && cp < 0xF100) { o[0] = (char)cp; return 1; }        /* already in the font's form (utf8_get) */
    if (cp == 0xAD || (cp >= 0x200B && cp <= 0x200F) || cp == 0xFEFF || (cp >= 0x300 && cp < 0x370) || (cp >= 0xFE00 && cp < 0xFE10)) return 0;   /* invisible */
    if (cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x3000) { o[0] = ' '; return 1; }
    if (cp == 0xB0) { o[0] = 0x7F; return 1; }
    if (cp > 0xA0 && cp < 0x100) { o[0] = (char)cp; return 1; }
    for (int i = 0; i < 32; i++) if (ext[i] == cp) { o[0] = (char)(0x80 + i); return 1; }
    if (cp >= 0x100 && cp < 0x180) { o[0] = latA[cp - 0x100]; return 1; }
    switch (cp) {
    case 0x2018: case 0x2019: case 0x201A: case 0x201B: case 0x2032: case 0x2B9: case 0x2BC: case 0x2039: case 0x203A: o[0] = '\''; return 1;
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: o[0] = '"'; return 1;
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212: o[0] = '-'; return 1;
    case 0x2026: o[0] = o[1] = o[2] = '.'; return 3;
    case 0x2022: case 0x25CF: case 0x2219: o[0] = (char)0xB7; return 1;
    case 0x2122: o[0] = 't'; o[1] = 'm'; return 2; case 0x2116: o[0] = 'N'; o[1] = 'o'; return 2;
    case 0x2044: case 0x2215: o[0] = '/'; return 1; case 0x2192: o[0] = '-'; o[1] = '>'; return 2; case 0x2190: o[0] = '<'; o[1] = '-'; return 2;
    case 0x218: o[0] = 'S'; return 1; case 0x219: o[0] = (char)0x9F; return 1; case 0x21A: o[0] = 'T'; return 1; case 0x21B: o[0] = 't'; return 1;
    case 0x192: o[0] = 'f'; return 1; case 0x2C6: o[0] = '^'; return 1; case 0x2DC: o[0] = '~'; return 1;
    }
    o[0] = '?'; return 1;
}
char font_ch(u32 cp) { char t[4]; return font_put(cp, t) ? t[0] : 0; }
u32 font_cp(u8 b) { return b == 0x7F ? 0xB0 : b >= 0x80 && b < 0xA0 ? ext[b - 0x80] : b; }
u32 cp1252(u8 b) { return b >= 0x80 && b < 0xA0 ? w1252[b - 0x80] ? w1252[b - 0x80] : '?' : b; }

/* the next code point of UTF-8 text; a byte that isn't UTF-8 comes back as 0xF000 + itself */
u32 utf8_get(const char **p, const char *e) {
    const u8 *s = (const u8 *)*p; u8 c = *s; int n = c >= 0xF0 && c < 0xF5 ? 3 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : 0;
    if (c < 0x80) { *p += 1; return c; }
    u32 cp = c & (0x3Fu >> n); int i = 1; for (; i <= n && (const char *)s + i < e && (s[i] & 0xC0) == 0x80; i++) cp = cp << 6 | (s[i] & 0x3F);
    if (!n || i <= n) { *p += 1; return 0xF000u + c; }
    *p += n + 1; return cp;
}
u32 text_to_font(char *s, u32 n) {                           /* in place; it never gets longer */
    const char *p = s, *e = s + n; u32 k = 0;
    while (p < e) { char t[4]; int m = font_put(utf8_get(&p, e), t); for (int i = 0; i < m; i++) s[k++] = t[i]; }
    if (k < n) s[k] = 0;
    return k;
}
void latin1_to_font(char *s, u32 n) {                        /* ISO-8859-1 or Windows-1252, in place, the same length */
    for (u32 i = 0; i < n; i++) { u8 c = (u8)s[i]; if (c >= 0x80) { char x = font_ch(cp1252(c)); s[i] = x ? x : ' '; } }
}
int font_utf8(u8 b, char *o) {                               /* one byte of the font's form as UTF-8 */
    u32 c = font_cp(b); if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3;
}
int text_has_high(const char *s, u32 n) { for (u32 i = 0; i < n; i++) if ((u8)s[i] >= 0x7F) return 1; return 0; }
int font_url(u8 b, char *o) {                                /* %C3%A9 for an address */
    static const char hx[] = "0123456789ABCDEF"; char t[4]; int m = font_utf8(b, t), k = 0;
    for (int i = 0; i < m; i++) { o[k++] = '%'; o[k++] = hx[(u8)t[i] >> 4]; o[k++] = hx[t[i] & 15]; }
    return k;
}
/* the name between & and ; -> its code point, 0: not known */
u32 html_entity(const char *s, int n) {
    static const char lat[] = "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy reg macr deg plusmn sup2 sup3 acute micro para middot cedil sup1 ordm raquo frac14 frac12 frac34 iquest "
        "Agrave Aacute Acirc Atilde Auml Aring AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH Ntilde Ograve Oacute Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc Uuml Yacute THORN szlig "
        "agrave aacute acirc atilde auml aring aelig ccedil egrave eacute ecirc euml igrave iacute icirc iuml eth ntilde ograve oacute ocirc otilde ouml divide oslash ugrave uacute ucirc uuml yacute thorn yuml ";
    static const struct { const char *s; u16 cp; } more[] = { { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "rsquo", 0x2019 }, { "lsquo", 0x2018 }, { "sbquo", 0x201A }, { "ldquo", 0x201C },
        { "rdquo", 0x201D }, { "bdquo", 0x201E }, { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "hellip", 0x2026 }, { "bull", 0x2022 }, { "euro", 0x20AC }, { "trade", 0x2122 }, { "OElig", 0x152 }, { "oelig", 0x153 },
        { "Scaron", 0x160 }, { "scaron", 0x161 }, { "Yuml", 0x178 }, { "rarr", 0x2192 }, { "larr", 0x2190 }, { "thinsp", 0x2009 }, { "ensp", 0x2002 }, { "emsp", 0x2003 }, { "minus", 0x2212 }, { "prime", 0x2032 }, { "zwnj", 0x200C }, { "zwj", 0x200D } };
    if (n < 2 || n > 8) return 0;
    for (unsigned i = 0; i < sizeof more / sizeof *more; i++) if (strlen_(more[i].s) == n && !mem_cmp(more[i].s, s, n)) return more[i].cp;
    u32 cp = 0xA0; for (const char *p = lat; *p; cp++) { const char *q = p; while (*q != ' ') q++; if (q - p == n && !mem_cmp(p, s, n)) return cp; p = q + 1; }
    return 0;
}
