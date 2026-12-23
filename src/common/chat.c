/* Chat: a small IRC client (the chat rooms of the nineties, still alive today). TLS, one server at
 * a time, up to six rooms or private talks. Halcyon's network has one connection, so Chat lets go
 * of it when another program needs it, and joins its rooms again when you come back to it.
 * Private messages are off until you turn them on; people can be ignored; settings in CHAT.CFG. */
#include "text.h"
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "net.h"
#include "tls.h"
#include "sound.h"

int apps_sd(void); void fat_now(u16 *fd, u16 *ft); const char *apps_cfg_dir(void); const char *ui_front_name(void);
#define CW 304
#define CH_ 196
#define ROOMS 6
#define PEOPLE 220
#define LINES 260
#define TXT 360
typedef struct { char name[40]; char topic[160]; char who[PEOPLE][18]; int n, unread, joined, call; } Room;   /* room 0: the server's own words */
static Room rm[ROOMS]; static int nrm, cur;
typedef struct { u8 room, kind; char nick[18]; char t[TXT]; } Line;    /* kind: 0 said, 1 action, 2 news (joins...), 3 yours, 4 mentions you */
static Line ln[LINES]; static int lhead, lcount;
static char nick[18], want_nick[18], server[64] = "irc.libera.chat", room[40]; static int privs; static char ign[16][18]; static int nign;
enum { OFF, ON, PAUSED }; static int state, registered, loaded_cfg, view, scroll, hot = -1, people, ptop, psel = -1; static char status[80];   /* view: 0 talk, 1 find rooms */
static char cin[2100]; static u32 cn; static u32 last_rx, last_try, ping_at; static int tries, drop_line;
static const char *const servers[3] = { "irc.libera.chat", "irc.oftc.net", "irc.rizon.net" };
/* the server's list of rooms, busiest first */
#define NLIST 100
static struct { char name[40], topic[100]; int n; } rl[NLIST]; static int nrl, rtop, listing;

static int lo(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int eq(const char *a, const char *b) { while (*a && lo(*a) == lo(*b)) { a++; b++; } return !*a && !*b; }
static void copy(char *o, const char *s, int max) { int k = 0; for (; s[k] && k < max - 1; k++) o[k] = s[k]; o[k] = 0; }
static void say(const char *m) { copy(status, m, sizeof status); ui_dirty(); }
static int isroom(const char *n) { return n[0] == '#' || n[0] == '&'; }
static int find(const char *n) { for (int i = 1; i < nrm; i++) if (eq(rm[i].name, n)) return i; return -1; }
static int ignored(const char *n) { for (int i = 0; i < nign; i++) if (eq(ign[i], n)) return 1; return 0; }

/* ---- settings ---- */
static void cfg_save(void) {
    static char t[1200]; t[0] = 0; cat_(t, "nick="); cat_(t, want_nick); cat_(t, "\nserver="); cat_(t, server); cat_(t, "\nroom="); cat_(t, room); cat_(t, privs ? "\nprivate=1\n" : "\nprivate=0\n");
    for (int i = 0; i < nign; i++) { cat_(t, "ignore="); cat_(t, ign[i]); cat_(t, "\n"); }
    u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), "CHAT.CFG", t, (u32)strlen_(t), fd, ft);
}
static void clean_nick(char *o, const char *s) {             /* what servers accept */
    int k = 0; for (; *s && k < 16; s++) { char c = *s; int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '|' || c == '[' || c == ']' || (k && ((c >= '0' && c <= '9') || c == '-')); if (ok) o[k++] = c; } o[k] = 0;
}
static void clean_room(char *o, const char *s) { int k = 0; while (*s == ' ') s++; if (*s && *s != '#' && *s != '&') o[k++] = '#'; for (; *s && k < 38; s++) if ((u8)*s > ' ' && *s != ',' && *s != ':') o[k++] = *s; o[k] = 0; if (k == 1) o[0] = 0; }
static void cfg_load(void) {
    if (loaded_cfg || !apps_sd_soon()) return; loaded_cfg = 1; static char t[1400]; u32 got = 0; char p[40] = ""; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "CHAT.CFG");
    if (apps_sd() && fat_read(p, t, sizeof t - 1, &got)) { t[got] = 0;
        for (char *l = t; *l;) { char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
            if (!mem_cmp(l, "nick=", 5)) clean_nick(want_nick, l + 5); else if (!mem_cmp(l, "server=", 7) && l[7]) copy(server, l + 7, sizeof server); else if (!mem_cmp(l, "room=", 5)) clean_room(room, l + 5); else if (!mem_cmp(l, "private=", 8)) privs = l[8] == '1'; else if (!mem_cmp(l, "ignore=", 7) && nign < 16) copy(ign[nign++], l + 7, 18);
            *e = sv; l = *e ? e + 1 : e; } }
    if (!want_nick[0]) { u8 r[2]; plat_random(r, 2); char n[8]; itoa_(1000 + (r[0] | r[1] << 8) % 9000, n); cat_(want_nick, "halcyon"); cat_(want_nick, n); }
}

