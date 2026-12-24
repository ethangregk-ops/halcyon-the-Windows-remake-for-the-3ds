/* A few sites whose own pages don't suit a small screen, laid out again for it: Startpage's results and old.reddit.com.
 * in: the page; o: where the new one goes. Each gives the new page's length, or 0: not a page it knows (show it as it is). */
#ifndef SITES_H
#define SITES_H
#include "gfx.h"
u32 site_startpage(const char *in, u32 n, const char *query, char *o, u32 max);
u32 site_reddit(const char *in, u32 n, char *o, u32 max);
int site_reddit_url(char *u, int max);           /* reddit's address -> the same page at old.reddit.com; 1: changed */
int site_reddit_ok(const char *in, u32 n);
#endif
