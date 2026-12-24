/* The Store. store/index.txt lists the programs; each is store/apps/ID.js, checked against the list's size and SHA-256 before
 * it is kept. tools/mkstore.py makes the list. See hstore.h. */
#include "hstore.h"
#include "hjs.h"
#include "ui.h"
#include "platform.h"
#include "fat.h"
#include "net.h"
#include "crypto.h"
#include "sound.h"
#include "text.h"
int apps_sd(void); void fat_now(u16 *fd, u16 *ft); int update_get(const char *url, u8 *b, u32 max, u32 *n, void (*tick)(u32)); const char *update_repo(void);
#define W 304
#define H 198
#define ROWS 5
#define ROW 30
#define MAXI 60                                              /* installed */
#define MAXS 300                                             /* in the Store */
typedef struct { char id[24], name[24], by[28], ver[12], kind[12], about[260]; char icon[16][17]; u32 size; u8 sha[32]; int needs, uses; } Ent;
typedef struct { Ent in[MAXI], st[MAXS]; u8 text[512 << 10]; } Mem;
static Mem *mem(void) { return (Mem *)(void *)hjs_mem(512); }       /* (1.5 MB of room; the check is below) */
typedef char fits_[sizeof(Mem) <= (1536u << 10) ? 1 : -1];
static int ni, ns, ni_ok, tab, top_, sel = -1, hot = -1, sure; static char status[90];
static void say(const char *m) { status[0] = 0; cat_(status, m); ui_dirty(); ui_draw_now(); }
static int lo(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, const char *b) { while (*a && lo(*a) == lo(*b)) a++, b++; return !*a && !*b; }
static int in(int x, int y, int a, int b, int w, int h) { return x >= a && y >= b && x < a + w && y < b + h; }
static int num(const char *s) { int v = 0; while (*s >= '0' && *s <= '9' && v < 100000000) v = v * 10 + *s++ - '0'; return v; }