/* ---- lines of talk ---- */
static void add(int r, int kind, const char *who, const char *text) {
    int at = (lhead + lcount) % LINES; if (lcount == LINES) { lhead = (lhead + 1) % LINES; } else lcount++;
    Line *l = &ln[at]; l->room = (u8)r; l->kind = (u8)kind; copy(l->nick, who, 18); copy(l->t, text, TXT);
    if (r != cur || view) { if (kind != 2) rm[r].unread = rm[r].unread < 99 ? rm[r].unread + 1 : 99; if (kind == 4) rm[r].call = 1; } else if (scroll && kind != 3) scroll++;
    ui_dirty();
}
static void news(int r, const char *a, const char *b, const char *c, const char *d) { static char t[TXT * 2]; t[0] = 0; const char *const p[4] = { a, b, c, d }; for (int i = 0; i < 4; i++) if (p[i] && strlen_(t) + strlen_(p[i]) < TXT) cat_(t, p[i]); add(r, 2, "", t); }
static int room_get(const char *n) {
    int i = find(n); if (i >= 0) return i; if (nrm >= ROOMS) return -1;
    i = nrm++; memset(&rm[i], 0, sizeof rm[i]); copy(rm[i].name, n, 40); return i;
}
static void room_drop(int i) {
    if (i <= 0 || i >= nrm) return; for (int k = i; k + 1 < nrm; k++) rm[k] = rm[k + 1]; nrm--;
    int out = 0; for (int k = 0; k < lcount; k++) { Line *a = &ln[(lhead + k) % LINES]; if (a->room == i) continue; if (a->room > i) a->room--; if (out != k) ln[(lhead + out) % LINES] = *a; out++; } lcount = out;
    if (cur >= i) cur--; if (cur < 0) cur = 0; if (!cur && nrm > 1) cur = 1; scroll = 0;
}
static int person(Room *r, const char *n) { for (int i = 0; i < r->n; i++) if (eq(r->who[i], n)) return i; return -1; }
static void enter(Room *r, const char *n) { if (person(r, n) >= 0 || r->n >= PEOPLE) return; int i = r->n++; while (i > 0) { const char *a = r->who[i - 1], *b = n; while (*a && lo(*a) == lo(*b)) { a++; b++; } if (lo(*a) <= lo(*b)) break; copy(r->who[i], r->who[i - 1], 18); i--; } copy(r->who[i], n, 18); }
static int leave_(Room *r, const char *n) { int i = person(r, n); if (i < 0) return 0; for (; i + 1 < r->n; i++) copy(r->who[i], r->who[i + 1], 18); r->n--; psel = -1; return 1; }

