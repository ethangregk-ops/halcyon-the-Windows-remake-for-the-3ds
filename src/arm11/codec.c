/* Halcyon CODEC driver: touchscreen, Circle Pad and speaker output.
 *
 * The 3DS CODEC sits on SPI bus 1 (0x10142800, chip select 0). Registers are
 * paged: register 0 of every page selects the page. Touch and Circle Pad ADC
 * results live on page 251; the touch controller is configured on page 103;
 * audio output on pages 0, 100 and 101.
 *
 * Register sequences follow the publicly documented behaviour used by other
 * open 3DS bare-metal projects (GodMode9, libn3ds); this is an independent
 * implementation. */
#include "../common/gfx.h"
#include "codec.h"

#define REG32(a) (*(vu32 *)(a))
#define REG16(a) (*(vu16 *)(a))
#define REG8(a)  (*(vu8 *)(a))

#define SPI1        0x10142800
#define SPI_CNT     0x00
#define SPI_DONE    0x04
#define SPI_BLKLEN  0x08
#define SPI_FIFO    0x0C
#define SPI_STAT    0x10
#define SPI_CODEC   (5 | (0 << 6))      /* clock divider 5, chip select 0 */
#define SPI_WRITE   (1u << 13)
#define SPI_BUSY    (1u << 15)
#define CFG_SPI_CNT 0x101401C0
#define PDN_I2S_CNT 0x10141220
#define I2S_CNT     0x10145000
#define CSND        0x10103000

extern u32 plat_ms(void);
static void sleep_ms(u32 ms) { u32 t = plat_ms(); while (plat_ms() - t < ms) {} }

static int spi_wait(u32 off, u32 mask) {
    for (u32 t = 0; t < 1000000; t++) if (!(REG32(SPI1 + off) & mask)) return 1;
    return 0;
}
static void spi_xfer(const u8 *tx, u32 txn, u8 *rx, u32 rxn) {
    if (txn) {
        spi_wait(SPI_CNT, SPI_BUSY);
        REG32(SPI1 + SPI_BLKLEN) = txn;
        REG32(SPI1 + SPI_CNT) = SPI_CODEC | SPI_WRITE | SPI_BUSY;
        for (u32 i = 0; i < txn; i += 4) {
            u32 w = 0;
            for (u32 k = 0; k < 4 && i + k < txn; k++) w |= (u32)tx[i + k] << (8 * k);
            spi_wait(SPI_STAT, 1);
            REG32(SPI1 + SPI_FIFO) = w;
        }
    }
    if (rxn) {
        spi_wait(SPI_CNT, SPI_BUSY);
        REG32(SPI1 + SPI_BLKLEN) = rxn;
        REG32(SPI1 + SPI_CNT) = SPI_CODEC | SPI_BUSY;
        for (u32 i = 0; i < rxn; i += 4) {
            spi_wait(SPI_STAT, 1);
            u32 w = REG32(SPI1 + SPI_FIFO);
            for (u32 k = 0; k < 4 && i + k < rxn; k++) rx[i + k] = (u8)(w >> (8 * k));
        }
    }
    spi_wait(SPI_CNT, SPI_BUSY);
    REG32(SPI1 + SPI_DONE) = 0;          /* release chip select */
}

static int cur_page = -1;
static void page(int p) { if (p != cur_page) { u8 c[2] = { 0, (u8)p }; spi_xfer(c, 2, 0, 0); cur_page = p; } }
static void wr(int p, u8 reg, u8 v) { page(p); u8 c[2] = { (u8)(reg << 1), v }; spi_xfer(c, 2, 0, 0); }
static void rdbuf(int p, u8 reg, u8 *out, u32 n) { page(p); u8 c = (u8)((reg << 1) | 1); spi_xfer(&c, 1, out, n); }
static u8 rd(int p, u8 reg) { u8 v[4]; rdbuf(p, reg, v, 1); return v[0]; }
static void mask(int p, u8 reg, u8 v, u8 m) { wr(p, reg, (rd(p, reg) & ~m) | (v & m)); }

static int codec_ok;
/* the microphone's filters in the CODEC's coefficient memory (big-endian 16-bit values): page 4
 * reg 8 a 10 Hz high-pass; page 5 regs 8 and 72 pass-through chains for the two I2S lines */
