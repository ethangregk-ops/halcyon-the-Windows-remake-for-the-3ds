/* Sites that need a hand on a small screen: Startpage's results laid out again for it, and a plain word about Reddit.
 * in: the page; o: where the new one goes. Each gives the new page's length, or 0: not a page it knows (show it as it is). */
#ifndef SITES_H
#define SITES_H
#include "gfx.h"
u32 site_startpage(const char *in, u32 n, const char *query, char *o, u32 max);
int site_is_reddit(const char *u);               /* Reddit turns small browsers away: */
u32 site_reddit_note(const char *u, char *o, u32 max);      /* a page that says so */
#endif
