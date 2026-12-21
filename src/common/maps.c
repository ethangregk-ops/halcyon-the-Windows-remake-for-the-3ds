/* Maps: OpenStreetMap on the top screen; drag on the bottom screen (or the D-pad / Circle Pad)
 * to move, L and R (or - and +) to zoom, Search to find a place (Nominatim).
 * Tiles are kept on the SD card (/halcyon/maps) and fetched one at a time, as the tile
 * servers ask. Map data (c) OpenStreetMap contributors, ODbL. */
#include "ui.h"
#include "net.h"
#include "fat.h"
#include "sound.h"
#include "image.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft);

/* ---- maths (no libm here) ---- */
static const double PI = 3.14159265358979323846;
static double sin_(double x) { while (x > PI) x -= 2 * PI; while (x < -PI) x += 2 * PI; double x2 = x * x, t = x, s = x; for (int i = 1; i < 14; i++) { t *= -x2 / ((2 * i) * (2 * i + 1)); s += t; } return s; }
static double ln_(double x) {                                   /* natural log, x > 0 */
    if (x <= 0) return -50; int k = 0; while (x > 1.5) { x /= 2; k++; } while (x < 0.75) { x *= 2; k--; }
    double z = (x - 1) / (x + 1), z2 = z * z, t = z, s = 0; for (int i = 1; i < 40; i += 2) { s += t / i; t *= z2; }
    return 2 * s + k * 0.69314718055994530942;
}
static double exp_(double x) { int k = 0; while (x > 0.5) { x -= 0.69314718055994530942; k++; } while (x < -0.5) { x += 0.69314718055994530942; k--; } double s = 1, t = 1; for (int i = 1; i < 25; i++) { t *= x / i; s += t; } while (k > 0) { s *= 2; k--; } while (k < 0) { s /= 2; k++; } return s; }
static double atan_(double x) {                                 /* atan(c) + atan((x - c) / (1 + x c)) with c = tan(pi / 8) */
    int inv = 0, neg = 0; if (x < 0) { x = -x; neg = 1; } if (x > 1) { x = 1 / x; inv = 1; }
    double r = 0; if (x > 0.2) { x = (x - 0.41421356237309503) / (1 + x * 0.41421356237309503); r = PI / 8; }
    double x2 = x * x, t = x, s = 0; for (int i = 0; i < 30; i++) { s += (i & 1 ? -t : t) / (2 * i + 1); t *= x2; }
    s += r; if (inv) s = PI / 2 - s; return neg ? -s : s;
}
/* the world as a square 0..1 (Web Mercator) */
static double fy_of_lat(double lat) { if (lat > 85) lat = 85; if (lat < -85) lat = -85; double s = sin_(lat * PI / 180); return 0.5 - ln_((1 + s) / (1 - s)) / (4 * PI); }
static double lat_of_fy(double fy) { double v = PI * (1 - 2 * fy); double sh = (exp_(v) - exp_(-v)) / 2; return atan_(sh) * 180 / PI; }

/* ---- where we look ---- */
static double fx = 0.5, fy = 0.37; static int zoom = 3;       /* the centre, and the zoom (0..18) */
static int loaded, hot = -1, dragging, drag_x, drag_y; static double drag_fx, drag_fy;
static char status[80];
static void cfg_path(char *p) { p[0] = 0; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "MAPS.CFG"); }
static void load_view(void) {
    if (loaded) return; loaded = 1;
    char p[48], t[96]; u32 n = 0; cfg_path(p);
    if (!apps_sd() || !fat_read(p, t, sizeof t - 1, &n)) return; t[n] = 0;
    u32 a = 0, b = 0, z = 0; const char *q = t;
    while (*q >= '0' && *q <= '9') a = a * 10 + (u32)(*q++ - '0'); if (*q) q++;
    while (*q >= '0' && *q <= '9') b = b * 10 + (u32)(*q++ - '0'); if (*q) q++;
    while (*q >= '0' && *q <= '9') z = z * 10 + (u32)(*q++ - '0');
    if (a && b && z <= 18) { fx = a / 1e9; fy = b / 1e9; zoom = (int)z; }
}
static void save_view(void) {
    char p[48], t[64] = "", n[16]; cfg_path(p); (void)p;
    itoa_((int)(fx * 1e9), n); cat_(t, n); cat_(t, " "); itoa_((int)(fy * 1e9), n); cat_(t, n); cat_(t, " "); itoa_(zoom, n); cat_(t, n); cat_(t, "\n");
    u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), "MAPS.CFG", t, (u32)strlen_(t), fd, ft);
}

