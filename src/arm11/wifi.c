/* Halcyon Wi-Fi groundwork: module power-up and SDIO bring-up.
 *
 * The 3DS Wi-Fi module (an Atheros SDIO device) hangs off the second TMIO
 * SD/SDIO host controller, mapped for the ARM11 at 0x10122000, port 0.
 *
 * This file brings the module out of reset, initialises the SDIO bus
 * (CMD0, CMD5, CMD3, CMD7), switches to a 4-bit bus, reads the card's CCCR
 * and CIS to identify the chip, and enables I/O function 1, the function
 * that carries the Atheros mailbox interface. Firmware upload (BMI) and the
 * WMI command layer come next and are not implemented yet.
 *
 * Register facts come from public 3DS documentation and open-source
 * bare-metal projects (libn3ds); the implementation is independent. */
#include "../common/platform.h"
#include "wifi.h"

#define R8(a)  (*(vu8 *)(a))
#define R16(a) (*(vu16 *)(a))
#define R32(a) (*(vu32 *)(a))

/* ---------------- TMIO controller ---------------- */
#define TM            0x10122000
#define TM_CMD        (TM + 0x000)
#define TM_PORTSEL    (TM + 0x002)
#define TM_ARG        (TM + 0x004)
#define TM_STOP       (TM + 0x008)
#define TM_BLKCNT     (TM + 0x00A)
#define TM_RESP0      (TM + 0x00C)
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
#define F32_FULL      (1u << 8)
#define F32_NOT_EMPTY (1u << 9)
#define F32_CLEAR     (1u << 10)

#define ST_RESP_END   (1u << 0)
#define ST_DATA_END   (1u << 2)
#define ST_ERRORS     (0x7Fu << 16 | 1u << 31)
#define ST_NOT_BUSY   (1u << 23)    /* DAT0 high */
#define ST_RX_RDY     (1u << 24)
#define ST_TX_REQ     (1u << 25)
#define ST_CMD_BUSY   (1u << 30)

#define CLK_EN        (1u << 8)
#define CLK_DIV4      (1u << 0)     /* 67 MHz / 4   = 16.8 MHz */
#define CLK_DIV256    (1u << 6)     /* 67 MHz / 256 = 262 kHz (init) */
#define OPT_1BIT      (1u << 15)
#define OPT_BASE      ((1u << 14) | (12u << 4) | 9u)

/* command register encodings */
#define RESP_NONE     (3u << 8)
#define RESP_R1       (4u << 8)     /* also R5, R6 */
#define RESP_R1B      (5u << 8)
#define RESP_R4       (7u << 8)
#define DATA_EN       (1u << 11)
#define DATA_RD       (1u << 12)
#define SDIO_CMD      (1u << 14)

#define CMD0   (RESP_NONE | 0)
#define CMD3   (RESP_R1 | 3)
#define CMD5   (RESP_R4 | 5)
#define CMD7   (RESP_R1B | 7)
#define CMD52  (RESP_R1 | 52)
#define CMD53R (SDIO_CMD | DATA_RD | DATA_EN | RESP_R1 | 53)

/* R5 response error flags */
#define R5_ERRS ((1u << 8) | (1u << 9) | (1u << 11) | (1u << 14) | (1u << 15))

/* ---------------- power / GPIO ---------------- */
#define CFG11_WIFI_POWER 0x10140180
#define GPIO2_DAT2       0x10147014   /* bit 0: 0 = 3DS Wi-Fi on SDIO */
#define GPIO3_DAT2       0x10147028   /* bit 0: Atheros reset, active low (fixed-direction output) */
#define WIFI_RESET_PIN   (1u << 0)

extern int mcu_write(u8 reg, u8 val);
#define MCU_WIFI_LED 0x2A

static int wmi_ok;                                     /* set once the WMI handshake completes */
static int connected;
static u32 resp;
static u16 rca;
static int bus_up;

static const char *tm_err_name(u32 st) {
    if (st & (1u << 29)) return "host stuck";
    if (st & (1u << 22)) return "no response";
    if (st & (1u << 17)) return "CRC error";
    if (st & (1u << 16)) return "bad command index";
    if (st & (1u << 18)) return "stop-bit error";
    if (st & (1u << 19)) return "data timeout";
    if (st & (1u << 20)) return "FIFO overflow";
    if (st & (1u << 31)) return "illegal access";
    return "error";
}
static u32 last_status;

static int wait_status(u32 bits, u32 timeout_ms) {
    u32 t0 = plat_ms();
    for (;;) {
        u32 st = R32(TM_STATUS);
        if (st & ST_ERRORS) { last_status = st; return -1; }
        if ((st & bits) == bits) return 0;
        if (plat_ms() - t0 > timeout_ms) { last_status = st | 1u << 29; return -1; }   /* bit 29: our timeout */
    }
}

static int tm_cmd(u32 cmd, u32 arg) {
    u32 t0 = plat_ms();
    while (R32(TM_STATUS) & ST_CMD_BUSY) if (plat_ms() - t0 > 100) { last_status = R32(TM_STATUS) | 1u << 29; return -1; }
    R32(TM_STATUS) = 0;                         /* acknowledge everything */
    R32(TM_ARG) = arg;
    R16(TM_CMD) = (u16)cmd;
    if (wait_status(ST_RESP_END, 100)) { R32(TM_STATUS) = 0; return -1; }
    resp = R32(TM_RESP0);
    if ((cmd & (7u << 8)) == RESP_R1B) {        /* wait while the card holds DAT0 busy */
        t0 = plat_ms();
        while (!(R32(TM_STATUS) & ST_NOT_BUSY)) if (plat_ms() - t0 > 250) break;
    }
    return 0;
}

static void tm_init(void) {
    R16(TM_SOFTRST) = 0;                        /* reset the controller */
    R16(TM_SOFTRST) = 1;
    R16(TM_FIFO32_CNT) = F32_CLEAR | F32_EN;    /* 32-bit FIFO (as for the SD card) */
    R16(TM_DMA_EXT) = 1u << 1;
    R16(TM_PORTSEL) = 0;
    R32(TM_STMASK) = 0xFFFFFFFF;                /* polled: mask all IRQs */
    R16(TM_SDIO_MODE) = 0;
    R16(TM_EXT_SDIO) = 0x0700;                  /* mask card IRQs */
    R16(TM_BLKLEN) = 512;
    R16(TM_OPTION) = OPT_1BIT | OPT_BASE;
    R16(TM_CLK) = CLK_EN | CLK_DIV256;
}

/* ---------------- SDIO commands ---------------- */
int sdio_rw_direct(int write, int fn, u32 addr, u8 in, u8 *out) {
    u32 arg = (u32)write << 31 | (u32)fn << 28 | (write && out ? 1u << 27 : 0) | (addr & 0x1FFFF) << 9 | in;
    if (tm_cmd(CMD52, arg)) return -1;
    if (resp & R5_ERRS) return -2;
    if (out) *out = (u8)resp;
    return 0;
}
static int rd8(int fn, u32 addr, u8 *v) { return sdio_rw_direct(0, fn, addr, 0, v); }
static int wr8(int fn, u32 addr, u8 v) { return sdio_rw_direct(1, fn, addr, v, 0); }

/* CMD53 byte-mode transfer of n bytes (4..512, multiple of 4) through the 32-bit FIFO.
 * incr: incrementing address (mailbox windows) or fixed. Returns 0 on success. */