/* ---- the line to the server ---- */
static void lost(const char *why) { tls_close(); net_line_hook = 0; state = PAUSED; registered = 0; cn = 0; for (int i = 0; i < nrm; i++) rm[i].joined = 0; last_try = plat_ms(); say(why); }
static void taken(void) { state = PAUSED; registered = 0; cn = 0; tries = 0; for (int i = 0; i < nrm; i++) rm[i].joined = 0; tcp_close(); last_try = plat_ms(); say("Paused: the line is in use"); }
static void send(const char *a, const char *b, const char *c, const char *d) {        /* one line, as UTF-8 */
    static char o[1100]; u32 k = 0; const char *const p[4] = { a, b, c, d }; if (state != ON) return;
    for (int i = 0; i < 4; i++) for (const char *q = p[i]; q && *q && k < 500; q++) if (*q != '\r' && *q != '\n') k += (u32)font_utf8((u8)*q, o + k);
    o[k++] = '\r'; o[k++] = '\n'; if (tls_send((const u8 *)o, k) < 0) lost("The connection was lost");
}
static void slog(int ok, const char *m) { (void)ok; copy(status, m, sizeof status); ui_draw_now(); }
static int lookup(u8 ip[4]) {                                 /* the server's address: the router first, then two public name servers */
    static const u8 pub[2][4] = { { 1, 1, 1, 1 }, { 8, 8, 8, 8 } }; if (net_dns(server, ip, 0)) return 1;
    u8 keep[4]; memcpy(keep, net_cfg.dns, 4); int ok = 0; for (int i = 0; i < 2 && !ok; i++) { memcpy(net_cfg.dns, pub[i], 4); ok = net_dns(server, ip, 0); } memcpy(net_cfg.dns, keep, 4); return ok || net_dns(server, ip, 0);
}
static void connect_(void) {
    if (!net_cfg.up) { say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return; }
    last_try = plat_ms(); u8 ip[4]; http_stream_take(); http_close(); net_line_hook = 0;
    slog(1, "Connecting..."); if (!lookup(ip)) { copy(status, "Can't find ", sizeof status); int k = strlen_(status); copy(status + k, server, 40); cat_(status, ". Try Next"); say(status); state = nrm ? PAUSED : OFF; return; }
    if (!tls_connect(server, ip, 6697, 0, slog)) { char m[80] = "No connection: "; int k = strlen_(m); copy(m + k, tls_cert_failed() ? "its certificate isn't trusted" : tls_error(), 60); say(m); sound_play(SND_ERROR); state = nrm ? PAUSED : OFF; return; }
    state = ON; registered = 0; cn = 0; drop_line = 0; last_rx = ping_at = plat_ms(); net_line_hook = taken; if (!nrm) { nrm = 1; memset(&rm[0], 0, sizeof rm[0]); copy(rm[0].name, "Server", 40); cur = 0; }
    copy(nick, want_nick, 18); send("NICK ", nick, 0, 0); send("USER halcyon 0 * :Halcyon", 0, 0, 0); say("Saying hello...");
}
static void hang_up(void) { if (state == ON) { send("QUIT :Halcyon", 0, 0, 0); if (state == ON) tls_close(); } net_line_hook = 0; state = OFF; registered = 0; nrm = 0; cur = 0; lcount = 0; view = 0; people = 0; nrl = 0; tries = 0; status[0] = 0; ui_dirty(); }
static void ask_list(void) { nrl = 0; rtop = 0; listing = 1; send("LIST >20", 0, 0, 0); say("Asking for the rooms..."); }
static int grown_up(const char *a) {                          /* rooms that say they're for adults aren't offered */
    static const char *const w[] = { "sex", "xxx", "nsfw", "porn", "adult", "18+", "erotic", "hentai", "fetish", "kink", "nude", 0 };
    for (int i = 0; w[i]; i++) for (const char *p = a; *p; p++) { const char *q = p, *z = w[i]; while (*z && lo(*q) == *z) { q++; z++; } if (!*z) return 1; } return 0;
}
static void strip(char *s) {                                  /* colours and bold */
    char *o = s; for (; *s; s++) { if (*s == 3) { int d = 0; while (d < 2 && s[1] >= '0' && s[1] <= '9') { s++; d++; } if (d && s[1] == ',' && s[2] >= '0' && s[2] <= '9') { s++; d = 0; while (d < 2 && s[1] >= '0' && s[1] <= '9') { s++; d++; } } continue; } if (*s == 4) { int d = 0; while (d < 6 && ((s[1] >= '0' && s[1] <= '9') || (lo(s[1]) >= 'a' && lo(s[1]) <= 'f'))) { s++; d++; } continue; } if ((u8)*s < 32) continue; *o++ = *s; } *o = 0;
}
static int mentions(const char *t) { int n = strlen_(nick); if (!n) return 0; for (const char *p = t; *p; p++) { int k = 0; while (k < n && lo(p[k]) == lo(nick[k])) k++; char b = p > t ? p[-1] : ' ', a = p[n < k ? n : k]; if (k == n && !((lo(b) >= 'a' && lo(b) <= 'z')) && !((lo(a) >= 'a' && lo(a) <= 'z') || (a >= '0' && a <= '9'))) return 1; } return 0; }
static void handle(char *l) {
    char *who = (char *)"", *cmd, *arg[16]; int na = 0; { int n = (int)text_to_font(l, (u32)strlen_(l)); l[n] = 0; }
    if (*l == '@') { while (*l && *l != ' ') l++; while (*l == ' ') l++; }
    if (*l == ':') { who = ++l; while (*l && *l != ' ') { if (*l == '!') *l = 0; l++; } if (*l) *l++ = 0; }
    while (*l == ' ') l++; cmd = l; while (*l && *l != ' ') l++; if (*l) *l++ = 0;
    while (*l && na < 15) { while (*l == ' ') l++; if (*l == ':') { arg[na++] = l + 1; break; } if (!*l) break; arg[na++] = l; while (*l && *l != ' ') l++; if (*l) *l++ = 0; }
    for (int i = na; i < 16; i++) arg[i] = (char *)""; char *last = na ? arg[na - 1] : (char *)""; int me = eq(who, nick);
    if (eq(cmd, "PING")) { send("PONG :", last, 0, 0); return; }
    if (eq(cmd, "PRIVMSG") || eq(cmd, "NOTICE")) {
        if (ignored(who) || (!registered && *cmd == 'N')) return; int note = eq(cmd, "NOTICE"), act = 0; char *t = last;
        if (*t == 1) { if (note || mem_cmp(t + 1, "ACTION ", 7)) return; t += 8; act = 1; }
        strip(t); if (!*t) return; int r;
        if (isroom(arg[0])) { r = find(arg[0]); if (r < 0) return; }
        else if (note) r = 0;                                   /* the server and its helpers */
        else { r = find(who); if (r < 0) { if (!privs) return; r = room_get(who); if (r < 0) return; } }
        int hit = !note && (mentions(t) || !isroom(arg[0])); add(r, act ? (hit ? 4 : 1) : note ? 2 : hit ? 4 : 0, who, t);
        if (hit && !eq(ui_front_name(), "Chat")) { char m[90] = ""; cat_(m, who); cat_(m, ": "); int k = strlen_(m); copy(m + k, t, 60); ui_notify(m, 1, 6000); sound_play(SND_DING); }
        return;
    }
    if (eq(cmd, "JOIN")) { int r = me ? room_get(arg[0]) : find(arg[0]); if (r < 0) return; if (me) { rm[r].joined = 1; rm[r].n = 0; cur = r; view = 0; scroll = 0; status[0] = 0; news(r, "You're in ", arg[0], 0, 0); } else { enter(&rm[r], who); if (rm[r].n < 30) news(r, who, " came in", 0, 0); } return; }
    if (eq(cmd, "PART")) { int r = find(arg[0]); if (r < 0) return; if (me) room_drop(r); else { leave_(&rm[r], who); if (rm[r].n < 30) news(r, who, " left", 0, 0); } return; }
    if (eq(cmd, "QUIT")) { for (int r = 1; r < nrm; r++) if (leave_(&rm[r], who) && rm[r].n < 30) news(r, who, " went offline", 0, 0); return; }
    if (eq(cmd, "KICK")) { int r = find(arg[0]); if (r < 0) return; news(r, arg[1], " was sent out by ", who, 0); if (eq(arg[1], nick)) rm[r].joined = 0; else leave_(&rm[r], arg[1]); return; }
    if (eq(cmd, "NICK")) { if (me) copy(nick, last, 18); for (int r = 1; r < nrm; r++) if (leave_(&rm[r], who)) { enter(&rm[r], last); news(r, who, " is now ", last, 0); } else if (eq(rm[r].name, who)) copy(rm[r].name, last, 40); return; }
    if (eq(cmd, "TOPIC")) { int r = find(arg[0]); if (r > 0) { strip(last); copy(rm[r].topic, last, 160); news(r, who, " changed the topic", 0, 0); } return; }
    if (eq(cmd, "ERROR")) { char m[80] = "The server said: "; copy(m + 17, last, 60); lost(m); tries = 9; return; }
    int num = cmd[0] >= '0' && cmd[0] <= '9' ? (cmd[0] - '0') * 100 + (cmd[1] - '0') * 10 + cmd[2] - '0' : 0;
    switch (num) {
    case 0: return;
    case 1: registered = 1; tries = 0; copy(nick, arg[0], 18); say("Connected"); news(0, "Connected to ", server, " as ", nick); { int any = 0; for (int i = 1; i < nrm; i++) if (isroom(rm[i].name)) { send("JOIN ", rm[i].name, 0, 0); any = 1; } if (!any) { if (room[0]) send("JOIN ", room, 0, 0); else { view = 1; ask_list(); } } } return;
    case 433: case 432: case 436: if (registered) { say("That nickname is taken"); return; } { int k = strlen_(nick); u8 r; plat_random(&r, 1); if (k > 13) k = 13; if (num == 432) { copy(nick, "halcyon", 18); k = 7; } nick[k++] = '_'; nick[k++] = (char)('0' + r % 10); nick[k] = 0; send("NICK ", nick, 0, 0); } return;
    case 332: { int r = find(arg[1]); if (r > 0) { strip(last); copy(rm[r].topic, last, 160); } return; }
    case 353: { int r = find(arg[2]); if (r < 0) return; for (char *p = last; *p;) { while (*p == ' ' || *p == '@' || *p == '+' || *p == '%' || *p == '&' || *p == '~') p++; char *e = p; while (*e && *e != ' ') e++; char sv = *e; *e = 0; if (*p) enter(&rm[r], p); *e = sv; p = e; } return; }
    case 322: { if (!listing) return; int n = 0; for (char *p = arg[2]; *p >= '0' && *p <= '9'; p++) n = n * 10 + *p - '0'; strip(last); if (grown_up(arg[1]) || grown_up(last)) return;
        int i = nrl < NLIST ? nrl++ : n > rl[NLIST - 1].n ? NLIST - 1 : -1; if (i < 0) return; while (i > 0 && rl[i - 1].n < n) { rl[i] = rl[i - 1]; i--; } copy(rl[i].name, arg[1], 40); copy(rl[i].topic, last, 100); rl[i].n = n; return; }
    case 323: listing = 0; if (!cur) view = 1; say(view ? nrl ? "Tap a room to join it" : "No rooms in the list: type a name" : ""); return;
    case 372: case 375: case 376: case 366: case 333: case 321: case 2: case 3: case 4: case 5: case 250: case 251: case 252: case 253: case 254: case 255: case 265: case 266: case 396: case 328: return;
    case 401: news(cur, arg[1], " isn't here", 0, 0); return;
    case 404: news(cur, "Not sent: you can't talk in this room", 0, 0, 0); return;
    case 471: say("That room is full"); return; case 473: say("That room is by invitation only"); return; case 474: say("That room doesn't let you in"); return; case 475: say("That room needs a password"); return;
    case 477: say("That room is for registered nicknames"); return; case 403: case 405: case 476: say("Can't join that room"); return;
    default: if (num >= 400) { strip(last); say(last); add(0, 2, "", last); } return;
    }
}
void chat_step(void) {                                        /* every frame */
    if (state == OFF) return; u32 now = plat_ms();
    if (state == PAUSED) {                                    /* back when Chat is in front and nothing else is using the line */
        if (tries < 5 && now - last_try > 4000u * (u32)(tries + 1) && eq(ui_front_name(), "Chat") && net_cfg.up && http_stream_state() != 1) { tries++; connect_(); } return;
    }
    static int skip; if (skip++ & 3) return;
    for (int g = 0; g < 4 && state == ON; g++) {
        static u8 b[1024]; int r = tls_recv_some(b, sizeof b, 1); if (r == -2) break; if (r <= 0) { lost("The connection was lost"); break; }
        last_rx = now; for (int i = 0; i < r && state == ON; i++) { if (b[i] == '\n') { if (cn && cin[cn - 1] == '\r') cn--; cin[cn] = 0; if (cn) handle(cin); cn = 0; } else if (b[i] && cn < sizeof cin - 1) cin[cn++] = (char)b[i]; }
    }
    if (state == ON && now - last_rx > 120000 && now - ping_at > 60000) { ping_at = now; send("PING :halcyon", 0, 0, 0); }
    if (state == ON && now - last_rx > 240000) lost("The server went quiet");
}