/* ---- tiles: in memory, on the card, from the network ---- */
#define SLOTS 40
typedef struct { s8 z; s32 x, y; u32 used; u8 state; } Slot;     /* state: 0 free, 1 ready, 2 failed */
static Slot slot[SLOTS]; static u32 tick;
static u16 *slot_px(int i) { u32 hs; u8 *h = plat_heap(&hs); return (u16 *)(h + (40u << 20)) + (u32)i * 256 * 256; }
static u8 *png_buf(void) { u32 hs; u8 *h = plat_heap(&hs); return h + (46u << 20); }
static int find(int z, s32 x, s32 y) { for (int i = 0; i < SLOTS; i++) if (slot[i].state && slot[i].z == z && slot[i].x == x && slot[i].y == y) { slot[i].used = ++tick; return i; } return -1; }
static int victim(void) { int v = 0; for (int i = 0; i < SLOTS; i++) { if (!slot[i].state) return i; if (slot[i].used < slot[v].used) v = i; } return v; }
static int fetched_now, net_fail, pending, was_failed;
static void forget_failed(void) { for (int i = 0; i < SLOTS; i++) if (slot[i].state == 2) slot[i].state = 0; net_fail = 0; }                         /* fetches this frame; a run of failures */
static void tile_dir(char *d, int z) { d[0] = 0; cat_(d, apps_cfg_dir()); if (d[1]) cat_(d, "/"); cat_(d, "maps"); if (z >= 0) { char n[4]; cat_(d, "/"); itoa_(z, n); cat_(d, n); } }
static void tile_name(char *f, s32 x, s32 y) { char n[12]; f[0] = 0; itoa_((int)x, n); cat_(f, n); cat_(f, "_"); itoa_((int)y, n); cat_(f, n); cat_(f, ".png"); }
static int load_tile(int z, s32 x, s32 y, int allow_net) {      /* into a slot; -1 if not (yet) */
    was_failed = 0; int i = find(z, x, y); if (i >= 0) { was_failed = slot[i].state == 2; return slot[i].state == 1 ? i : -1; }
    u8 *b = png_buf(); u32 n = 0; char d[48], f[32], p[80]; tile_dir(d, z); tile_name(f, x, y); p[0] = 0; cat_(p, d); cat_(p, "/"); cat_(p, f);
    int from_card = apps_sd() && fat_read(p, b, 256 * 1024, &n) && n > 8;
    if (!from_card) {
        if (!allow_net || !net_cfg.up || fetched_now) return -1;
        fetched_now = 1;
        static char path[48]; char t[12]; path[0] = 0; cat_(path, "/"); itoa_(z, t); cat_(path, t); cat_(path, "/"); itoa_((int)x, t); cat_(path, t); cat_(path, "/"); itoa_((int)y, t); cat_(path, t); cat_(path, ".png");
        int st = http_get("tile.openstreetmap.org", 443, path, b, 256 * 1024, &n, 1, 0);
        if (st != 200 || n < 8) {
            net_fail++; i = victim(); slot[i].z = (s8)z; slot[i].x = x; slot[i].y = y; slot[i].used = ++tick; slot[i].state = 2;
            char m[64] = "Map tiles didn't come ("; itoa_(st, t); cat_(m, st <= 0 ? "no connection" : t); cat_(m, ")"); status[0] = 0; cat_(status, m);
            return -1;
        }
        net_fail = 0; status[0] = 0;
        if (apps_sd()) {                                           /* keep it on the card */
            u16 fd, ft; fat_now(&fd, &ft); FatEnt e; char top[48]; tile_dir(top, -1);
            if (!fat_stat(top, &e)) { char par[40]; par[0] = 0; cat_(par, apps_cfg_dir()); fat_mkdir(par, "maps", fd, ft); }
            if (!fat_stat(d, &e)) { char zn[4]; itoa_(z, zn); fat_mkdir(top, zn, fd, ft); }
            fat_save(d, f, b, n, fd, ft);
        }
    }
    i = victim(); ImageInfo inf;
    if (!image_decode(b, n, slot_px(i), 256, 256, &inf) || inf.w != 256 || inf.h != 256) { slot[i].state = 2; slot[i].z = (s8)z; slot[i].x = x; slot[i].y = y; slot[i].used = ++tick; return -1; }
    slot[i].z = (s8)z; slot[i].x = x; slot[i].y = y; slot[i].used = ++tick; slot[i].state = 1;
    return i;
}