#define CMD53W (SDIO_CMD | DATA_EN | RESP_R1 | 53)
extern volatile unsigned int plat_heartbeat;
static int sdio_xfer(int write, int fn, u32 addr, int incr, u8 *buf, u32 n) {
    plat_heartbeat++;                                  /* Wi-Fi work: Halcyon is responding */
    if (n < 4 || n > 512 || (n & 3)) return -3;
    R16(TM_STOP) = 0;
    R16(TM_BLKLEN) = (u16)n; R16(TM_BLKCNT) = 1;
    R16(TM_FIFO32_CNT) = F32_CLEAR | F32_EN; R16(TM_BLKLEN32) = (u16)n; R16(TM_BLKCNT32) = 1;
    u32 arg = (u32)write << 31 | (u32)fn << 28 | (incr ? 1u << 26 : 0) | (addr & 0x1FFFF) << 9 | (n == 512 ? 0 : n);
    if (tm_cmd(write ? CMD53W : CMD53R, arg)) return -1;
    if (resp & R5_ERRS) { R32(TM_STATUS) = 0; return -2; }
    u32 t0 = plat_ms();
    if (write) {
        while (R16(TM_FIFO32_CNT) & F32_NOT_EMPTY) {                 /* wait until the FIFO can take a block */
            if ((R32(TM_STATUS) & ST_ERRORS) || plat_ms() - t0 > 100) { last_status = R32(TM_STATUS); R32(TM_STATUS) = 0; return -1; }
        }
        for (u32 i = 0; i < n; i += 4) R32(TM_FIFO32) = buf[i] | buf[i + 1] << 8 | buf[i + 2] << 16 | (u32)buf[i + 3] << 24;
    } else {
        while (!(R16(TM_FIFO32_CNT) & F32_FULL)) {                   /* wait for the whole block */
            if ((R32(TM_STATUS) & ST_ERRORS) || plat_ms() - t0 > 100) { last_status = R32(TM_STATUS); R32(TM_STATUS) = 0; return -1; }
        }
        for (u32 i = 0; i < n; i += 4) { u32 v = R32(TM_FIFO32); buf[i] = (u8)v; buf[i + 1] = (u8)(v >> 8); buf[i + 2] = (u8)(v >> 16); buf[i + 3] = (u8)(v >> 24); }
    }
    if (wait_status(ST_DATA_END, 200)) { R32(TM_STATUS) = 0; return -1; }
    R32(TM_STATUS) = 0;
    return 0;
}
int sdio_read_ext(int fn, u32 addr, int incr, u8 *buf, u32 n) { return sdio_xfer(0, fn, addr, incr, buf, n); }

/* Fast mailbox transfers: whole 128-byte chunks per command. Falls back to
 * one byte per command if a fast transfer ever fails (or wifi_fast=0). */
static int fast_rd = 1, fast_wr = 1, fast_failed;   /* tested separately after the handshake */
static int f1w(u32 a, u8 v);
static int mbox_write_bytes(u32 a, const u8 *d, u32 n) {
    if (fast_wr) {
        u32 i = 0;
        for (; i < n; i += 128) if (sdio_xfer(1, 1, a + i, 1, (u8 *)d + i, n - i < 128 ? n - i : 128)) break;
        if (i >= n) return 0;
        fast_wr = 0; fast_failed = 1;                                 /* retry this one the slow way */
    }
    for (u32 i = 0; i < n; i++) if (f1w(a + i, d[i])) return -1;
    return 0;
}

/* ---------------- probe ---------------- */
static char line[64];
static void put(char *o, const char *s) { while (*o) o++; while ((*o++ = *s++)); }
static void hex(char *o, u32 v, int digits) {
    while (*o) o++;
    for (int i = digits - 1; i >= 0; i--) *o++ = "0123456789ABCDEF"[(v >> (i * 4)) & 15];
    *o = 0;
}
#define LOG(ok, ...) do { line[0] = 0; __VA_ARGS__; log(ok, line); } while (0)
#define FAIL(what) do { LOG(0, put(line, what); put(line, ": "); put(line, tm_err_name(last_status))); \
    LOG(0, put(line, "  status "); hex(line, last_status & ~(1u << 29), 8); put(line, " clk "); hex(line, R16(TM_CLK), 4)); return 0; } while (0)

static void parse_cis(u32 p, int fn, WifiInfo *info, void (*log)(int, const char *)) {
    for (int guard = 0; guard < 64; guard++) {
        u8 code = 0xFF, link = 0;
        if (rd8(0, p, &code) || code == 0xFF) return;
        if (rd8(0, p + 1, &link)) return;
        if (code == 0x20 && link >= 4) {        /* MANFID */
            u8 b[4]; for (int i = 0; i < 4; i++) rd8(0, p + 2 + i, &b[i]);
            u16 m = b[0] | b[1] << 8, c = b[2] | b[3] << 8;
            if (fn == 0) { info->vendor = m; info->product = c; }
            LOG(1, put(line, fn ? "F1 CIS  vendor " : "CIS     vendor "); hex(line, m, 4); put(line, "  product "); hex(line, c, 4));
        } else if (code == 0x22 && link >= 4 && fn == 0) {   /* FUNCE (function 0) */
            u8 lo = 0, hi = 0, sp = 0; rd8(0, p + 3, &lo); rd8(0, p + 4, &hi); rd8(0, p + 5, &sp);
            info->max_block = lo | hi << 8;
            LOG(1, put(line, "FUNCE   max block "); hex(line, info->max_block, 4); put(line, "  speed code "); hex(line, sp, 2));
        }
        p += 2 + link;
    }
}

extern int wifi_fast_allowed(void);
int wifi_fast_mode(void) { return (fast_rd ? 1 : 0) | (fast_wr ? 2 : 0); }
int wifi_probe(WifiInfo *info, void (*log)(int ok, const char *msg)) {
    info->vendor = info->product = info->max_block = 0; info->functions = 0; info->stage = 0;
    bus_up = 0;

    /* 1. module power-up */
    R8(CFG11_WIFI_POWER) = 1;
    R16(GPIO2_DAT2) = 0;                                       /* select SDIO Wi-Fi */
    R16(GPIO3_DAT2) &= ~WIFI_RESET_PIN; plat_sleep_ms(5);      /* assert reset */
    R16(GPIO3_DAT2) |= WIFI_RESET_PIN;                         /* release reset */
    mcu_write(MCU_WIFI_LED, 1);
    plat_sleep_ms(2);
    u16 g = R16(GPIO3_DAT2);
    LOG(g & WIFI_RESET_PIN, put(line, "Module powered, reset released (GPIO "); hex(line, g, 4); put(line, ")"));
    info->stage = 1;

    /* 2. host controller + 74 init clocks */
    tm_init();
    plat_sleep_ms(2);
    LOG(1, put(line, "SDIO host ready at 262 kHz"));

    /* 3. card identification */
    tm_cmd(CMD0, 0);                                           /* no response expected for SDIO */
    u32 ocr = 0; int tries;
    for (tries = 0; tries < 200; tries++) {
        if (tm_cmd(CMD5, 1u << 20)) FAIL("CMD5");   /* 3.2-3.3 V */
        ocr = resp;
        if (ocr & (1u << 31)) break;
        plat_sleep_ms(5);
    }
    if (!(ocr & (1u << 31))) { LOG(0, put(line, "CMD5: card never became ready, OCR "); hex(line, ocr, 8)); return 0; }
    info->functions = (ocr >> 28) & 7;
    LOG(1, put(line, "CMD5    OCR "); hex(line, ocr, 8); put(line, "  functions "); hex(line, info->functions, 1));
    info->stage = 2;

    if (tm_cmd(CMD3, 0)) FAIL("CMD3 (SEND_RELATIVE_ADDR)");
    rca = (u16)(resp >> 16);
    R16(TM_CLK) = CLK_EN | CLK_DIV4;
    if (tm_cmd(CMD7, (u32)rca << 16)) FAIL("CMD7 (SELECT_CARD)");
    LOG(1, put(line, "CMD3/7  RCA "); hex(line, rca, 4); put(line, ", selected, 16.8 MHz"));
    info->stage = 3;
    bus_up = 1;

    /* 4. CCCR */
    u8 rev = 0, cap = 0, c0 = 0, c1 = 0, c2 = 0;
    if (rd8(0, 0x00, &rev) || rd8(0, 0x08, &cap)) FAIL("CMD52 read CCCR");
    LOG(1, put(line, "CCCR    rev "); hex(line, rev, 2); put(line, "  caps "); hex(line, cap, 2));
    if (wr8(0, 0x07, 0x82)) FAIL("CMD52 set 4-bit bus");      /* 4-bit, card-detect pull-up off */
    R16(TM_OPTION) = OPT_BASE;
    u8 bw = 0; rd8(0, 0x07, &bw);
    LOG((bw & 3) == 2, put(line, "Bus width 4-bit (CCCR 07 = "); hex(line, bw, 2); put(line, ")"));
    info->stage = 4;

    /* 5. CIS: identify the chip */
    rd8(0, 0x09, &c0); rd8(0, 0x0A, &c1); rd8(0, 0x0B, &c2);
    u32 cis = c0 | c1 << 8 | (u32)c2 << 16;
    LOG(1, put(line, "CIS pointer "); hex(line, cis, 6));
    parse_cis(cis, 0, info, log);
    if (info->vendor == 0x0271) LOG(1, put(line, "Atheros wireless chip identified"));
    else LOG(0, put(line, "Unexpected vendor (Atheros is 0271)"));
    info->stage = 5;

    /* 6. function 1 (mailbox interface) */
    u8 f1if = 0; rd8(0, 0x100, &f1if);
    rd8(0, 0x109, &c0); rd8(0, 0x10A, &c1); rd8(0, 0x10B, &c2);
    u32 f1cis = c0 | c1 << 8 | (u32)c2 << 16;
    LOG(1, put(line, "F1 FBR  interface "); hex(line, f1if & 0xF, 1); put(line, "  CIS "); hex(line, f1cis, 6));
    parse_cis(f1cis, 1, info, log);
    if (wr8(0, 0x110, 128) || wr8(0, 0x111, 0)) FAIL("set F1 block size");
    if (wr8(0, 0x02, 0x02)) FAIL("enable function 1");
    u8 rdy = 0; u32 t0 = plat_ms();
    while (!(rdy & 2) && plat_ms() - t0 < 200) { rd8(0, 0x03, &rdy); plat_sleep_ms(1); }
    if (!(rdy & 2)) { LOG(0, put(line, "Function 1 not ready after 200 ms")); return 0; }
    LOG(1, put(line, "Function 1 enabled and ready, block 128"));
    info->stage = 6;

    /* 7. cross-check CMD53 against CMD52 on the CIS bytes */
    u8 a[16], b = 0; int same = 1;
    if (sdio_read_ext(0, cis & ~3u, 1, a, 16)) { fast_rd = fast_wr = 0; LOG(0, put(line, "CMD53 read failed: "); put(line, tm_err_name(last_status))); LOG(1, put(line, "Fast transfers: off (byte mode)")); return 1; }
    cis &= ~3u;
    for (int i = 0; i < 16; i++) { rd8(0, cis + i, &b); if (b != a[i]) same = 0; }
    LOG(same, put(line, same ? "CMD53 block read matches CMD52" : "CMD53 data differs from CMD52"));
    if (same) info->stage = 7;
    fast_rd = fast_wr = same && wifi_fast_allowed();
    fast_failed = 0;
    LOG(1, put(line, fast_rd ? "Block transfers available (tested after firmware)" : "Fast transfers: off (byte mode)"));
    LOG(1, put(line, "Next: BMI firmware upload (not yet built)"));
    return 1;
}

