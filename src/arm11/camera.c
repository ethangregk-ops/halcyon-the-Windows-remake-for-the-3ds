/* The 3DS cameras: three Aptina MT9V113 sensors (chip id 2280h).
 *   outer (left eye)  I2C 0x10144000 device 78h  -> CAM1 (0x10121000), FIFO window 0x10321000
 *   inner (self)      I2C 0x10161000 device 7Ah  -> CAM0 (0x10120000), FIFO window 0x10320000
 *   outer (right eye) I2C 0x10161000 device 78h  -> CAM0 (kept quiet: it shares CAM0's bus)
 * The sensors answer on I2C only while CFG11_CAMERA_CNT (0x10141224) bit 0 gives them a clock.
 * Each sensor is set to 320x240 YUV422 (Y0 U Y1 V per word, 38400 words a frame) and streams
 * into its CAM block; the FIFO holds only a few milliseconds of picture, so it is emptied every
 * millisecond from the timer interrupt, and a pause in the data (the sensor's vertical blank)
 * marks where a frame ends. Hardware facts: GBATEK (DSi/3DS camera and Aptina chapters) and the
 * ios3ds project's notes from real consoles; the code is Halcyon's own. */
#include "../common/platform.h"
#include "../common/gfx.h"

#define REG32(a) (*(vu32 *)(a))
#define REG16(a) (*(vu16 *)(a))
#define REG8(a)  (*(vu8 *)(a))
#define CFG11_CAMERA_CNT 0x10141224
#define CAM_BLOCK(n) (0x10120000u + (u32)(n) * 0x1000u)
#define CAM_FIFO(n)  (0x10320000u + (u32)(n) * 0x1000u)
#define CAM_CNT(n)   REG32(CAM_BLOCK(n) + 0x00)
#define CAM_STAT(n)  REG16(CAM_BLOCK(n) + 0x04)
#define CAM_UNIT(n)  REG16(CAM_BLOCK(n) + 0x06)     /* bits 0-5: transfer unit (256-byte blocks - 1); bit 15: clear overrun */
#define CAM_SOFS(n)  REG32(CAM_BLOCK(n) + 0x10)
#define CAM_EOFS(n)  REG32(CAM_BLOCK(n) + 0x14)
#define UNIT 9                                      /* 2560 bytes: four 320-pixel lines */
#define FRAME_WORDS (320 * 240 / 2)

void plat_sleep_ms(u32 ms);
u32 plat_ms(void);
#define plat_ms_cam plat_ms
void plat_cam_stop_(void);
void plat_irq_fast(int who, int on);                /* main.c: the 1 ms timer interrupt */

/* ---- I2C with 16-bit register numbers, big-endian 16-bit values ---- */
static u32 bus;
static int wait(void) { for (u32 t = 0; t < 2000000; t++) if (!(REG8(bus + 1) & 0x80)) return 1; return 0; }
static int put(u8 b, u8 cnt) { if (!wait()) return 0; REG8(bus + 0) = b; REG8(bus + 1) = cnt; return wait() && (REG8(bus + 1) & 0x10); }
static void abort_(void) { REG8(bus + 1) = 0xC5; wait(); }
typedef struct { u32 bus; u8 dev, block; const char *name; } Sensor;
static const Sensor sensors[3] = { { 0x10144000, 0x78, 1, "outer" }, { 0x10161000, 0x7A, 0, "inner" }, { 0x10161000, 0x78, 0, "outer right" } };
static const Sensor *S;
static int wr(u16 reg, u16 v) {
    bus = S->bus;
    for (int t = 0; t < 3; t++) {
        if (put(S->dev, 0xC2) && put((u8)(reg >> 8), 0xC0) && put((u8)reg, 0xC0) && put((u8)(v >> 8), 0xC0) && put((u8)v, 0xC1)) return 1;
        abort_();
    }
    return 0;
}
static int rd(u16 reg, u16 *v) {
    bus = S->bus;
    for (int t = 0; t < 3; t++) {
        if (put(S->dev, 0xC2) && put((u8)(reg >> 8), 0xC0) && put((u8)reg, 0xC0) && put(S->dev | 1, 0xC2)) {
            u8 hi, lo;
            if (!wait()) { abort_(); continue; } REG8(bus + 1) = 0xF0; if (!wait()) { abort_(); continue; } hi = REG8(bus);
            REG8(bus + 1) = 0xE1; if (!wait()) { abort_(); continue; } lo = REG8(bus);
            *v = (u16)(hi << 8 | lo); return 1;
        }
        abort_();
    }
    return 0;
}
static int setb(u16 reg, u16 bits, int on) { u16 v; if (!rd(reg, &v)) return 0; return wr(reg, on ? (u16)(v | bits) : (u16)(v & ~bits)); }
static int wait_reg(u16 reg, u16 bits, int want_set) {      /* up to half a second */
    for (int i = 0; i < 250; i++) { u16 v; if (rd(reg, &v) && (((v & bits) != 0) == want_set)) return 1; plat_sleep_ms(2); }
    return 0;
}
/* the sensor's variables, through MCU_ADDRESS (098Ch) / MCU_DATA_0 (0990h); addresses with bit 15 are bytes */
static int wrv(u16 var, u16 v) { return wr(0x098C, var) && wr(0x0990, v); }
static int rdv(u16 var, u16 *v) { return wr(0x098C, var) && rd(0x0990, v); }
static int setv(u16 var, u16 bits) { u16 v; return rdv(var, &v) && wrv(var, (u16)(v | bits)); }
static int wait_seq_cmd(void) { for (int i = 0; i < 250; i++) { u16 v; if (rdv(0xA103, &v) && !(v & 0x0F)) return 1; plat_sleep_ms(2); } return 0; }

