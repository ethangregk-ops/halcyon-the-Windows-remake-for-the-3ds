/* text.c: every letter of the font to UTF-8 and back, broken UTF-8, entities, addresses */
#include <stdio.h>
#include <string.h>
#include "../src/common/text.h"
static int bad; static void ck(const char *n, int ok) { printf("%-46s %s\n", n, ok ? "PASS" : "FAIL"); bad += !ok; }
int main(void) {
    int ok = 1; for (int b = 0x20; b < 256; b++) { char u[8]; int m = font_utf8((u8)b, u); const char *p = u; u32 c = utf8_get(&p, u + m); char t[4]; int k = font_put(c, t);
        if (b == 0xA0 || b == 0xAD || b == 0xB0) continue;   /* a space, invisible, and the degree sign (0x7F) */ if (p != u + m || k != 1 || (u8)t[0] != b) { ok = 0; printf("byte %02x -> U+%04X -> %d %02x\n", b, c, k, (u8)t[0]); } }
    ck("every letter there and back", ok);
    char s[64] = "Dvo\xc5\x99\xc3\xa1k \xe2\x80\x9cna\xc3\xafve\xe2\x80\x9d \xe2\x80\xa6 5\xc2\xb0"; text_to_font(s, strlen(s)); ck("UTF-8", !strcmp(s, "Dvo\x98\xe1k \"na\xefve\" ... 5\x7f"));
    char a[64]; strcpy(a, s); text_to_font(a, strlen(a)); ck("a second time changes nothing", !strcmp(a, s));
    char b[8] = "a\xe2\x80"; text_to_font(b, 3); ck("cut-off UTF-8 stays inside", strlen(b) == 3);
    char w[16] = "\x93\xe9\x94\x85"; latin1_to_font(w, 4); ck("Windows-1252, same length", !strcmp(w, "\"\xe9\"."));
    char e[8] = "e\xcc\x81"; text_to_font(e, 3); ck("combining marks vanish", !strcmp(e, "e"));
    char u[16]; u[font_url(0xE9, u)] = 0; ck("%C3%A9", !strcmp(u, "%C3%A9"));
    ck("entities", html_entity("eacute", 6) == 0xE9 && html_entity("yuml", 4) == 0xFF && html_entity("nbsp", 4) == 0xA0 && html_entity("hellip", 6) == 0x2026 && !html_entity("nope", 4));
    printf("text: %d failed\n", bad); return bad != 0;
}