int wifi_is_connected(void) { return connected; }
int wifi_is_ready(void) { return wmi_ok; }
void wifi_off(void) {
    wmi_ok = 0; connected = 0;
    if (bus_up) wr8(0, 0x06, 1u << 3);                         /* CCCR I/O reset */
    R16(TM_CLK) = 0;
    R16(GPIO3_DAT2) &= ~WIFI_RESET_PIN;
    mcu_write(MCU_WIFI_LED, 0);
    R8(CFG11_WIFI_POWER) = 0;
    bus_up = 0;
}

/* =====================================================================
 * Firmware upload over BMI (the Atheros ROM bootloader protocol).
 *
 * Function-1 registers used (Atheros AR6k host interface):
 *   0x0FF            mailbox 0, end-of-message byte (commands/data)
 *   0x405            RX lookahead valid (bit 0: a reply is waiting)
 *   0x474/0x478/0x47C window data / write address / read address
 * Step order follows the MIT-licensed dsiwifi project (Max Thomas) and the
 * Linux ath6kl driver; this is an independent implementation.
 * ===================================================================== */
#include "../common/wififw.h"
#include "../common/crypto.h"
static int memcmp_(const u8 *a, const u8 *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return a[i] - b[i]; return 0; }

#define F1_MBOX_EOM       0x0FF
#define F1_RX_LOOKAHEAD_V 0x405
#define F1_WIN_DATA       0x474
#define F1_WIN_WRITE      0x478
#define F1_WIN_READ       0x47C
#define AR601X_HOST_INTEREST 0x00520000
#define CHIP_AR6014       0x0D000001
#define CHIP_AR6013       0x0D000000

#define BMI_DONE            0x1
#define BMI_WRITE_MEMORY    0x3
#define BMI_EXECUTE         0x4
#define BMI_READ_SOC_REG    0x6
#define BMI_WRITE_SOC_REG   0x7
#define BMI_GET_TARGET_ID   0x8
#define BMI_LZ_STREAM_START 0xD
#define BMI_LZ_DATA         0xE

static int f1w(u32 a, u8 v) { return sdio_rw_direct(1, 1, a, v, 0); }
static int f1r(u32 a, u8 *v) { return sdio_rw_direct(0, 1, a, 0, v); }
static int f1w32(u32 a, u32 v) {          /* MSB first: the low byte write triggers the action */
    return f1w(a + 3, (u8)(v >> 24)) | f1w(a + 2, (u8)(v >> 16)) | f1w(a + 1, (u8)(v >> 8)) | f1w(a, (u8)v);
}
static int f1r32(u32 a, u32 *v) {
    u8 b[4]; int e = 0; for (int i = 0; i < 4; i++) e |= f1r(a + i, &b[i]);
    *v = b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; return e;
}
static int win_rd(u32 addr, u32 *v) { return f1w32(F1_WIN_READ, addr) | f1r32(F1_WIN_DATA, v); }
static int win_wr(u32 addr, u32 v) { return f1w32(F1_WIN_DATA, v) | f1w32(F1_WIN_WRITE, addr); }
static int mb_put32(u32 v) { int e = 0; for (int i = 0; i < 4; i++, v >>= 8) e |= f1w(F1_MBOX_EOM, (u8)v); return e; }
static int mb_get32(u32 *v, u32 timeout_ms) {
    u32 t0 = plat_ms(); u8 s = 0;
    while (!(s & 1)) { if (f1r(F1_RX_LOOKAHEAD_V, &s)) return -1; if (plat_ms() - t0 > timeout_ms) return -2; }
    u8 b[4]; for (int i = 0; i < 4; i++) if (f1r(F1_MBOX_EOM, &b[i])) return -1;
    *v = b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; return 0;
}
static int mb_put_bytes(const u8 *d, u32 n) {
    u32 r = (n + 3) & ~3u; int e = 0;
    for (u32 i = 0; i < r; i++) e |= f1w(F1_MBOX_EOM, i < n ? d[i] : 0);
    return e;
}
static int bmi_target_id(u32 *ver) {
    if (mb_put32(BMI_GET_TARGET_ID)) return -1;
    u32 v; if (mb_get32(&v, 300)) return -2;
    if (v == 0xFFFFFFFF) {                               /* extended reply: length, version, more words */
        u32 len; if (mb_get32(&len, 300)) return -2;
        if (mb_get32(&v, 300)) return -2;
        for (u32 i = 2; i < len / 4; i++) { u32 x; mb_get32(&x, 300); }
    }
    *ver = v; return 0;
}
static int bmi_rreg(u32 a, u32 *v) { if (mb_put32(BMI_READ_SOC_REG) || mb_put32(a)) return -1; return mb_get32(v, 300); }
static int bmi_wreg(u32 a, u32 v) { return mb_put32(BMI_WRITE_SOC_REG) | mb_put32(a) | mb_put32(v); }
static int bmi_write(u32 addr, const u8 *d, u32 n) {
    for (u32 i = 0; i < n; i += 0x1F0) {
        u32 k = n - i < 0x1F0 ? n - i : 0x1F0;
        if (mb_put32(BMI_WRITE_MEMORY) || mb_put32(addr + i) || mb_put32((k + 3) & ~3u) || mb_put_bytes(d + i, k)) return -1;
    }
    return 0;
}
static int bmi_lz(u32 addr, const u8 *d, u32 n) {
    if (mb_put32(BMI_LZ_STREAM_START) || mb_put32(addr)) return -1;
    for (u32 i = 0; i < n; i += 0x1F8) {
        u32 k = n - i < 0x1F8 ? n - i : 0x1F8;
        if (mb_put32(BMI_LZ_DATA) || mb_put32((k + 3) & ~3u) || mb_put_bytes(d + i, k)) return -1;
    }
    return mb_put32(BMI_LZ_STREAM_START) | mb_put32(0);  /* close the stream (flushes target caches) */
}

