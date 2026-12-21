/* The hardware check shown before the startup screen: an old-PC style power-on self test that
 * lists this machine's parts as Halcyon finds them. START skips it; System > Screens turns it off. */
#include "platform.h"
#include "ui.h"
#include "hsys.h"
#include "fat.h"

#define FG RGB(190, 190, 190)
#define HI RGB(255, 255, 255)
#define OK RGB(120, 230, 120)
#define LINE_Y0 64
static int row;

static int skip(void) { return (plat_buttons() & BTN_START) != 0; }
static void wait_ms(u32 ms) { u32 t = plat_ms(); while (plat_ms() - t < ms) if (skip()) return; }
static void show(void) { plat_present(); }
/* an original badge in the top right corner: a leaf over a power symbol, "POWER SAVER" */
static void badge(int x, int y) {
    gfx_rect(x, y, 92, 46, RGB(60, 170, 90)); gfx_rect(x + 1, y + 1, 90, 44, RGB(60, 170, 90));
    for (int i = 0; i < 14; i++) {                                   /* the leaf: two arcs */
        int w = i < 7 ? i * 2 + 2 : (14 - i) * 2;
        gfx_hline(x + 22 - w / 2 + (i - 7) / 2, y + 6 + i, w, RGB(80, 200, 100));
    }
    gfx_line(x + 16, y + 21, x + 28, y + 7, RGB(30, 110, 50));
    gfx_disc(x + 22, y + 33, 6, RGB(60, 170, 90)); gfx_disc(x + 22, y + 33, 4, 0);   /* power symbol */
    gfx_fill(x + 21, y + 26, 3, 7, 0); gfx_vline(x + 22, y + 26, 7, RGB(60, 170, 90));
    gfx_text(x + 38, y + 12, "POWER", HI);
    gfx_text(x + 38, y + 24, "SAVER", HI);
    gfx_text(x + 38, y + 35, "ready", RGB(120, 200, 140));
}
static void line(const char *label, const char *value, u16 vc) {
    int y = LINE_Y0 + row * 11;
    gfx_text(8, y, label, FG);
    if (value) gfx_text(8 + 17 * 6, y, value, vc);
    row++;
}
/* one short beep, as an old PC gave when its memory test passed: a 1 kHz square wave, 0.18 s */
static void beep(void) {
    static s16 tone[16000 * 18 / 100]; static const void *ready;
    if (!ready) {
        for (u32 i = 0; i < sizeof tone / 2; i++) {
            int v = (i / 8) & 1 ? 7000 : -7000;                     /* 16 kHz / 16 = 1 kHz */
            u32 left = sizeof tone / 2 - i; if (i < 80) v = v * (int)i / 80; if (left < 160) v = v * (int)left / 160;   /* no clicks */
            tone[i] = (s16)v;
        }
        ready = plat_sound_prepare(tone, sizeof tone);
    }
    if (ready) plat_sound_play(ready, sizeof tone, 16000, 90);
}
/* while memory is counted: a small, slightly lower tick for each step, quick enough to buzz
 * (about 640 Hz, 9 ms long, quieter than the beep) */
static void tick(void) {
    static s16 t[16000 * 9 / 1000]; static const void *ready;
    if (!ready) {
        for (u32 i = 0; i < sizeof t / 2; i++) {
            int v = (i * 2 / 25) & 1 ? 5000 : -5000;                 /* 16 kHz / 25 = 640 Hz */
            u32 left = sizeof t / 2 - i; if (i < 12) v = v * (int)i / 12; if (left < 24) v = v * (int)left / 24;
            t[i] = (s16)v;
        }
        ready = plat_sound_prepare(t, sizeof t);
    }
    if (ready) plat_sound_play(ready, sizeof t, 16000, 45);
}
static void put_num(char *o, u32 v) { char t[12]; itoa_((int)v, t); cat_(o, t); }

