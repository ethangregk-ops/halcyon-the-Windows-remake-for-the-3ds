/* Halcyon SD card driver (ARM11, SD/MMC controller 3 at 0x10100000).
 *
 * The ARM9 stub routes the card slot to controller 3 and maps that
 * controller to the ARM11, then sets a flag word at 0x1FFFF800. This driver
 * waits for the flag, initialises the card (SDSC, SDHC and SDXC), switches
 * to a 4-bit bus and reads 512-byte sectors through the 16-bit FIFO.
 * Writes go one 512-byte sector at a time (CMD24) and are read back to check. */
#include "../common/platform.h"

#define R16(a) (*(vu16 *)(a))
#define R32(a) (*(vu32 *)(a))

#define TM            0x10100000
#define TM_CMD        (TM + 0x000)
#define TM_PORTSEL    (TM + 0x002)
#define TM_ARG        (TM + 0x004)
#define TM_STOP       (TM + 0x008)
#define TM_BLKCNT     (TM + 0x00A)
#define TM_RESP       (TM + 0x00C)
#define TM_STATUS     (TM + 0x01C)
#define TM_STMASK     (TM + 0x020)
#define TM_CLK        (TM + 0x024)
#define TM_BLKLEN     (TM + 0x026)
#define TM_OPTION     (TM + 0x028)
#define TM_FIFO16     (TM + 0x030)
#define TM_SDIO_MODE  (TM + 0x034)
#define TM_DMA_EXT    (TM + 0x0D8)
#define TM_SOFTRST    (TM + 0x0E0)
#define TM_EXT_SDIO   (TM + 0x0F4)
#define TM_FIFO32_CNT (TM + 0x100)
#define TM_BLKLEN32   (TM + 0x104)
#define TM_BLKCNT32   (TM + 0x108)
#define TM_FIFO32     (TM + 0x200000)   /* 32-bit FIFO window (ARM11 side) */
#define F32_EN        (1u << 1)
#define F32_FULL      (1u << 8)         /* a whole block is buffered */
#define F32_EMPTY     (1u << 9)         /* room for a whole block (writes) */
#define F32_CLEAR     (1u << 10)
#define DMA_EXT_MODE  (1u << 1)         /* required for the 32-bit FIFO to operate */

#define ST_RESP_END   (1u << 0)
#define ST_DATA_END   (1u << 2)
#define ST_DETECT     (1u << 5)
#define ST_ERRORS     (0x7Fu << 16 | 1u << 31)
#define ST_NOT_BUSY   (1u << 23)
#define ST_RX_RDY     (1u << 24)
#define ST_CMD_BUSY   (1u << 30)

#define CLK_EN        (1u << 8)
#define CLK_DIV4      (1u << 0)
#define CLK_DIV256    (1u << 6)
#define OPT_1BIT      (1u << 15)
#define OPT_BASE      ((1u << 14) | (12u << 4) | 9u)

#define RESP_NONE (3u << 8)
#define RESP_R1   (4u << 8)
#define RESP_R1B  (5u << 8)
#define RESP_R2   (6u << 8)
#define RESP_R3   (7u << 8)
#define ACMD      (1u << 6)
#define DATA_EN   (1u << 11)
#define DATA_RD   (1u << 12)
#define MULTI     (1u << 13)

#define HANDSHAKE 0x1FFFF800
#define HANDSHAKE_MAGIC 0x48534443

static u32 last_status, resp[4], ocr_seen;
static char rd_err[64];
static int sdhc, ready;
static u16 rca;

static int wait_bits(u32 bits, u32 ms) {
    u32 t0 = plat_ms();
    for (;;) {
        u32 st = R32(TM_STATUS);
        if (st & ST_ERRORS) { last_status = st; return -1; }
        if ((st & bits) == bits) return 0;
        if (plat_ms() - t0 > ms) { last_status = st | 1u << 29; return -1; }
    }
}
static int cmd(u32 c, u32 arg) {
    u32 t0 = plat_ms();
    while (R32(TM_STATUS) & ST_CMD_BUSY) if (plat_ms() - t0 > 100) { last_status = R32(TM_STATUS) | 1u << 29; return -1; }
    R32(TM_STATUS) = 0;
    R32(TM_ARG) = arg;
    R16(TM_CMD) = (u16)c;
    if ((c & (7u << 8)) == RESP_NONE) { plat_sleep_ms(1); R32(TM_STATUS) = 0; return 0; }
    if (wait_bits(ST_RESP_END, 200)) { R32(TM_STATUS) = 0; return -1; }
    for (int i = 0; i < 4; i++) resp[i] = R32(TM_RESP + i * 4);
    if ((c & (7u << 8)) == RESP_R1B) { t0 = plat_ms(); while (!(R32(TM_STATUS) & ST_NOT_BUSY) && plat_ms() - t0 < 500) {} }
    return 0;
}
static int acmd(u32 c, u32 arg) { if (cmd(RESP_R1 | 55, (u32)rca << 16)) return -1; return cmd(c | ACMD, arg); }