static char why[64]; static u16 chip[3];
static int step(int ok, const char *what) { if (!ok && !why[0]) { why[0] = 0; cat_(why, what); } return ok; }
/* reset, wake, PLL, YUV 320x240 (context A), exposure, sequencer refresh; then standby */
static int sensor_setup(int which) {
    S = &sensors[which]; why[0] = 0;
    if (!step(rd(0x0000, &chip[which]), "no answer on I2C")) return 0;
    if (!step(chip[which] == 0x2280, "not the expected camera chip")) return 0;
    int ok = wr(0x001A, 0x0003) && wr(0x001A, 0x0000);                              /* reset */
    ok = ok && wr(0x0018, 0x4028) && wr(0x001E, 0x0201) && wr(0x0016, 0x42DF);       /* wake up */
    if (!step(ok && wait_reg(0x0018, 0x4000, 0) && wait_reg(0x301A, 0x0004, 1), "didn't wake up")) return 0;
    ok = wrv(0x02F0, 0x0000) && wrv(0x02F2, 0x0210) && wrv(0x02F4, 0x001A) && wrv(0x2145, 0x02F4) && wrv(0xA134, 0x0001);
    ok = ok && setv(0xA115, 0x0002);                                                 /* video capture */
    ok = ok && wrv(0x2755, 0x0002) && wrv(0x2757, 0x0002);                           /* YUV out */
    ok = ok && wr(0x0014, 0x2145) && wr(0x0010, 0x0111) && wr(0x0012, 0x0000) && wr(0x0014, 0x244B) && wr(0x0014, 0x304B);   /* PLL */
    if (!step(ok && wait_reg(0x0014, 0x8000, 1), "clock didn't lock")) return 0;
    ok = setb(0x0014, 0x0001, 0);                                                    /* PLL bypass off */
    ok = ok && wrv(0x2703, 320) && wrv(0x2705, 240) && wrv(0x2707, 640) && wrv(0x2709, 480);   /* sizes A and B */
    ok = ok && wrv(0x2715, 0x0001) && wrv(0x2719, 0x001A) && wrv(0x271B, 0x006B) && wrv(0x271D, 0x006B) && wrv(0x271F, 0x02C0) && wrv(0x2721, 0x034B);
    ok = ok && wrv(0xA20B, 0x0000) && wrv(0xA20C, 0x0006);                           /* exposure range */
    ok = ok && wrv(0x272B, 0x0001) && wrv(0x272F, 0x001A) && wrv(0x2731, 0x006B) && wrv(0x2733, 0x006B) && wrv(0x2735, 0x02C0) && wrv(0x2737, 0x034B);
    ok = ok && setb(0x3210, 0x0008, 1) && wrv(0xA208, 0x0000) && wrv(0xA24C, 0x0020) && wrv(0xA24F, 0x0070);
    u16 rm = S->dev == 0x7A ? 0x0024 : 0x0025;
    ok = ok && wrv(0x2717, rm) && wrv(0x272D, rm);                                   /* read mode */
    ok = ok && wrv(0xA202, S->dev == 0x7A ? 0x0022 : 0x0000) && wrv(0xA203, S->dev == 0x7A ? 0x00BB : 0x00FF);   /* exposure window */
    ok = ok && setb(0x0016, 0x0020, 1) && wrv(0xA115, 0x0072) && wrv(0xA11F, 0x0001);
    ok = ok && wr(0x326C, S->dev == 0x7A ? 0x0900 : 0x1000) && wrv(0xAB22, S->dev == 0x7A ? 0x0001 : 0x0002);
    if (!step(ok, "set-up write failed")) return 0;
    if (!step(wrv(0xA103, 0x0006) && wait_seq_cmd() && wrv(0xA103, 0x0005) && wait_seq_cmd(), "didn't take the settings")) return 0;
    return 1;
}
static int sensor_on(int which) {                   /* out of standby, data onto the bus */
    S = &sensors[which];
    return setb(0x0018, 0x0001, 0) && wait_reg(0x0018, 0x4000, 0) && wait_reg(0x301A, 0x0004, 1) && setb(0x001A, 0x0200, 1);
}
static void sensor_off(int which) {                 /* data off the bus, standby */
    S = &sensors[which];
    setb(0x001A, 0x0200, 0); setb(0x0018, 0x0001, 1);
}