/* ---------------- HTC / WMI: the running firmware's message channel ----------------
 * Mailbox packets (DSi/3DS Atheros firmware):
 *   u8 type (0 = HTC control, 1 = WMI control, 2+ = data), u8 ack flag,
 *   u16 length, u16 spare, then u16 command ID and the payload;
 *   padded to a multiple of 0x80 bytes. The next header can be previewed at 0x408.
 * Facts from the MIT-licensed dsiwifi project; independent implementation. */
#define F1_HOST_INT_STATUS 0x400
#define F1_RX_LOOKAHEAD0   0x408
#define F1_INT_ENABLE      0x418
#define PKT_HTC 0
#define PKT_WMI 1
#define HTC_READY 1
#define HTC_CONN_SVC 2
#define HTC_SETUP_COMPLETE 4
#define WMI_READY_EVENT 0x1001

static u8 pkt[0x800];
static u8 own_mac[6];
static const u8 *raw_payload; static u16 raw_len;        /* last packet's payload (after the 6-byte header) */
static int pkt_recv(u8 *type, u16 *cmd, u8 **data, u16 *dlen, u32 timeout_ms) {
    u32 t0 = plat_ms(); u8 st = 0;
    while (!(st & 1)) { if (f1r(F1_HOST_INT_STATUS, &st)) return -1; if (plat_ms() - t0 > timeout_ms) return -2; }
    u32 h; if (f1r32(F1_RX_LOOKAHEAD0, &h)) return -1;
    u16 len = (u16)(h >> 16); u32 full = (len + 6 + 0x7F) & ~0x7Fu;
    if (len < 2 || full > sizeof pkt) return -3;
    int done = 0;
    if (fast_rd) {                                    /* whole packet in 128-byte chunks, ending on the EOM address */
        u32 a = 0x4000 - full, i = 0;
        for (; i < full; i += 128) if (sdio_xfer(0, 1, a + i, 1, pkt + i, 128)) break;
        if (i >= full) done = 1; else { fast_rd = 0; fast_failed = 1; return -1; }
    }
    if (!done) for (u32 i = 0; i < full; i++) {
        t0 = plat_ms(); st = 0;
        while (!(st & 1)) { if (f1r(F1_HOST_INT_STATUS, &st)) return -1; if (plat_ms() - t0 > 200) return -4; }
        if (f1r(F1_MBOX_EOM, &pkt[i])) return -1;
    }
    u8 ack = ((h >> 8) & 0xFF) ? pkt[4] : 0;
    if (ack > len - 2) ack = 0;
    *type = (u8)h; *cmd = (u16)(pkt[6] | pkt[7] << 8); *data = pkt + 8; *dlen = (u16)(len - ack - 2);
    raw_payload = pkt + 6; raw_len = (u16)(len - ack);
    return 0;
}
static int pkt_send(u8 type, u16 cmd, const u8 *data, u16 n) {
    static u8 out[0x80];
    u16 len = (u16)(n + 2); u32 full = (len + 6 + 0x7F) & ~0x7Fu;
    if (full > sizeof out) return -1;
    memset(out, 0, sizeof out);
    out[0] = type; out[1] = 0; out[2] = (u8)len; out[3] = (u8)(len >> 8);
    out[6] = (u8)cmd; out[7] = (u8)(cmd >> 8);
    for (u16 i = 0; i < n; i++) out[8 + i] = data[i];
    u32 a = 0x4000 - full;                            /* the last byte lands on the end-of-message address */
    return mbox_write_bytes(a, out, full);
}

#define REQACK 1
#define WMI_SET_SCAN_PARAMS     0x0008
#define WMI_SET_BSS_FILTER      0x0009
#define WMI_SET_PROBED_SSID     0x000A
#define WMI_GET_CHANNEL_LIST    0x000E
#define WMI_SET_CHANNEL_PARAMS  0x0011
#define WMI_START_SCAN          0x0007
#define WMI_ERROR_REPORT_MASK   0x0022
#define WMI_WMIX                0x002E
#define WMI_SET_HEARTBEAT       0x0047
#define WMI_BSS_INFO_EVENT      0x1004
#define WMI_CMD_ERROR_EVENT     0x1005
#define WMI_REG_DOMAIN_EVENT    0x1006
#define WMI_SCAN_COMPLETE_EVENT 0x100A


static int mbox_send(u8 type, u8 ack, u16 spare, const u8 *payload, u16 n) {
    static u8 out[0x800];
    u32 full = (n + 6 + 0x7Fu) & ~0x7Fu;
    if (full > sizeof out) return -1;
    memset(out, 0, full);
    out[0] = type; out[1] = ack; out[2] = (u8)n; out[3] = (u8)(n >> 8); out[4] = (u8)spare; out[5] = (u8)(spare >> 8);
    for (u16 i = 0; i < n; i++) out[6 + i] = payload[i];
    u32 a = 0x4000 - full;                            /* last byte on the end-of-message address */
    return mbox_write_bytes(a, out, full);
}
static int wmi_send_sp(u16 cmd, const void *data, u16 n, u16 spare) {
    static u8 p[0x1F0];
    if (n + 2u > sizeof p) return -1;
    p[0] = (u8)cmd; p[1] = (u8)(cmd >> 8);
    for (u16 i = 0; i < n; i++) p[2 + i] = ((const u8 *)data)[i];
    return mbox_send(PKT_WMI, REQACK, spare, p, (u16)(n + 2));
}
static int wmi_send(u16 cmd, const void *data, u16 n) { return wmi_send_sp(cmd, data, n, 0); }
static void put16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, (u16)v); put16(p + 2, (u16)(v >> 16)); }

/* Ask the firmware for its channel list and check a well-formed reply comes back. */
static int wmi_send(u16 cmd, const void *data, u16 n);
static int chanlist_roundtrip(void) {
    if (wmi_send(0x000E, 0, 0)) return 0;
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < 800) {
        u8 ty; u16 cm, n; u8 *d;
        if (pkt_recv(&ty, &cm, &d, &n, 100)) continue;
        if (ty == PKT_WMI && cm == 0x000E && n >= 4 && d[1] >= 1 && d[1] <= 32) {
            u16 f = (u16)(d[2] | d[3] << 8);
            return f >= 2400 && f <= 6000;                       /* first channel must be a real frequency */
        }
    }
    return 0;
}
static void fast_selftest(void (*log)(int, const char *)) {
    int want_r = fast_rd, want_w = fast_wr;
    if (!want_r && !want_w) { LOG(1, put(line, "Fast transfers: off (byte mode)")); return; }
    fast_wr = 0;                                                  /* 1: slow send, fast receive */
    int r_ok = want_r && chanlist_roundtrip();
    fast_rd = r_ok;
    fast_wr = want_w;                                             /* 2: fast send */
    int w_ok = want_w && chanlist_roundtrip();
    if (!w_ok) { fast_wr = 0; if (!chanlist_roundtrip()) fast_rd = 0; }   /* make sure the slow path still answers */
    fast_failed = 0;
    LOG(r_ok, put(line, r_ok ? "Fast receive: on" : "Fast receive: off (failed test)"));
    LOG(w_ok, put(line, w_ok ? "Fast send: on" : "Fast send: off (failed test)"));
}

