/* POP3 over TLS: log in, count, read the headers of the newest messages (TOP n 0), and read one
 * message (RETR n), turned into plain text: headers decoded (=?utf-8?B/Q?...?=), the text part of
 * a multipart message, base64 / quoted-printable undone, HTML reduced to its text. */
#include "text.h"
#include "platform.h"
#include "net.h"
#include "tls.h"
#include "mail.h"

MailCfg mail_cfg;
MailItem mail_items[MAIL_LIST]; int mail_n, mail_total;
static u8 rx[4096]; static u32 rx_n, rx_p;
static void (*LOG)(int, const char *);
static void say(int ok, const char *a, const char *b) { char m[96] = ""; cat_(m, a); if (b) { int k = strlen_(m); for (int i = 0; b[i] && k < 90; i++) m[k++] = b[i]; m[k] = 0; } if (LOG) LOG(ok, m); }
static int getc_(void) {
    if (rx_p >= rx_n) { int r = tls_recv(rx, sizeof rx, 15000); if (r <= 0) return -1; rx_n = (u32)r; rx_p = 0; }
    return rx[rx_p++];
}
static int line(char *o, int max) {                       /* one line, without CR LF; -1 on error */
    int k = 0, c;
    while ((c = getc_()) >= 0) { if (c == '\n') { if (k && o[k - 1] == '\r') k--; o[k] = 0; return k; } if (k < max - 1) o[k++] = (char)c; }
    o[k] = 0; return -1;
}
static int cmd(const char *c, const char *arg, char *reply, int rmax) {   /* "+OK ..." -> 1 */
    static char b[3600]; b[0] = 0; cat_(b, c); if (arg) cat_(b, arg); cat_(b, "\r\n");
    if (tls_send((const u8 *)b, (u32)strlen_(b)) < 0) return 0;
    if (line(reply, rmax) < 0) return 0;
    return reply[0] == '+';
}
/* a multi-line reply, dots unstuffed, up to max bytes (the rest is read and dropped) */
static int multi(char *out, u32 max, u32 *len) {
    u32 k = 0;                                             /* (a line can be of any length) */
    for (;;) {
        int c = getc_(); if (c == '.') { c = getc_(); if (c == '\r') { c = getc_(); if (c == '\n') break; } else if (c == '\n') break; }
        for (; c >= 0 && c != '\n'; c = getc_()) if (c && k + 2 < max) out[k++] = (char)c;
        if (c < 0) return 0;
        if (k && out[k - 1] == '\r') k--;
        if (k + 2 < max) out[k++] = '\n';
    }
    out[k] = 0; *len = k; return 1;
}
static u32 unb64(const char *s, u32 n, char *o);
/* a name lookup that keeps the reason it failed, and tries again once */
static char dns_why[64];
static void dns_log(int ok, const char *m) { if (!ok) { int k = 0; for (; m[k] && k < 63; k++) dns_why[k] = m[k]; dns_why[k] = 0; } }
static int lookup(const char *host, u8 ip[4]) {
    dns_why[0] = 0;
    if (net_dns(host, ip, dns_log)) return 1;
    if (!mem_cmp(dns_why, "No such host", 12)) return 0;      /* the name really doesn't exist: no point asking again */
    say(1, "Looking it up again...", 0);
    return net_dns(host, ip, dns_log);
}
static void lookup_failed(const char *what, const char *host) {
    char m[96] = ""; cat_(m, what); cat_(m, host);
    if (dns_why[0]) { cat_(m, " ("); int k = strlen_(m); for (int i = 0; dns_why[i] && k < 92; i++) m[k++] = dns_why[i]; m[k] = 0; if (k < 94) cat_(m, ")"); }
    say(0, m, 0);
}
/* ---- Google sign-in: a fresh access token from the refresh token, then AUTH XOAUTH2 ---- */
static char tok[2048]; static u32 tok_until;           /* the access token, and when it runs out (plat_ms) */
static void urlenc(char *o, const char *s) {
    static const char hx[] = "0123456789ABCDEF"; int k = strlen_(o);
    for (; *s; s++) { u8 c = (u8)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') o[k++] = (char)c;
        else { o[k++] = '%'; o[k++] = hx[c >> 4]; o[k++] = hx[c & 15]; } }
    o[k] = 0;
}
static int json_str(const char *j, const char *key, char *out, int max) {   /* "key": "value" */
    int L = strlen_(key);
    for (const char *p = j; *p; p++) {
        if (*p != '"' || mem_cmp(p + 1, key, L) || p[1 + L] != '"') continue;
        const char *q = p + 2 + L; while (*q == ' ' || *q == ':' || *q == '\n' || *q == '\r' || *q == '\t') q++;
        if (*q == '"') { q++; int k = 0; while (*q && *q != '"' && k < max - 1) out[k++] = *q++; out[k] = 0; return 1; }
        int k = 0; while (*q && *q != ',' && *q != '}' && *q != ' ' && *q != '\n' && k < max - 1) out[k++] = *q++; out[k] = 0; return 1;
    }
    out[0] = 0; return 0;
}
static int google_token(void) {
    if (tok[0] && (s32)(tok_until - plat_ms()) > 60000) return 1;   /* still good for a minute */
    tok[0] = 0;
    say(1, "Signing in with Google...", 0);
    static char body[2048]; body[0] = 0;
    cat_(body, "grant_type=refresh_token&client_id="); urlenc(body, mail_cfg.client_id);
    cat_(body, "&client_secret="); urlenc(body, mail_cfg.client_secret);
    cat_(body, "&refresh_token="); urlenc(body, mail_cfg.refresh);
    static u8 resp[8192]; u32 n = 0;
    int st = http_request("POST", "oauth2.googleapis.com", 443, "/token", (const u8 *)body, (u32)strlen_(body), "application/x-www-form-urlencoded", resp, sizeof resp - 1, &n, 1, LOG);
    http_close();
    if (st < 0) { say(0, "Google sign-in: secure connection failed: ", tls_cert_failed() ? tls_cert_note() : tls_error()); return 0; }
    resp[n] = 0;
    char e[64], v[24];
    if (json_str((char *)resp, "access_token", tok, sizeof tok) && tok[0]) {
        int secs = 3600; if (json_str((char *)resp, "expires_in", v, sizeof v)) { secs = 0; for (char *p = v; *p >= '0' && *p <= '9' && secs < 100000; p++) secs = secs * 10 + (*p - '0'); }
        tok_until = plat_ms() + (u32)secs * 1000; return 1;
    }
    json_str((char *)resp, "error", e, sizeof e);
    if (!mem_cmp(e, "invalid_grant", 13)) say(0, "Google sign-in has expired or was removed: run the setup page again", 0);
    else if (!mem_cmp(e, "invalid_client", 14) || !mem_cmp(e, "unauthorized_client", 19)) say(0, "Google doesn't know this client ID / secret: check MAIL.CFG", 0);
    else if (st == 0) say(0, "Can't reach Google (oauth2.googleapis.com)", 0);
    else say(0, "Google sign-in failed: ", e[0] ? e : "no token");
    return 0;
}
/* for Calendar: a Google access token (0 if there's no Google sign-in, or it failed: log says why) */
const char *mail_google_token(void (*log)(int ok, const char *msg)) {
    LOG = log;
    if (!MAIL_GOOGLE) { say(0, "No Google sign-in: run GMAIL-SETUP.HTML (in /halcyon) on a computer", 0); return 0; }
    return google_token() ? tok : 0;
}
static u32 b64enc(const u8 *s, u32 n, char *o) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; u32 k = 0;
    for (u32 i = 0; i < n; i += 3) {
        u32 v = (u32)s[i] << 16 | (i + 1 < n ? (u32)s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        o[k++] = t[v >> 18 & 63]; o[k++] = t[v >> 12 & 63]; o[k++] = i + 1 < n ? t[v >> 6 & 63] : '='; o[k++] = i + 2 < n ? t[v & 63] : '=';
    }
    o[k] = 0; return k;
}
/* AUTH XOAUTH2 with "user=<who>\1auth=Bearer <token>\1\1". 1 signed in; 0 refused (r: why) */
static int xoauth2(const char *who, char *r, int rmax) {
    static char raw[2400], b[3300]; raw[0] = 0;
    cat_(raw, "user="); cat_(raw, who); cat_(raw, "\1auth=Bearer "); cat_(raw, tok); cat_(raw, "\1\1");
    b64enc((const u8 *)raw, (u32)strlen_(raw), b);
    cmd("AUTH XOAUTH2 ", b, r, rmax);
    if (r[0] == '+' && r[1] == 'O') return 1;
    if (r[0] == '+') {                                    /* an error challenge (base64 JSON): answer with an empty line */
        static char why[600]; u32 n = unb64(r + 2, (u32)strlen_(r + 2), why); why[n < 599 ? n : 599] = 0;
        char st[16]; json_str(why, "status", st, sizeof st);
        tls_send((const u8 *)"\r\n", 2);
        if (line(r, rmax) < 0 || r[0] != '-' || !r[5]) { r[0] = 0; cat_(r, "-ERR Google said "); cat_(r, st[0] ? st : "no"); }   /* Gmail's own reason, else the status */
    }
    return 0;
}
static int open_(void) {
    u8 ip[4]; rx_n = rx_p = 0;
    if (!net_cfg.up) { say(0, "Not online: join Wi-Fi first", 0); return 0; }
    if (!mail_cfg.server[0] || !mail_cfg.user[0]) { say(0, "Set up your account first (Account)", 0); return 0; }
    if (MAIL_GOOGLE && !google_token()) return 0;
    say(1, "Finding ", mail_cfg.server);
    if (!lookup(mail_cfg.server, ip)) { lookup_failed("Can't find the server ", mail_cfg.server); return 0; }
    say(1, "Connecting securely...", 0);
    if (!tls_connect(mail_cfg.server, ip, mail_cfg.port ? mail_cfg.port : 995, 0, 0) && (tls_cert_failed() || (say(1, "Trying again...", 0), !tls_connect(mail_cfg.server, ip, mail_cfg.port ? mail_cfg.port : 995, 0, 0)))) { say(0, "Secure connection failed: ", tls_cert_failed() ? tls_cert_note() : tls_error()); return 0; }
    char r[256] = "";
    if (line(r, sizeof r) < 0 || r[0] != '+') { say(0, "The server didn't greet us", 0); tls_close(); return 0; }
    if (MAIL_GOOGLE) {
        /* "recent:you@gmail.com" asks Gmail for the last 30 days even if read before; if Gmail won't take it with a token, plain */
        if (xoauth2(mail_cfg.user, r, sizeof r)) return 1;
        if (!mem_cmp(mail_cfg.user, "recent:", 7)) {
            tls_close(); rx_n = rx_p = 0;
            if (tls_connect(mail_cfg.server, ip, mail_cfg.port ? mail_cfg.port : 995, 0, 0) && line(r, sizeof r) >= 0 && r[0] == '+' && xoauth2(mail_cfg.user + 7, r, sizeof r)) return 1;
        }
        tok[0] = 0;                                       /* maybe the token: a fresh one next time */
        say(0, "Gmail refused the Google sign-in: ", r[0] == '-' ? r + 5 : "is POP turned on in Gmail's settings?"); tls_close(); return 0;
    }
    if (!cmd("USER ", mail_cfg.user, r, sizeof r) || !cmd("PASS ", mail_cfg.pass, r, sizeof r)) { say(0, "Sign-in refused: ", r[0] == '-' ? r + 5 : "check the name and password"); tls_close(); return 0; }
    return 1;
}
static void close_(void) { char r[64]; cmd("QUIT", 0, r, sizeof r); tls_close(); }
/* ---- decoding ---- */
static int b64v(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static u32 unb64(const char *s, u32 n, char *o) { u32 k = 0, acc = 0; int bits = 0; for (u32 i = 0; i < n; i++) { int v = b64v((u8)s[i]); if (v < 0) continue; acc = acc << 6 | (u32)v; bits += 6; if (bits >= 8) { bits -= 8; o[k++] = (char)(acc >> bits); } } return k; }
static u32 unqp(const char *s, u32 n, char *o, int header) {
    u32 k = 0;
    for (u32 i = 0; i < n; i++) {
        if (s[i] == '=' && i + 1 < n && s[i + 1] == '\n') { i++; continue; }                         /* a soft line break */
        if (s[i] == '=' && i + 2 < n && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0) { o[k++] = (char)(hexv(s[i + 1]) * 16 + hexv(s[i + 2])); i += 2; continue; }
        o[k++] = header && s[i] == '_' ? ' ' : s[i];
    }
    return k;
}
static void latin1(char *s, u32 n) { latin1_to_font(s, n); }
static int ieq(const char *a, const char *b, int n);
static int is_utf8(const char *cs) { for (; *cs; cs++) if (ieq(cs, "utf-8", 5) || ieq(cs, "utf8", 4)) return 1; return 0; }
static void ascii(char *s) { text_to_font(s, (u32)strlen_(s)); }     /* UTF-8 -> what the font has */
static void decode_words(const char *in, char *out, int max) {   /* =?charset?B?...?= and =?charset?Q?...?= */
    int k = 0;
    for (int i = 0; in[i] && k < max - 1;) {
        if (in[i] == '=' && in[i + 1] == '?') {
            int q1 = i + 2; while (in[q1] && in[q1] != '?') q1++;
            if (in[q1] == '?' && in[q1 + 1] && in[q1 + 2] == '?') {
                char enc = (char)(in[q1 + 1] | 32); int st = q1 + 3, e = st; while (in[e] && !(in[e] == '?' && in[e + 1] == '=')) e++;
                char cs[24]; int cn = 0; for (int c = i + 2; c < q1 && cn < 23; c++) cs[cn++] = in[c]; cs[cn] = 0;
                if (in[e]) { char tmp[400]; u32 n = enc == 'b' ? unb64(in + st, (u32)(e - st), tmp) : unqp(in + st, (u32)(e - st), tmp, 1);
                    if (!is_utf8(cs)) latin1(tmp, n);
                    for (u32 j = 0; j < n && k < max - 1; j++) out[k++] = tmp[j];
                    i = e + 2; while (in[i] == ' ' && in[i + 1] == '=' && in[i + 2] == '?') i++;   /* spaces between encoded words vanish */
                    continue; }
            }
        }
        out[k++] = in[i++];
    }
    out[k] = 0; ascii(out);
}
/* a header's value (unfolded) from a block of headers */
static int header(const char *h, u32 n, const char *name, char *out, int max) {
    int L = strlen_(name);
    for (u32 i = 0; i < n; i++) {
        if ((i == 0 || h[i - 1] == '\n') && i + (u32)L < n) {
            int ok = 1; for (int j = 0; j < L; j++) { char a = h[i + j], b = name[j]; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) { ok = 0; break; } }
            if (!ok || h[i + L] != ':') continue;
            u32 p = i + L + 1; while (p < n && h[p] == ' ') p++;
            char raw[300]; int k = 0;
            while (p < n && k < 299) { if (h[p] == '\n') { if (p + 1 < n && (h[p + 1] == ' ' || h[p + 1] == '\t')) { p++; continue; } break; } raw[k++] = h[p] == '\t' ? ' ' : h[p]; p++; }
            raw[k] = 0; decode_words(raw, out, max); return 1;
        }
    }
    out[0] = 0; return 0;
}
static void short_from(char *f) {                          /* "Sam Smith <sam@x.com>" -> "Sam Smith" */
    char *lt = 0; for (char *p = f; *p; p++) if (*p == '<') lt = p;
    if (lt && lt > f) { *lt = 0; int k = strlen_(f); while (k && (f[k - 1] == ' ' || f[k - 1] == '"')) f[--k] = 0; if (f[0] == '"') { int i = 0; for (; f[i + 1]; i++) f[i] = f[i + 1]; f[i] = 0; } }
}
char mail_newest_uid[80];
static void uid_of(const char *r, char *uid, int max) {    /* "+OK 12 abcd" -> "abcd" */
    const char *p = r; int sp = 0; while (*p && sp < 2) { if (*p == ' ') { sp++; while (p[1] == ' ') p++; } p++; }
    int k = 0; while (*p && *p != ' ' && k < max - 1) uid[k++] = *p++; uid[k] = 0;
}
int mail_check(void (*log)(int, const char *)) {
    LOG = log; mail_n = 0; mail_total = 0;
    if (!open_()) return 0;
    char r[256];
    if (!cmd("STAT", 0, r, sizeof r)) { say(0, "The server didn't count the messages", 0); close_(); return 0; }
    int t = 0; for (char *p = r + 4; *p >= '0' && *p <= '9'; p++) t = t * 10 + (*p - '0');
    mail_total = t;
    mail_newest_uid[0] = 0;
    if (t > 0) { char a[12]; itoa_(t, a); if (cmd("UIDL ", a, r, sizeof r)) uid_of(r, mail_newest_uid, sizeof mail_newest_uid); }
    say(1, "Reading the newest messages...", 0);
    static char h[8192];
    for (int num = t; num >= 1 && mail_n < MAIL_LIST; num--) {
        char a[16]; itoa_(num, a); cat_(a, " 0");
        if (!cmd("TOP ", a, r, sizeof r)) break;
        u32 n = 0; if (!multi(h, sizeof h, &n)) break;
        MailItem *m = &mail_items[mail_n++]; m->num = num;
        header(h, n, "From", m->from, sizeof m->from); short_from(m->from);
        header(h, n, "Subject", m->subject, sizeof m->subject); if (!m->subject[0]) cat_(m->subject, "(no subject)");
        header(h, n, "Date", m->date, sizeof m->date);
    }
    close_();
    char m[48] = ""; char k[8]; itoa_(mail_total, k); cat_(m, k); cat_(m, mail_total == 1 ? " message" : " messages"); say(1, m, 0);
    return 1;
}
/* the readable text of a message: a few headers, then the text */
static int ieq(const char *a, const char *b, int n);
static u32 strip_html(char *s, u32 n) {
    u32 k = 0; int tag = 0;
    for (u32 i = 0; i < n; i++) {
        if (s[i] == '<') {
            int skip = n - i > 8 ? !mem_cmp(s + i, "<!--", 4) ? 1 : ieq(s + i, "<style", 6) ? 2 : ieq(s + i, "<script", 7) ? 3 : ieq(s + i, "<title", 6) ? 4 : 0 : 0;      /* what isn't for reading */
            if (skip) { const char *const end[5] = { 0, "-->", "</style", "</script", "</title" }; int L = strlen_(end[skip]); u32 j = i + 4; while (j + (u32)L <= n && !ieq(s + j, end[skip], L)) j++; if (j + (u32)L <= n) { i = j + (skip == 1 ? 2 : (u32)L - 1); if (skip > 1) tag = 1; continue; } }
            if (n - i > 6 && (ieq(s + i, "</div", 5) || ieq(s + i, "</tr", 4) || ieq(s + i, "<li", 3) || ieq(s + i, "</h", 3)) && k && s[k - 1] != '\n') s[k++] = '\n';
            tag = 1; if (i + 3 < n && (s[i + 1] | 32) == 'b' && (s[i + 2] | 32) == 'r') s[k++] = '\n'; if (i + 2 < n && (s[i + 1] | 32) == 'p') s[k++] = '\n'; continue; }
        if (s[i] == '>') { tag = 0; continue; }
        if (tag) continue;
        if (s[i] == '&') {                                    /* &eacute; &#233; &#xE9; -> UTF-8, never longer */
            u32 e = i + 1; while (e < n && e < i + 10 && s[e] != ';' && (u8)s[e] > ' ') e++;
            u32 v = 0;
            if (e < n && s[e] == ';') { if (s[i + 1] == '#') { int hx = (s[i + 2] | 32) == 'x'; for (u32 j = i + 2 + (u32)hx; j < e; j++) v = v * (hx ? 16 : 10) + (u32)(hexv(s[j]) < 0 ? 0 : hexv(s[j])); } else v = html_entity(s + i + 1, (int)(e - i - 1)); }
            if (v == 0xA0) v = ' ';
            if (v && v < 0x80) { s[k++] = (char)v; i = e; continue; }
            if (v) { char t[4]; int m = font_put(v, t); for (int j = 0; j < m; j++) { char u[4]; int q = font_utf8((u8)t[j], u); for (int z = 0; z < q; z++) s[k++] = u[z]; } i = e; continue; }
        }
        s[k++] = s[i];
    }
    s[k] = 0; return k;
}
static int ieq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) { char x = a[i], y = b[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; } return 1; }
/* find the body to show: the text/plain part (else text/html) of a multipart message */
static u32 body_text(char *msg, u32 n, char *out, u32 max, int depth) {
    u32 hb = 0; while (hb + 1 < n && !(msg[hb] == '\n' && msg[hb + 1] == '\n')) hb++;
    char ct[200], cte[60]; header(msg, hb, "Content-Type", ct, sizeof ct); header(msg, hb, "Content-Transfer-Encoding", cte, sizeof cte);
    const char *body = msg + hb + 2; u32 bn = hb + 2 < n ? n - hb - 2 : 0;
    char *bd = 0; for (char *p = ct; *p; p++) if (ieq(p, "boundary=", 9)) { bd = p + 9; break; }
    if (bd && ieq(ct, "multipart/", 10) && depth < 8) {
        char b[100] = "--"; int k = 2; if (*bd == '"') bd++; while (*bd && *bd != '"' && *bd != ';' && k < 98) b[k++] = *bd++; b[k] = 0;
        int best = -1; u32 bs = 0, be = 0; int bl = k;
        for (u32 i = 0; i + (u32)bl < bn; i++) {                 /* each part: its headers say what it is */
            if ((i == 0 || body[i - 1] == '\n') && !mem_cmp(body + i, b, bl)) {
                u32 ps = i + (u32)bl; while (ps < bn && body[ps] != '\n') ps++; ps++;
                u32 pe = ps; while (pe + (u32)bl < bn && !((pe == 0 || body[pe - 1] == '\n') && !mem_cmp(body + pe, b, bl))) pe++;
                if (pe + (u32)bl >= bn) pe = bn;
                char pct[120]; u32 ph = ps; while (ph + 1 < pe && !(body[ph] == '\n' && body[ph + 1] == '\n')) ph++;
                header(body + ps, ph - ps, "Content-Type", pct, sizeof pct);
                char pcd[80]; header(body + ps, ph - ps, "Content-Disposition", pcd, sizeof pcd);
                int score = ieq(pcd, "attachment", 10) ? -1 : ieq(pct, "text/plain", 10) ? 2 : ieq(pct, "text/html", 9) ? 1 : ieq(pct, "multipart/", 10) ? 1 : 0;
                if (score > best) { best = score; bs = ps; be = pe; }
                i = pe - 1;
            }
        }
        if (best > 0) return body_text((char *)body + bs, be - bs, out, max, depth + 1);   /* the part, decoded the same way */
    }
    u32 k;
    if (ieq(cte, "base64", 6)) k = unb64(body, bn, out); else if (ieq(cte, "quoted-printable", 16)) k = unqp(body, bn, out, 0);
    else { k = bn < max - 1 ? bn : max - 1; memcpy(out, body, k); }
    if (k >= max) k = max - 1; out[k] = 0;
    { char *cs = 0; for (char *p = ct; *p; p++) if (ieq(p, "charset=", 8)) { cs = p + 8; break; } if (cs && !is_utf8(cs)) latin1(out, k); }
    if (ieq(ct, "text/html", 9)) k = strip_html(out, k);
    ascii(out); return (u32)strlen_(out);
}
static void raw_keep(int num, const char *raw, u32 n); static void msg_fill(int num, const char *raw, u32 n, u32 hb);
static void cat_ok(char *out, u32 *k, u32 max, const char *s); static int raw_cut;
int mail_read(int num, char *out, u32 max, u32 *len, void (*log)(int, const char *)) {
    LOG = log; *len = 0;
    if (!open_()) return 0;
    char r[256], a[12]; itoa_(num, a);
    say(1, "Reading the message...", 0);
    u32 hs; u8 *h = plat_heap(&hs); char *raw = (char *)h + (16u << 20); u32 n = 0; (void)hs;
    if (!cmd("RETR ", a, r, sizeof r) || !multi(raw, 3u << 20, &n)) { say(0, "The message couldn't be read", 0); close_(); return 0; }
    close_();
    raw_keep(num, raw, n);
    u32 hb = 0; while (hb + 1 < n && !(raw[hb] == '\n' && raw[hb + 1] == '\n')) hb++;
    char v[300]; out[0] = 0;
    msg_fill(num, raw, n, hb);
    header(raw, hb, "From", v, sizeof v); cat_(out, "From:    "); cat_(out, v); cat_(out, "\n");
    if (header(raw, hb, "Date", v, sizeof v) && v[0]) { cat_(out, "Date:    "); cat_(out, v); cat_(out, "\n"); }
    header(raw, hb, "Subject", v, sizeof v); cat_(out, "Subject: "); cat_(out, v); cat_(out, "\n\n");
    u32 k = (u32)strlen_(out);
    char *bodyout = (char *)h + (19u << 20) + (512u << 10);
    u32 bn = body_text(raw, n, bodyout, 3u << 20, 0);
    for (u32 i = 0; i < bn && k + 1 < max; i++) if (bodyout[i] != '\r') out[k++] = bodyout[i];
    out[k] = 0;
    if (mail_msg.natt) {                                  /* the attachments: tap [n] to open */
        static char t[160]; cat_ok(out, &k, max, "\n\n--- Attachments (tap one to save it in /Mail and open it) ---\n");
        for (int i = 0; i < mail_msg.natt; i++) {
            t[0] = 0; cat_(t, mail_msg.att[i].name); cat_(t, "  (");
            u32 sz = mail_msg.att[i].size; char z[12];
            if (sz >= 1024 * 1024) { itoa_((int)(sz / (1024 * 1024)), z); cat_(t, z); cat_(t, "."); itoa_((int)(sz % (1024 * 1024) * 10 / (1024 * 1024)), z); cat_(t, z); cat_(t, " MB"); }
            else { itoa_((int)((sz + 1023) / 1024), z); cat_(t, z); cat_(t, " KB"); }
            cat_(t, ") ["); itoa_(i + 1, z); cat_(t, z); cat_(t, "]\n");
            cat_ok(out, &k, max, t);
        }
    }
    if (raw_cut) cat_ok(out, &k, max, "\n(This message is over 3 MB: only its first 3 MB were read.)\n");
    *len = k; return 1;
}
/* ==================== attachments, sending, new-mail checks ==================== */
MailMsg mail_msg;
static u32 raw_len, raw_sum, raw_num;   /* the message in the heap: still there? (pictures share that memory) */
static u32 sum_of(const char *p, u32 n) { u32 s = n * 2654435761u; u32 step = n > 4096 ? n / 4096 : 1; for (u32 i = 0; i < n; i += step) s = s * 31 + (u8)p[i]; return s; }
static void raw_keep(int num, const char *raw, u32 n) { raw_num = (u32)num; raw_len = n; raw_sum = sum_of(raw, n); raw_cut = n >= (3u << 20) - 4096; }
static char *raw_buf(void) { u32 hs; return (char *)plat_heap(&hs) + (16u << 20); }
static void cat_ok(char *out, u32 *k, u32 max, const char *s) { while (*s && *k + 1 < max) out[(*k)++] = *s++; out[*k] = 0; }
static void addr_of(const char *v, char *out, int max) {    /* "Sam <sam@x.com>" -> "sam@x.com" */
    const char *lt = 0, *gt = 0; for (const char *p = v; *p; p++) { if (*p == '<') lt = p; if (*p == '>' && lt) { gt = p; break; } }
    int k = 0;
    if (lt && gt) for (const char *p = lt + 1; p < gt && k < max - 1; p++) out[k++] = *p;
    else for (const char *p = v; *p && k < max - 1; p++) if (*p != ' ' && *p != '"') out[k++] = *p;
    out[k] = 0;
}
static int param(const char *h, const char *name, char *out, int max) {   /* name="value" / name=value / name*=utf-8''va%20lue in a header */
    int L = strlen_(name);
    for (const char *p = h; *p; p++) {
        if (!(p == h || p[-1] == ';' || p[-1] == ' ' || p[-1] == '\t') || !ieq(p, name, L)) continue;
        const char *q = p + L; int star = 0; if (*q == '*') { star = 1; q++; while (*q >= '0' && *q <= '9') q++; if (*q == '*') q++; }
        if (*q != '=') continue; q++;
        int k = 0;
        if (*q == '"') { q++; while (*q && *q != '"' && k < max - 1) out[k++] = *q++; }
        else { while (*q && *q != ';' && *q != ' ' && k < max - 1) out[k++] = *q++; }
        out[k] = 0;
        if (star) {                                        /* charset'lang'percent-encoded */
            char *a = out; int ticks = 0; for (char *c = out; *c; c++) if (*c == '\'' && ++ticks == 2) { a = c + 1; break; }
            int utf = is_utf8(out); k = 0;
            for (char *c = a; *c; c++) { if (*c == '%' && hexv(c[1]) >= 0 && hexv(c[2]) >= 0) { out[k++] = (char)(hexv(c[1]) * 16 + hexv(c[2])); c += 2; } else out[k++] = *c; }
            out[k] = 0; if (!utf) latin1(out, (u32)k); ascii(out);
        }
        return 1;
    }
    out[0] = 0; return 0;
}
/* every part with a file name, through nested multiparts */
static void walk_parts(const char *base, const char *msg, u32 n, int depth) {
    u32 hb = 0; while (hb + 1 < n && !(msg[hb] == '\n' && msg[hb + 1] == '\n')) hb++;
    char ct[300], cd[300], cte[60]; header(msg, hb, "Content-Type", ct, sizeof ct); header(msg, hb, "Content-Disposition", cd, sizeof cd);
    header(msg, hb, "Content-Transfer-Encoding", cte, sizeof cte);
    const char *body = msg + hb + 2; u32 bn = hb + 2 < n ? n - hb - 2 : 0;
    if (ieq(ct, "multipart/", 10) && depth < 6) {
        char bd[100]; if (!param(ct, "boundary", bd, sizeof bd)) return;
        char b[104] = "--"; cat_(b, bd); int bl = strlen_(b);
        for (u32 i = 0; i + (u32)bl < bn; i++) {
            if ((i == 0 || body[i - 1] == '\n') && !mem_cmp(body + i, b, bl)) {
                if (i + (u32)bl + 1 < bn && body[i + bl] == '-' && body[i + bl + 1] == '-') break;   /* the closing boundary */
                u32 ps = i + (u32)bl; while (ps < bn && body[ps] != '\n') ps++; ps++;
                u32 pe = ps; while (pe + (u32)bl < bn && !((pe == 0 || body[pe - 1] == '\n') && !mem_cmp(body + pe, b, bl))) pe++;
                if (pe + (u32)bl >= bn) pe = bn;
                if (ps < pe) walk_parts(base, body + ps, pe - ps, depth + 1);
                i = pe - 1;
            }
        }
        return;
    }
    if (depth == 0) return;                                 /* a one-part message is its text */
    char name[160] = "";
    if (!param(cd, "filename", name, sizeof name)) param(ct, "name", name, sizeof name);
    int attach = ieq(cd, "attachment", 10) || name[0];
    if (!attach || mail_msg.natt >= MAIL_ATT) return;
    if (name[0] == '=' && name[1] == '?') { char t[160]; decode_words(name, t, sizeof t); memcpy(name, t, sizeof t); }
    MailAtt *a = &mail_msg.att[mail_msg.natt++];
    int k = 0; for (const char *c = name; *c && k < 63; c++) { char ch = *c; if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|' || (u8)ch < 32) ch = '_'; a->name[k++] = ch; }
    a->name[k] = 0;
    { int L = strlen_(name), dot = -1; for (int i = 0; i < L; i++) if (name[i] == '.') dot = i;      /* a long name keeps its ending: it says what opens it */
      if (L > 63 && dot > 0 && L - dot < 10) { for (int i = dot; i < L; i++) if ((name[i] >= '0' && name[i] <= '9') || (name[i] | 32) >= 'a' || name[i] == '.') a->name[63 - (L - i)] = name[i]; } }
    if (!k) { cat_(a->name, "attachment"); char z[4]; itoa_(mail_msg.natt, z); cat_(a->name, z); }
    a->off = (u32)(body - base); a->len = bn; a->enc = ieq(cte, "base64", 6) ? 1 : ieq(cte, "quoted-printable", 16) ? 2 : 0;
    a->size = a->enc == 1 ? bn / 4 * 3 * 76 / 78 : bn;
}
static void msg_fill(int num, const char *raw, u32 n, u32 hb) {
    memset(&mail_msg, 0, sizeof mail_msg); mail_msg.num = num;
    char v[300];
    header(raw, hb, "From", v, sizeof v); addr_of(v, mail_msg.from_addr, sizeof mail_msg.from_addr);
    { int k = 0; for (; v[k] && k < 63; k++) mail_msg.from_name[k] = v[k]; mail_msg.from_name[k] = 0; short_from(mail_msg.from_name); }
    header(raw, hb, "Subject", mail_msg.subject, sizeof mail_msg.subject);
    header(raw, hb, "Date", mail_msg.date, sizeof mail_msg.date);
    header(raw, hb, "Message-ID", mail_msg.msgid, sizeof mail_msg.msgid);
    walk_parts(raw, raw, n, 0);
}
const u8 *mail_att_data(int i, u32 *len, void (*log)(int, const char *)) {
    LOG = log; *len = 0;
    if (i < 0 || i >= mail_msg.natt) return 0;
    char *raw = raw_buf();
    if (sum_of(raw, raw_len) != raw_sum) {                  /* the memory was used for something else: fetch the message again */
        if (!open_()) return 0;
        char r[256], a[12]; itoa_((int)raw_num, a); u32 n = 0;
        say(1, "Getting the attachment...", 0);
        if (!cmd("RETR ", a, r, sizeof r) || !multi(raw, 3u << 20, &n)) { say(0, "The message couldn't be read again", 0); close_(); return 0; }
        close_();
        if (n != raw_len) { say(0, "The message has changed on the server", 0); return 0; }
        raw_sum = sum_of(raw, n);
    }
    const MailAtt *at = &mail_msg.att[i]; u32 hs; u8 *out = (u8 *)plat_heap(&hs) + (19u << 20) + (512u << 10);
    u32 k = at->enc == 1 ? unb64(raw + at->off, at->len, (char *)out) : at->enc == 2 ? unqp(raw + at->off, at->len, (char *)out, 0) : 0;
    if (at->enc == 0) {                                       /* as is: the lines' LF back to CR LF */
        for (u32 j = 0; j < at->len; j++) { if (raw[at->off + j] == '\n') out[k++] = '\r'; out[k++] = (u8)raw[at->off + j]; }
        if (k >= 2) k -= 2;                                     /* the line end before the boundary */
    } else if (at->enc == 2 && k && out[k - 1] == '\n') k--;
    *len = k; return out;
}
/* ---- new mail: just the newest message's id, and who it's from ---- */
int mail_peek(char *uid, int umax, MailItem *it, void (*log)(int, const char *)) {
    LOG = log; uid[0] = 0;
    if (!open_()) return -1;
    char r[256];
    if (!cmd("STAT", 0, r, sizeof r)) { close_(); return -1; }
    int t = 0; for (char *p = r + 4; *p >= '0' && *p <= '9'; p++) t = t * 10 + (*p - '0');
    if (t > 0) {
        char a[16]; itoa_(t, a);
        if (cmd("UIDL ", a, r, sizeof r)) uid_of(r, uid, umax);
        cat_(a, " 0"); static char h[8192]; u32 n = 0;
        if (it && cmd("TOP ", a, r, sizeof r) && multi(h, sizeof h, &n)) {
            it->num = t; header(h, n, "From", it->from, sizeof it->from); short_from(it->from);
            header(h, n, "Subject", it->subject, sizeof it->subject); header(h, n, "Date", it->date, sizeof it->date);
        }
    }
    close_(); return t;
}