/* ---- what a program says about itself: "key: value" lines, and 16 rows of icon ---- */
static void word(char *d, int max, const char *s, const char *e) {
    while (s < e && (*s == ' ' || *s == '\t')) s++; while (e > s && (u8)e[-1] <= 32) e--; char t[1000]; int n = (int)(e - s); if (n > 900) n = 900; memcpy(t, s, (u32)n); n = (int)text_to_font(t, (u32)n); if (n > max - 1) n = max - 1; for (int i = 0; i < n; i++) d[i] = (u8)t[i] < 32 ? ' ' : t[i]; d[n] = 0;
}
static const char *line(const char **p, const char *e) { const char *s = *p; while (*p < e && **p != '\n') (*p)++; return s; }
static const char *about_it(Ent *a, const char *p, const char *e, const char *stop) {   /* to the line that starts with stop; what follows it */
    int row = -1; while (p < e) {
        const char *s = line(&p, e), *q = p; if (p < e) p++; while (q > s && (u8)q[-1] <= 32) q--; int n = (int)(q - s), L = strlen_(stop); if (n >= L && !mem_cmp(s, stop, L)) return p;
        if (row >= 0 && row < 16) { for (int i = 0; i < 16; i++) { char c = i < n ? s[i] : '.'; a->icon[row][i] = (c >= 'a' && c <= 'z') ? c : '.'; } row++; continue; }
        const char *v = s; while (v < q && *v != ':' && v - s < 10) v++; if (v >= q || *v != ':') continue; int k = (int)(v - s); v++;
        #define KEY(t_) (k == (int)sizeof t_ - 1 && !mem_cmp(s, t_, k))
        if (KEY("name")) word(a->name, sizeof a->name, v, q); else if (KEY("by")) word(a->by, sizeof a->by, v, q); else if (KEY("version")) word(a->ver, sizeof a->ver, v, q); else if (KEY("kind")) word(a->kind, sizeof a->kind, v, q); else if (KEY("about")) word(a->about, sizeof a->about, v, q);
        else if (KEY("needs")) { char t[8]; word(t, 8, v, q); a->needs = num(t); } else if (KEY("uses")) { char t[12]; word(t, 12, v, q); if (same(t, "claude")) a->uses = USES_CLAUDE; } else if (KEY("size")) { char t[12]; word(t, 12, v, q); a->size = (u32)num(t); } else if (KEY("icon")) row = 0;
        else if (KEY("sha")) { while (v < q && *v == ' ') v++; for (int i = 0; i < 32 && v + 1 < q + 1; i++, v += 2) { int x = v[0] <= '9' ? v[0] - '0' : (v[0] | 32) - 'a' + 10, y = v[1] <= '9' ? v[1] - '0' : (v[1] | 32) - 'a' + 10; a->sha[i] = (u8)((x & 15) << 4 | (y & 15)); } }
    }
    return 0;
}
static const char *const plain[16] = { "................",".kkkkkkkkkkkkk..",".kwwwwwwwwwwwk..",".kwbbbbbbbbbwk..",".kwwwwwwwwwwwk..",".kwggggggwwwwk..",".kwwwwwwwwwwwk..",".kwoooooooowwk..",".kwwwwwwwwwwwk..",".kwbbbbbwwwwwk..",".kwwwwwwwwwwwk..",".kwgggggggggwk..",".kwwwwwwwwwwwk..",".kkkkkkkkkkkkk..","................","................" };
static void fresh(Ent *a) { memset(a, 0, sizeof *a); a->needs = 1; for (int i = 0; i < 16; i++) memcpy(a->icon[i], plain[i], 17); }
static int good_id(const char *s) { int n = 0; for (; s[n]; n++) if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '-')) return 0; return n > 0 && n <= 20; }
static void draw_icon(const Ent *a, int x, int y, int z) { const char *r[16]; for (int i = 0; i < 16; i++) r[i] = a->icon[i]; if (z > 1) gfx_icon_scaled(x, y, r, z); else gfx_icon(x, y, r); }
static void path_of(char *p, const char *id) { p[0] = 0; cat_n(p, 64, "/halcyon/apps/"); cat_n(p, 64, id); cat_n(p, 64, ".js"); }
static void describe(Ent *a, const char *id, const char *t, u32 n) {
    fresh(a); cat_(a->id, id); const char *p = t, *e = t + n; for (; p + 12 < e && p < t + 400; p++) if (!mem_cmp(p, "halcyon-app", 11)) { p += 11; if (e - p > 4000) e = p + 4000; about_it(a, p, e, "*/"); break; }
    if (!a->name[0]) { cat_(a->name, id); if (a->name[0] >= 'a' && a->name[0] <= 'z') a->name[0] -= 32; } a->size = n; sha256((const u8 *)t, n, a->sha);
}
static void scan(void) {
    Mem *m = mem(); ni = 0; if (!m || !apps_sd()) return; ni_ok = 1; FatEnt *e = (FatEnt *)(void *)(m->text + (300 << 10)); int n = fat_list("/halcyon/apps", e, 600);
    for (int i = 0; i < n && ni < MAXI; i++) {
        int L = strlen_(e[i].name); if (e[i].dir || L < 4 || L > 23 || e[i].name[0] == '.' || !same(e[i].name + L - 3, ".js") || e[i].size > HJS_SRC_MAX) continue; char id[24], p[64]; memcpy(id, e[i].name, (u32)L - 3); id[L - 3] = 0; path_of(p, id); u32 g = 0;
        if (fat_read(p, m->text, HJS_SRC_MAX, &g) && g) describe(&m->in[ni++], id, (const char *)m->text, g);
    }
    for (int i = 1; i < ni; i++) for (int j = i; j > 0; j--) { const char *a = m->in[j - 1].name, *b = m->in[j].name; while (*a && lo(*a) == lo(*b)) a++, b++; if ((u8)lo(*a) <= (u8)lo(*b)) break; static Ent t; t = m->in[j]; m->in[j] = m->in[j - 1]; m->in[j - 1] = t; }
}
int hst_count(void) { if (!ni_ok) scan(); return ni; }
const char *hst_name(int i) { return i >= 0 && i < ni ? mem()->in[i].name : ""; }
void hst_icon(int i, int x, int y) { if (i >= 0 && i < ni) draw_icon(&mem()->in[i], x, y, 1); }
static int have(const char *id) { for (int i = 0; i < ni; i++) if (same(mem()->in[i].id, id)) return i; return -1; }
/* of one in the Store: 0 not here, 1 here, 2 here but another version */
static int here(const Ent *s) { int i = have(s->id); return i < 0 ? 0 : mem_cmp(mem()->in[i].sha, s->sha, 32) ? 2 : 1; }

