/* The blue error screen: shown when something goes badly wrong (the processor stops on a bad
 * memory access or an instruction it doesn't know, or a stack runs out of room). It says what
 * happened and where, in which function (from HALCYON.SYM on the system volume), and lets you
 * press A to close the program in front and carry on, or START to restart. */
#include "platform.h"
#include "ui.h"
#include "hsys.h"
#include "bsod.h"

#define BLUE RGB(0, 0, 170)
#define WHITE RGB(255, 255, 255)
#define GREY RGB(170, 170, 170)

static void hex8(char *o, u32 v) { char t[9]; for (int i = 7; i >= 0; i--) { int d = v & 15; t[i] = (char)(d < 10 ? '0' + d : 'A' + d - 10); v >>= 4; } t[8] = 0; cat_(o, t); }
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* "in web_draw + 00000152": the function holding pc, from the symbol list made at build time */
static int where(u32 pc, char *name, int max, u32 *off) {
    int i = hsys_find("HALCYON.SYM"); if (i < 0) return 0;
    u32 n; const char *s = hsys_data(i, &n), *end = s + n, *best = 0; u32 best_a = 0;
    while (s < end) {
        u32 a = 0; int k = 0, d; while (s < end && (d = hexv(*s)) >= 0 && k < 8) { a = a << 4 | (u32)d; s++; k++; }
        if (s < end && *s == ' ') s++;
        if (k == 8 && a <= pc && a >= best_a) { best_a = a; best = s; }
        while (s < end && *s != '\n') s++;
        if (s < end) s++;
    }
    if (!best || pc - best_a > 0x10000) return 0;
    int k = 0; while (best < end && *best != '\n' && *best != '\r' && k < max - 1) name[k++] = *best++; name[k] = 0;
    *off = pc - best_a; return 1;
}
/* word-wrapped text; returns the next line's y */
static int para(int x, int y, int w, const char *s, u16 c) {
    int cols = w / 6; char line[80];
    while (*s) {
        int n = 0, cut = -1; while (s[n] && n < cols) { if (s[n] == ' ') cut = n; n++; }
        if (s[n] && cut > 0) n = cut;
        int k = 0; for (; k < n && k < 79; k++) line[k] = s[k]; line[k] = 0;
        gfx_text(x, y, line, c); y += 11; s += n; while (*s == ' ') s++;
    }
    return y;
}
static const char *kind_name(int code) {
    switch (code) {
    case BSOD_UNDEF: return "an instruction the processor doesn't know";
    case BSOD_PABT: return "running code where there is none";
    case BSOD_DABT: return "a memory access fault";
    case BSOD_STACK: return "memory overload (a stack ran out of room)";
    case BSOD_TEST: return "a test, started from System";
    }
    return "an unexpected interrupt";
}
static int crashing, booted_ui;
int bsod_cur_x, bsod_cur_y;           /* where the blinking cursor goes */
void bsod_ui_ready(void) { booted_ui = 1; }

