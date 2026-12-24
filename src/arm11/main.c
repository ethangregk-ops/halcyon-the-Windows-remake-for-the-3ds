/* Halcyon hardware layer for the Nintendo 3DS ARM11 (bare metal). */
#include "../common/ui.h"
#include "../common/hsys.h"
#include "../common/fat.h"
#include "codec.h"
#include "wifi.h"

#define REG32(a) (*(vu32 *)(a))
#define REG16(a) (*(vu16 *)(a))
#define REG8(a)  (*(vu8 *)(a))

/* ---------------- memory map ---------------- */
#define PDC0 0x10400400                 /* top screen display controller    */
#define PDC1 0x10400500                 /* bottom screen display controller */
#define LCD  0x10202000
#define HID_PAD 0x10146000
#define SOCINFO 0x10140FFC
#define PTIMER  0x17E00600              /* MPCore private timer */
#define I2C_MCU_BUS 0x10144000
#define MCU_ADDR 0x4A   /* 8-bit bus address (7-bit 0x25), already includes the R/W bit position */
#define TOP_SZ (400 * 240 * 3)
#define BOT_SZ (320 * 240 * 3)
static const u32 fb_top[2] = { 0x18300000, 0x18400000 };
static const u32 fb_bot[2] = { 0x18300000 + TOP_SZ, 0x18400000 + TOP_SZ };
static const u32 fb_right[2] = { 0x18500000, 0x18550000 };   /* the top screen's right-eye pictures (3D) */
static int fb_cur;

u16 wallpaper_buf[VW * VH] __attribute__((aligned(16)));
static u16 backbuf[VW * VH] __attribute__((aligned(16)));
static const u16 *blit_src = backbuf;
static u32 l1_table[4096] __attribute__((aligned(16384)));

static int cpu_mhz;
static void delay(u32 n) { n = n * (u32)(cpu_mhz ? cpu_mhz : 268) / 268; while (n--) __asm__ volatile("nop"); }

/* ---------------- I2C (MCU) ---------------- */
static u32 i2c_base = I2C_MCU_BUS;       /* the bus in use (the MCU's, or bus 3 for the C-stick) */
static int i2c_wait(void) {
    for (u32 t = 0; t < 2000000; t++) if (!(REG8(i2c_base + 1) & 0x80)) return 1;
    return 0;
}
static int i2c_ack(void) { return i2c_wait() && (REG8(i2c_base + 1) & 0x10); }
static int i2c_xfer(u8 data, u8 cnt) {
    if (!i2c_wait()) return 0;
    REG8(i2c_base + 0) = data; REG8(i2c_base + 1) = cnt;
    return i2c_ack();
}
static void i2c_abort(void) { REG8(i2c_base + 1) = 0xC5; i2c_wait(); }
/* read n bytes from register reg of the device at (8-bit) address dev on bus base: 1 = ok */
static int i2c_read_regs(u32 base, u8 dev, u8 reg, u8 *out, int n) {
    u32 keep = i2c_base; i2c_base = base; int ok = 0;
    for (int tries = 0; tries < 2 && !ok; tries++) {
        if (!(i2c_xfer(dev, 0xC2) && i2c_xfer(reg, 0xC0) && i2c_xfer(dev | 1, 0xC2))) { i2c_abort(); continue; }
        ok = 1;
        for (int i = 0; i < n && ok; i++) {
            if (!i2c_wait()) { ok = 0; break; }
            REG8(i2c_base + 1) = i == n - 1 ? 0xE1 : 0xF0;        /* last byte: NACK and stop */
            if (!i2c_wait()) { ok = 0; break; }
            out[i] = REG8(i2c_base + 0);
        }
        if (!ok) i2c_abort();
    }
    i2c_base = keep; return ok;
}
int mcu_write(u8 reg, u8 val) {
    for (int tries = 0; tries < 8; tries++) {
        if (i2c_xfer(MCU_ADDR, 0xC2) && i2c_xfer(reg, 0xC0) && i2c_xfer(val, 0xC1)) return 1;
        i2c_abort();
    }
    return 0;
}
static int mcu_read(u8 reg, u8 *out) {
    for (int tries = 0; tries < 8; tries++) {
        if (i2c_xfer(MCU_ADDR, 0xC2) && i2c_xfer(reg, 0xC0) && i2c_xfer(MCU_ADDR | 1, 0xC2)) {
            if (!i2c_wait()) { i2c_abort(); continue; }
            REG8(I2C_MCU_BUS + 1) = 0xE1;             /* read one byte, NACK, stop */
            if (!i2c_wait()) { i2c_abort(); continue; }
            *out = REG8(I2C_MCU_BUS + 0);
            return 1;
        }
        i2c_abort();
    }
    return 0;
}

/* ---------------- LCD / GPU bring-up ---------------- */
static void screens_init(void) {
    REG32(0x10141200) = 0x1007F;                 /* power up GPU blocks   */
    REG32(LCD + 0x014) = 1;
    REG32(LCD + 0x00C) &= 0xFFFEFFFE;
    REG32(LCD + 0x204) = 0;                      /* disable colour fill   */
    REG32(LCD + 0xA04) = 0;
    REG32(LCD + 0x240) = 0x45;                   /* backlight levels      */
    REG32(LCD + 0xA40) = 0x45;
    REG32(LCD + 0x244) = 0x1023E;
    REG32(LCD + 0xA44) = 0x1023E;

    static const u32 top[] = { 0x1C2, 0xD1, 0x1C1, 0x1C1, 0, 0xCF, 0xD1, 0x01C501C1, 0x10000, 0x19D, 2, 0x192,
                               0x192, 0x192, 1, 2, 0x01960192, 0, 0 };
    static const u32 bot[] = { 0x1C2, 0xD1, 0x1C1, 0x1C1, 0xCD, 0xCF, 0xD1, 0x01C501C1, 0x10000, 0x19D, 0x52, 0x192,
                               0x192, 0x4F, 0x50, 0x52, 0x01980194, 0, 0x11 };
    for (int i = 0; i < 19; i++) { REG32(PDC0 + i * 4) = top[i]; REG32(PDC1 + i * 4) = bot[i]; }
    REG32(PDC0 + 0x5C) = 0x00F00190;  REG32(PDC1 + 0x5C) = 0x00F00140;   /* 240x400 / 240x320 */
    REG32(PDC0 + 0x60) = 0x01C100D1;  REG32(PDC1 + 0x60) = 0x01C100D1;
    REG32(PDC0 + 0x64) = 0x01920002;  REG32(PDC1 + 0x64) = 0x01920052;
    REG32(PDC0 + 0x68) = fb_top[0];   REG32(PDC0 + 0x6C) = fb_top[1];    /* left eye A/B  */
    REG32(PDC0 + 0x94) = fb_right[0]; REG32(PDC0 + 0x98) = fb_right[1];  /* right eye A/B */
    REG32(PDC1 + 0x68) = fb_bot[0];   REG32(PDC1 + 0x6C) = fb_bot[1];
    REG32(PDC1 + 0x94) = fb_bot[0];   REG32(PDC1 + 0x98) = fb_bot[1];
    REG32(PDC0 + 0x70) = 0x80341;     REG32(PDC1 + 0x70) = 0x80301;      /* RGB8 */
    REG32(PDC0 + 0x74) = 0x10501;     REG32(PDC1 + 0x74) = 0x10501;
    REG32(PDC0 + 0x78) = 0;           REG32(PDC1 + 0x78) = 0;            /* show A */
    REG32(PDC0 + 0x90) = 240 * 3;     REG32(PDC1 + 0x90) = 240 * 3;      /* stride */
    REG32(PDC0 + 0x9C) = 0;           REG32(PDC1 + 0x9C) = 0;
    for (u32 i = 0; i < 256; i++) { REG32(PDC0 + 0x84) = 0x10101 * i; REG32(PDC1 + 0x84) = 0x10101 * i; }

    /* clear both framebuffer pairs */
    for (u32 *p = (u32 *)0x18300000; p < (u32 *)(0x18400000 + TOP_SZ + BOT_SZ); p++) *p = 0;
    for (u32 *p = (u32 *)fb_right[0]; p < (u32 *)(fb_right[1] + TOP_SZ); p++) *p = 0;
    mcu_write(0x22, 0x2A);                       /* LCD power + both backlights on */
    delay(100000);
}