static int wifi_handshake(void (*log)(int, const char *)) {
    u8 type; u16 cmd, n; u8 *d;
    int e = pkt_recv(&type, &cmd, &d, &n, 2000);
    if (e) { LOG(0, put(line, e == -2 ? "No message from firmware (timeout)" : "Mailbox read error")); return 0; }
    if (type != PKT_HTC || cmd != HTC_READY) { LOG(0, put(line, "Unexpected first message "); hex(line, type, 2); put(line, "/"); hex(line, cmd, 4)); return 0; }
    LOG(1, put(line, "HTC ready, credits "); hex(line, n >= 2 ? d[0] | d[1] << 8 : 0, 4); put(line, " size "); hex(line, n >= 4 ? d[2] | d[3] << 8 : 0, 4));

    /* connect the WMI control service and the four data priorities */
    static const u8 svc[5][6] = { {0x00, 0x01, 0x00, 0, 0, 0}, {0x01, 0x01, 0x05, 0, 0, 0}, {0x02, 0x01, 0x05, 0, 0, 0},
                                  {0x03, 0x01, 0x05, 0, 0, 0}, {0x04, 0x01, 0x05, 0, 0, 0} };
    int connected = 0;
    for (int i = 0; i < 5; i++) {
        if (pkt_send(PKT_HTC, HTC_CONN_SVC, svc[i], 6)) { LOG(0, put(line, "Service request failed")); return 0; }
        if (pkt_recv(&type, &cmd, &d, &n, 1000) == 0) connected++;
    }
    LOG(connected == 5, put(line, "Services connected: "); hex(line, connected, 1); put(line, "/5"));
    if (pkt_send(PKT_HTC, HTC_SETUP_COMPLETE, 0, 0)) { LOG(0, put(line, "Setup-complete failed")); return 0; }
    f1w32(F1_INT_ENABLE, 0x010300D1);

    for (int tries = 0; tries < 12; tries++) {
        e = pkt_recv(&type, &cmd, &d, &n, 3000);
        if (e) { LOG(0, put(line, e == -2 ? "No WMI ready event (timeout)" : "No WMI ready event (read error)")); return 0; }
        if (type == PKT_WMI && cmd == WMI_READY_EVENT && n >= 6) {
            memcpy(own_mac, d, 6);
            LOG(1, put(line, "WMI READY  MAC ");
                for (int i = 0; i < 6; i++) { hex(line, d[i], 2); if (i < 5) put(line, ":"); });
            /* the firmware follows up with its regulatory domain; then configure scanning */
            u32 t0 = plat_ms();
            while (plat_ms() - t0 < 1500) {
                if (pkt_recv(&type, &cmd, &d, &n, 300)) continue;
                if (type == PKT_WMI && cmd == WMI_REG_DOMAIN_EVENT) {
                    LOG(1, put(line, "Regulatory domain "); hex(line, n >= 4 ? d[0] | d[1] << 8 | d[2] << 16 | (u32)d[3] << 24 : 0, 8));
                    break;
                }
            }
            u32 a = 0; win_rd(AR601X_HOST_INTEREST, &a);
            if (a) win_wr(a, 3);                              /* WMI protocol version */
            u8 sp[20]; memset(sp, 0, sizeof sp);
            put16(sp, 0xFFFF); put16(sp + 2, 0xFFFF); put16(sp + 4, 0xFFFF); put16(sp + 6, 20); put16(sp + 8, 50); sp[10] = 3;
            wmi_send(WMI_SET_SCAN_PARAMS, sp, sizeof sp);
            u8 dbg[12]; put32(dbg, 0x2009); put32(dbg + 4, 0xFFFFFFFF); put32(dbg + 8, 0);   /* debug log off */
            wmi_send(WMI_WMIX, dbg, sizeof dbg);
            wmi_ok = 1;
            fast_selftest(log);
            return 1;
        }
        LOG(1, put(line, "  message type "); hex(line, type, 2); put(line, " id "); hex(line, cmd, 4));
    }
    LOG(0, put(line, "WMI ready event never arrived"));
    return 0;
}

/* ---------------- scanning ---------------- */
static WifiNet *scan_out; static int scan_n, scan_max, scan_done;
static u16 chan_mhz[32]; static int chan_count;

static void add_bss(const u8 *d, u16 n) {
    if (n < 0x1C) return;
    u16 mhz = (u16)(d[0] | d[1] << 8); u8 snr = d[3]; s8 rssi = (s8)d[4];
    const u8 *bssid = d + 6, *body = d + 16;
    u16 cap = (u16)(body[10] | body[11] << 8);
    const u8 *ie = body + 12; int left = (int)n - 16 - 12;
    WifiNet w; memset(&w, 0, sizeof w);
    int rsn = 0, wpa = 0; u8 grp = 4, ccmp = 0;
    while (left >= 2) {
        u8 id = ie[0], l = ie[1];
        if (l + 2 > left) break;
        if (id == 0) { int k = l > 32 ? 32 : l; for (int i = 0; i < k; i++) w.ssid[i] = (ie[2 + i] >= 32 && ie[2 + i] < 127) ? (char)ie[2 + i] : '?'; w.ssid[k] = 0; }
        else if (id == 0x30 && l >= 8) {
            rsn = 1; grp = ie[2 + 2 + 3];
            u16 np = (u16)(ie[8] | ie[9] << 8);
            for (u16 k = 0; k < np && 10 + 4 * k + 3 < 2 + l; k++) if (ie[10 + 4 * k + 3] == 4) ccmp = 1;
        }
        else if (id == 0xDD && l >= 4 && ie[2] == 0x00 && ie[3] == 0x50 && ie[4] == 0xF2 && ie[5] == 1) wpa = 1;
        ie += 2 + l; left -= 2 + l;
    }
    w.sec = rsn ? (ccmp ? SEC_WPA2 : SEC_WPA) : wpa ? SEC_WPA : (cap & 0x10) ? SEC_WEP : SEC_OPEN;
    w.mhz = mhz; w.grp = grp; w.ccmp = ccmp;
    memcpy(w.bssid, bssid, 6); w.snr = snr; w.rssi = rssi;
    w.channel = mhz == 2484 ? 14 : mhz >= 2412 && mhz < 2484 ? (u8)((mhz - 2407) / 5) : mhz > 5000 ? (u8)((mhz - 5000) / 5) : 0;
    for (int i = 0; i < scan_n; i++)                          /* same access point seen again */
        if (!memcmp_(scan_out[i].bssid, w.bssid, 6)) { if (snr > scan_out[i].snr) { scan_out[i].snr = snr; scan_out[i].rssi = rssi; } if (!scan_out[i].ssid[0]) memcpy(scan_out[i].ssid, w.ssid, 33); return; }
    if (scan_n < scan_max) { scan_out[scan_n++] = w; return; }
    int low = 0; for (int i = 1; i < scan_n; i++) if (scan_out[i].snr < scan_out[low].snr) low = i;      /* full: the weakest goes */
    if (scan_n && w.snr > scan_out[low].snr) scan_out[low] = w;
}
/* read and dispatch incoming packets for up to ms milliseconds (or until scan complete) */
static void pump(u32 ms, int stop_on_scan_done, void (*log)(int, const char *)) {
    u32 t0 = plat_ms(); u8 type; u16 cmd, n; u8 *d;
    while (plat_ms() - t0 < ms) {
        if (pkt_recv(&type, &cmd, &d, &n, 20)) continue;
        if (type != PKT_WMI) continue;
        if (cmd == WMI_BSS_INFO_EVENT) add_bss(d, n);
        else if (cmd == WMI_SCAN_COMPLETE_EVENT) { scan_done = 1; if (stop_on_scan_done) return; }
        else if (cmd == WMI_GET_CHANNEL_LIST && n >= 2) {
            chan_count = d[1] > 32 ? 32 : d[1];
            for (int i = 0; i < chan_count && 2 + i * 2 + 1 < n; i++) chan_mhz[i] = (u16)(d[2 + i * 2] | d[3 + i * 2] << 8);
        } else if (cmd == WMI_CMD_ERROR_EVENT && log) {
            LOG(0, put(line, "  firmware rejected command "); hex(line, n >= 2 ? d[0] | d[1] << 8 : 0, 4));
        }
    }
}
static int scan_internal(WifiNet *out, int max, int passes, void (*log)(int, const char *));
int wifi_scan(WifiNet *out, int max, void (*log)(int, const char *)) { return scan_internal(out, max, 2, log); }
static int scan_internal(WifiNet *out, int max, int passes, void (*log)(int, const char *)) {
    if (!wmi_ok) { LOG(0, put(line, "Firmware not ready: press Firmware first")); return -1; }
    scan_out = out; scan_n = 0; scan_max = max; chan_count = 0;
    u8 b[36];
    put32(b, 0x7F);  wmi_send(WMI_ERROR_REPORT_MASK, b, 4);
    put32(b, 0);     wmi_send(WMI_SET_HEARTBEAT, b, 4);      /* Type4 firmware: no heartbeat */
    wmi_send(WMI_GET_CHANNEL_LIST, 0, 0);
    pump(300, 0, log);
    if (!chan_count) {                                        /* fall back to the 2.4 GHz channels */
        LOG(0, put(line, "No channel list; using channels 1-13"));
        for (int i = 0; i < 13; i++) chan_mhz[i] = (u16)(2412 + 5 * i);
        chan_count = 13;
    } else if (passes > 1) LOG(1, put(line, "Channel list: "); hex(line, chan_count, 2); put(line, " channels"));
    memset(b, 0, 8); wmi_send(WMI_SET_BSS_FILTER, b, 8);
    memset(b, 0, 35); wmi_send(WMI_SET_PROBED_SSID, b, 35);   /* any network */
    pump(50, 0, log);

    for (int pass = 0; pass < passes; pass++) {
        for (int c = 0; c < chan_count; c++) {
            u8 cp[6] = { 0, 0, 3, 1, 0, 0 }; put16(cp + 4, chan_mhz[c]);
            wmi_send(WMI_SET_CHANNEL_PARAMS, cp, 6);
            u8 sp[20]; memset(sp, 0, sizeof sp);
            put16(sp, 0xFFFF); put16(sp + 2, 0xFFFF); put16(sp + 4, 0xFFFF); put16(sp + 6, 20); put16(sp + 8, 50); sp[10] = 3; sp[11] = 1;
            wmi_send(WMI_SET_SCAN_PARAMS, sp, sizeof sp);
            memset(b, 0, 8); b[0] = 1; wmi_send(WMI_SET_BSS_FILTER, b, 8);
            u8 ss[20]; memset(ss, 0, sizeof ss); put32(ss + 8, 20);
            wmi_send(WMI_START_SCAN, ss, sizeof ss);
            scan_done = 0;
            pump(400, 1, log);
        }
        if (passes > 1) LOG(1, put(line, "Pass "); hex(line, pass + 1, 1); put(line, ": "); hex(line, scan_n, 2); put(line, " networks so far"));
    }
    memset(b, 0, 8); wmi_send(WMI_SET_BSS_FILTER, b, 8);
    /* strongest first */
    for (int i = 1; i < scan_n; i++) { WifiNet t = out[i]; int j = i - 1; while (j >= 0 && out[j].snr < t.snr) { out[j + 1] = out[j]; j--; } out[j + 1] = t; }
    return scan_n;
}

