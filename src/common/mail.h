#ifndef HALCYON_MAIL_H
#define HALCYON_MAIL_H
#include "gfx.h"
/* Email for Inbox: POP3 over TLS (port 995). Messages are only read, never deleted; Halcyon doesn't send mail. */
/* Sign-in: a password, or Google sign-in (OAuth 2.0: client id + secret + refresh token, made once
 * by the setup page on a computer). With Google sign-in, an access token is fetched as needed. */
typedef struct { char server[64], user[64], pass[64]; u16 port; char client_id[128], client_secret[64], refresh[256]; } MailCfg;
#define MAIL_GOOGLE (mail_cfg.refresh[0] && mail_cfg.client_id[0])
typedef struct { int num; char from[48], subject[72], date[32]; } MailItem;
extern MailCfg mail_cfg;
#define MAIL_LIST 30
extern MailItem mail_items[MAIL_LIST]; extern int mail_n, mail_total;
int  mail_check(void (*log)(int ok, const char *msg));                  /* the newest MAIL_LIST headers; 1 = ok */
int  mail_read(int num, char *out, u32 max, u32 *len, void (*log)(int ok, const char *msg));   /* one message as text */
/* The message last read: for Reply, and its attachments */
#define MAIL_ATT 16
typedef struct { char name[64]; u32 off, len; u8 enc; u32 size; } MailAtt;   /* enc: 0 as is, 1 base64, 2 quoted-printable; size: decoded, about */
typedef struct { int num; char from_addr[96], from_name[64], subject[128], date[48], msgid[160]; int natt; MailAtt att[MAIL_ATT]; } MailMsg;
extern MailMsg mail_msg;
const u8 *mail_att_data(int i, u32 *len, void (*log)(int ok, const char *msg));   /* decoded (fetched again if need be); 0 failed */
/* New mail: the newest message's id (UIDL) and who it's from; -1 failed, else the number of messages */
int  mail_peek(char *uid, int umax, MailItem *newest, void (*log)(int ok, const char *msg));
extern char mail_newest_uid[80];
const char *mail_google_token(void (*log)(int ok, const char *msg));   /* Calendar: an access token, or 0 */                  /* set by mail_check: the newest message's id */
#endif
