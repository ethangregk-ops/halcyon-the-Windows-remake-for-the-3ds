/* Updates: the newest Halcyon from GitHub (System > About > Updates).
 * Asks GitHub's API for the latest release of the Halcyon repository, shows what's new, and on
 * Install downloads its halcyon.firm, checks it (size, FIRM header, every section's SHA-256,
 * and that it is Halcyon), keeps the old one as halcyon.firm.bak and writes the new one where
 * the old one was. /halcyon/UPDATE.CFG ("repo=owner/name") points it at another repository. */
#include "ui.h"
#include "net.h"
#include "fat.h"
#include "sound.h"
#include "crypto.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft);
void reader_open_text(const char *title, const char *text, u32 len);

#define UW 250
#define UH 150
static char repo[100] = "ethangregk-ops/halcyon-the-Windows-remake-for-the-3ds";
static char latest[32], rel_name[64], firm_url[1024], status[96];
static u32 firm_size; static int state, hot = -1;              /* 0 not checked, 1 up to date, 2 newer there, 3 installed, 4 failed */
static char notes[8192];

static void say(const char *m) { status[0] = 0; int k = 0; for (; m[k] && k < 94; k++) status[k] = m[k]; status[k] = 0; ui_draw_now(); }
static const char *jkey(const char *s, const char *e, const char *key) {
    int L = strlen_(key);
    for (const char *p = s; p + L + 2 < e; p++) if (*p == '"' && !mem_cmp(p + 1, key, L) && p[1 + L] == '"') { p += L + 2; while (p < e && (*p == ' ' || *p == ':')) p++; return p; }
    return 0;
}
static u32 jstr(const char *p, const char *e, char *o, u32 max) {     /* a JSON string (escapes decoded; non-ASCII to '?') */
    u32 k = 0; if (p >= e || *p != '"') { o[0] = 0; return 0; } p++;
    while (p < e && *p != '"' && k + 1 < max) {
        char c = *p++;
        if (c == '\\' && p < e) { char x = *p++; c = x == 'n' ? '\n' : x == 'r' ? '\r' : x == 't' ? ' ' : x == 'u' ? (p += 4, '?') : x; }
        else if ((u8)c >= 0x80) { while (p < e && ((u8)*p & 0xC0) == 0x80) p++; c = '?'; }
        if (c != '\r') o[k++] = c;
    }
    o[k] = 0; return k;
}
static void load_cfg(void) {
    static int done; if (done) return; done = 1;
    char p[48] = "", t[160]; u32 n = 0; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "UPDATE.CFG");
    if (!apps_sd() || !fat_read(p, t, sizeof t - 1, &n)) return; t[n] = 0;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0;
        if (!mem_cmp(l, "repo=", 5)) { int k = 0; for (char *q = l + 5; *q && *q != '\r' && *q != ' ' && k < 99; q++) repo[k++] = *q; repo[k] = 0; }
        *e = sv; l = *e ? e + 1 : e;
    }
}
/* "v1.2.3" / "1.2.3" -> 1002003 (each part up to 999) */
static u32 ver_num(const char *v) {
    if (*v == 'v' || *v == 'V') v++;
    u32 r = 0; for (int part = 0; part < 3; part++) { u32 n = 0; while (*v >= '0' && *v <= '9') n = n * 10 + (u32)(*v++ - '0'); r = r * 1000 + (n > 999 ? 999 : n); if (*v == '.') v++; }
    return r;
}
/* the version in a tag or a title: "v1.0.2", "Halcyon 1.0.2" -> "1.0.2". Digits, a dot, digits: "release#1" has none */
static int find_ver(const char *t, char *o, int max) {
    o[0] = 0;
    for (const char *p = t; *p; p++) {
        if (*p < '0' || *p > '9' || (p > t && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.'))) continue;
        const char *q = p; while (*q >= '0' && *q <= '9') q++;
        if (*q != '.' || q[1] < '0' || q[1] > '9') continue;
        int k = 0; while (((*p >= '0' && *p <= '9') || (*p == '.' && p[1] >= '0' && p[1] <= '9')) && k < max - 1) o[k++] = *p++;
        o[k] = 0; return 1;
    }
    return 0;
}
static u8 *buf(void) { u32 hs; return (u8 *)plat_heap(&hs) + (16u << 20); }

static void check(void) {
    load_cfg(); state = 0; latest[0] = 0; firm_url[0] = 0; notes[0] = 0;
    if (!net_cfg.up) { say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return; }
    say("Asking GitHub...");
    static char path[160]; path[0] = 0; cat_(path, "/repos/"); cat_(path, repo); cat_(path, "/releases/latest");
    u8 *b = buf(); u32 n = 0;
    int st = http_get("api.github.com", 443, path, b, (2u << 20) - 1, &n, 1, 0); http_close();
    if (st == 404) { say("No release on GitHub yet"); state = 4; return; }
    if (st == 403 || st == 429) { say("Too many checks from this network: GitHub says try again in an hour"); state = 4; sound_play(SND_ERROR); return; }
    if (st != 200) { char m[64] = "GitHub didn't answer ("; char t[8]; itoa_(st, t); cat_(m, st <= 0 ? "no connection" : t); cat_(m, ")"); say(m); state = 4; sound_play(SND_ERROR); return; }
    b[n] = 0; const char *s = (const char *)b, *e = s + n;
    static char tag[64]; tag[0] = 0; rel_name[0] = 0;
    const char *t = jkey(s, e, "tag_name"); if (t) jstr(t, e, tag, sizeof tag);
    const char *nm = jkey(s, e, "name"); if (nm) jstr(nm, e, rel_name, sizeof rel_name);
    if (!find_ver(tag, latest, sizeof latest)) find_ver(rel_name, latest, sizeof latest);   /* the tag, else the title */
    const char *bd = jkey(s, e, "body"); if (bd) jstr(bd, e, notes, sizeof notes);
    const char *as = jkey(s, e, "assets");
    for (const char *an = as ? jkey(as, e, "name") : 0; an;) {     /* the asset called halcyon.firm */
        char name[64]; jstr(an, e, name, sizeof name);
        const char *nx = jkey(an, e, "name");
        if (!mem_cmp(name, "halcyon.firm", 13)) {
            const char *u = jkey(an, nx ? nx : e, "browser_download_url"), *sz = jkey(an, nx ? nx : e, "size");
            if (u) jstr(u, e, firm_url, sizeof firm_url);
            firm_size = 0; if (sz) for (const char *q = sz; *q >= '0' && *q <= '9'; q++) firm_size = firm_size * 10 + (u32)(*q - '0');
            break;
        }
        an = nx;
    }
    if (!latest[0]) { say(t ? "The newest release has no version number in its tag or title" : "GitHub's answer made no sense"); state = 4; return; }
    if (ver_num(latest) > ver_num(HALCYON_VER)) {
        state = 2; char m[80] = "Halcyon "; cat_(m, latest); cat_(m, firm_url[0] ? " is out: tap Install" : " is out, but has no halcyon.firm"); say(m); sound_play(SND_DING);
    } else { state = 1; say("You have the newest Halcyon"); }
}
/* the FIRM: header, section hashes, and Halcyon inside */
static int firm_ok(const u8 *f, u32 n, char *why) {
    if (n < 0x200 || mem_cmp(f, "FIRM", 4)) { cat_(why, "not a FIRM file"); return 0; }
    for (int i = 0; i < 4; i++) {
        const u8 *h = f + 0x40 + 0x30 * i;
        u32 off = h[0] | h[1] << 8 | h[2] << 16 | (u32)h[3] << 24, size = h[8] | h[9] << 8 | h[10] << 16 | (u32)h[11] << 24;
        if (!size) continue;
        if (off < 0x200 || off + size > n || off + size < off) { cat_(why, "a section is outside the file"); return 0; }
        u8 d[32]; sha256(f + off, size, d);
        if (mem_cmp(d, h + 16, 32)) { cat_(why, "a section's checksum is wrong (damaged download)"); return 0; }
    }
    int found = 0; for (u32 i = 0; i + 8 < n && !found; i++) if (f[i] == 'H' && !mem_cmp(f + i, "Halcyon/", 8)) found = 1;
    if (!found) { cat_(why, "it isn't Halcyon"); return 0; }
    return 1;
}
static char where[96];                                            /* the firm Halcyon was started from (best guess) */
static void find_target(void) {
    FatEnt e; where[0] = 0;
    static const char *const c[4] = { "/luma/payloads/halcyon.firm", "/halcyon.firm", "/gm9/payloads/halcyon.firm", 0 };
    for (int i = 0; c[i]; i++) if (fat_stat(c[i], &e) && !e.dir) { cat_(where, c[i]); return; }
    cat_(where, "/luma/payloads/halcyon.firm");                       /* not found: where Luma's chainloader looks */
}
static void install(void) {
    if (state != 2 || !firm_url[0]) return;
    if (!apps_sd()) { say("No SD card"); return; }
    if (!net_cfg.up) { say("Not online: join Wi-Fi first"); return; }
    say("Downloading the new Halcyon...");
    static char u[1024]; u[0] = 0; cat_(u, firm_url);
    u8 *b = buf(); u32 n = 0; int st = 0;
    for (int hop = 0; hop < 6; hop++) {                               /* github.com -> the file's real home */
        char host[100]; static char path[1024]; const char *q = u;
        if (mem_cmp(q, "https://", 8)) break; q += 8;
        int k = 0; while (*q && *q != '/' && k < 99) host[k++] = *q++; host[k] = 0;
        k = 0; while (*q && k < 1023) path[k++] = *q++; path[k] = 0;
        st = http_get(host, 443, path, b, (8u << 20), &n, 1, 0); http_close();
        if (st >= 300 && st < 400 && http_location[0]) { u[0] = 0; if (http_location[0] == '/') { cat_(u, "https://"); cat_(u, host); } cat_(u, http_location); continue; }
        break;
    }
    if (st != 200) { char m[64] = "The download failed ("; char t[8]; itoa_(st, t); cat_(m, t); cat_(m, ")"); say(m); state = 4; sound_play(SND_ERROR); return; }
    if (firm_size && n != firm_size) { say("The download is incomplete: try again"); state = 4; sound_play(SND_ERROR); return; }
    char why[80] = "Not installed: "; if (!firm_ok(b, n, why)) { say(why); state = 4; sound_play(SND_ERROR); return; }
    find_target();
    char dir[96] = "", name[40] = ""; { int s = strlen_(where); while (s > 0 && where[s - 1] != '/') s--; for (int i = 0; i < s - 1; i++) dir[i] = where[i]; dir[s > 1 ? s - 1 : 0] = 0; if (!dir[0]) { dir[0] = '/'; dir[1] = 0; } int k = 0; for (int i = s; where[i] && k < 39; i++) name[k++] = where[i]; name[k] = 0; }
    u16 fd, ft; fat_now(&fd, &ft); FatEnt e;
    if (!fat_stat(dir, &e)) {                                          /* /luma/payloads: make it */
        if (!fat_stat("/luma", &e)) fat_mkdir("/", "luma", fd, ft);
        fat_mkdir("/luma", "payloads", fd, ft);
    }
    char bak[110] = ""; cat_(bak, where); cat_(bak, ".bak"); char bakname[48] = ""; cat_(bakname, name); cat_(bakname, ".bak");
    int had = fat_stat(where, &e) && !e.dir;
    if (had) { if (fat_stat(bak, &e)) fat_erase(bak, 0); if (!fat_rename(where, bakname)) { char m[90] = "Couldn't keep the old one: "; cat_(m, fat_write_error()); say(m); state = 4; return; } }
    say("Writing it to the SD card...");
    if (!fat_save(dir, name, b, n, fd, ft)) {
        char m[90] = "Not saved: "; cat_(m, fat_write_error()); say(m);
        if (had) fat_rename(bak, name);                                 /* put the old one back */
        state = 4; sound_play(SND_ERROR); return;
    }
    state = 3; char m[96] = "Installed in "; cat_(m, where); cat_(m, ". Restart to use it."); say(m); sound_play(SND_TADA);
}
static void show_notes(void) {                                     /* the release notes, made plain */
    static char o[8192]; u32 k = 0; const char *p = notes;
    if (rel_name[0]) { for (const char *q = rel_name; *q && k < 100; q++) o[k++] = *q; o[k++] = '\n'; o[k++] = '\n'; }
    while (*p && k + 4 < sizeof o) {
        if (p[0] == '!' && p[1] == '[') { while (*p && *p != '\n') p++; continue; }   /* pictures: left out */
        if (p[0] == '[') {                                            /* [text](link) -> text */
            const char *c = p + 1; while (*c && *c != ']' && *c != '\n') c++;
            if (*c == ']' && c[1] == '(') { for (const char *q = p + 1; q < c && k + 4 < sizeof o; q++) o[k++] = *q; p = c + 2; while (*p && *p != ')') p++; if (*p) p++; continue; }
        }
        if (*p == '#' && (p == notes || p[-1] == '\n')) { while (*p == '#' || *p == ' ') p++; continue; }
        if (*p == '*' || *p == '`') { p++; continue; }
        o[k++] = *p++;
    }
    o[k] = 0;
    reader_open_text("What's new", k ? o : "No notes with this release.", k ? k : 27);
}

static void u_draw(int cx, int cy) {
    gfx_fill(cx, cy, UW, UH, C_FACE);
    gfx_text(cx + 8, cy + 8, "Halcyon updates", C_TEXT); gfx_text(cx + 9, cy + 8, "Halcyon updates", C_TEXT);
    char b[80] = "This Halcyon:  " HALCYON_VER; gfx_text(cx + 8, cy + 24, b, C_TEXT);
    b[0] = 0; cat_(b, "Newest:        "); cat_(b, latest[0] ? latest : "(tap Check)"); gfx_text(cx + 8, cy + 36, b, latest[0] ? C_TEXT : C_SHADOW);
    gfx_clip(cx + 8, cy + 48, UW - 16, 11); b[0] = 0; cat_(b, "From github.com/"); cat_(b, repo); gfx_text(cx + 8, cy + 49, b, C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, UW, UH);
    gfx_button(cx + 8, cy + 66, 72, 18, hot == 0, "Check");
    gfx_button(cx + 86, cy + 66, 76, 18, hot == 1 || !latest[0], "What's new");
    gfx_button(cx + 168, cy + 66, 74, 18, hot == 2 || (state != 2 && state != 3), state == 3 ? "Restart" : "Install");
    /* the status, wrapped on two lines */
    const char *s = status; for (int line = 0; line < 3 && *s; line++) {
        int len = strlen_(s), cut = len > 38 ? 38 : len; if (len > 38) { while (cut > 0 && s[cut] != ' ') cut--; if (!cut) cut = 38; }
        char t[40]; int k = 0; for (; k < cut; k++) t[k] = s[k]; t[k] = 0;
        gfx_text(cx + 8, cy + 92 + line * 12, t, state == 4 ? RGB(170, 40, 30) : state == 3 || state == 2 ? RGB(20, 110, 50) : RGB(40, 70, 140));
        s += cut; while (*s == ' ') s++;
    }
    gfx_text(cx + 8, cy + UH - 14, "The old one is kept as halcyon.firm.bak", C_SHADOW);
}
static void u_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (in(x, y, 8, 66, 72, 18)) { hot = 0; check(); return; }
    if (in(x, y, 86, 66, 76, 18) && latest[0]) { hot = 1; show_notes(); return; }
    if (in(x, y, 168, 66, 74, 18)) {
        hot = 2;
        if (state == 3) { say("Restarting..."); plat_sleep_ms(400); plat_power(1); return; }
        install(); return;
    }
}
static void u_release(void) { hot = -1; }
static void u_open(int arg) { (void)arg; load_cfg(); }
const char *const icon_update[] = {
"................","......kkkk......","....kkbbbbkk....","...kbbbbbbbbk...","..kbbbbwwbbbbk..","..kbbbbwwbbbbk..",".kbbbbbwwbbbbbk.",".kbbbbbwwbbbbbk.",".kbbwwwwwwwwbbk.",
".kbbbwwwwwwbbbk.","..kbbbwwwwbbbk..","..kbbbbwwbbbbk..","...kbbbbbbbbk...","....kkbbbbkk....","......kkkk......","................"};
const App app_update = { "Updates", icon_update, UW, UH, u_open, u_draw, u_press, 0, u_release, 0 };