static void coeffs(int p, u8 reg, const s16 *c, int n) { for (int i = 0; i < n; i++) { wr(p, (u8)(reg + 2 * i), (u8)((u16)c[i] >> 8)); wr(p, (u8)(reg + 2 * i + 1), (u8)c[i]); } }
static void mic_filters(void) {
    static const s16 hp[3] = { 32737, -32737, 32705 };
    static const s16 thru[28] = { 32767, 0, 0,  32767, 0, 0, 0, 0,  32767, 0, 0, 0, 0,  32767, 0, 0, 0, 0,  32767, 0, 0, 0, 0,  32767, 0, 0, 0, 0 };
    coeffs(4, 8, hp, 3); coeffs(5, 8, thru, 28); coeffs(5, 72, thru, 28);
}
/* ---- headphones: the jack is GPIO 2 bit 0 (1 = plugged in). Page 100 register 69 picks the
 * output: bit 5 = Halcyon chooses, bit 4 = headphones (0 = speakers). ---- */
#define GPIO2_DAT 0x10147010
#define GPIO2_DIR 0x10147011
static int hp_in, hp_mode, hp_out = 1, hp_slider = 63;   /* mode: 0 automatic, 1 speakers, 2 headphones; out: 1 or 2 */
static void hp_apply(void);
void codec_volume(int slider);

static void audio_init(void) {
    /* I2S lines: both enabled, 16 MHz MCLK; line 1 at 32 kHz, line 2 at 47 kHz */
    REG16(I2S_CNT) = 0; REG16(I2S_CNT + 2) = 0;
    REG16(I2S_CNT) = 0x8000 | 0x4000 | (32 << 6) | 32;
    REG16(I2S_CNT + 2) = 0x8000 | 0x4000 | 0x2000;
    mask(101, 17, 0x10, 0x1C);
    wr(100, 122, 0); wr(100, 120, 0);
    mask(100, 118, 0xC0, 0xC0);                      /* DAC power */
    sleep_ms(10);
    for (int i = 0; i < 100 && (~rd(100, 37) & 0x88); i++) sleep_ms(1);
    wr(101, 10, 0x0A);                               /* DAC routing */
    mask(0, 63, 0xC0, 0xC0); wr(0, 64, 0);           /* unmute line 1 */
    mask(100, 119, 0, 0x0C);                         /* unmute line 2 */
    /* headphone amp */
    wr(101, 11, ((rd(0, 2) & 0xF) <= 1 && ((rd(0, 3) & 0x70) >> 4) <= 2) ? 0x3C : 0x1C);
    wr(101, 12, 4); wr(101, 22, 0); wr(101, 23, 0);
    /* speaker amp: +12 dB driver gain, 0 dB analogue volume */
    mask(101, 17, 0xC0, 0xC0);
    wr(101, 18, (1 << 2) | 2); wr(101, 19, (1 << 2) | 2);
    wr(101, 27, 0); wr(101, 28, 0);                  /* speaker analogue volume 0 dB (was -3.5) */
    sleep_ms(38);

    /* CSND: master volume, enable with resampling filter, all channels stopped */
    REG16(CSND + 0) = 0x8000;
    REG16(CSND + 2) = 0x8000 | 0x4000;
    for (int c = 0; c < 32; c++) REG16(CSND + 0x400 + c * 0x20) = 0;
}

static void touch_init(void) {
    wr(103, 36, 0x98);
    wr(103, 38, 0x00);
    wr(103, 37, 0x43);
    wr(103, 36, 0x18);
    wr(103, 23, (4 << 4) | 3);     /* precharge / sense time   */
    wr(103, 25, (6 << 4) | 9);     /* X+ pull-up / stabilise   */
    wr(103, 27, (1 << 7) | 0);     /* Y- driver / debounce     */
    wr(103, 39, 0x10 | 1);         /* sampling interval        */
    wr(103, 38, 0xEC);
    wr(103, 36, 0x18);
    wr(103, 37, 0x53);
    mask(103, 38, 0x80, 0x80);     /* enable touch conversion */
    mask(103, 36, 0x00, 0x80);
    mask(103, 37, 0x10, 0x3C);
}