void bsod_show(int code, const char *detail, const CrashRegs *r) {
    if (crashing++) { plat_power(1); for (;;) {} }               /* a crash while showing a crash: restart */
    plat_stream_stop();
    gfx_noclip();
    gfx_fill(0, 0, VW, VH, BLUE);
    const char *title = " Halcyon "; int tw = gfx_textw(title) + 4, tx = (400 - tw) / 2;
    gfx_fill(tx, 30, tw, 11, GREY); gfx_text(tx + 2, 32, title, BLUE);

    char b[400] = "", t[16]; char fn[48] = ""; u32 off = 0;
    cat_(b, "Halcyon has stopped: exception "); t[0] = 0; hex8(t, (u32)code); cat_(b, t + 6);
    cat_(b, " ("); cat_(b, kind_name(code)); cat_(b, ")");
    if (r) {
        cat_(b, " at "); t[0] = 0; hex8(t, r->pc); cat_(b, t);
        if (where(r->pc, fn, sizeof fn, &off)) { cat_(b, " in "); cat_(b, fn); cat_(b, " + "); t[0] = 0; hex8(t, off); cat_(b, t); }
    }
    cat_(b, ".");
    if (detail && detail[0]) { cat_(b, " "); cat_(b, detail); }
    int y = para(16, 56, 368, b, WHITE);
    y = para(16, y + 6, 368, booted_ui ? "It may be possible to keep going: the program in front will be closed."
                                      : "This happened while Halcyon was starting, so it has to restart.", WHITE);
    y += 10;
    if (booted_ui) y = para(16, y, 368, "*  Press A to close the program and carry on.", WHITE);
    y = para(16, y, 368, "*  Press START to restart Halcyon. Anything you haven't saved will be lost.", WHITE);
    { const char *p = booted_ui ? "Press A to continue " : "Press START to restart ";
      int py = y + 12 > 220 ? y + 12 : 220; gfx_textc(0, py, 400, p, WHITE);
      bsod_cur_x = (400 - gfx_textw(p)) / 2 + gfx_textw(p) + 1; bsod_cur_y = py; }

    /* the bottom screen: the technical details */
    int bx = BOT_X0 + 8, by = BOT_Y0 + 8;
    gfx_text(bx, by, "Technical information", GREY); by += 14;
    if (r) {
        static const char *const rn[16] = { "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "sp", "lr", "pc" };
        for (int i = 0; i < 16; i++) {
            char l[24] = ""; cat_(l, rn[i]); while (strlen_(l) < 4) cat_(l, " "); hex8(l, i < 13 ? r->r[i] : i == 13 ? r->sp : i == 14 ? r->lr : r->pc);
            gfx_text(bx + (i % 3) * 102, by + (i / 3) * 11, l, WHITE);
        }
        by += 6 * 11 + 4;
        char l[64] = "cpsr "; hex8(l, r->cpsr); gfx_text(bx, by, l, WHITE); by += 11;
        if (code == BSOD_DABT || code == BSOD_PABT) {
            l[0] = 0; cat_(l, code == BSOD_DABT ? "data address " : "code address "); hex8(l, r->far); cat_(l, "  status "); hex8(l, r->fsr);
            gfx_text(bx, by, l, WHITE); by += 11;
        }
    } else { gfx_text(bx, by, "(stopped by Halcyon itself, not the processor)", WHITE); by += 11; }
    by += 6;
    { char l[64] = "Halcyon "; cat_(l, HALCYON_VER); cat_(l, ", "); cat_(l, plat_model()); gfx_text(bx, by, l, GREY); }
    plat_present();
    int choice = plat_crash_wait(booted_ui, 0);            /* 1: carry on, 0: restart */
    crashing = 0;
    if (choice && booted_ui) plat_crash_resume();
#ifdef HALCYON_APP
    void app_fatal_exit(void); app_fatal_exit();
#endif
    plat_power(1);
    for (;;) {}
}
void halcyon_fatal(int code, const char *detail) { bsod_show(code, detail, 0); }
/* Nothing has happened for a while (no screen update, no SD card or Wi-Fi work): the program in
 * front may be stuck in a loop. */
int bsod_hang(const char *prog, u32 pc, u32 secs) {
    if (crashing) return 2;
    plat_stream_stop();
    gfx_noclip();
    gfx_fill(0, 0, VW, VH, BLUE);
    const char *title = " Halcyon "; int tw = gfx_textw(title) + 4, tx = (400 - tw) / 2;
    gfx_fill(tx, 30, tw, 11, GREY); gfx_text(tx + 2, 32, title, BLUE);
    char b[300] = "", t[16];
    cat_(b, prog && prog[0] ? prog : "Halcyon"); cat_(b, " is not responding: nothing has moved for ");
    itoa_((int)secs, t); cat_(b, t); cat_(b, " seconds. It may be busy, or it may be stuck.");
    int y = para(16, 56, 368, b, WHITE);
    y = para(16, y + 6, 368, "*  Press B to wait for it.", WHITE);
    y = para(16, y, 368, "*  Press A to close it and go back to the desktop. Anything it hasn't saved will be lost.", WHITE);
    y = para(16, y, 368, "*  Press START to restart Halcyon.", WHITE);
    const char *p = "Press B to wait ";
    int py = y + 12 > 220 ? y + 12 : 220; gfx_textc(0, py, 400, p, WHITE);
    bsod_cur_x = (400 - gfx_textw(p)) / 2 + gfx_textw(p) + 1; bsod_cur_y = py;
    int bx = BOT_X0 + 8, by = BOT_Y0 + 8; char fn[48]; u32 off;
    gfx_text(bx, by, "Technical information", GREY); by += 14;
    char l[80] = "It was running at "; t[0] = 0; hex8(t, pc); cat_(l, t); gfx_text(bx, by, l, WHITE); by += 11;
    if (where(pc, fn, sizeof fn, &off)) { l[0] = 0; cat_(l, "in "); cat_(l, fn); cat_(l, " + "); t[0] = 0; hex8(t, off); cat_(l, t); gfx_text(bx, by, l, WHITE); by += 11; }
    by += 6; { char v[64] = "Halcyon "; cat_(v, HALCYON_VER); cat_(v, ", "); cat_(v, plat_model()); gfx_text(bx, by, v, GREY); }
    plat_present();
    return plat_crash_wait(1, 1);
}