/* ---------------- connecting (WPA2-PSK / open) ---------------- */
#include "../common/wpa.h"
#define WMI_CONNECT_CMD        0x0001
#define WMI_DISCONNECT_CMD     0x0003
#define WMI_DELETE_BAD_AP      0x001F
/* Forget any association and the firmware's "bad AP" list (a failed join marks
 * the router bad, and later joins then report "no network"). */
static void clear_join_state(void) {
    u8 z[4] = { 0, 0, 0, 0 };
    wmi_send(WMI_DISCONNECT_CMD, z, 4);
    wmi_send(WMI_DELETE_BAD_AP, z, 1);
    u32 tq = plat_ms(); while (plat_ms() - tq < 300) { u8 ty; u16 cm, l2; u8 *dd; pkt_recv(&ty, &cm, &dd, &l2, 50); }
}
#define WMI_SYNCHRONIZE        0x0004
#define WMI_CREATE_PSTREAM     0x0005
#define WMI_SET_DISCONNECT_TO  0x000D
#define WMI_SET_POWER_MODE     0x0012
#define WMI_ADD_CIPHER_KEY     0x0016
#define WMI_SET_KEEPALIVE      0x003D
#define WMI_SET_WSC_STATUS     0x0041
#define WMI_CONNECT_EVENT      0x1002
#define WMI_DISCONNECT_EVENT   0x1003
static Wpa wpa;

static void random32(u8 out[32]) {                         /* timer jitter, I2C/SDIO timing and the PMK, hashed */
    static u8 pool[20]; static u32 ctr;
    for (int r = 0; r < 2; r++) {
        u8 buf[20 + 32 + 12];
        memcpy(buf, pool, 20); memcpy(buf + 20, wpa.pmk, 32);
        u32 t = *(vu32 *)0x17E00604, m = plat_ms(); ctr++;
        memcpy(buf + 52, &t, 4); memcpy(buf + 56, &m, 4); memcpy(buf + 60, &ctr, 4);
        sha1(buf, sizeof buf, pool);
        memcpy(out + r * 16, pool, 16);
        for (volatile int k = 0; k < (int)(t & 255); k++) {}
    }
}
static int send_eapol(const u8 *e, u32 n) {
    static u8 f[0x180];
    if (n + 24 > sizeof f) return -1;
    f[0] = 0x00; f[1] = 0x1C;
    memcpy(f + 2, wpa.ap, 6); memcpy(f + 8, own_mac, 6);
    u16 l = (u16)(n + 8); f[14] = (u8)(l >> 8); f[15] = (u8)l;
    static const u8 snap[8] = { 0xAA, 0xAA, 0x03, 0, 0, 0, 0x88, 0x8E };
    memcpy(f + 16, snap, 8); memcpy(f + 24, e, n);
    return mbox_send(2, 0, 0, f, (u16)(n + 24));
}
static void add_key(u8 idx, u8 type, u8 usage, const u8 *key, u8 klen, const u8 *rsc) {
    u8 p[45]; memset(p, 0, sizeof p);
    p[0] = idx; p[1] = type; p[2] = usage; p[3] = klen;
    if (rsc) memcpy(p + 4, rsc, 8);
    if (klen <= 16) memcpy(p + 12, key, klen);
    else { memcpy(p + 12, key, 16); memcpy(p + 28, key + 24, 8); memcpy(p + 36, key + 16, 8); }  /* TKIP: swap MIC keys */
    p[44] = 3;
    wmi_send(WMI_ADD_CIPHER_KEY, p, sizeof p);
}
static void after_handshake(int wpa2) {
    u8 one = 1; u8 dummy[2] = { 0x00, 0x02 };
    wmi_send(WMI_SYNCHRONIZE, &one, 1);
    mbox_send(2, 0, 0, dummy, 2); mbox_send(2, 0, 0, dummy, 2);
    if (wpa2) {
        add_key(0, 4, 0, wpa.tk, 16, 0);                                       /* pairwise, CCMP */
        add_key(wpa.gtk_idx, wpa.group_suite == 2 ? 3 : 4, 1, wpa.gtk, wpa.group_suite == 2 ? 32 : 16, wpa.rsc);
    }
    wmi_send(WMI_SYNCHRONIZE, &one, 1);
}
static const char *reason_text(u8 r) {
    switch (r) { case 1: return "no network"; case 2: return "lost link"; case 3: return "disconnected"; case 4: return "AP rejected (assoc)";
                 case 5: return "auth failed"; case 6: return "no resources"; case 8: return "key exchange failed"; case 9: return "AP disconnected us"; }
    return "unknown";
}