static void run(const Ent *a) {
    char p[64]; path_of(p, a->id); u32 g = 0; u8 *src = mem()->text; char id[24], name[24], ver[12]; memcpy(id, a->id, 24); memcpy(name, a->name, 24); memcpy(ver, a->ver, 12); for (int i = 0; id[i]; i++) id[i] = (char)lo(id[i]);
    int uses = a->uses; if (a->needs > HJS_API) { ui_notify("That program needs a newer Halcyon: see Halcyon Update", 0, 6000); sound_play(SND_ERROR); return; }
    if (!apps_sd() || !fat_read(p, src, HJS_SRC_MAX, &g) || !g) { ui_notify("Can't read that program from the SD card", 0, 5000); sound_play(SND_ERROR); ni_ok = 0; return; }
    src[g] = 0;                                              /* (the engine reads up to a 0) */
    void pictures_hide(void); pictures_hide(); status[0] = 0; if (!hjs_start((const char *)src, g, id, name, ver, uses)) { ui_notify("That program couldn't start", 0, 5000); sound_play(SND_ERROR); } else sound_play(SND_OPEN);
}
void hst_run(int i) { if (i >= 0 && i < ni) run(&mem()->in[i]); }

/* ---- from GitHub ---- */
static int online(void) { if (net_cfg.up) return 1; say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return 0; }
static void url_of(char *u, u32 max, const char *what) { u[0] = 0; cat_n(u, max, "https://raw.githubusercontent.com/"); cat_n(u, max, update_repo()); cat_n(u, max, "/main/store/"); cat_n(u, max, what); }
static void refresh(void) {
    static char u[256]; if (!online()) return; say("Asking GitHub what's in the Store..."); url_of(u, sizeof u, "index.txt"); Mem *m = mem(); u32 n = 0; int st = update_get(u, m->text, sizeof m->text - 1, &n, 0); if (st != 200) { say(st <= 0 ? "Can't reach the Store" : st == 404 ? "The Store isn't open yet" : "GitHub didn't give the list: try again later"); sound_play(SND_ERROR); return; }
    m->text[n] = 0; const char *p = (const char *)m->text, *e = p + n; if (n < 15 || mem_cmp(p, "halcyon-store 1", 15)) { say("The Store's list can't be read"); sound_play(SND_ERROR); return; }
    ns = 0; while (p && p < e && ns < MAXS) { const char *s = line(&p, e); if (p < e) p++; if (p - s < 6 || mem_cmp(s, "app: ", 5)) continue; Ent *a = &m->st[ns]; fresh(a); word(a->id, sizeof a->id, s + 5, p); p = about_it(a, p, e, "end"); if (p && good_id(a->id) && a->name[0] && a->size && a->size <= HJS_SRC_MAX) ns++; }
    if (sel >= ns) sel = -1; char t[90] = "", q[12]; itoa_(ns, q); cat_(t, q); cat_(t, ns == 1 ? " program" : " programs"); int up = 0; if (!ni_ok) scan(); for (int i = 0; i < ns; i++) up += here(&m->st[i]) == 2; if (up) { cat_(t, ", updates for "); itoa_(up, q); cat_(t, q); cat_(t, " of yours"); } say(t);
}
static void get(const Ent *a) {
    static char u[256]; if (!online()) return; if (!apps_sd()) { say("Put an SD card in first"); sound_play(SND_ERROR); return; } if (a->needs > HJS_API) { say("It needs a newer Halcyon: see Halcyon Update"); sound_play(SND_ERROR); return; }
    char w[48] = "apps/", f[32] = "", t[90] = "Getting "; cat_(w, a->id); cat_(w, ".js"); cat_(f, a->id); cat_(f, ".js"); url_of(u, sizeof u, w); cat_(t, a->name); cat_(t, "..."); say(t); u8 *b = mem()->text; u32 n = 0; int st = update_get(u, b, HJS_SRC_MAX + 1, &n, 0);
    if (st != 200) { say(st <= 0 ? "Can't reach the Store" : "GitHub didn't give the program: try again later"); sound_play(SND_ERROR); return; }
    u8 h[32]; sha256(b, n, h); if (n != a->size || mem_cmp(h, a->sha, 32)) { say("It doesn't match the list: try again in 5 minutes"); sound_play(SND_ERROR); return; }      /* (just updated, or damaged on the way) */
    u16 fd, ft; fat_now(&fd, &ft); FatEnt x; if (!fat_stat("/halcyon", &x)) fat_mkdir("/", "halcyon", fd, ft); if (!fat_stat("/halcyon/apps", &x)) fat_mkdir("/halcyon", "apps", fd, ft);
    if (!fat_save("/halcyon/apps", f, b, n, fd, ft)) { char m[90] = "Not saved: "; cat_(m, fat_write_error()); say(m); sound_play(SND_ERROR); return; }
    int was = have(a->id) >= 0; scan(); say(was ? "Updated" : "Got it. It's in Start > Accessories > Apps too."); sound_play(SND_TADA);
}
static void drop(const Ent *a) { char p[64]; path_of(p, a->id); if (!apps_sd() || !fat_erase(p, 0)) { say("It couldn't be removed"); sound_play(SND_ERROR); return; } if (tab) sel = -1; scan(); say("Removed (its save is still on the SD card)"); sound_play(SND_DING); }

