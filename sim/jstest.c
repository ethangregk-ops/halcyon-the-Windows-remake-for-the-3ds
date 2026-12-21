/* jstest FILE: runs JavaScript test cases. Each case: the script, a line "=>", what it should
 * document.write (and "NAV:url" / "ALERT:text" lines), then a line "----". */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "js.h"
#include "platform.h"
void plat_rtc(RtcTime *t) { t->ok = 1; t->year = 2026; t->month = 12; t->day = 18; t->hour = 9; t->min = 5; t->sec = 7; }
u32 plat_ms(void) { return 1234; }
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
    static char all[1 << 20]; size_t n = fread(all, 1, sizeof all - 1, f); all[n] = 0; fclose(f);
    int pass = 0, fail = 0; char *p = all;
    while (*p) {
        char *arrow = strstr(p, "\n=>\n"), *end = arrow ? strstr(arrow + 4, "\n----") : 0;
        if (!arrow || !end) break;
        *arrow = 0; *end = 0;
        const char *code = p, *want = arrow + 4;
        js_page("http://www.example.com/dir/page.html?x=1#top", "Test page");
        static char out[65536]; u32 len = 0;
        int ok = js_run(code, (u32)strlen(code), out, &len, sizeof out - 1);
        js_run_timers(out, &len, sizeof out - 1);
        out[len] = 0;
        static char got[70000]; snprintf(got, sizeof got, "%s", out);
        if (!ok) { strcat(got, "ERROR:"); strcat(got, js_error()); }
        if (js_nav()[0]) { strcat(got, "NAV:"); strcat(got, js_nav()); }
        if (js_nav_back()) strcat(got, "BACK");
        if (js_alerts()[0]) { strcat(got, "ALERT:"); strcat(got, js_alerts()); size_t L = strlen(got); if (got[L - 1] == '\n') got[L - 1] = 0; }
        if (!strcmp(got, want)) pass++;
        else { fail++; printf("FAIL: %.300s\n  want: %s\n  got:  %s\n", code, want, got); }
        p = end + 5; while (*p == '-' || *p == '\n') p++;
    }
    printf("%d/%d checks passed\n", pass, pass + fail);
    return fail != 0;
}