/* ---- what you type ---- */
static char typed[300]; static void joinroom(const char *n) { static char r[40]; clean_room(r, n); if (!r[0]) return; int i = find(r); if (i > 0 && rm[i].joined) { cur = i; view = 0; return; } if (i < 0 && nrm >= ROOMS) { say("Six at once is the most: leave one first"); return; } send("JOIN ", r, 0, 0); copy(room, r, 40); cfg_save(); say("Joining..."); }
static void ignore_(const char *n) { if (ignored(n) || !n[0]) return; if (nign == 16) { for (int i = 1; i < 16; i++) copy(ign[i - 1], ign[i], 18); nign--; } copy(ign[nign++], n, 18); cfg_save(); char m[60] = "You won't see messages from "; cat_(m, n); say(m); }
static void talk(const char *n) { if (eq(n, nick)) return; int i = room_get(n); if (i < 0) { say("Six at once is the most: leave one first"); return; } cur = i; view = 0; people = 0; scroll = 0; rm[i].unread = rm[i].call = 0; }
static void said(int ok) {
    if (!ok || !typed[0]) return; char *t = typed; if (state != ON || !registered) { say("Not connected"); return; }
    if (t[0] == '/' && t[1] != '/') {
        char *c = t + 1, *a = c; while (*a && *a != ' ') a++; if (*a) *a++ = 0;
        if (eq(c, "me")) { if (cur > 0 && *a) { char x[270] = ""; cat_(x, a); cat_(x, "\001"); send("PRIVMSG ", rm[cur].name, " :\001ACTION ", x); add(cur, 1, nick, a); scroll = 0; } return; }
        if (eq(c, "join")) joinroom(a); else if (eq(c, "nick")) { char n[18]; clean_nick(n, a); if (n[0]) { copy(want_nick, n, 18); cfg_save(); send("NICK ", n, 0, 0); } }
        else if (eq(c, "msg")) { char *m = a; while (*m && *m != ' ') m++; if (*m) *m++ = 0; if (*a && *m) { talk(a); add(cur, 3, nick, m); send("PRIVMSG ", a, " :", m); } }
        else if (eq(c, "ignore")) ignore_(a); else if (eq(c, "part") || eq(c, "leave")) { if (cur > 0) { if (isroom(rm[cur].name)) send("PART ", rm[cur].name, 0, 0); else room_drop(cur); } } else if (eq(c, "list")) { view = 1; ask_list(); } else if (eq(c, "quit")) hang_up(); else say("Commands: /me /join /nick /msg /ignore /leave /quit");
        return;
    }
    if (cur < 1) { say("Join a room first: tap Rooms"); return; }
    send("PRIVMSG ", rm[cur].name, " :", t); add(cur, 3, nick, t); scroll = 0;
}
static void t_nick(int ok) { if (ok) { char n[18]; clean_nick(n, typed); if (n[0]) { copy(want_nick, n, 18); cfg_save(); } } }
static void t_server(int ok) { char *t = typed; int k = 0; while (*t == ' ') t++; for (; t[k] > ' ' && t[k] != '/' && t[k] != ':'; k++) {} t[k] = 0; if (ok && k) { copy(server, t, sizeof server); cfg_save(); } }
static void t_room(int ok) { if (ok) { clean_room(room, typed); cfg_save(); } }
static void t_join(int ok) { if (ok && typed[0]) joinroom(typed); }