static WifiNet found[48]; static int found_n; static u32 found_at;      /* the last quick look around */
int wifi_scan_quick(WifiNet *out, int max, void (*log)(int, const char *)) {
    if (!found_at || plat_ms() - found_at > 4000) return scan_internal(out, max, 1, log);
    int k = found_n < max ? found_n : max; if (k > 0) memcpy(out, found, (u32)k * sizeof *out); return k;      /* a join has just looked */
}
/* Find the access point again (it may have changed channel). Updates n; 1 = found. */
static int rescan_for(WifiNet *n, void (*log)(int, const char *)) {
    LOG(1, put(line, "Looking for the network again..."));
    int k = scan_internal(found, 48, 1, log); found_n = k; found_at = plat_ms() | 1;
    int best = -1;
    for (int i = 0; i < k; i++) if (!memcmp_(found[i].bssid, n->bssid, 6)) best = i;               /* same router */
    if (best < 0) for (int i = 0; i < k; i++)                                                        /* same name */
        if (!memcmp_((const u8 *)found[i].ssid, (const u8 *)n->ssid, 33) && found[i].sec == n->sec && (best < 0 || found[i].snr > found[best].snr)) best = i;
    if (best < 0) { LOG(0, put(line, "Network not found nearby")); return 0; }
    int moved = found[best].mhz != n->mhz, other = memcmp_(found[best].bssid, n->bssid, 6) != 0;
    n->mhz = found[best].mhz; n->channel = found[best].channel; n->grp = found[best].grp; memcpy(n->bssid, found[best].bssid, 6);
    LOG(1, put(line, other ? "Found another access point on ch " : moved ? "Network moved to channel " : "Still on channel ");
        { char t[4]; t[0] = (char)('0' + n->channel / 10); t[1] = (char)('0' + n->channel % 10); t[2] = 0; put(line, n->channel < 10 ? t + 1 : t); });
    return 1;
}

void wifi_pmk(u8 out[32]) { memcpy(out, wpa.pmk, 32); }
int wifi_connect(WifiNet *n, const char *pass, void (*log)(int, const char *)) {
    int rescans = 0;
    if (!wmi_ok) { LOG(0, put(line, "Firmware not ready: press Firmware first")); return 0; }
    int wpa2 = n->sec == SEC_WPA2;
    connected = 0;
    if (wpa2) {
        u32 t0 = plat_ms();
        wpa_setup(&wpa, pass, n->ssid, own_mac, n->bssid, n->grp == 2 ? 2 : 4);
        LOG(1, put(line, "Network key derived ("); hex(line, plat_ms() - t0, 4); put(line, " ms)"));
    } else { memset(&wpa, 0, sizeof wpa); memcpy(wpa.ap, n->bssid, 6); memcpy(wpa.own, own_mac, 6); }

    u8 b[64];
start:
    memcpy(wpa.ap, n->bssid, 6);
    clear_join_state();                                                                  /* old association, bad-AP list */
    memset(b, 0, 8); b[0] = 4; wmi_send(WMI_SET_BSS_FILTER, b, 8);                     /* current BSS beacons */
    u8 sp[20]; memset(sp, 0, sizeof sp);
    put16(sp, 0xFFFF); put16(sp + 2, 0xFFFF); put16(sp + 4, 0xFFFF); put16(sp + 6, 200); put16(sp + 8, 200); sp[10] = 3; sp[11] = 5; put16(sp + 12, 200);
    wmi_send(WMI_SET_SCAN_PARAMS, sp, sizeof sp);
    u8 cp[6] = { 0, 0, 3, 1, 0, 0 }; put16(cp + 4, n->mhz); wmi_send(WMI_SET_CHANNEL_PARAMS, cp, 6);
    b[0] = 0; wmi_send_sp(WMI_SYNCHRONIZE, b, 1, 0x2008);
    b[0] = 2; wmi_send(WMI_SET_POWER_MODE, b, 1);
    b[0] = 0; wmi_send(WMI_SYNCHRONIZE, b, 1);
    u8 ps[63]; memset(ps, 0, sizeof ps);                                                 /* traffic stream */
    put32(ps, 20); put32(ps + 4, 20); put32(ps + 8, 9999999); put32(ps + 12, 0xFFFFFFFF);
    put32(ps + 20, 83200); put32(ps + 24, 83200); put32(ps + 28, 83200); put32(ps + 40, 6000000); put32(ps + 44, 8192);
    put16(ps + 52, 0x80D0); put16(ps + 54, 0x00D0); ps[57] = 2; ps[58] = 0xFF; ps[59] = 1; ps[61] = 5;
    wmi_send(WMI_CREATE_PSTREAM, ps, sizeof ps);
    b[0] = 0; wmi_send(WMI_SET_WSC_STATUS, b, 1);
    b[0] = 5; wmi_send(WMI_SET_DISCONNECT_TO, b, 1);
    b[0] = 0; wmi_send(WMI_SET_KEEPALIVE, b, 1);
    u8 c[52]; memset(c, 0, sizeof c);
    c[0] = 1; c[1] = 1;                                                                  /* infrastructure, open system */
    c[2] = wpa2 ? 5 : 1; c[3] = wpa2 ? 4 : 1; c[5] = wpa2 ? (n->grp == 2 ? 3 : 4) : 1;  /* WPA2-PSK, CCMP / none */
    int sl = strlen_(n->ssid); c[7] = (u8)sl; memcpy(c + 8, n->ssid, (u32)sl);
    put16(c + 40, n->mhz); memcpy(c + 42, n->bssid, 6);
    wmi_send(WMI_CONNECT_CMD, c, sizeof c);
    LOG(1, put(line, "Connecting on "); hex(line, n->mhz, 4); put(line, " MHz..."));

    u32 t0 = plat_ms(); int assoc = 0, attempt = 1;
    static u8 reply[300]; u32 rl;
    while (plat_ms() - t0 < 20000) {
        u8 type; u16 cmd, ln; u8 *d;
        if (pkt_recv(&type, &cmd, &d, &ln, 50)) continue;
        if (type == PKT_WMI && cmd == WMI_CONNECT_EVENT) {
            assoc = 1; LOG(1, put(line, "Associated with the access point"));
            if (!wpa2) { after_handshake(0); connected = 1; LOG(1, put(line, "CONNECTED (open network)")); return 1; }
        } else if (type == PKT_WMI && cmd == WMI_DISCONNECT_EVENT) {
            u8 r = ln > 8 ? d[8] : 0;
            if (!assoc && !wpa.msg1_count && rescans < 2 && (r == 1 || attempt >= 3)) {   /* not found / keeps refusing: look again */
                LOG(0, put(line, "Refused ("); put(line, reason_text(r)); put(line, ")"));
                rescans++;
                clear_join_state();
                if (!rescan_for(n, log)) return 0;
                goto start;
            }
            if (!assoc && !wpa.msg1_count && attempt < 3) {                              /* refused before the key exchange */
                LOG(0, put(line, "Refused ("); put(line, reason_text(r)); put(line, "), retrying..."));
                clear_join_state();                                                      /* else the router stays on the bad list */
                plat_sleep_ms(2000 * (u32)attempt);
                wmi_send(WMI_CONNECT_CMD, c, sizeof c);
                attempt++; t0 = plat_ms();
                continue;
            }
            if (!assoc && !wpa.msg1_count) { LOG(0, put(line, "Disconnected: "); put(line, reason_text(r)); put(line, " (3 tries)")); return 0; }
            if (wpa.msg1_count && !wpa.gtk_len) { LOG(0, put(line, "Router rejected the key: check the password")); return 0; }
            LOG(0, put(line, "Disconnected: "); put(line, reason_text(r))); return 0;
        } else if (type == PKT_WMI && cmd == WMI_CMD_ERROR_EVENT) {
            LOG(0, put(line, "  firmware rejected command "); hex(line, ln >= 2 ? d[0] | d[1] << 8 : 0, 4));
        } else if (type >= 2 && type <= 5 && raw_len > 24 && raw_payload[16 + 6] == 0x88 && raw_payload[16 + 7] == 0x8E) {
            const u8 *e = raw_payload + 24; u32 el = raw_len - 24u;
            u8 rnd[32]; random32(rnd);
            int r = wpa_rx(&wpa, e, el, rnd, reply, &rl);
            if (r == 1) {
                send_eapol(reply, rl);
                LOG(1, put(line, wpa.msg1_count > 1 ? "Key exchange 1/4 again (password?)" : "Key exchange 1/4 -> sent 2/4"));
            } else if (r == 2) {
                send_eapol(reply, rl);
                LOG(1, put(line, "Key exchange 3/4 -> sent 4/4"));
                after_handshake(1);
                LOG(1, put(line, "Keys installed (group key "); hex(line, wpa.gtk_idx, 1); put(line, ")"));
                connected = 1;
                LOG(1, put(line, "CONNECTED to "); put(line, n->ssid));
                if (fast_failed) LOG(0, put(line, "Note: fast transfers failed, using byte mode"));
                return 1;
            } else if (r == -1) { LOG(0, put(line, "Message 3 MIC mismatch")); }
            else if (r == -2) { LOG(0, put(line, "Could not unwrap the group key")); }
        }
    }
    LOG(0, put(line, assoc ? "Key exchange timed out" : "No answer from the access point"));
    return 0;
}