void codec_init(void) {
    REG16(CFG_SPI_CNT) = 7;                    /* route SPI buses to the new interface */
    REG8(PDN_I2S_CNT) = 2;                     /* CODEC master clock on */
    cur_page = -1;
    wr(100, 1, 1);                             /* soft reset */
    sleep_ms(40);
    cur_page = -1; page(0);
    wr(100, 67, 0x11);
    mask(101, 119, 1, 1);
    mask(0, 57, 0x66, 0x66);
    wr(101, 122, 1);                           /* VREF */
    mask(100, 34, 0x18, 0x18);                 /* PLL */
    mic_filters();                             /* while the coefficient memory is still open (DAC power-up locks it) */
    mask(100, 49, 0x44, 0x44);                 /* the second I2S line in 3DS (not GBA) mode: the microphone uses it */
    REG8(GPIO2_DIR) &= (u8)~1;                 /* the headphone jack's pin: an input */
    hp_in = REG8(GPIO2_DAT) & 1; hp_apply();   /* speakers or headphones, as plugged in now */
    mask(100, 67, 0x00, 0x80); mask(100, 67, 0x80, 0x80);
    wr(0, 11, 0x87);                           /* line 1 dividers: 32 kHz */
    mask(100, 124, 0, 1);                      /* line 2: 47 kHz */
    audio_init();
    touch_init();
    codec_ok = 1;
}

int codec_read(CodecInput *in) {
    in->touch = 0; in->cx = in->cy = 0;
    if (!codec_ok) return 0;
    if (rd(103, 38) & 2) return 0;             /* conversion not ready */
    u8 raw[0x34] __attribute__((aligned(4)));
    rdbuf(251, 1, raw, sizeof raw);
    if (!(raw[0] & 0x10)) {
        /* five touch samples per axis; average the valid ones */
        u32 sx = 0, sy = 0, n = 0;
        for (int i = 0; i < 5; i++) {
            u32 x = ((raw[i * 2] << 8) | raw[i * 2 + 1]), y = ((raw[10 + i * 2] << 8) | raw[11 + i * 2]);
            if ((x & 0x1000) || (y & 0x1000)) continue;
            sx += x & 0xFFF; sy += y & 0xFFF; n++;
        }
        if (n) { in->touch = 1; in->tx = (int)(sx / n); in->ty = (int)(sy / n); }
    }
    in->cx = 2048 - ((((raw[0x24] << 8) | raw[0x25]) & 0xFFF));
    in->cy = ((((raw[0x14] << 8) | raw[0x15]) & 0xFFF)) - 2048;
    return 1;
}

/* ---------------- CSND playback ---------------- */
void csnd_play(int ch, const void *pcm16, u32 bytes, u32 rate, u32 vol) {
    if (!codec_ok) return;
    u32 b = CSND + 0x400 + ch * 0x20;
    REG16(b + 0x00) = 0;                                   /* stop */
    REG16(b + 0x02) = (u16)(0x10000 - 67027964u / rate);   /* sample rate */
    REG32(b + 0x04) = vol | (vol << 16);
    REG32(b + 0x08) = vol | (vol << 16);
    REG32(b + 0x0C) = (u32)pcm16;
    REG32(b + 0x10) = bytes;
    REG32(b + 0x14) = (u32)pcm16;
    REG32(b + 0x18) = 0; REG32(b + 0x1C) = 0;
    /* start | playing | PCM16 | one shot */
    REG16(b + 0x00) = 0x8000 | 0x4000 | 0x1000 | 0x0800;
}
int csnd_busy(int ch) { return (REG16(CSND + 0x400 + ch * 0x20) & 0x8000) != 0; }