/* ---- the CAM blocks, and the FIFO drain (from the 1 ms interrupt) ---- */
static u32 frames[3][FRAME_WORDS];
#define BIG_WORDS (640 * 480 / 2)
static u32 bigframe[BIG_WORDS];                     /* one 640x480 photo (the sensor's capture setting, context B) */
static volatile int big_mode, big_done;
static volatile int cam_on, blk, ready = -1, held = -1, fill_buf;
static volatile u32 wpos, rd_idx, empty_runs, seq, overruns, dropped, words, services, over;
static int powered;
static void blocks_init(void) {                     /* the order the console's own camera module uses */
    CAM_CNT(0) &= ~0x10u;                           /* hold the blocks in reset */
    REG16(CFG11_CAMERA_CNT) |= 1; plat_sleep_ms(1);  /* clock on */
    CAM_CNT(0) |= 0x10u; plat_sleep_ms(1);          /* reset released with the clock running */
    REG16(CFG11_CAMERA_CNT) &= ~1; plat_sleep_ms(1);
    for (int n = 0; n < 2; n++) {
        CAM_CNT(n) &= ~0x8000u;                     /* transfer off */
        CAM_UNIT(n) = 0x8000 | UNIT;                /* overrun cleared, transfer unit */
        CAM_SOFS(n) = 0; CAM_EOFS(n) = 0;
        CAM_CNT(n) = (CAM_CNT(n) & 0x10u) | 0x4600u;   /* bits 8-9 = 2, 10, 14 (and CAM0's bit 4 kept) */
    }
    REG16(CFG11_CAMERA_CNT) |= 1; plat_sleep_ms(10); /* the clock on for good */
    powered = 1;
}
static int pick(void) {                             /* a buffer that isn't the newest frame or the one being shown */
    for (int i = 0; i < 3; i++) if (i != ready && i != held) return i;
    return 0;
}
void cam_drain(void) {
    if (!cam_on) return;
    services++;
    u16 st = CAM_STAT(blk);
    if (st & 0x8000) {                              /* overrun: start the transfer again (from the next frame) */
        CAM_CNT(blk) &= ~0x8000u; CAM_UNIT(blk) = 0x8000 | UNIT; CAM_CNT(blk) |= 0x8000u;
        overruns++; wpos = 0; over = 0; empty_runs = 0; return;
    }
    u32 n = (u32)(st & 0x7FF) * 2;                  /* 8-byte units */
    u32 *dst = big_mode ? bigframe : frames[fill_buf], fw = big_mode ? BIG_WORDS : FRAME_WORDS;
    for (u32 i = 0; i < n; i++) {
        u32 w = REG32(CAM_FIFO(blk) + rd_idx * 4); rd_idx = (rd_idx + 1) & 31;   /* a word is taken when the address moves on */
        if (wpos < fw) dst[wpos++] = w; else over = 1;
    }
    words += n;
    if (n) { empty_runs = 0; return; }
    if (++empty_runs != 2) return;                  /* two empty services in a row: the gap between frames */
    if (big_mode) { if (wpos == BIG_WORDS && !over && big_mode == 2) { big_done = 1; big_mode = 0; } else if (big_mode == 1) big_mode = 2; }   /* (1: skip the frame the switch fell in) */
    else if (wpos == FRAME_WORDS && !over) { ready = fill_buf; seq++; fill_buf = pick(); }
    else if (wpos) dropped++;
    wpos = 0; over = 0;
}
static int cur = -1;
int plat_cam_start(int which, char *msg) {
    msg[0] = 0;
    if (cam_on) plat_cam_stop_();
    if (!powered) blocks_init();
    for (int i = 0; i < 3; i++) chip[i] = 0;
    /* both sensors on CAM0's bus are set up and left in standby, so only the chosen one talks */
    static int done[3];
    if (!done[which] && !sensor_setup(which)) { cat_(msg, sensors[which].name); cat_(msg, " camera: "); cat_(msg, why); return 0; }
    done[which] = 1;
    if (which != 2 && !done[2]) { if (sensor_setup(2)) done[2] = 1; sensor_off(2); }
    if (which == 0 && done[1]) sensor_off(1);
    if (which == 1 && done[2]) sensor_off(2);
    if (!sensor_on(which)) { cat_(msg, "the camera didn't start streaming"); return 0; }
    blk = sensors[which].block; cur = which;
    ready = -1; held = -1; fill_buf = 0; wpos = 0; rd_idx = 0; over = 0; empty_runs = 0;
    CAM_CNT(blk) &= ~0x8000u; CAM_UNIT(blk) = 0x8000 | UNIT;
    CAM_CNT(blk) |= 0x8000u;                        /* transfer on: from the next frame */
    cam_on = 1; plat_irq_fast(1, 1);
    return 1;
}
void plat_cam_stop_(void) {
    if (!cam_on) return;
    cam_on = 0; plat_irq_fast(1, 0);
    CAM_CNT(blk) &= ~0x8000u;                       /* (bit 4 left alone) */
    if (cur >= 0) sensor_off(cur);
    cur = -1;
}
void plat_cam_stop(void) { plat_cam_stop_(); }
const u32 *plat_cam_frame(u32 *s) {                 /* the newest whole frame (it stays put until the next call) */
    int r;
    do { r = ready; if (r < 0) return 0; held = r; } while (r != ready);   /* held before the interrupt could pick it to fill */
    *s = seq; return frames[r];
}
/* one 640x480 photo: the sensor to its capture setting, a whole frame, back to the live picture */
const u32 *plat_cam_big(char *msg) {
    msg[0] = 0;
    if (!cam_on || cur < 0) { cat_(msg, "the camera isn't on"); return 0; }
    S = &sensors[cur];
    big_done = 0; wpos = 0; over = 0; empty_runs = 0;
    if (!(wrv(0xA103, 0x0002) && wait_seq_cmd())) { cat_(msg, "the camera didn't switch to big photos"); wrv(0xA103, 0x0001); wait_seq_cmd(); return 0; }
    big_mode = 1;
    u32 t0 = plat_ms_cam();
    while (!big_done && plat_ms_cam() - t0 < 3000) plat_sleep_ms(5);
    big_mode = 0;
    wrv(0xA103, 0x0001); wait_seq_cmd();             /* back to the live (preview) setting */
    wpos = 0; over = 0; empty_runs = 0;
    if (!big_done) { char t[12]; cat_(msg, "no whole big frame came (overruns "); itoa_((int)overruns, t); cat_(msg, t); cat_(msg, ")"); return 0; }
    return bigframe;
}
void plat_cam_info(char *o) {
    char t[12]; o[0] = 0;
    cat_(o, "frames "); itoa_((int)seq, t); cat_(o, t); cat_(o, " dropped "); itoa_((int)dropped, t); cat_(o, t);
    cat_(o, " overruns "); itoa_((int)overruns, t); cat_(o, t); cat_(o, " words "); itoa_((int)words, t); cat_(o, t);
    cat_(o, " cnt "); static const char hx[] = "0123456789ABCDEF"; u32 c = CAM_CNT(blk); for (int i = 3; i >= 0; i--) { char h[2] = { hx[(c >> (i * 4)) & 15], 0 }; cat_(o, h); }
}