/* CSD bit k (127..8) out of the CRC-stripped R2 response */
static u32 csd_bits(int hi, int lo) {
    u32 v = 0;
    for (int k = hi; k >= lo; k--) { int b = k - 8; v = v << 1 | ((resp[b / 32] >> (b % 32)) & 1); }
    return v;
}

static void err(SdInfo *in, const char *step) {
    const char *why = (last_status & (1u << 29)) ? "timeout" : (last_status & (1u << 22)) ? "no response" :
                      (last_status & (1u << 17)) ? "CRC error" : (last_status & (1u << 19)) ? "data timeout" : "error";
    int n = 0;
    for (const char *s = step; *s && n < 30; s++) in->err[n++] = *s;
    in->err[n++] = ':'; in->err[n++] = ' ';
    for (const char *s = why; *s && n < 46; s++) in->err[n++] = *s;
    in->err[n] = 0;
}

int plat_sd_init(SdInfo *in) {
    in->ok = 0; in->sectors = 0; in->sdhc = 0; in->err[0] = 0; ready = 0;

    /* wait for the ARM9 to hand the slot over */
    u32 t0 = plat_ms();
    for (;;) {
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" :: "r"(HANDSHAKE) : "memory");   /* drop stale cache line */
        if (R32(HANDSHAKE) == HANDSHAKE_MAGIC) break;
        if (plat_ms() - t0 > 200) { err(in, "ARM9 handover"); return 0; }
    }

    R16(TM_SOFTRST) = 0; R16(TM_SOFTRST) = 1;
    R16(TM_FIFO32_CNT) = F32_CLEAR | F32_EN; R16(TM_DMA_EXT) = DMA_EXT_MODE;
    R16(TM_PORTSEL) = 0;
    R32(TM_STMASK) = 0xFFFFFFFF;
    R16(TM_SDIO_MODE) = 0; R16(TM_EXT_SDIO) = 0x0700;
    R16(TM_BLKLEN) = 512;
    R16(TM_OPTION) = OPT_1BIT | OPT_BASE;
    R16(TM_CLK) = CLK_EN | CLK_DIV256;

    t0 = plat_ms();                                   /* card-detect debounce */
    while (!(R32(TM_STATUS) & ST_DETECT)) if (plat_ms() - t0 > 600) { err(in, "No card in slot"); return 0; }
    plat_sleep_ms(2);                                 /* >= 74 init clocks */

    rca = 0;
    cmd(RESP_NONE | 0, 0);                            /* GO_IDLE */
    int v2 = cmd(RESP_R1 | 8, 0x1AA) == 0 && (resp[0] & 0xFFF) == 0x1AA;   /* SEND_IF_COND */
    u32 ocr = 0;
    for (int i = 0; i < 300; i++) {                   /* SD_SEND_OP_COND until powered up */
        if (acmd(RESP_R3 | 41, (1u << 20) | (1u << 28) | (v2 ? 1u << 30 : 0))) { err(in, "ACMD41"); return 0; }
        ocr = resp[0];
        if (ocr & (1u << 31)) break;
        plat_sleep_ms(5);
    }
    if (!(ocr & (1u << 31))) { err(in, "Card never ready"); return 0; }
    sdhc = (ocr >> 30) & 1; ocr_seen = ocr;

    if (cmd(RESP_R2 | 2, 0)) { err(in, "CMD2"); return 0; }               /* ALL_SEND_CID */
    if (cmd(RESP_R1 | 3, 0)) { err(in, "CMD3"); return 0; }               /* SEND_RELATIVE_ADDR */
    rca = (u16)(resp[0] >> 16);
    if (cmd(RESP_R2 | 9, (u32)rca << 16)) { err(in, "CMD9 (CSD)"); return 0; }
    int csd_v2 = csd_bits(127, 126) == 1;
    if (csd_v2) sdhc = 1;          /* CSD 2.0 is only used by block-addressed (SDHC/SDXC) cards */
    if (csd_v2) in->sectors = (csd_bits(69, 48) + 1) * 1024;
    else {
        u32 c_size = csd_bits(73, 62), mult = csd_bits(49, 47), bl = csd_bits(83, 80);
        in->sectors = ((c_size + 1) << (mult + 2)) << bl >> 9;
    }
    if (cmd(RESP_R1B | 7, (u32)rca << 16)) { err(in, "CMD7"); return 0; }  /* SELECT */
    R16(TM_CLK) = CLK_EN | CLK_DIV4;                                       /* 16.8 MHz */
    acmd(RESP_R1 | 42, 0);                                                 /* card-detect pull-up off */
    if (acmd(RESP_R1 | 6, 2)) { err(in, "ACMD6 (4-bit bus)"); return 0; }
    R16(TM_OPTION) = OPT_BASE;
    if (!sdhc && cmd(RESP_R1 | 16, 512)) { err(in, "CMD16"); return 0; }

    in->sdhc = sdhc; in->ok = 1; ready = 1;
    return 1;
}