void post_run(void) {
    if (ui_look.post_off) return;
    row = 0;
    gfx_noclip();
    gfx_fill(0, 0, VW, VH, 0);
    /* header */
    gfx_disc(18, 18, 9, RGB(252, 214, 130)); gfx_fill(6, 20, 26, 8, 0);
    for (int i = 0; i < 3; i++) gfx_hline(12 + i * 2, 21 + i * 2, 12 - i * 4, RGB(250, 200, 130));
    gfx_text(36, 8, "Halcyon Power-On Check  v" HALCYON_VER, HI);
    gfx_text(36, 19, "An original bare-metal system for the 3DS", FG);
    badge(300, 4);
    gfx_fill(BOT_X0, BOT_Y0, BOT_W, 240, 0);
    gfx_text(BOT_X0 + 8, BOT_Y0 + 222, "START: skip    System > Screens: turn off", RGB(140, 140, 140));
    show(); wait_ms(250);

    char b[64];
    line("Machine", plat_model(), HI); show(); wait_ms(160);
    line("Main processor", plat_cpu(), HI); show(); wait_ms(160);

    /* memory: counted up, as the old ones did */
    u32 kb = (u32)plat_ram_mb() * 1024;
    int my = LINE_Y0 + row * 11;
    gfx_text(8, my, "Memory test", FG); row++;
    for (u32 k = 0; k <= kb; k += kb / 48 ? kb / 48 : 1) {
        gfx_fill(8 + 17 * 6, my, 200, 9, 0);
        b[0] = 0; put_num(b, k); cat_(b, "K"); gfx_text(8 + 17 * 6, my, b, HI); show();
        if (skip()) break;
        tick();
        u32 t = plat_ms(); while (plat_ms() - t < 15) {}
    }
    gfx_fill(8 + 17 * 6, my, 200, 9, 0);
    b[0] = 0; put_num(b, kb); cat_(b, "K FCRAM  OK"); gfx_text(8 + 17 * 6, my, b, OK); show();
    beep(); wait_ms(250);

    line("Graphics", "PICA200, 400x240 + 320x240 LCDs", HI); show(); wait_ms(140);
    line("Sound", plat_headphones_in() ? "CSND stereo, headphones plugged in" : "CSND stereo speakers, headphone jack", HI); show(); wait_ms(140);
    b[0] = 0; cat_(b, "buttons, Circle Pad, touch"); if (plat_model()[0] == 'N') cat_(b, ", C-stick, ZL/ZR");
    line("Input", b, HI); show(); wait_ms(140);
    int bat = plat_battery();
    b[0] = 0; if (bat < 0) cat_(b, "unknown"); else { put_num(b, (u32)bat); cat_(b, "%"); }
    line("Battery", b, bat >= 0 && bat < 15 ? RGB(240, 120, 90) : HI); show(); wait_ms(140);
    line("SD card", "detecting...", FG); show();
    { int y = LINE_Y0 + (row - 1) * 11; gfx_fill(8 + 17 * 6, y, 290, 9, 0);
      if (fat_mounted()) { u32 mb = fat_size_mb(); b[0] = 0;
          if (mb >= 10240) { put_num(b, mb / 1024); cat_(b, " GB"); } else { put_num(b, mb); cat_(b, " MB"); }
          cat_(b, ", "); cat_(b, fat_kind()); const char *l = fat_label(); if (l[0]) { cat_(b, " \""); cat_(b, l); cat_(b, "\""); }
          gfx_text(8 + 17 * 6, y, b, HI); }
      else gfx_text(8 + 17 * 6, y, "none (Halcyon works without one)", RGB(240, 200, 90)); }
    show(); wait_ms(140);
    b[0] = 0; cat_(b, "HSYS, "); put_num(b, (u32)hsys_count()); cat_(b, " files"); line("System volume", b, HI); show(); wait_ms(140);
    line("Wireless", "SDIO module (started by Halcyon later)", HI); show(); wait_ms(300);
    row++;
    line("All checks passed. Starting Halcyon...", 0, 0); show(); wait_ms(2500);   /* time to read it */
}