/* ---- the window ---- */
static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h) { gfx_fill(x, y, w, h, C_PAPER); gfx_bevel(x, y, w, h, 1); }
static u16 nick_col(const char *n) { static const u16 c[8] = { RGB(170,40,40), RGB(30,90,170), RGB(20,120,60), RGB(150,80,10), RGB(120,50,150), RGB(0,120,130), RGB(170,40,110), RGB(80,90,30) }; u32 h = 0; for (; *n; n++) h = h * 31 + (u32)lo(*n); u16 k = c[(h ^ h >> 7) & 7]; return (C_PAPER >> 11) < 12 ? gfx_mix(k, C_WHITE, 17) : k; }
#define TY 32
#define TB 175
static int cols(void) { return (CW - 26 - (people ? 96 : 0)) / 6; }
/* one line of talk broken into rows of n characters; draws row `want` onwards or counts */
static int wrap(const Line *l, int n, int x, int y, int from, int upto) {     /* rows from..upto-1 are drawn at y + (row-from)*10 (x < 0: only count) */
    char h[24] = ""; int hl = 0; if (l->kind != 2) { if (l->kind == 1) { cat_(h, "* "); cat_(h, l->nick); cat_(h, " "); } else { cat_(h, l->nick); cat_(h, ": "); } hl = strlen_(h); }
    const char *t = l->t; int row = 0; do {
        int room_ = n - (row ? 2 : hl), k = 0; if (room_ < 8) room_ = 8; int L = strlen_(t); if (L <= room_) k = L; else { k = room_; while (k > room_ / 2 && t[k] != ' ') k--; if (t[k] != ' ') k = room_; }
        if (x >= 0 && row >= from && row < upto) { char b[64]; int q = 0; for (; q < k && q < 63; q++) b[q] = t[q]; b[q] = 0; int yy = y + (row - from) * 10; if (l->kind == 4) gfx_tint(x - 2, yy - 1, n * 6 + 4, 10, C_SEL, 7); if (!row && hl) gfx_text(x, yy, h, l->kind == 3 ? C_SEL : nick_col(l->nick)); gfx_text(x + (row ? 12 : hl * 6), yy, b, l->kind == 2 ? C_SHADOW : C_TEXT); }
        t += k; while (*t == ' ') t++; row++;
    } while (*t && row < 30); return row;
}
static void draw_talk(int cx, int cy) {
    int n = cols(), h = TB - TY, rows = (h - 4) / 10, w = CW - 18 - (people ? 96 : 0); field(cx + 2, cy + TY, w, h); gfx_clip(cx + 3, cy + TY + 1, w - 2, h - 2);
    int left = rows, skip = scroll;                             /* from the newest upwards */
    for (int i = lcount - 1; i >= 0 && left > 0; i--) { const Line *l = &ln[(lhead + i) % LINES]; if (l->room != cur) continue; int r = wrap(l, n, -1, 0, 0, 0), hi = r - skip; if (hi <= 0) { skip -= r; continue; } skip = 0; int lo_ = hi > left ? hi - left : 0; wrap(l, n, cx + 7, cy + TY + 3 + (left - (hi - lo_)) * 10, lo_, hi); left -= hi - lo_; }
    if (left == rows && scroll) scroll = 0; if (!cur && registered) { gfx_button(cx + 82, cy + TY + 40, 124, 24, hot == 16, "Choose a room"); gfx_textc(cx + 2, cy + TY + 72, w, "You're connected. Pick a room to start.", C_TEXT); } gfx_noclip();
    int sx = cx + w + 3; gfx_button(sx, cy + TY, 12, h / 2, 0, 0); gfx_button(sx, cy + TY + h / 2, 12, h - h / 2, 0, 0); for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, cy + TY + h / 4 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, cy + TY + h * 3 / 4 - k, 2 * k + 1, C_TEXT); }
    if (people && cur > 0) {
        Room *r = &rm[cur]; int px = cx + CW - 94, ph = h - 16; field(px, cy + TY, 92, ph); int pr = (ph - 4) / 10; gfx_clip(px + 1, cy + TY + 1, 90, ph - 2);
        for (int i = 0; i < pr && ptop + i < r->n; i++) { int k = ptop + i, y = cy + TY + 3 + i * 10; if (k == psel) gfx_fill(px + 2, y - 1, 88, 10, C_SEL); gfx_text(px + 5, y, r->who[k], k == psel ? C_WHITE : ignored(r->who[k]) ? C_SHADOW : nick_col(r->who[k])); } gfx_noclip();
        if (psel >= 0) { gfx_button(px, cy + TB - 15, 45, 15, hot == 30, "Talk"); gfx_button(px + 46, cy + TB - 15, 46, 15, hot == 31, "Ignore"); } else { gfx_button(px, cy + TB - 15, 45, 15, hot == 32, "Up"); gfx_button(px + 46, cy + TB - 15, 46, 15, hot == 33, "Down"); }
    }
}
static void draw_rooms(int cx, int cy) {
    field(cx + 2, cy + 18, CW - 18, 157); gfx_clip(cx + 3, cy + 19, CW - 20, 155);
    for (int i = 0; i < 7 && rtop + i < nrl; i++) { int k = rtop + i, y = cy + 21 + i * 22; char c[8]; itoa_(rl[k].n, c); gfx_text(cx + 7, y, rl[k].name, C_TEXT); gfx_text(cx + 8, y, rl[k].name, C_TEXT); gfx_text(cx + CW - 22 - gfx_textw(c), y, c, C_SEL); gfx_text(cx + 13, y + 10, rl[k].topic, C_SHADOW); }
    if (!nrl) gfx_text(cx + 8, cy + 26, !registered ? "Signing in to the server..." : listing ? "Asking the server for its rooms..." : "No list yet. Tap Refresh, or type a name.", C_SHADOW); gfx_noclip();
    int sx = cx + CW - 15; gfx_button(sx, cy + 18, 12, 78, 0, 0); gfx_button(sx, cy + 96, 12, 79, 0, 0); for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, cy + 55 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, cy + 138 - k, 2 * k + 1, C_TEXT); }
}
static void draw_hello(int cx, int cy) {
    gfx_text(cx + 8, cy + 9, "Nickname", C_TEXT); field(cx + 66, cy + 4, 150, 16); gfx_text(cx + 71, cy + 9, want_nick, C_TEXT);
    gfx_text(cx + 8, cy + 28, "Server", C_TEXT); field(cx + 66, cy + 23, 150, 16); gfx_clip(cx + 68, cy + 23, 146, 16); gfx_text(cx + 71, cy + 28, server, C_TEXT); gfx_noclip(); gfx_button(cx + 220, cy + 23, 40, 16, hot == 2, "Next");
    gfx_text(cx + 8, cy + 47, "Room", C_TEXT); field(cx + 66, cy + 42, 150, 16); gfx_text(cx + 71, cy + 47, room[0] ? room : "(choose from a list)", room[0] ? C_TEXT : C_SHADOW); if (room[0]) gfx_button(cx + 220, cy + 42, 40, 16, hot == 5, "Clear");
    gfx_fill(cx + 66, cy + 63, 11, 11, C_PAPER); gfx_bevel(cx + 66, cy + 63, 11, 11, 1); if (privs) { gfx_line(cx + 68, cy + 68, cx + 70, cy + 71, C_TEXT); gfx_line(cx + 70, cy + 71, cx + 74, cy + 65, C_TEXT); } gfx_text(cx + 82, cy + 65, "Let people send me private messages", C_TEXT);
    field(cx + 6, cy + 80, CW - 12, 76); static const char *const w[6] = { "Before you go in: chat rooms are public. Anyone", "can be there, and what you write may be kept.", "Never give your real name, address, school,", "phone number, photos or passwords. Others may", "see your Internet address. If someone bothers", "you: People > their name > Ignore, or Leave." };
    for (int i = 0; i < 6; i++) gfx_text(cx + 12, cy + 86 + i * 11, w[i], i ? C_TEXT : C_SEL);
    gfx_button(cx + CW / 2 - 50, cy + 160, 100, 18, hot == 4, "Connect"); gfx_clip(cx, cy + 182, CW, 12); gfx_textc(cx, cy + 184, CW, status, C_SHADOW); gfx_noclip();
}
static void c_draw(int cx, int cy) {
    cfg_load(); gfx_fill(cx, cy, CW, CH_, C_FACE); if (state == OFF) { draw_hello(cx, cy); return; }
    int tw = nrm > 1 ? (CW - 56) / (nrm > 4 ? nrm : 4) : (CW - 56) / 4;
    for (int i = 0; i < nrm; i++) { int x = cx + 2 + i * tw, on = i == cur && !view; gfx_button(x, cy + 2, tw - 1, 14, on, 0); gfx_clip(x + 2, cy + 2, tw - 5, 14); char t[48] = ""; if (rm[i].unread) { char n[6]; itoa_(rm[i].unread, n); cat_(t, n); cat_(t, " "); } cat_(t, rm[i].name); gfx_text(x + 4, cy + 5, t, rm[i].call ? RGB(200,40,40) : rm[i].unread ? C_SEL : C_TEXT); gfx_noclip(); }
    gfx_button(cx + CW - 52, cy + 2, 50, 14, hot == 10 || view == 1, "Rooms");
    if (view) draw_rooms(cx, cy);
    else { Room *r = &rm[cur]; char t[220] = ""; if (cur && isroom(r->name)) { itoa_(r->n, t); cat_(t, r->n == 1 ? " person  " : r->n >= PEOPLE ? "+ people  " : " people  "); } cat_(t, cur ? r->topic : server); gfx_clip(cx + 4, cy + 18, CW - 8, 12); gfx_text(cx + 5, cy + 20, t, C_SHADOW); gfx_noclip(); draw_talk(cx, cy); }
    int y = cy + 178; if (view) { gfx_button(cx + 2, y, 74, 16, hot == 11, "By name..."); gfx_button(cx + 78, y, 56, 16, hot == 12, "Refresh"); gfx_clip(cx + 138, y, CW - 140, 16); gfx_text(cx + 140, y + 5, status, C_SHADOW); gfx_noclip(); return; }
    field(cx + 2, y, 168, 16); gfx_clip(cx + 4, y, 164, 16); gfx_text(cx + 7, y + 5, status[0] ? status : cur ? "Tap to write..." : registered ? "Tap to choose a room" : "Waiting for the server...", C_SHADOW); gfx_noclip();
    gfx_button(cx + 172, y, 44, 16, hot == 13 || people, "People"); gfx_button(cx + 218, y, 40, 16, hot == 14, "Leave"); gfx_button(cx + 260, y, 42, 16, hot == 15, "Quit");
}
static void show(int i) { cur = i; view = 0; scroll = 0; ptop = 0; psel = -1; rm[i].unread = rm[i].call = 0; }
static void c_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (state == OFF) {
        if (in(x, y, 66, 4, 150, 16)) { copy(typed, want_nick, 17); ui_keyboard("Nickname (not your real name)", typed, 16, 0, t_nick); } else if (in(x, y, 66, 23, 150, 16)) { copy(typed, server, 60); ui_keyboard("IRC server", typed, 60, 0, t_server); }
        else if (in(x, y, 220, 23, 40, 16)) { hot = 2; int i = 0; while (i < 3 && !eq(servers[i], server)) i++; copy(server, servers[i < 2 ? i + 1 : 0], sizeof server); cfg_save(); } else if (in(x, y, 66, 42, 150, 16)) { copy(typed, room, 40); ui_keyboard("Room to join (empty: a list)", typed, 38, 0, t_room); }
        else if (in(x, y, 220, 42, 40, 16)) { room[0] = 0; cfg_save(); } else if (in(x, y, 62, 60, 236, 17)) { privs = !privs; cfg_save(); sound_play(SND_CLICK); } else if (in(x, y, CW / 2 - 50, 160, 100, 18)) { hot = 4; connect_(); } return;
    }
    if (y < 17) { if (x >= CW - 52) { hot = 10; view = !view || !cur; if (view && !nrl && !listing && registered) ask_list(); status[0] = view ? status[0] : 0; return; } int tw = nrm > 1 ? (CW - 56) / (nrm > 4 ? nrm : 4) : (CW - 56) / 4, i = (x - 2) / tw; if (i >= 0 && i < nrm) { show(i); if (i || registered) status[0] = 0; } return; }
    if (!view && !cur && registered && y >= TY && y < TB && x < CW - 18) { hot = 16; view = 1; if (!nrl && !listing) ask_list(); return; }      /* the server's page: anywhere opens the list */
    if (view) {
        if (y >= 178) { if (x < 76) { typed[0] = 0; hot = 11; ui_keyboard("Join which room?", typed, 38, 0, t_join); } else if (x < 134) { hot = 12; ask_list(); } return; }
        if (x >= CW - 16) { rtop += y < 96 ? -6 : 6; if (rtop > nrl - 7) rtop = nrl - 7; if (rtop < 0) rtop = 0; return; } int k = rtop + (y - 20) / 22; if (y >= 20 && k < nrl && k < rtop + 7) joinroom(rl[k].name); return;
    }
    if (y >= 178) {
        if (x < 171) { status[0] = 0; if (cur) { typed[0] = 0; ui_keyboard(rm[cur].name, typed, 250, 0, said); } else { view = 1; if (!nrl && !listing && registered) ask_list(); } }
        else if (x < 217) { hot = 13; people = !people && cur > 0 && isroom(rm[cur].name); ptop = 0; psel = -1; } else if (x < 259) { hot = 14; if (cur > 0) { if (isroom(rm[cur].name) && rm[cur].joined && state == ON) send("PART ", rm[cur].name, 0, 0); else room_drop(cur); } } else hang_up(); return;
    }
    if (people && cur > 0 && x >= CW - 94) {
        Room *r = &rm[cur]; int pr = (TB - TY - 20) / 10; if (y >= TB - 15) { int L = x < CW - 48; if (psel >= 0 && psel < r->n) { char n[18]; copy(n, r->who[psel], 18); psel = -1; hot = L ? 30 : 31; if (L) { if (privs) talk(n); else say("Private messages are off (Quit to change)"); } else ignore_(n); } else { hot = L ? 32 : 33; ptop += L ? -pr : pr; if (ptop > r->n - pr) ptop = r->n - pr; if (ptop < 0) ptop = 0; } return; }
        int k = ptop + (y - TY - 3) / 10; if (y >= TY && k < r->n) psel = k == psel ? -1 : k; return;
    }
    int w = CW - 18 - (people ? 96 : 0); if (x >= w + 3 && x < w + 16 && y >= TY && y < TB) { if (y < (TY + TB) / 2) scroll += 8; else { scroll -= 8; if (scroll < 0) scroll = 0; } }
}
static void c_release(void) { hot = -1; }
static void c_scroll(int dx, int dy) { (void)dx; static int acc; acc += dy; while (acc >= 10) { acc -= 10; if (view) { if (rtop + 7 < nrl) rtop++; } else if (scroll) scroll--; } while (acc <= -10) { acc += 10; if (view) { if (rtop) rtop--; } else scroll++; } ui_dirty(); }
static void c_open(int arg) { (void)arg; cfg_load(); }
static void c_close(void) { hang_up(); }
const char *const icon_chat[] = {                                /* two speech balloons */
"..kkkkkkkkk.....",".kyyyyyyyyyk....","kyyyyyyyyyyyk...","kyykkykkykkyk...","kyyyyyyyyyyyk...","kyyyyyyyyyyyk...",".kyyyyykkkkkkkk.","..kyykkccccccwck","..kykkccccccccck",".kkk.kckkckkckck",".....kccccccccck",".....kccccccccck","......kccccccck.",".......kkkkcck..","..........kcck..","...........kkk.."};
const App app_chat = { "Chat", icon_chat, CW, CH_, c_open, c_draw, c_press, 0, c_release, 0, 0, c_close, c_scroll };