static void hex8(char *o, u32 v) { for (int i = 7; i >= 0; i--) *o++ = "0123456789ABCDEF"[(v >> (i * 4)) & 15]; *o = 0; }
static void dec(char *o, u32 v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *o++ = t[--n]; *o = 0; }
static void app(char *o, const char *s) { while (*o) o++; while ((*o++ = *s++)); }
static void read_error(u32 lba, const char *phase) {
    char t[12];
    rd_err[0] = 0; app(rd_err, "LBA "); dec(t, lba); app(rd_err, t); app(rd_err, " "); app(rd_err, phase); app(rd_err, ": ");
    app(rd_err, (last_status & (1u << 29)) ? "timeout" : (last_status & (1u << 22)) ? "no resp" :
                (last_status & (1u << 19)) ? "data t/o" : (last_status & (1u << 17)) ? "CRC" : "error");
    u32 r1 = resp[0];
    app(rd_err, "\nR1 "); hex8(t, r1); app(rd_err, t); app(rd_err, sdhc ? " blk" : " byte");
    u32 save = last_status;
    if (cmd(RESP_R1 | 13, (u32)rca << 16) == 0) {          /* SEND_STATUS: current card state */
        app(rd_err, " S"); dec(t, (resp[0] >> 9) & 15); app(rd_err, t);
    } else app(rd_err, " S?");
    last_status = save;
}
const char *plat_sd_error(void) { return rd_err; }

/* After a failed transfer: stop any open data phase so the next command starts clean. */
static void recover(void) {
    R32(TM_STATUS) = 0;
    R16(TM_STOP) = 1;                                  /* abort transfer, controller sends CMD12 */
    plat_sleep_ms(2);
    R16(TM_STOP) = 0;
    R32(TM_STATUS) = 0;
}

static int read_chunk(u32 lba, u32 n, u8 *out) {
    R16(TM_BLKLEN) = 512;
    R16(TM_BLKCNT) = (u16)n;
    R16(TM_FIFO32_CNT) = F32_CLEAR | F32_EN;           /* empty the 32-bit FIFO */
    R16(TM_BLKLEN32) = 512;
    R16(TM_BLKCNT32) = (u16)n;
    R16(TM_STOP) = n > 1 ? 0x100 : 0;                  /* auto STOP_TRANSMISSION */
    u32 c = RESP_R1 | DATA_EN | DATA_RD | (n > 1 ? MULTI | 18 : 17);
    if (cmd(c, sdhc ? lba : lba << 9)) { read_error(lba, "cmd"); return -1; }
    if (resp[0] & 0xFDF90008u) { last_status = 0; read_error(lba, "card"); recover(); return -1; }  /* R1 error bits */
    /* Drain each block only once the 32-bit FIFO reports it full. (DATA_END can
     * fire before the CPU has read anything, so it is not used as a data gate.) */
    for (u32 b = 0; b < n; b++) {
        u32 t0 = plat_ms();
        while (!(R16(TM_FIFO32_CNT) & F32_FULL)) {
            u32 st = R32(TM_STATUS);
            if (st & ST_ERRORS) { last_status = st; read_error(lba + b, "data"); recover(); return -1; }
            if (plat_ms() - t0 > 500) { last_status = st | 1u << 29; read_error(lba + b, "data"); recover(); return -1; }
        }
        if (((u32)out & 3) == 0) { u32 *o = (u32 *)out; for (int i = 0; i < 128; i++) o[i] = R32(TM_FIFO32); }
        else for (int i = 0; i < 128; i++) { u32 w = R32(TM_FIFO32); out[4*i] = (u8)w; out[4*i+1] = (u8)(w >> 8); out[4*i+2] = (u8)(w >> 16); out[4*i+3] = (u8)(w >> 24); }
        out += 512;
    }
    if (wait_bits(ST_DATA_END, 500)) { read_error(lba, "end"); recover(); return -1; }
    R32(TM_STATUS) = 0;
    /* wait for the card to release DAT0 before the next command */
    u32 t0 = plat_ms(); while (!(R32(TM_STATUS) & ST_NOT_BUSY) && plat_ms() - t0 < 100) {}
    return 0;
}

