/* Sites that need a hand on a small screen: Startpage's results laid out again for it, and Reddit's address.
 * in: the page; o: where the new one goes. Each gives the new page's length, or 0: not a page it knows (show it as it is). */
#ifndef SITES_H
#define SITES_H
#include "gfx.h"
u32 site_startpage(const char *in, u32 n, const char *query, char *o, u32 max);
int site_reddit_url(char *u);                    /* old.reddit.com only gives small browsers an error: the regular site instead. 1: changed */
u32 site_reddit(const char *url, const char *in, u32 n, char *o, u32 max);
int site_reddit_empty(const char *url, const char *in, u32 n);
#endif