/* the backlights: the same level registers the start-up sets to 0x45 (Normal) */
static int bright_level = 2;
void plat_brightness(int level) {
    static const u8 lv[5] = { 0x16, 0x2A, 0x45, 0x68, 0x90 };
    if (level < 0) level = 0; if (level > 4) level = 4;
    REG32(LCD + 0x240) = lv[level]; REG32(LCD + 0xA40) = lv[level]; bright_level = level;
}
/* ---------------- exceptions: the blue error screen ---------------- */
#include "../common/bsod.h"
extern volatile u32 plat_heartbeat;
u8 exc_stack[16 * 1024] __attribute__((aligned(8)));
__asm__(".global exc_stack_top\n.set exc_stack_top, exc_stack + 16384");
extern const u32 vec_table[], vec_table_end[];
static u32 vec_page[1024] __attribute__((aligned(4096)));          /* mapped at address 0, read-only */
static u32 l2_low[256] __attribute__((aligned(1024)));             /* the first megabyte, in 4 KB pages */
void crash_entry(int code, u32 *frame, u32 spsr, u32 *spl) {
    CrashRegs r;
    for (int i = 0; i < 13; i++) r.r[i] = frame[i];
    r.pc = frame[13]; r.sp = spl[0]; r.lr = spl[1]; r.cpsr = spsr; r.far = r.fsr = 0;
    if (code == BSOD_DABT) __asm__ volatile("mrc p15, 0, %0, c6, c0, 0\n mrc p15, 0, %1, c5, c0, 0" : "=r"(r.far), "=r"(r.fsr));
    if (code == BSOD_PABT) __asm__ volatile("mrc p15, 0, %0, c6, c0, 2\n mrc p15, 0, %1, c5, c0, 1" : "=r"(r.far), "=r"(r.fsr));
    char d[120] = "";
    if (code == BSOD_DABT) {
        char t[12]; u32 a = r.far; int k; for (k = 7; k >= 0; k--) { int x = a & 15; t[k] = (char)(x < 10 ? '0' + x : 'A' + x - 10); a >>= 4; } t[8] = 0;
        cat_(d, (r.fsr & (1 << 11)) ? "The program tried to write to address " : "The program tried to read address ");
        cat_(d, t); cat_(d, r.far < 0x1000 ? " (an empty pointer)." : ", where it may not.");
    }
    bsod_show(code, d, &r);
}
int plat_crash_wait(int can_continue, int can_wait) {
    while (plat_buttons() & (BTN_A | BTN_B | BTN_START)) {}         /* let go first */
    u32 t0 = plat_ms(); int on = 1;
    for (;;) {
        u32 b = plat_buttons();
        if (b & BTN_START) return 0;
        if ((b & BTN_A) && can_continue) return 1;
        if ((b & BTN_B) && can_wait) { while (plat_buttons() & BTN_B) {} return 2; }
        if (plat_ms() - t0 > 500) {                                  /* a blinking cursor */
            t0 = plat_ms(); on = !on;
            gfx_fill(bsod_cur_x, bsod_cur_y, 6, 9, on ? RGB(255, 255, 255) : RGB(0, 0, 170)); plat_present();
        }
    }
}
/* The bottom of the 48 KB system stack (just above the program in AXI WRAM): a pattern that
 * should never change. If it does, the stack overflowed: a memory overload. */
#define STACK_GUARD ((volatile u32 *)(0x1FFF8000 - 48 * 1024))
static void guard_set(void) { for (int i = 0; i < 64; i++) STACK_GUARD[i] = 0x5AFE57AC; }
static void guard_check(void) {
    for (int i = 0; i < 64; i++) if (STACK_GUARD[i] != 0x5AFE57AC) {
        guard_set();
        halcyon_fatal(BSOD_STACK, "The system stack (48 KB) overflowed: a program went too deep. Memory near the top of the stack may be damaged.");
    }
}

/* ---------------- MMU: flat map, caches on ---------------- */
static void mmu_init(void) {
    u32 fcram_end = (REG16(SOCINFO) & 2) ? 0x30000000 : 0x28000000;   /* New 3DS: 256 MB; Old 3DS: 128 MB */
    for (u32 i = 0; i < 4096; i++) {
        u32 base = i << 20, d = base | 0xC02;                     /* strongly ordered, RW */
        if (base >= 0x20000000 && base < fcram_end) d = base | 0x1C0E;   /* FCRAM: normal WB   */
        else if (base >= fcram_end && base < 0x30000000) d = 0;          /* no memory there (Old 3DS): a fault, not a silent miss */
        else if (base == 0x1FF00000) d = base | 0x1C0E;                  /* AXI WRAM: normal WB*/
        else if (base >= 0x18000000 && base < 0x18600000) d = base | 0x1C02; /* VRAM: uncached normal */
        l1_table[i] = d;
    }
    /* the first megabyte: page 0 holds Halcyon's exception vectors (read-only, so writing through
     * an empty pointer stops on the blue screen); the rest stays as it was (the boot ROM) */
    for (u32 i = 0; i < (u32)(vec_table_end - vec_table); i++) vec_page[i] = vec_table[i];
    l2_low[0] = (u32)vec_page | (1 << 9) | (1 << 4) | (1 << 6) | 0xC | 2;      /* APX+AP=01: read-only; normal WB */
    for (u32 i = 1; i < 256; i++) l2_low[i] = (i << 12) | (1 << 4) | 2;        /* strongly ordered, RW */
    l1_table[0] = (u32)l2_low | (1 << 5) | 1;                                   /* domain 1: permissions checked */
    u32 z = 0;
    __asm__ volatile(
        "mcr p15, 0, %0, c7, c7, 0\n"     /* invalidate both caches */
        "mcr p15, 0, %0, c8, c7, 0\n"     /* invalidate TLB         */
        "mcr p15, 0, %0, c7, c10, 4\n"    /* DSB                    */
        "mcr p15, 0, %0, c2, c0, 2\n"     /* TTBCR = 0              */
        "mcr p15, 0, %1, c2, c0, 0\n"     /* TTBR0                  */
        "mcr p15, 0, %2, c3, c0, 0\n"     /* DACR: manager; domain 1 client */
        :: "r"(z), "r"((u32)l1_table), "r"(0xFFFFFFF7) : "memory");
    u32 sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr |= (1 << 0) | (1 << 2) | (1 << 11) | (1 << 12) | (1 << 23);   /* M C Z I XP */
    sctlr &= ~(1u << 13);                                               /* V = 0: vectors at address 0 */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0\n" "mcr p15, 0, %1, c7, c5, 4\n" :: "r"(sctlr), "r"(z) : "memory");
}

/* ---------------- New 3DS: the second-level cache (2 MB, an ARM L2C-310) ----------------
 * It sits between the processor and FCRAM. The sound hardware reads FCRAM by itself, so what it reads must not wait in
 * there (plat_sound_flush writes it back): only the program parts (0x210.....), plat_heap and the scripts' memory use this cache; everything else (Halcyon's own variables with
 * the sound buffers, recordings, sounds, work buffers) is cached by the processor alone, as before. The controller keeps the
 * (slowest) timing it starts with. It is only used at 804 MHz, after a test; hold L while starting to go without. */