extern volatile unsigned int plat_heartbeat;
int plat_sd_read(u32 lba, u32 count, void *buf) {
    plat_heartbeat++;
    if (!ready) { rd_err[0] = 0; app(rd_err, "card not ready"); return -1; }
    u8 *out = buf;
    while (count) {
        u32 n = count > 0xFFFF ? 0xFFFF : count;
        int ok = 0;
        for (int tries = 0; tries < 3 && !ok; tries++) ok = read_chunk(lba, n, out) == 0;
        if (!ok) return -1;
        out += n * 512; lba += n; count -= n;
    }
    return 0;
}

/* ---- writing ---- */
static int write_one(u32 lba, const u8 *in) {
    R16(TM_BLKLEN) = 512; R16(TM_BLKCNT) = 1;
    R16(TM_FIFO32_CNT) = F32_CLEAR | F32_EN;
    R16(TM_BLKLEN32) = 512; R16(TM_BLKCNT32) = 1;
    R16(TM_STOP) = 0;
    if (cmd(RESP_R1 | DATA_EN | 24, sdhc ? lba : lba << 9)) { read_error(lba, "wcmd"); return -1; }   /* WRITE_BLOCK */
    if (resp[0] & 0xFDF90008u) { last_status = 0; read_error(lba, "wcard"); recover(); return -1; }
    u32 t0 = plat_ms();
    while (!(R16(TM_FIFO32_CNT) & F32_EMPTY) && !(R32(TM_STATUS) & (1u << 25))) {   /* FIFO ready / TX request */
        u32 st = R32(TM_STATUS);
        if (st & ST_ERRORS) { last_status = st; read_error(lba, "wdata"); recover(); return -1; }
        if (plat_ms() - t0 > 500) { last_status = st | 1u << 29; read_error(lba, "wdata"); recover(); return -1; }
    }
    if (((u32)in & 3) == 0) { const u32 *w = (const u32 *)in; for (int i = 0; i < 128; i++) R32(TM_FIFO32) = w[i]; }
    else for (int i = 0; i < 128; i++) R32(TM_FIFO32) = in[4*i] | in[4*i+1] << 8 | in[4*i+2] << 16 | (u32)in[4*i+3] << 24;
    if (wait_bits(ST_DATA_END, 1000)) { read_error(lba, "wend"); recover(); return -1; }
    R32(TM_STATUS) = 0;
    t0 = plat_ms(); while (!(R32(TM_STATUS) & ST_NOT_BUSY) && plat_ms() - t0 < 1000) {}   /* card programming */
    for (int i = 0; i < 50; i++) {                                                       /* back to "transfer" state */
        if (cmd(RESP_R1 | 13, (u32)rca << 16) == 0 && ((resp[0] >> 9) & 15) == 4) return 0;
        plat_sleep_ms(2);
    }
    last_status = 1u << 29; read_error(lba, "wbusy"); return -1;
}
int plat_sd_write(u32 lba, u32 count, const void *buf) {
    plat_heartbeat++;
    if (!ready) { rd_err[0] = 0; app(rd_err, "card not ready"); return -1; }
    static u8 check[512] __attribute__((aligned(4)));
    const u8 *in = buf;
    for (u32 k = 0; k < count; k++, in += 512, lba++) {
        int ok = 0;
        for (int tries = 0; tries < 3 && !ok; tries++) {
            if (write_one(lba, in)) continue;
            if (plat_sd_read(lba, 1, check)) continue;
            ok = 1; for (int i = 0; i < 512; i++) if (check[i] != in[i]) { ok = 0; break; }
            if (!ok) { rd_err[0] = 0; app(rd_err, "written sector reads back different"); }
        }
        if (!ok) return -1;
    }
    return 0;
}