/* ---- the window ---- */
static int rows(void) { return tab ? ni : ns; }
static const Ent *ent(int i) { return i < 0 || i >= rows() ? 0 : tab ? &mem()->in[i] : &mem()->st[i]; }
static void size_text(char *o, u32 n) { char q[12]; itoa_((int)((n + 1023) / 1024), q); cat_n(o, 60, q); cat_n(o, 60, " KB"); }
void hst_draw(int cx, int cy) {
    if (!mem()) return; gfx_fill(cx, cy, W, H, C_FACE); const Ent *a = sel >= 0 ? ent(sel) : 0;
    gfx_button(cx + 2, cy + 2, 76, 16, !tab, "Get apps"); gfx_button(cx + 80, cy + 2, 76, 16, tab, "My apps"); gfx_button(cx + 238, cy + 2, 64, 16, hot == 2, a ? "Back" : tab ? "Rescan" : "Refresh");
    gfx_fill(cx + 2, cy + 21, W - 4, 160, C_PAPER); gfx_bevel(cx + 2, cy + 21, W - 4, 160, 1);
    if (a) {
        int y = cy + 28; draw_icon(a, cx + 12, y, 3); gfx_clip(cx + 68, y, W - 74, 60); gfx_textz(cx + 70, y + 2, a->name, C_TEXT, 3); char t[60] = "by "; cat_(t, a->by[0] ? a->by : "someone"); gfx_text(cx + 70, y + 23, t, C_SHADOW); t[0] = 0; if (a->kind[0]) { cat_(t, a->kind); cat_(t, ", "); } if (a->ver[0]) { cat_(t, "version "); cat_(t, a->ver); cat_(t, ", "); } size_text(t, a->size); gfx_text(cx + 70, y + 35, t, C_SHADOW); gfx_noclip();
        const char *s = a->about; for (int l = 0; l < 6 && *s; l++) { char v[50]; int k = 0, sp = 0; while (s[k] && k < 46) { if (s[k] == ' ') sp = k; k++; } if (s[k] && sp) k = sp; memcpy(v, s, (u32)k); v[k] = 0; gfx_text(cx + 12, y + 56 + l * 11, v, C_TEXT); s += k; while (*s == ' ') s++; }
        if (a->uses) gfx_text(cx + 12, y + 56 + 66, "Talks to Claude, with a key of your own", RGB(30,110,60));
        int h = tab ? 1 : here(a); if (h) gfx_button(cx + 12, cy + 156, 84, 20, hot == 20, "Open"); if (h != 1) gfx_button(cx + (h ? 102 : 12), cy + 156, 84, 20, hot == 21, h ? "Update" : "Get"); if (h) gfx_button(cx + 206, cy + 156, 84, 20, hot == 22, sure ? "Sure?" : "Remove");
    } else {
        int n = rows(); for (int i = 0; i < ROWS && top_ + i < n; i++) {
            const Ent *q = ent(top_ + i); int y = cy + 25 + i * ROW, on = hot == 10 + i; if (on) gfx_fill(cx + 4, y - 1, W - 22, ROW - 1, C_SEL); draw_icon(q, cx + 10, y + 6, 1); u16 c = on ? C_WHITE : C_TEXT, d = on ? C_WHITE : C_SHADOW;
            gfx_clip(cx + 34, y, W - 100, ROW); gfx_text(cx + 34, y + 5, q->name, c); gfx_text(cx + 35, y + 5, q->name, c); char t[60] = ""; if (q->kind[0]) { cat_(t, q->kind); cat_(t, " by "); } else cat_(t, "by "); cat_(t, q->by[0] ? q->by : "someone"); gfx_text(cx + 34, y + 16, t, d); gfx_noclip();
            int h = tab ? 1 : here(q); if (h == 2 || !tab) { const char *w = h == 2 ? "Update" : h ? "Here" : "Get"; gfx_text(cx + W - 24 - gfx_textw(w), y + 10, w, on ? C_WHITE : h == 1 ? C_SHADOW : RGB(30,110,60)); } gfx_hline(cx + 8, y + ROW - 3, W - 30, C_FACE);
        }
        if (!n) { gfx_text(cx + 12, cy + 32, tab ? "Nothing here yet. Tap Get apps." : "Tap Refresh to see what there is.", C_SHADOW); if (tab) gfx_text(cx + 12, cy + 46, "(Made your own? Put it in /halcyon/apps.)", C_SHADOW); }
        int sx = cx + W - 16; gfx_button(sx, cy + 22, 13, 79, 0, 0); gfx_button(sx, cy + 101, 13, 79, 0, 0); for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, cy + 58 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, cy + 142 - k, 2 * k + 1, C_TEXT); }
    }
    gfx_clip(cx + 4, cy + 183, W - 8, 13); gfx_text(cx + 6, cy + 186, status[0] ? status : tab ? "They're in Start > Accessories > Apps too" : "Programs made for Halcyon", C_SHADOW); gfx_noclip();
}
static void move(int d) { int n = rows(); top_ += d; if (top_ > n - ROWS) top_ = n - ROWS; if (top_ < 0) top_ = 0; ui_dirty(); }
void hst_press(int x, int y) {
    if (!mem()) return; int s = sure; sure = 0;
    if (y < 19) { if (x < 79) { tab = 0; sel = -1; top_ = 0; status[0] = 0; if (!ns) refresh(); } else if (x < 158) { tab = 1; sel = -1; top_ = 0; status[0] = 0; scan(); } else if (x >= 238) { hot = 2; if (sel >= 0) { sel = -1; status[0] = 0; } else if (tab) { scan(); status[0] = 0; } else { ui_draw_now(); refresh(); } } return; }
    const Ent *a = sel >= 0 ? ent(sel) : 0;
    if (a) { int h = tab ? 1 : here(a); if (h && in(x, y, 12, 156, 84, 20)) { hot = 20; run(a); } else if (h != 1 && in(x, y, h ? 102 : 12, 156, 84, 20)) { hot = 21; ui_draw_now(); get(a); } else if (h && in(x, y, 206, 156, 84, 20)) { if (!s) { sure = 1; say("Tap again to remove it"); } else { hot = 22; drop(a); } } return; }
    if (y < 21 || y >= 181) return; if (x >= W - 17) { move(y < 101 ? -ROWS : ROWS); return; } int r = (y - 24) / ROW; if (r >= 0 && r < ROWS && top_ + r < rows()) { hot = 10 + r; ui_draw_now(); sel = top_ + r; status[0] = 0; sound_play(SND_CLICK); }
}
void hst_release(void) { hot = -1; ui_dirty(); }
void hst_scroll(int dy) { static int acc; if (sel >= 0) return; acc += dy; while (acc >= ROW) { acc -= ROW; move(1); } while (acc <= -ROW) { acc += ROW; move(-1); } }
void hst_open(void) { if (!mem()) return; hst_count(); hot = -1; sure = 0; if (!ns && net_cfg.up) { ui_draw_now(); refresh(); } else if (!ns && ni) tab = 1; }