#define L2C 0x17E10000
static int l2_on;
static void l2_sync(void) { REG32(L2C + 0x730) = 0; for (u32 g = 0; g < 1000000 && (REG32(L2C + 0x730) & 1); g++) {} }
static int l2_ways(u32 op) {                      /* the whole cache: 0x77C empty it, 0x7BC write it back, 0x7FC both */
    u32 all = REG32(L2C + 0x104) & (1u << 16) ? 0xFFFF : 0xFF, g = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    REG32(L2C + op) = all; while ((REG32(L2C + op) & all) && ++g < 20000000) {}
    l2_sync(); return g < 20000000;
}
static void l1_flush(void) { __asm__ volatile("mcr p15, 0, %0, c7, c14, 0\n mcr p15, 0, %0, c7, c10, 4\n mcr p15, 0, %0, c8, c7, 0\n mcr p15, 0, %0, c7, c5, 0\n mcr p15, 0, %0, c7, c5, 4\n mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory"); }
static void l2_stop(void) {                       /* everything to memory, then off (before a restart) */
    if (!l2_on) return;
    l1_flush(); l2_ways(0x7FC); REG32(L2C + 0x100) = 0; __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory"); l2_on = 0;
}
static int l2_test(void) {                        /* 5 MB through it: more than it holds, so it has to write back and read again */
    volatile u32 *a = (volatile u32 *)0x21200000; u32 n = (5u << 20) / 4;
    for (u32 round = 0; round < 2; round++) {
        u32 k = round ? 0xFFFFFFFFu : 0;
        for (u32 i = 0; i < n; i++) a[i] = (i * 0x9E3779B1u) ^ k;
        for (u32 i = 0; i < n; i++) if (a[i] != ((i * 0x9E3779B1u) ^ k)) return 0;
    }
    return 1;
}
static void l2_start(int fast) {
    if (!fast || !(REG16(SOCINFO) & 4) || !(REG16(0x10141304) & 1) || !(REG16(0x10141304) & (1u << 8))) return;
    u32 id = REG32(L2C); if (id >> 24 != 0x41 || (id >> 6 & 15) != 3 || (REG32(L2C + 0x100) & 1)) return;        /* an ARM L2C-310, and off */
    l1_flush();
    for (u32 i = 0x1FF; i < 0x300; i++) if (i != 0x210 && i != 0x211 && !(i >= 0x212 && i < 0x270) && !(i >= 0x280) && l1_table[i])
        l1_table[i] = (i << 20) | 0x4C06;         /* normal, write-back in the processor's cache, not in this one */
    l1_flush();
    if (!l2_ways(0x77C)) return;
    REG32(L2C + 0x214) = 0; REG32(L2C + 0x220) = 0x1FF; REG32(L2C + 0x100) = 1; l2_on = 1;                        /* no interrupts from it; on */
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    int ok = l2_test(); if (!ok) l2_stop();
}

/* used by the restart code before their own parts of this file */
#define GICC 0x17E00100
#define GICD 0x17E01000
#define WDT  0x17E00620
static void stereo(int on);

/* ---------------- timer ---------------- */
static u32 TICKS_PER_MS = 134056u; /* private timer runs at CPU/2: 134 MHz, or 402 MHz at 804 MHz */
static u32 t_last, t_acc, t_ms;
static void timer_init(void) {
    REG32(PTIMER + 0x08) = 0;
    REG32(PTIMER + 0x00) = 0xFFFFFFFF;
    REG32(PTIMER + 0x08) = 0x3;             /* enable, auto-reload, prescaler 0 */
    t_last = REG32(PTIMER + 0x04);
}
u32 plat_ms(void) {
    u32 c = REG32(PTIMER + 0x04);
    t_acc += t_last - c; t_last = c;
    while (t_acc >= TICKS_PER_MS) { t_acc -= TICKS_PER_MS; t_ms++; }
    return t_ms;
}

/* ---------------- platform API ---------------- */
u32 plat_buttons(void) { return ~REG16(HID_PAD) & 0xFFF; }
void plat_sleep_ms(u32 ms) { u32 t = plat_ms(); while (plat_ms() - t < ms) {} }
/* Random bytes: the CPU timer's low bits jitter with bus and I2C/SDIO timing;
 * each block hashes the pool, several timer reads and a counter with SHA-256. */
#include "../common/crypto.h"
void plat_random(u8 *out, u32 n) {
    static u8 pool[32]; static u32 ctr;
    while (n) {
        u8 buf[32 + 40]; memcpy(buf, pool, 32);
        for (int i = 0; i < 8; i++) {
            u32 t = REG32(PTIMER + 0x04);
            for (volatile u32 j = 0; j < ((t ^ (t >> 7)) & 31) + 3; j++) {}
            memcpy(buf + 32 + 4 * i, &t, 4);
        }
        u32 m = plat_ms() ^ ((u32)REG16(HID_PAD) << 16); ctr++;
        memcpy(buf + 64, &m, 4); memcpy(buf + 68, &ctr, 4);
        sha256(buf, sizeof buf, pool);
        u32 k = n < 16 ? n : 16;
        memcpy(out, pool + 16, k); out += k; n -= k;
    }
}

/* Touch calibration (raw 12-bit ADC -> pixels) and Circle Pad tuning come
 * from HALCYON.INI so they can be adjusted per console without new code. */