/* ---------------- streaming: a looping PCM16 channel ---------------- */
void csnd_loop(int ch, const void *pcm16, u32 bytes, u32 rate, u32 vol_l, u32 vol_r) {
    if (!codec_ok) return;
    u32 b = CSND + 0x400 + ch * 0x20;
    REG16(b + 0x00) = 0;
    REG16(b + 0x02) = (u16)(0x10000 - 67027964u / rate);
    REG32(b + 0x04) = vol_r | (vol_l << 16);
    REG32(b + 0x08) = vol_r | (vol_l << 16);
    REG32(b + 0x0C) = (u32)pcm16;
    REG32(b + 0x10) = bytes;
    REG32(b + 0x14) = (u32)pcm16;                         /* loop back to the start */
    REG32(b + 0x18) = 0; REG32(b + 0x1C) = 0;
}
void csnd_start(int ch) { if (codec_ok) REG16(CSND + 0x400 + ch * 0x20) = 0x8000 | 0x4000 | 0x1000 | 0x0400; }   /* start | playing | PCM16 | loop */
void csnd_stop(int ch) { REG16(CSND + 0x400 + ch * 0x20) = 0; }
u32  csnd_pos(int ch) { return REG32(CSND + 0x400 + ch * 0x20 + 0x0C); }      /* current playback address */
void csnd_volume(int ch, u32 vol_l, u32 vol_r) { REG32(CSND + 0x400 + ch * 0x20 + 0x04) = vol_r | (vol_l << 16); }

static void hp_apply(void) {
    int out = hp_mode ? hp_mode : hp_in ? 2 : 1;
    mask(100, 69, (u8)(0x20 | (out == 2 ? 0x10 : 0)), 0x30);
    if (out != hp_out) { hp_out = out; codec_volume(hp_slider); }
}
/* every pass of the main loop: a change at the jack that lasts 80 ms switches the output */
int codec_headphones_poll(void) {
    static u32 since; static int seen = -1;
    if (!codec_ok) return hp_out;
    int now_in = REG8(GPIO2_DAT) & 1; u32 t = plat_ms();
    if (now_in != seen) { seen = now_in; since = t; }
    else if (now_in != hp_in && t - since >= 80) { hp_in = now_in; hp_apply(); }
    return hp_out;
}
int codec_audio_out(int mode) {                       /* -1: just ask. Returns 1 speakers, 2 headphones */
    if (mode >= 0 && mode <= 2) { hp_mode = mode; if (codec_ok) hp_apply(); }
    return hp_out;
}
int codec_headphones_in(void) { return hp_in; }
/* the microphone: input selection, bias and gain (the numbers the system's own set-up uses),
 * then the ADC powered and unmuted */
void codec_mic_on(void) {
    if (!codec_ok) return;
    mask(100, 34, 0, 4);                      /* the microphone ADC's output */
    mask(1, 48, 0x40, 0xC0); mask(1, 49, 0x40, 0xC0);   /* input impedance */
    wr(101, 51, 3);                           /* bias */
    mask(101, 65, 0, 0x3F);                   /* gain correction */
    mask(101, 66, 2, 3);                      /* quick charge */
    mask(100, 69, 0x80, 0xC0);                /* the built-in microphone (not a headset's) */
    wr(1, 46, 0x0B);                          /* MICBIAS: the microphone's power (AVDD, always on) */
    wr(1, 47, 0x37);                          /* PGA 27.5 dB */
    mask(0, 81, 0x80, 0x80);                  /* ADC on */
    mask(0, 82, 0x00, 0x80);                  /* not muted */
}
/* for Sound Recorder's details line: the registers that matter */
void codec_mic_regs(u8 *r) { if (!codec_ok) { r[0] = r[1] = r[2] = r[3] = r[4] = 0xEE; return; } r[0] = rd(0, 81); r[1] = rd(0, 82); r[2] = rd(1, 46); r[3] = rd(1, 47); r[4] = rd(100, 69); }
void codec_mic_off(void) { if (codec_ok) { mask(0, 82, 0x80, 0x80); mask(0, 81, 0, 0x80); wr(1, 46, 0); mask(100, 69, 0, 0xC0); } }
/* The volume slider (0..63, read from the power controller) sets the DAC's digital volume:
 * off at the bottom, then -40 dB up to +6 dB at the top, in 0.5 dB steps. With headphones the top
 * is 0 dB: the speakers' extra loudness would be too much in your ears. */
void codec_volume(int slider) {
    if (slider < 0) slider = 0; if (slider > 63) slider = 63;
    hp_slider = slider;
    if (!codec_ok) return;
    int top = hp_out == 2 ? 0 : 12;
    int half_db = slider ? -80 + slider * (80 + top) / 63 : -127;
    wr(0, 65, (u8)(s8)half_db); wr(0, 66, (u8)(s8)half_db);
}
