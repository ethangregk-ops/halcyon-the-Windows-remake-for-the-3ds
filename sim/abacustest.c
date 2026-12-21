/* Abacus's own maths (sqrt, exp, ln, sin, atan, pow) and number formatting against known values. */
#include <stdio.h>
#include "../src/common/ui.h"
const char *const icon_abacus[16]; void sound_play(int s) { (void)s; } void ui_set_client(int a, int w, int h) { (void)a; (void)w; (void)h; }
int abacus_selftest(char *out);
int main(void) { char o[400]; int n = abacus_selftest(o); if (n) printf("abacus maths FAIL: %s\n", o); else printf("abacus: maths and formatting PASS\n"); return n != 0; }