static int tc_x0 = 0, tc_x1 = 4095, tc_y0 = 0, tc_y1 = 4095, cp_dead = 300, cp_fx = 1, cp_fy = 1;
static void input_config(void) {
    tc_x0 = ini_int("touch_x_min", 0);  tc_x1 = ini_int("touch_x_max", 4095);
    tc_y0 = ini_int("touch_y_min", 0);  tc_y1 = ini_int("touch_y_max", 4095);
    if (tc_x1 <= tc_x0) tc_x1 = tc_x0 + 1; if (tc_y1 <= tc_y0) tc_y1 = tc_y0 + 1;
    cp_dead = ini_int("cpad_deadzone", 300);
    cp_fx = ini_int("cpad_invert_x", 0) ? -1 : 1; cp_fy = ini_int("cpad_invert_y", 0) ? -1 : 1;
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int deadzone(int v) {
    int a = v < 0 ? -v : v; if (a <= cp_dead) return 0;
    int r = (a - cp_dead) * 1024 / (1500 - cp_dead > 1 ? 1500 - cp_dead : 1); if (r > 1024) r = 1024;
    return v < 0 ? -r : r;
}
/* New 3DS C-stick / ZL / ZR chip (I2C bus 3, 0x54): its raw bytes, and the 3D slider (MCU 0x08) */
static PlatExtra ex;
static int cs_n; static u8 cs_x, cs_y;
void plat_cstick_center(void) { cs_n = 4; }       /* the next reading becomes the centre */
void plat_extra(PlatExtra *e) {
    static u32 ms_c, ms_s; static int woke;
    u32 now = plat_ms();
    if ((REG16(SOCINFO) & 4) && now - ms_c >= 33) {
        ms_c = now;
        if (!woke) { woke = 1; REG16(0x10147022) |= 1u << 3; REG16(0x10147020) |= 1u << 3; }   /* GPIO 3.3: wake the chip */
        ex.ok = i2c_read_regs(0x10148000, 0x54, 0x00, ex.raw, 16);
        /* the stick (raw[8], raw[9]) doesn't rest at 0: its centre is taken from the readings
         * just after start-up (the 5th one, once the chip has settled), or when recentred */
        if (ex.ok) {
            if (cs_n < 5) { cs_n++; cs_x = ex.raw[8]; cs_y = ex.raw[9]; }
            /* the chip counts the other way round: right and up are negative, so flip both */
            ex.cx = cs_n < 5 ? 0 : -(int)(s8)(u8)(ex.raw[8] - cs_x);
            ex.cy = cs_n < 5 ? 0 : -(int)(s8)(u8)(ex.raw[9] - cs_y);
        }
    }
    if (now - ms_s >= 100) { ms_s = now; u8 v; if (mcu_read(0x08, &v)) ex.slider3d = v; }
    *e = ex;
}
void plat_input(Input *in) {
    static CodecInput last; static u32 last_ms;
    in->held = plat_buttons();
    u32 now = plat_ms();
    if (now != last_ms) { CodecInput c; if (codec_read(&c)) last = c; last_ms = now; }   /* ADC updates ~1 kHz */
    in->touch = last.touch;
    in->tx = clampi((last.tx - tc_x0) * 320 / (tc_x1 - tc_x0), 0, 319);
    in->ty = clampi((last.ty - tc_y0) * 240 / (tc_y1 - tc_y0), 0, 239);
    in->cx = deadzone(last.cx) * cp_fx; in->cy = deadzone(last.cy) * cp_fy;
}

/* Sound data is copied into FCRAM (DMA-visible), then the D-cache is
 * cleaned so the CSND unit sees it. */
static u8 snd_pool[640 * 1024] __attribute__((aligned(32)));
static u32 snd_used;
const void *plat_sound_prepare(const void *pcm, u32 bytes) {
    if (snd_used + bytes > sizeof snd_pool) return 0;
    u8 *d = snd_pool + snd_used; memcpy(d, pcm, bytes); snd_used += (bytes + 31) & ~31u;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n" "mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    return d;
}
static u8 snd_scratch[256 * 1024] __attribute__((aligned(32)));
const void *plat_sound_slot(int slot, const void *pcm, u32 bytes) {
    if (bytes > 65536) bytes = 65536; memcpy(snd_scratch + slot * 65536, pcm, bytes);
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n" "mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory"); return snd_scratch + slot * 65536;
}
const void *plat_sound_scratch(const void *pcm, u32 bytes) {
    if (bytes > sizeof snd_scratch) bytes = sizeof snd_scratch;
    memcpy(snd_scratch, pcm, bytes);
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n" "mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    return snd_scratch;
}
void plat_sound_play(const void *pcm, u32 bytes, u32 rate, int volume) {
    static int ch;
    csnd_play(ch, pcm, bytes, rate, (u32)volume * 0x8000 / 100);
    ch = (ch + 1) & 3;                     /* four PCM voices, round robin */
}
/* Streaming sound: CSND channels 6 (left) and 7 (right) loop over a ring in FCRAM. The
 * channel's address register reads back the playback position; if it doesn't move, the
 * position is worked out from the time instead. */
#define STREAM_MAX (64 * 1024)
static s16 stream_ring[2 * STREAM_MAX] __attribute__((aligned(32)));
static struct { int on, stereo, by_time; u32 frames, rate, t0, last, laps, moved; } st;
/* ---- the engine for modern pages' scripts: a New 3DS has 128 MB that nothing else here uses (0x28000000 on). The program part
 * (link.ld, .jcode) was loaded into plat_heap; it is moved there before anything uses the heap. ---- */
extern u8 __jcode[], __jcode_end[], __jcode_from[], __jbss[], __jbss_end[];
int mem_probe(u32 at); void js_on_stack(void (*f)(void *), void *arg, u32 top);
#define JS_AREA 0x28000000u
#define JS_STACK 0x2F000000u                      /* down from here: 1 MB */
static int js_mem;
static void js_mem_init(void) {
    if (!(REG16(SOCINFO) & 2)) return;
    static const u32 at[] = { 0x28000000, 0x2BFFFFE0, 0x2C000000, 0x2EFFFFE0, 0x2F000000, 0x2FFFFFE0 };
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++) if (!mem_probe(at[i])) return;
    volatile u32 *a = (volatile u32 *)0x2F000000, *b = (volatile u32 *)0x27000000;   /* not the lower half seen again? */
    *b = 0x11111111; *a = 0x22222222; __asm__ volatile("mcr p15, 0, %0, c7, c14, 0\n mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    if (*b != 0x11111111 || *a != 0x22222222) return;
    memcpy(__jcode, __jcode_from, (u32)(__jcode_end - __jcode)); memset(__jbss, 0, (u32)(__jbss_end - __jbss));
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n mcr p15, 0, %0, c7, c10, 4\n mcr p15, 0, %0, c7, c5, 0\n mcr p15, 0, %0, c7, c5, 4" :: "r"(0) : "memory");
    js_mem = 1;
}
u8 *plat_js_area(u32 *size) { *size = js_mem ? JS_STACK - (1u << 20) - JS_AREA : 0; return js_mem ? (u8 *)JS_AREA : 0; }
void plat_js_call(void (*f)(void *), void *arg) { js_on_stack(f, arg, JS_STACK); }
static void dcache_clean(void) { __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n" "mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory"); }
s16 *plat_stream_start(u32 rate, int stereo, u32 frames, int volume) {
    plat_stream_stop();
    if (frames > STREAM_MAX) frames = STREAM_MAX;
    if (rate < 4000) rate = 4000;
    st.frames = frames; st.rate = rate; st.stereo = stereo; st.laps = 0; st.last = 0; st.moved = 0; st.by_time = 0;
    memset(stream_ring, 0, sizeof stream_ring); dcache_clean();
    u32 v = (u32)volume * 0x8000 / 100;
    if (stereo) { csnd_loop(6, stream_ring, frames * 2, rate, v, 0); csnd_loop(7, stream_ring + frames, frames * 2, rate, 0, v); }
    else csnd_loop(6, stream_ring, frames * 2, rate, v, v);
    csnd_start(6); if (stereo) csnd_start(7);
    st.t0 = plat_ms(); st.on = 1;
    return stream_ring;
}
u32 plat_stream_pos(void) {
    if (!st.on) return 0;
    u32 now = plat_ms();
    if (!st.by_time) {
        u32 a = csnd_pos(6), base = (u32)stream_ring;
        if (a >= base && a < base + st.frames * 2) {
            u32 p = (a - base) / 2;
            if (p != st.last) st.moved = 1;
            if (p < st.last) st.laps++;
            st.last = p;
            if (st.moved || now - st.t0 < 300) return st.laps * st.frames + p;
        }
        st.by_time = 1;                                 /* no usable position: go by the clock */
    }
    /* the hardware's actual rate: 67027964 / round(67027964 / rate) */
    u32 div = 67027964u / st.rate;
    unsigned long long n = (unsigned long long)(now - st.t0) * 67027964u / div / 1000u;
    return (u32)n;
}
void plat_stream_commit(void) { dcache_clean(); }
void plat_stream_volume(int volume) {
    if (!st.on) return;
    u32 v = (u32)volume * 0x8000 / 100;
    if (st.stereo) { csnd_volume(6, v, 0); csnd_volume(7, 0, v); } else csnd_volume(6, v, v);
}
void plat_stream_stop(void) { if (st.on) { csnd_stop(6); csnd_stop(7); st.on = 0; } }
static int is_new(void) { return (REG16(SOCINFO) & 2) != 0; }

const char *plat_model(void) { return is_new() ? "New Nintendo 3DS family" : "Nintendo 3DS family"; }
const char *plat_cpu(void) { return !is_new() ? "ARM11 MPCore x2 268 MHz" : cpu_mhz == 804 ? l2_on ? "ARM11 MPCore x4 804 MHz + L2" : "ARM11 MPCore x4 804 MHz" : "ARM11 MPCore x4 268 MHz"; }
int plat_ram_mb(void) { return is_new() ? 256 : 128; }
int plat_audio_out(int mode) { return codec_audio_out(mode); }
/* ---- the microphone: its FIFO holds 2 ms, so while recording the watchdog timer interrupts
 * every millisecond and the interrupt empties it into the recording area (7 MB above the heap) ---- */
#define MIC_CNT  0x10162000
#define MIC_DATA 0x10162004
#define REC_AREA ((s16 *)0x27000000)
#define REC_MAX  ((0x27700000 - 0x27000000) / 2)
static u32 mic_sa[2], mic_sd[2], mic_cnt2; static s16 mic_last[2]; static s16 mic_lo2[2], mic_hi2[2]; static u32 mic_bits_or, mic_bits_and;
static volatile u32 mic_n, mic_skip; static volatile int mic_on, mic_peak; static volatile u32 mic_words, mic_bad, mic_overruns; static volatile s16 mic_lo, mic_hi; static u16 mic_cnt_seen;
static void watch_period(u32 ms);
static u32 fast_users;                       /* the microphone (bit 0) and the camera (bit 1) need the 1 ms interrupt */
void plat_irq_fast(int who, int on) { if (on) fast_users |= 1u << who; else fast_users &= ~(1u << who); watch_period(fast_users ? 1 : 250); }
void cam_drain(void);
static void mic_drain(void) {
    for (int k = 0; k < 32 && !(REG16(MIC_CNT) & 0x100); k++) {        /* not empty */
        u32 w = REG32(MIC_DATA); mic_words++;
        if (w == 0 || w == 0xFFFFFFFF) mic_bad++;
        s16 a = (s16)w, b = (s16)(w >> 16);
        if (a < mic_lo) mic_lo = a; if (a > mic_hi) mic_hi = a;
        {   /* each half of the word on its own: its range, how loud, how much it jumps sample to sample */
            s16 v[2] = { a, b };
            for (int q = 0; q < 2; q++) { int x = v[q], d = x - mic_last[q]; mic_sa[q] += (u32)(x < 0 ? -x : x) >> 4; mic_sd[q] += (u32)(d < 0 ? -d : d) >> 4; mic_last[q] = v[q];
                if (v[q] < mic_lo2[q]) mic_lo2[q] = v[q]; if (v[q] > mic_hi2[q]) mic_hi2[q] = v[q]; }
            mic_cnt2++; mic_bits_or |= w; mic_bits_and &= w;
        }
        int pa = a < 0 ? -a : a, pb = b < 0 ? -b : b; if (pa > mic_peak) mic_peak = pa; if (pb > mic_peak) mic_peak = pb;
        if (mic_skip) { mic_skip--; continue; }                         /* the microphone powering up: a thump */
        if (mic_n + 2 <= REC_MAX) { REC_AREA[mic_n] = a; REC_AREA[mic_n + 1] = b; mic_n += 2; }
    }
    mic_cnt_seen = REG16(MIC_CNT);
    if (REG16(MIC_CNT) & 0x800) {                                        /* overrun: start the FIFO again */
        mic_overruns++;
        REG16(MIC_CNT) = 0; REG16(MIC_CNT) = 0x1000; REG16(MIC_CNT) = 0x8000 | (3 << 2) | 2;
    }
}
int plat_mic_start(void) {
    codec_mic_on();
    mic_sa[0] = mic_sa[1] = mic_sd[0] = mic_sd[1] = 0; mic_cnt2 = 0; mic_lo2[0] = mic_lo2[1] = 32767; mic_hi2[0] = mic_hi2[1] = -32768; mic_bits_or = 0; mic_bits_and = 0xFFFFFFFF;
    mic_n = 0; mic_peak = 0; mic_words = 0; mic_bad = 0; mic_overruns = 0; mic_lo = 32767; mic_hi = -32768; mic_cnt_seen = 0;
    REG16(MIC_CNT) = 0; REG16(MIC_CNT) = 0x1000;                         /* clear the FIFO */
    REG16(MIC_CNT) = 0x8000 | (3 << 2) | 2;                              /* on; the second I2S line (47.6 kHz) / 4; two samples a word */
    mic_skip = 11901 * 3 / 10 / 2; mic_on = 1; plat_irq_fast(0, 1);
    return 11901;
}
u32 plat_mic_stop(void) {
    mic_on = 0; plat_irq_fast(0, 0);
    REG16(MIC_CNT) = 0; codec_mic_off();
    return mic_n;
}
const s16 *plat_mic_data(u32 *n, int *peak) { *n = mic_n; *peak = mic_peak; mic_peak = 0; return REC_AREA; }
int plat_mic_silent(void) { return mic_words > 200 && mic_bad * 10 > mic_words * 9; }   /* nothing but 0000 / FFFF: no sound reaches it */
u32 plat_rec_max(void) { return REC_MAX; }
/* "words 123 zero/FFFF 120 range -3..2 cnt 8106 over 0 tsc 80 00 0B 37 80" */
static void hx(char *o, u32 v, int d) { char t[9]; for (int i = d - 1; i >= 0; i--) { t[i] = "0123456789ABCDEF"[v & 15]; v >>= 4; } t[d] = 0; cat_(o, t); }
void plat_mic_diag(char *o) {
    char t[12]; o[0] = 0; u8 r[5]; codec_mic_regs(r);
    cat_(o, "words "); itoa_((int)mic_words, t); cat_(o, t); cat_(o, " 0/FFFF "); itoa_((int)mic_bad, t); cat_(o, t);
    cat_(o, " range "); itoa_(mic_words ? mic_lo : 0, t); cat_(o, t); cat_(o, ".."); itoa_(mic_words ? mic_hi : 0, t); cat_(o, t);
    cat_(o, " cnt "); hx(o, mic_cnt_seen ? mic_cnt_seen : REG16(MIC_CNT), 4); cat_(o, " ov "); itoa_((int)mic_overruns, t); cat_(o, t);
    cat_(o, " i2s "); hx(o, REG32(0x10145000), 8);
    cat_(o, " tsc"); for (int i = 0; i < 5; i++) { cat_(o, " "); hx(o, r[i], 2); }
    /* per half: A (low 16 bits) and B (high 16 bits): range, average size, average jump; and which bits ever change */
    for (int q = 0; q < 2; q++) {
        cat_(o, q ? " | B " : " | A "); itoa_(mic_cnt2 ? mic_lo2[q] : 0, t); cat_(o, t); cat_(o, ".."); itoa_(mic_cnt2 ? mic_hi2[q] : 0, t); cat_(o, t);
        cat_(o, " avg "); itoa_(mic_cnt2 ? (int)(mic_sa[q] / mic_cnt2 * 16) : 0, t); cat_(o, t);
        cat_(o, " jump "); itoa_(mic_cnt2 ? (int)(mic_sd[q] / mic_cnt2 * 16) : 0, t); cat_(o, t);
    }
    cat_(o, " bits "); hx(o, mic_bits_or ^ mic_bits_and, 8);
}
int plat_headphones_in(void) { return codec_headphones_in(); }
/* FCRAM above the system volume (0x21000000) and the code in FCRAM (0x21100000): 0x21200000-0x27700000,
 * ~101 MB on every model; then 8 MB for sounds from the SD card (0x27700000-0x27F00000) */
void *plat_heap(u32 *size) { *size = 0x27000000 - 0x21200000; return (void *)0x21200000; }   /* then 7 MB for recordings */
void *plat_sound_area(u32 *size) { *size = 0x27B00000 - 0x27700000; return (void *)0x27700000; }   /* 4 MB: sounds from the card */
void *plat_big_area(u32 *size) { *size = 0x27F00000 - 0x27B00000; return (void *)0x27B00000; }     /* 4 MB: Files' and Wi-Fi's buffers */
void plat_sound_flush(void) {                     /* the sound hardware can read it all (Recorder plays from plat_heap) */
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n" "mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    if (l2_on) l2_ways(0x7BC);                    /* written back, and kept */
}

static int bcd(u8 v) { return (v >> 4) * 10 + (v & 15); }
void plat_rtc(RtcTime *t) {
    static u32 cache_ms = 0xFFFFFFFF; static RtcTime c;
    u32 now = plat_ms();
    if (cache_ms != 0xFFFFFFFF && now - cache_ms < 500) { *t = c; return; }
    u8 r[7]; int ok = 1;
    for (int again = 0; again < 2; again++) {     /* the seconds went back to 0 while reading: the rest may be old or new, so read again */
        for (int i = 0; i < 7 && ok; i++) ok = mcu_read(0x30 + i, &r[i]);
        u8 s = 0; if (!ok || !mcu_read(0x30, &s) || bcd(s) >= bcd(r[0])) break;
    }
    c.ok = ok;
    if (ok) { c.sec = bcd(r[0]); c.min = bcd(r[1]); c.hour = bcd(r[2]); c.day = bcd(r[4]); c.month = bcd(r[5]); c.year = 2000 + bcd(r[6]); }
    cache_ms = now; *t = c;
}
int plat_battery(void) {
    static u32 cache_ms = 0xFFFFFFFF; static int pct = -1;
    u32 now = plat_ms();
    if (cache_ms == 0xFFFFFFFF || now - cache_ms > 5000) {
        u8 v; pct = mcu_read(0x0B, &v) ? (v > 100 ? 100 : v) : -1; cache_ms = now;
    }
    return pct;
}
int plat_wifi_probe(WifiInfo *info, void (*log)(int, const char *)) { return wifi_probe(info, log); }
void plat_wifi_off(void) { wifi_off(); }
int plat_wifi_connected(void) { return wifi_is_connected(); }
int plat_wifi_ready(void) { return wifi_is_ready(); }
int wifi_fast_allowed(void) { return ini_int("wifi_fast", 1); }
void plat_net_mac(u8 m[6]) { wifi_mac(m); }
int plat_net_send(const u8 d[6], u16 t, const u8 *p, u16 n) { return wifi_net_send(d, t, p, n); }
int plat_net_recv(u8 s[6], u16 *t, u8 *b, u16 m, u16 *n, u32 to) { return wifi_net_recv(s, t, b, m, n, to); }
int plat_wifi_connect(WifiNet *n, const char *p, void (*log)(int, const char *)) { return wifi_connect(n, p, log); }
void wifi_pmk(u8 out[32]);
void plat_wifi_key(u8 out[32]) { wifi_pmk(out); }
int wifi_scan_quick(WifiNet *out, int max, void (*log)(int, const char *));
int plat_wifi_scan_quick(WifiNet *out, int max, void (*log)(int, const char *)) { return wifi_scan_quick(out, max, log); }
int plat_wifi_scan(WifiNet *out, int max, void (*log)(int, const char *)) { return wifi_scan(out, max, log); }
int plat_wifi_upload(const void *fw, void (*log)(int, const char *)) { return wifi_fw_upload((const WifiFw *)fw, log); }

#define MCU_IRQ       0x10    /* interrupt status, clear on read */
#define MCU_IRQ_MASK  0x18    /* 0 = enabled */
#define MCU_SYS_PWR   0x20
#define MCU_LCD_PWR   0x22
#define MCU_PWR_LED   0x29

static void events_init(void) {
    u8 junk;
    mcu_write(MCU_IRQ_MASK, (u8)~(EVT_POWER_PRESS | EVT_POWER_HELD | EVT_HOME | EVT_LID_CLOSE | EVT_LID_OPEN));
    mcu_read(MCU_IRQ, &junk);                     /* discard anything pending from before boot */
}
u32 plat_events(void) {
    static u32 last_poll;
    u32 now = plat_ms();
    if (now - last_poll < 50) return 0;           /* the I2C bus is slow: poll at 20 Hz */
    last_poll = now;
    u8 v = 0;
    if (!mcu_read(MCU_IRQ, &v)) return 0;
    return v & (EVT_POWER_PRESS | EVT_POWER_HELD | EVT_HOME | EVT_LID_CLOSE | EVT_LID_OPEN);
}

/* Sleep: LCDs and backlights off, power LED breathing, then poll the power
 * controller until the lid opens or POWER is pressed. (The ARM11 keeps
 * polling rather than halting, so battery life is better than awake but
 * not as good as the stock system's sleep.) */
#include "../common/net.h"
void plat_sleep(void) {
    for (int c = 0; c < 32; c++) REG16(0x10103400 + c * 0x20) = 0;   /* silence CSND */
    /* Wi-Fi stays on while asleep (unless wifi_in_sleep=0): the network is still answered -
     * ARP, pings and the router's key renewals - so the connection is there on waking. */
    int keep = ini_int("wifi_in_sleep", 1) && wifi_is_connected() && net_cfg.up;
    if (!keep) wifi_off();
    mcu_write(MCU_LCD_PWR, 1 << 0);               /* both LCDs + backlights off */
    mcu_write(MCU_PWR_LED, 2);                    /* breathing LED */
    u8 junk; mcu_read(MCU_IRQ, &junk);
    for (;;) {
        plat_heartbeat++;                         /* asleep, not stuck: the freeze watch keeps quiet */
        if (keep && wifi_is_connected()) net_poll(100); else plat_sleep_ms(100);
        u8 v = 0;
        if (!mcu_read(MCU_IRQ, &v)) continue;
        if (v & (EVT_LID_OPEN | EVT_POWER_PRESS)) break;
        if (v & EVT_POWER_HELD) plat_power(0);
    }
    mcu_write(MCU_PWR_LED, 1);                    /* LED back to blue */
    screens_init();                               /* re-init the display pipeline, LCDs on */
    plat_brightness(bright_level);                /* (that set it to Normal) */
    plat_present(); plat_present();               /* refill both framebuffers */
}

/* ---- restart straight into Halcyon ----
 * A restart by the power controller goes through the console's normal start-up. So Halcyon starts
 * halcyon.firm from the SD card itself, as a bootloader would: read it, check it, put its parts
 * in place and jump. The ARM9 stays as it is, so its part has to be the same. Returns if it can't. */
u32 update_load_firm(u8 *b, u32 max);
extern const u8 soft_go[], soft_go_end[], arm9_img[], arm9_img_end[];
#define SOFT_BUF 0x26000000u                      /* the file: above everything a FIRM is loaded to */
#define SOFT_RUN 0x26F00000u                      /* the list of parts, then the code that copies them */
static u32 soft_plan(const u8 *f, u32 *t) {       /* the parts to copy -> t; the entry point, or 0 */
    const u32 *h = (const u32 *)f; u32 entry = h[2], nine = 0, in_ = 0;
    for (int i = 0; i < 4; i++) {
        const u32 *s = h + 16 + 12 * i; u32 off = s[0], to = s[1], n = s[2], an = (u32)(arm9_img_end - arm9_img);
        if (!n) continue;
        if ((off | to | n) & 31) return 0;
        if (to >= 0x1FF80000 && n <= 0x1FFF8000 - 0x1FF80000 && to + n <= 0x1FFF8000) {}
        else if (to >= 0x20000000 && n <= SOFT_BUF - 0x20000000 && to + n <= SOFT_BUF) {}
        else if (to >> 24 == 0x08 && to == h[3]) {
            if (n < an) return 0;
            for (u32 k = 0; k < n; k++) if (f[off + k] != (k < an ? arm9_img[k] : 0)) return 0;
            nine = 1; continue;
        } else return 0;
        if (entry >= to && entry < to + n) in_ = 1;
        *t++ = (u32)f + off; *t++ = to; *t++ = n;
    }
    t[0] = entry; t[1] = t[2] = 0;
    return nine && in_ ? entry : 0;
}
static void soft_restart(void) {
    SdInfo sd; char e[80];
    if (!plat_sd_init(&sd) || !fat_mount(sd.sectors, e, sizeof e)) return;
    if (!update_load_firm((u8 *)SOFT_BUF, 8u << 20)) return;
    u32 *t = (u32 *)SOFT_RUN; u8 *code = (u8 *)SOFT_RUN + 256;
    if (!soft_plan((const u8 *)SOFT_BUF, t)) return;
    memcpy(code, soft_go, (u32)(soft_go_end - soft_go));
    void plat_cam_stop(void); plat_cam_stop(); if (mic_on) plat_mic_stop();
    stereo(0); l2_stop();
    mcu_write(MCU_LCD_PWR, 1 << 0); plat_sleep_ms(100);                  /* screens off, as when sleeping: starting turns them on */
    __asm__ volatile("cpsid aif" ::: "memory");
    REG32(WDT + 0x08) = 0; REG32(WDT + 0x0C) = 1;                         /* the freeze watch and every interrupt: off */
    for (int n = 0; n < 8; n++) { REG32(GICD + 0x180 + n * 4) = 0xFFFFFFFF; REG32(GICD + 0x280 + n * 4) = 0xFFFFFFFF; }
    REG32(GICC + 0x00) = 0; REG32(GICD + 0x00) = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 0\n mcr p15, 0, %0, c7, c10, 4\n mcr p15, 0, %0, c7, c5, 0\n mcr p15, 0, %0, c7, c5, 4" :: "r"(0) : "memory");
    ((void (*)(u32 *))code)(t);
}
void plat_power(int reboot) {
    static int tried;
    for (int c = 0; c < 32; c++) REG16(0x10103400 + c * 0x20) = 0;
    wifi_off();
    if (reboot && !tried) {                       /* START held: a full restart, through Luma */
        tried = 1; u32 t0 = plat_ms(); while ((plat_buttons() & BTN_START) && plat_ms() - t0 < 1500) {}
        if (!(plat_buttons() & BTN_START)) soft_restart();
    }
    /* Ask the power controller to switch off (bit 0) or restart (bit 2). The
     * write is retried; if the console is somehow still running afterwards,
     * say so instead of freezing on a dark screen. */
    for (int tries = 0; tries < 5; tries++) {
        mcu_write(MCU_SYS_PWR, reboot ? (1 << 2) : (1 << 0));
        plat_sleep_ms(400);
    }
    gfx_noclip();
    gfx_fill(BOT_X0, BOT_Y0 + 100, BOT_W, 40, RGB(20, 26, 48));
    gfx_textc(BOT_X0, BOT_Y0 + 106, BOT_W, "The power controller did not respond.", RGB(255, 200, 160));
    gfx_textc(BOT_X0, BOT_Y0 + 120, BOT_W, "Hold POWER for 5 seconds to switch off.", RGB(230, 220, 240));
    plat_present();
    for (;;) { plat_sleep_ms(200); mcu_write(MCU_SYS_PWR, reboot ? (1 << 2) : (1 << 0)); }
}

/* Convert the RGB565 virtual desktop into the two column-major BGR8
 * framebuffers, four pixels -> three words at a time. */
static u32 px_lo[256], px_hi[256];                         /* a colour's two bytes, each as its part of blue, green, red */
static inline u32 px24(const u16 *c) { const u8 *b = (const u8 *)c; return px_lo[b[0]] + px_hi[b[1]]; }
static void px_tables(void) {
    for (u32 i = 0; i < 256; i++) {
        u32 b = i & 31, g = i >> 5, r = i >> 3, G = (i & 7) << 3; px_lo[i] = (b << 3 | b >> 2) | g << 10; px_hi[i] = (G << 2 | G >> 4) << 8 | (r << 3 | r >> 2) << 16; }
}
static void blit(u32 dst, int x0, int y0, int w) {
    u32 *o = (u32 *)dst; if (!px_hi[255]) px_tables();
    for (int x = 0; x < w; x++) {
        const u16 *col = blit_src + (y0 + 239) * VW + x0 + x;
        for (int k = 0; k < 60; k++) {
            u32 p0 = px24(col), p1 = px24(col - VW), p2 = px24(col - 2 * VW), p3 = px24(col - 3 * VW);
            col -= 4 * VW;
            o[0] = p0 | (p1 << 24); o[1] = (p1 >> 8) | (p2 << 16); o[2] = (p2 >> 16) | (p3 << 8);
            o += 3;
        }
    }
}
static int top_cur;
void plat_present(void) {
    plat_heartbeat++;
    int n = fb_cur ^ 1, t = top_cur ^ 1;
    blit(fb_top[t], 0, 0, 400);
    blit(fb_bot[n], BOT_X0, BOT_Y0, BOT_W);
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");   /* drain write buffer */
    REG32(PDC0 + 0x78) = t; REG32(PDC1 + 0x78) = n;
    fb_cur = n; top_cur = t;
}
/* 3D: the top screen shows a second (right-eye) picture through the parallax barrier */
static int stereo_on;
static void stereo(int on) {
    if (on == stereo_on) return;
    stereo_on = on;
    /* 3D needs the 800-line timing (left and right lines interleaved: output A/B, no line
     * doubling); 2D shows each line twice (400-line timing). As libn3ds's stereo preset. */
    u32 vt = on ? 827 : 413, vb = on ? 802 : 402;
    REG32(PDC0 + 0x70) = on ? 0x80321 : 0x80341;            /* BGR8, burst; 3D: interleave A/B; 2D: double lines */
    REG32(PDC0 + 0x24) = vt;
    REG32(PDC0 + 0x2C) = vb; REG32(PDC0 + 0x30) = vb; REG32(PDC0 + 0x34) = vb;
    REG32(PDC0 + 0x40) = ((vb + 4) << 16) | vb;
    REG32(PDC0 + 0x64) = (vb << 16) | 2;
    REG32(LCD + 0x004) = 0x0A390A39;                          /* barrier PWM timing */
    REG32(LCD + 0x000) = on ? 0x10001 : 0;                    /* parallax barrier on/off */
}
static void blit_from(const u16 *src, u32 dst) {             /* a VW-wide top-screen picture -> a framebuffer */
    blit_src = src; blit(dst, 0, 0, 400); blit_src = backbuf;
}
void plat_present_stereo(const u16 *right) {
    int t = top_cur ^ 1;
    if (right) blit_from(right, fb_right[t]);
    stereo(right != 0);
    plat_present();
}
void plat_present_top(void) {                     /* only the top screen changed (a video picture) */
    int t = top_cur ^ 1;
    blit(fb_top[t], 0, 0, 400);
    if (stereo_on) blit(fb_right[t], 0, 0, 400);  /* flat: the same picture for both eyes */
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
    REG32(PDC0 + 0x78) = t; top_cur = t;
}

/* ---------------- New 3DS: 804 MHz ----------------
 * As fastboot3DS/libn3ds do it, before the MMU is on: power the L2 cache block and the extra
 * WRAM, ask the power controller for the 804 MHz mode, and wait (WFI) for its acknowledge
 * interrupt (88), which the interrupt controller is set up to deliver to this core.
 * Holding L at power-on, or cpu_speed=268 in HALCYON.INI, keeps the normal 268 MHz. */
#define PDN_SOCMODE 0x10141300
#define PDN_LGR_CNT 0x10141304
#define CFG11_GPU_N3DS 0x10140400
static void cpu_fast(void) {
    if (!(REG16(SOCINFO) & 4)) return;                            /* New 3DS (LGR2) only */
    if (plat_buttons() & BTN_L) return;
    char b[8]; if (ini_get("cpu_speed", "804", b, sizeof b)[0] == '2') return;
    REG32(GICC + 0x00) = 1; REG32(GICC + 0x04) = 0xF0;          /* CPU interface on, all priorities pass */
    REG32(GICD + 0x00) = 1;                                       /* distributor on */
    REG32(GICD + 0x180 + 8) = 1u << 24;                           /* id 88: off while it is set up */
    REG32(GICD + 0x280 + 8) = 1u << 24;                           /* not pending */
    REG32(GICD + 0x400 + 88) = 0;                                 /* priority 0 (ids 88-91) */
    REG32(GICD + 0x800 + 88) = 1;                                 /* to core 0 */
    REG32(GICD + 0x100 + 8) = 1u << 24;                           /* on */
    REG16(PDN_SOCMODE) = REG16(PDN_SOCMODE);                      /* clear an acknowledge a bootloader left */
    if ((REG16(PDN_SOCMODE) & 7) != 5) {
        REG16(PDN_LGR_CNT) = (1u << 8) | 1u;                      /* L2 cache block and extra WRAM on */
        for (volatile int i = 0; i < 403; i++) {}
        REG16(PDN_SOCMODE) = 5;                                   /* 804 MHz */
        for (int guard = 0; guard < 1000 && !(REG16(PDN_SOCMODE) & 0x8000); guard++) __asm__ volatile("wfi");
        REG16(PDN_SOCMODE) = REG16(PDN_SOCMODE);                  /* acknowledge */
        REG32(GICD + 0x280 + 8) = 1u << 24;
        REG8(CFG11_GPU_N3DS) = 3;
    }
    REG32(GICD + 0x180 + 8) = 1u << 24;                           /* id 88 off again */
    REG32(GICD + 0x280 + 8) = 1u << 24;
    if ((REG16(PDN_SOCMODE) & 7) == 5) { cpu_mhz = 804; TICKS_PER_MS = 402168u; }
}

/* ---------------- boot splash ---------------- */
static void splash(int pct) { ui_draw_boot(pct); plat_present(); }

/* ---- the freeze watch: the MPCore watchdog, as a timer, interrupts 4 times a second ----
 * plat_heartbeat goes up as Halcyon works (each pass of the main loop, each screen update, SD card
 * and Wi-Fi transfers). If it hasn't moved for 10 seconds, "not responding". */
volatile u32 plat_heartbeat;
static int watch_on; static u32 watch_last, watch_still, watch_ms = 250;
static void watch_period(u32 ms) { REG32(WDT + 0x00) = TICKS_PER_MS * ms; watch_ms = ms; }
static void watch_start(void) {
    for (int n = 1; n < 8; n++) REG32(GICD + 0x180 + n * 4) = 0xFFFFFFFF;   /* every other interrupt: off */
    REG32(GICD + 0x180) = ~(1u << 30) & 0xFFFF0000u;
    REG32(WDT + 0x14) = 0x12345678; REG32(WDT + 0x14) = 0x87654321;          /* out of watchdog (reset) mode */
    REG32(WDT + 0x08) = 0;
    REG32(WDT + 0x0C) = 1;
    REG32(WDT + 0x00) = TICKS_PER_MS * 250; watch_ms = 250;
    REG32(WDT + 0x08) = 0x7;                                             /* enable, auto-reload, interrupt */
    REG32(GICD + 0x400 + 28) = 0;                                        /* priority 0 for ids 28-31 (passes the 0xF0 mask) */
    REG32(GICD + 0x280) = 1u << 30;
    REG32(GICD + 0x100) = 1u << 30;                                      /* id 30 on */
    REG32(GICC + 0x04) = 0xF0; REG32(GICC + 0x00) = 1; REG32(GICD + 0x00) = 1;
    watch_last = plat_heartbeat; watch_still = 0; watch_on = 1;
    __asm__ volatile("cpsie i" ::: "memory");
}
const char *ui_front_name(void);
void irq_entry(u32 *frame) {
    u32 iar = REG32(GICC + 0x0C), id = iar & 0x3FF;
    if (id == 1023) return;                                              /* spurious */
    if (id == 30) {
        REG32(WDT + 0x0C) = 1;
        if (mic_on) mic_drain();
        if (fast_users & 2) cam_drain();
        if (watch_on) {
            u32 hb = plat_heartbeat;
            if (hb != watch_last) { watch_last = hb; watch_still = 0; }
            else if ((watch_still += watch_ms) >= 10000) {
                watch_still = 0;
                REG32(GICC + 0x10) = iar;                                    /* done with this interrupt first */
                int c = bsod_hang(ui_front_name(), frame[13], 10);
                if (c == 0) plat_power(1);
                if (c == 1) plat_crash_resume();
                ui_dirty(); watch_last = plat_heartbeat;
                return;
            }
        }
    }
    REG32(GICC + 0x10) = iar;
}
static void run_loop(void) __attribute__((noreturn));
int main(void) {
    if ((REG16(SOCINFO) & 4) && (REG16(PDN_SOCMODE) & 7) == 5) { cpu_mhz = 804; TICKS_PER_MS = 402168u; }      /* already fast (restarted) */
    timer_init();
    gfx_fb = backbuf;
    for (u32 i = 0; i < VW * VH; i++) backbuf[i] = 0;
    screens_init();
    guard_set();
    hsys_mount();                     /* (for HALCYON.INI) */
    cpu_fast();
#ifndef HALCYON_NO_MMU
    mmu_init();
    js_mem_init();                    /* before anything uses plat_heap */
    l2_start(cpu_mhz == 804);
#endif
    codec_init();                     /* touchscreen, Circle Pad, speaker (first: the hardware check beeps) */
    { u8 v; if (mcu_read(0x09, &v)) codec_volume(v & 0x3F); }     /* the volume slider's setting */
    apps_boot_screen();               /* your startup picture, if you chose one (System > Screens) */
    post_run();                       /* the hardware check (System > Screens can turn it off) */
    splash(10);
    if (!hsys_mount()) { gfx_text(BOT_X0 + 10, BOT_Y0 + 200, "HSYS volume missing!", RGB(255, 80, 80)); plat_present(); }
    splash(30);
    input_config();
    events_init();
    splash(60);
    ui_init();
    splash(100);
    u32 t0 = plat_ms(); while (plat_ms() - t0 < 600) {}

    bsod_ui_ready();
    watch_start();
    run_loop();
}
/* after the blue screen (A): close the program in front, then carry on */
void main_recover(void) { ui_recover(); watch_start(); run_loop(); }
static void run_loop(void) {
    u32 last = plat_ms(); int need = 1;
    for (;;) {
        guard_check(); plat_heartbeat++;
        codec_headphones_poll();
        Input in; plat_input(&in);
        { static u32 vol_ms; static int vol_last = -1; u32 t = plat_ms();       /* the volume slider, 10 times a second */
          if (t - vol_ms >= 100) { vol_ms = t; u8 v; if (mcu_read(0x09, &v) && (v & 0x3F) != vol_last) { vol_last = v & 0x3F; codec_volume(vol_last); } } }
        u32 now = plat_ms(), steps = 0;
        while (now - last >= 16 && steps < 6) { last += 16; need |= ui_step(&in, last); steps++; if (need & 2) break; }      /* a video's picture is ready: on the screen with it first */
        if (!steps && !need && ui_spare) ui_spare();
        if (now - last > 96) last = now - 16;                            /* too far behind to catch up */
        if (steps == 6) last = now;
        if (need & 1) ui_draw_now();
        else if (need & 2) { if (ui_render_top()) plat_present_top(); else ui_draw_now(); }
        need = 0;
    }
}