/* ---------------- IP frames over the data channel ----------------
 * Sent in the same 802.3 + SNAP layout as the (hardware-proven) EAPOL frames;
 * received frames are RSSI, destination, source, length, SNAP, payload. */
void wifi_mac(u8 m[6]) { memcpy(m, own_mac, 6); }
int wifi_net_send(const u8 dst[6], u16 type, const u8 *p, u16 n) {
    static u8 f[0x7E0];
    if (!connected || n + 24u > sizeof f) return -1;
    f[0] = 0x00; f[1] = 0x1C;
    memcpy(f + 2, dst, 6); memcpy(f + 8, own_mac, 6);
    u16 l = (u16)(n + 8); f[14] = (u8)(l >> 8); f[15] = (u8)l;
    f[16] = 0xAA; f[17] = 0xAA; f[18] = 0x03; f[19] = 0; f[20] = 0; f[21] = 0; f[22] = (u8)(type >> 8); f[23] = (u8)type;
    memcpy(f + 24, p, n);
    return mbox_send(2, 0, 0, f, (u16)(n + 24));
}
int wifi_net_recv(u8 src[6], u16 *type, u8 *buf, u16 max, u16 *n, u32 timeout_ms) {
    if (!connected) return -1;
    u32 t0 = plat_ms();
    for (;;) {
        u32 el = plat_ms() - t0; if (el >= timeout_ms) return 0;
        u8 ty; u16 cmd, ln; u8 *d;
        int e = pkt_recv(&ty, &cmd, &d, &ln, timeout_ms - el);
        static int errs;
        if (e == -2) return 0;
        if (e) { if (++errs >= 100) { errs = 0; connected = 0; wmi_ok = 0; return -1; } continue; }      /* the chip has stopped making sense: it must be started again */
        errs = 0;
        if (ty == PKT_WMI && cmd == WMI_DISCONNECT_EVENT) { connected = 0; return -1; }
        if (ty < 2 || ty > 5 || raw_len < 24) continue;
        const u8 *f = raw_payload;
        u16 et = (u16)(f[22] << 8 | f[23]);
        if (f[16] != 0xAA || f[17] != 0xAA) continue;              /* only SNAP-encapsulated frames */
        if (et == 0x888E) {                                          /* group-key renewal while online */
            static u8 reply[300]; u32 rl; u8 rnd[32]; random32(rnd);
            if (wpa_rx(&wpa, f + 24, raw_len - 24u, rnd, reply, &rl) == 3) {
                send_eapol(reply, rl);
                add_key(wpa.gtk_idx, wpa.group_suite == 2 ? 3 : 4, 1, wpa.gtk, wpa.group_suite == 2 ? 32 : 16, wpa.rsc);
            }
            continue;
        }
        u16 pl = (u16)(raw_len - 24u); if (pl > max) pl = max;
        memcpy(src, f + 8, 6); *type = et; memcpy(buf, f + 24, pl); *n = pl;
        return 1;
    }
}

int wifi_fw_upload(const WifiFw *fw, void (*log)(int ok, const char *msg)) {
    if (!bus_up) { LOG(0, put(line, "Run Probe first (SDIO bus is down)")); return 0; }
    u32 hi = AR601X_HOST_INTEREST, chip = 0, v = 0;
    if (win_rd(0x40EC, &chip)) { LOG(0, put(line, "Window read failed")); return 0; }
    LOG(chip == CHIP_AR6014 || chip == CHIP_AR6013, put(line, "Chip ID "); hex(line, chip, 8);
        put(line, chip == CHIP_AR6014 ? " (AR6014)" : chip == CHIP_AR6013 ? " (AR6013)" : " (unknown)"));
    win_rd(hi + 0x58, &v);
    LOG(1, put(line, "Firmware flag before reset "); hex(line, v, 8));

    win_wr(0x4000, 0x100);                                 /* reset into the ROM bootloader */
    plat_sleep_ms(30);
    win_rd(0x40C0, &v);
    LOG(v == 2, put(line, "Reset cause "); hex(line, v, 8); put(line, v == 2 ? " (warm reset)" : ""));

    u32 ver = 0; int e = bmi_target_id(&ver);
    if (e) { LOG(0, put(line, e == -2 ? "Bootloader did not answer (timeout)" : "Bootloader I/O error")); return 0; }
    LOG(1, put(line, "Bootloader version "); hex(line, ver, 8));

    win_wr(hi, 2);
    u32 scratch = 0, sleepr = 0;
    if (bmi_rreg(0x180C0, &scratch) || bmi_wreg(0x180C0, scratch | 8) ||
        bmi_rreg(0x40C4, &sleepr) || bmi_wreg(0x40C4, sleepr | 1) ||
        bmi_wreg(0x4028, 5) || bmi_wreg(0x4020, 0)) { LOG(0, put(line, "Setting chip registers failed")); return 0; }
    LOG(1, put(line, "Chip clocks and sleep configured"));

    if (bmi_write(fw->stub_data.dst, fw->stub_data.p, fw->stub_data.n) ||
        bmi_write(fw->stub_code.dst, fw->stub_code.p, fw->stub_code.n)) { LOG(0, put(line, "Stub upload failed")); return 0; }
    u32 r = 0;
    if (mb_put32(BMI_EXECUTE) || mb_put32(fw->stub_code.dst + 0x400000) || mb_put32(fw->stub_code.dst) || mb_get32(&r, 1000)) {
        LOG(0, put(line, "Stub did not return")); return 0;
    }
    LOG(1, put(line, "Stub ran, returned "); hex(line, r, 8));

    u32 t0 = plat_ms();
    if (bmi_lz(fw->main.dst, fw->main.p, fw->main.n)) { LOG(0, put(line, "Main firmware upload failed")); return 0; }
    LOG(1, put(line, "Main firmware sent ("); hex(line, (plat_ms() - t0), 4); put(line, " ms)"));
    if (bmi_write(fw->stub_data.dst, fw->stub_data.p, fw->stub_data.n) ||
        bmi_write(fw->database.dst, fw->database.p, fw->database.n)) { LOG(0, put(line, "Database upload failed")); return 0; }
    win_wr(hi + 0x18, fw->database.dst);
    win_wr(hi + 0x6C, 0x80);
    win_wr(hi + 0x74, 0x63);
    LOG(1, put(line, "Database written, launching"));

    if (mb_put32(BMI_DONE)) { LOG(0, put(line, "Launch command failed")); return 0; }
    t0 = plat_ms();
    for (;;) {
        if (!win_rd(hi + 0x58, &v) && v == 1) break;
        if (plat_ms() - t0 > 3000) { LOG(0, put(line, "No ready flag after 3 s (flag "); hex(line, v, 8); put(line, ")")); return 0; }
        plat_sleep_ms(10);
    }
    LOG(1, put(line, "FIRMWARE RUNNING ("); hex(line, plat_ms() - t0, 4); put(line, " ms)"));
    return wifi_handshake(log) ? 2 : 1;                 /* 2 = firmware confirmed by its WMI ready event */
}