/* ---- searching for a place ---- */
#define NPL 8
static char pl_name[NPL][100]; static double pl_lat[NPL], pl_lon[NPL]; static int npl, pl_shown;
static char query[64];
static double num(const char *p) { double v = 0, f = 0.1; int neg = 0; if (*p == '-') { neg = 1; p++; } while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); if (*p == '.') { p++; while (*p >= '0' && *p <= '9') { v += (*p++ - '0') * f; f *= 0.1; } } return neg ? -v : v; }
static const char lat1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
static void jcopy(const char *p, const char *e, char *o, int max) {   /* a JSON string, UTF-8 folded to plain letters */
    int k = 0; if (p >= e || *p != '"') { o[0] = 0; return; } p++;
    while (p < e && *p != '"' && k < max - 1) {
        u8 c = (u8)*p; u32 cp;
        if (c == '\\' && p + 1 < e) { p++; cp = (u8)*p++; if (cp == 'u' && p + 4 <= e) { cp = 0; for (int i = 0; i < 4; i++) { char h = *p++; cp = cp * 16 + (u32)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); } } }
        else if (c < 0x80) { cp = c; p++; }
        else { int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1; cp = c & (0x3F >> n); p++; for (int i = 0; i < n && p < e; i++) cp = cp << 6 | ((u8)*p++ & 0x3F); }
        o[k++] = cp < 0x80 ? (char)cp : (cp >= 0xC0 && cp <= 0xFF) ? lat1[cp - 0xC0] : cp == 0x2013 || cp == 0x2014 ? '-' : '?';
    }
    o[k] = 0;
}
static const char *jkey(const char *s, const char *e, const char *key) { int L = strlen_(key); for (const char *p = s; p + L + 2 < e; p++) if (*p == '"' && !mem_cmp(p + 1, key, L) && p[1 + L] == '"') { p += L + 2; while (p < e && (*p == ' ' || *p == ':')) p++; return p; } return 0; }
static void go(double lat, double lon, int z) { fx = (lon + 180) / 360; fy = fy_of_lat(lat); zoom = z; save_view(); }
static void search(void) {
    if (!query[0]) return;
    if (!net_cfg.up) { status[0] = 0; cat_(status, "Not online: join Wi-Fi first"); return; }
    status[0] = 0; cat_(status, "Searching..."); ui_draw_now();
    static char path[300]; static const char hx[] = "0123456789ABCDEF";
    path[0] = 0; cat_(path, "/search?format=jsonv2&limit=8&q="); int k = strlen_(path);
    for (const char *c = query; *c && k < 280; c++) { u8 v = (u8)*c; if ((v >= 'A' && v <= 'Z') || (v >= 'a' && v <= 'z') || (v >= '0' && v <= '9') || v == '-' || v == '.') path[k++] = (char)v; else if (v == ' ') path[k++] = '+'; else { path[k++] = '%'; path[k++] = hx[v >> 4]; path[k++] = hx[v & 15]; } }
    path[k] = 0;
    u8 *b = png_buf(); u32 n = 0;
    int st = http_get("nominatim.openstreetmap.org", 443, path, b, 256 * 1024 - 1, &n, 1, 0);
    if (st != 200) { status[0] = 0; cat_(status, "The place search didn't answer"); sound_play(SND_ERROR); return; }
    b[n] = 0; const char *e = (const char *)b + n; npl = 0;
    for (const char *p = (const char *)b; p < e && npl < NPL; p++) {
        if (*p != '{') continue;
        const char *z = p; int d = 0; for (; z < e; z++) { if (*z == '{') d++; else if (*z == '}' && --d == 0) break; }
        const char *la = jkey(p, z, "lat"), *lo = jkey(p, z, "lon"), *nm = jkey(p, z, "display_name");
        if (la && lo && nm) { pl_lat[npl] = num(la + 1); pl_lon[npl] = num(lo + 1); jcopy(nm, z, pl_name[npl], sizeof pl_name[0]); npl++; }
        p = z;
    }
    pl_shown = 1; status[0] = 0;
    if (!npl) { cat_(status, "No place by that name"); sound_play(SND_ERROR); }
    else if (npl == 1) { go(pl_lat[0], pl_lon[0], 14); pl_shown = 0; }
}
static void typed(int ok) { if (ok && query[0]) search(); }

/* ---- the screens ---- */
static void draw(void) {
    gfx_fill(0, 0, VW, BOT_Y0, RGB(170, 200, 220));
    fetched_now = 0;
    double world = 256.0 * (double)(1u << zoom);
    double cxp = fx * world, cyp = fy * world;                   /* the centre in world pixels */
    s32 left = (s32)(cxp - 200), topp = (s32)(cyp - 120), n = (s32)1 << zoom;
    s32 tx0 = left >= 0 ? left / 256 : -((-left + 255) / 256), ty0 = topp >= 0 ? topp / 256 : -((-topp + 255) / 256);
    int missing = 0;
    for (int pass = 0; pass < 2; pass++)                         /* the tile under the centre first */
    for (s32 ty = ty0; ty * 256 < topp + 240; ty++) for (s32 tx = tx0; tx * 256 < left + 400; tx++) {
        int centre = cxp >= tx * 256 && cxp < tx * 256 + 256 && cyp >= ty * 256 && cyp < ty * 256 + 256;
        if ((pass == 0) != centre) continue;
        if (ty < 0 || ty >= n) continue;
        s32 wx = ((tx % n) + n) % n;
        int i = load_tile(zoom, wx, ty, !dragging);
        int sx = (int)(tx * 256 - left), sy = (int)(ty * 256 - topp);
        if (i < 0) {                                              /* not here yet: a lighter square */
            if (!was_failed) missing++;
            int x0 = sx < 0 ? 0 : sx, y0 = sy < 0 ? 0 : sy, x1 = sx + 256 > VW ? VW : sx + 256, y1 = sy + 256 > 240 ? 240 : sy + 256;
            if (x1 > x0 && y1 > y0) { gfx_fill(x0, y0, x1 - x0, y1 - y0, RGB(214, 222, 228)); gfx_rect(sx, sy, 256, 256, RGB(190, 200, 210)); }
            continue;
        }
        const u16 *px = slot_px(i);
        for (int r = 0; r < 256; r++) {
            int y = sy + r; if (y < 0 || y >= 240) continue;
            int c0 = sx < 0 ? -sx : 0, c1 = sx + 256 > VW ? VW - sx : 256; if (c1 <= c0) continue;
            memcpy(gfx_fb + y * VW + sx + c0, px + r * 256 + c0, (u32)(c1 - c0) * 2);
        }
    }
    pending = missing && !dragging && net_cfg.up && net_fail < 3;      /* more to fetch: keys() asks for another frame */
    /* the centre mark, the attribution, the zoom */
    gfx_hline(194, 120, 13, RGB(200, 30, 30)); gfx_vline(200, 114, 13, RGB(200, 30, 30));
    const char *attr = "(c) OpenStreetMap contributors"; int aw = gfx_textw(attr);
    gfx_fill(VW - aw - 6, 240 - 12, aw + 6, 12, RGB(250, 250, 245)); gfx_text(VW - aw - 3, 240 - 10, attr, RGB(40, 40, 40));
    /* the bottom screen */
    int bx = BOT_X0, by = BOT_Y0;
    gfx_fill(bx, by, BOT_W, 240, C_FACE);
    gfx_fill(bx, by, BOT_W, 16, RGB(20, 40, 120)); gfx_text(bx + 6, by + 4, "Maps", C_WHITE);
    { char z[32] = "Zoom "; char t[6]; itoa_(zoom, t); cat_(z, t); double lat = lat_of_fy(fy), lon = fx * 360 - 180;
      char c[40] = ""; int a = (int)(lat * 100); int o = (int)(lon * 100); if (a < 0) { cat_(c, "-"); a = -a; } itoa_(a / 100, t); cat_(c, t); cat_(c, "."); if (a % 100 < 10) cat_(c, "0"); itoa_(a % 100, t); cat_(c, t);
      cat_(c, ", "); if (o < 0) { cat_(c, "-"); o = -o; } itoa_(o / 100, t); cat_(c, t); cat_(c, "."); if (o % 100 < 10) cat_(c, "0"); itoa_(o % 100, t); cat_(c, t);
      gfx_text(bx + 60, by + 4, z, C_WHITE); gfx_text(bx + BOT_W - 6 - gfx_textw(c), by + 4, c, RGB(190, 200, 240)); }
    static const char *const lab[5] = { "Search", "Zoom -", "Zoom +", "Places", "Close" };
    for (int i = 0; i < 5; i++) gfx_button(bx + 4 + i * 63, by + 20, 60, 20, hot == i, lab[i]);
    int ay = by + 46, ah = 240 - 46 - 16;
    gfx_fill(bx + 4, ay, BOT_W - 8, ah, C_PAPER); gfx_bevel(bx + 4, ay, BOT_W - 8, ah, 1);
    if (pl_shown && npl) {
        for (int i = 0; i < npl && i < 7; i++) { int y = ay + 3 + i * 25; gfx_clip(bx + 6, y, BOT_W - 12, 24); gfx_text(bx + 8, y + 2, pl_name[i], C_TEXT); gfx_text(bx + 9, y + 2, pl_name[i], C_TEXT);
            char ll[40] = ""; char t[8]; int a = (int)(pl_lat[i] * 1000), o = (int)(pl_lon[i] * 1000); if (a < 0) { cat_(ll, "-"); a = -a; } itoa_(a / 1000, t); cat_(ll, t); cat_(ll, "."); itoa_(a % 1000 + 1000, t); cat_(ll, t + 1); cat_(ll, ", ");
            if (o < 0) { cat_(ll, "-"); o = -o; } itoa_(o / 1000, t); cat_(ll, t); cat_(ll, "."); itoa_(o % 1000 + 1000, t); cat_(ll, t + 1); gfx_text(bx + 8, y + 13, ll, C_SHADOW);
            gfx_noclip(); gfx_hline(bx + 6, y + 24, BOT_W - 12, RGB(220, 214, 196)); }
    } else {
        gfx_textc(bx, ay + ah / 2 - 22, BOT_W, "Drag here to move the map", C_SHADOW);
        gfx_textc(bx, ay + ah / 2 - 8, BOT_W, "L / R or Zoom - / + to zoom; double-tap: zoom in", C_SHADOW);
        gfx_textc(bx, ay + ah / 2 + 6, BOT_W, "D-pad or Circle Pad moves too.  B: close", C_SHADOW);
    }
    gfx_fill(bx, by + 240 - 14, BOT_W, 14, C_FACE);
    gfx_text(bx + 6, by + 240 - 12, status[0] ? status : (missing && net_cfg.up ? "Getting the map..." : !net_cfg.up && missing ? "Offline: only maps kept on the card" : ""), status[0] ? RGB(170, 40, 30) : RGB(40, 70, 140));
}
static void zoom_by(int d) { int z = zoom + d; if (z < 1) z = 1; if (z > 18) z = 18; if (z != zoom) { zoom = z; forget_failed(); status[0] = 0; sound_play(SND_CLICK); ui_dirty(); } }
static void leave(void) { save_view(); ui_fullscreen(0); ui_close(APP_MAPS); }
static u32 last_tap; static int last_tx, last_ty;
static void press(int x, int y) {
    int bx = BOT_X0, by = BOT_Y0;
    if (y < BOT_Y0) return;
    for (int i = 0; i < 5; i++) if (in(x, y, bx + 4 + i * 63, by + 20, 60, 20)) {
        hot = i;
        if (i == 0) ui_keyboard("Find a place (town, street, landmark)", query, 60, 0, typed);
        else if (i == 1) zoom_by(-1); else if (i == 2) zoom_by(1);
        else if (i == 3) { pl_shown = !pl_shown; if (!npl) { status[0] = 0; cat_(status, "Search for a place first"); } }
        else leave();
        ui_dirty(); return;
    }
    int ay = by + 46;
    if (pl_shown && npl && y >= ay) { int r = (y - ay - 3) / 25; if (r >= 0 && r < npl && r < 7) { go(pl_lat[r], pl_lon[r], 14); pl_shown = 0; sound_play(SND_CLICK); ui_dirty(); } return; }
    if (y >= ay) {
        if (plat_ms() - last_tap < 350 && x - last_tx < 12 && last_tx - x < 12 && y - last_ty < 12 && last_ty - y < 12) { zoom_by(1); last_tap = 0; return; }
        last_tap = plat_ms(); last_tx = x; last_ty = y;
        dragging = 1; drag_x = x; drag_y = y; drag_fx = fx; drag_fy = fy;
    }
}
static void drag(int x, int y) {
    if (!dragging) return;
    double world = 256.0 * (double)(1u << zoom);
    fx = drag_fx - (x - drag_x) / world; fy = drag_fy - (y - drag_y) / world;
    while (fx < 0) fx += 1; while (fx >= 1) fx -= 1;
    if (fy < 0.0) fy = 0.0; if (fy > 1.0) fy = 1.0;
    ui_dirty();
}
static void release(int x, int y) { (void)x; (void)y; hot = -1; if (dragging) { dragging = 0; forget_failed(); save_view(); } ui_dirty(); }
static void keys(u32 down, u32 held, int cx, int cy) {
    if (pending) ui_dirty();
    if (down & (BTN_B | BTN_START)) { leave(); return; }
    if (down & BTN_L) zoom_by(-1);
    if (down & BTN_R) zoom_by(1);
    if (down & BTN_Y) ui_keyboard("Find a place (town, street, landmark)", query, 60, 0, typed);
    double world = 256.0 * (double)(1u << zoom), step = 6 / world;
    int moved = 0;
    if (held & BTN_LEFT) { fx -= step; moved = 1; } if (held & BTN_RIGHT) { fx += step; moved = 1; }
    if (held & BTN_UP) { fy -= step; moved = 1; } if (held & BTN_DOWN) { fy += step; moved = 1; }
    if (cx > 200 || cx < -200 || cy > 200 || cy < -200) { fx += cx / 60.0 / world; fy -= cy / 60.0 / world; moved = 1; }
    if (moved) { while (fx < 0) fx += 1; while (fx >= 1) fx -= 1; if (fy < 0) fy = 0; if (fy > 1) fy = 1; ui_dirty(); }
}
static const UiFull full = { draw, press, drag, release, keys };
static void m_open(int arg) {
    (void)arg; load_view();
    for (int i = 0; i < SLOTS; i++) slot[i].state = 0;              /* other programs may have used this memory */
    net_fail = 0; status[0] = 0; pl_shown = 0;
    ui_fullscreen(&full);
}
static void m_draw(int cx, int cy) { gfx_fill(cx, cy, 160, 40, C_FACE); gfx_text(cx + 8, cy + 16, "Maps is open", C_TEXT); }
const char *const icon_maps[] = {
"................",".kkkkkkkkkkkkkk.",".kgggggbbbggggk.",".kgggggbbggyggk.",".kggggbbgggyggk.",".kyyyybyyyyyyyk.",".kggggbgggyrrgk.",".kgggbbggyrwwrk.",".kgggbgggyrwwrk.",
".kggbbgggygrrgk.",".kggbggggyggrgk.",".kgbbgggyyggggk.",".kgbggggygggggk.",".kkkkkkkkkkkkkk.","................","................"};
const App app_maps = { "Maps", icon_maps, 160, 40, m_open, m_draw, 0, 0, 0, 0 };
