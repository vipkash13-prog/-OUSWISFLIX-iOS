/* OUSWISFLIX: Home's daily Top 10 rows (films, series, anime), from TMDB's lists of the day. They are asked like an
   addon's catalog (an address "tmdbtop:<kind>/<day>", answered with {"metas": [...]}), so Home keeps, shows and
   refreshes them as any row; the day in the address makes each day's list a new one (never yesterday's kept copy).
   kind: movie (trending/movie/day), tv (trending/tv/day), anime (Japanese animation series, by TMDB's daily
   popularity). No TMDB key, or no answer: Cinemeta's list of the same kind, as before */
#ifndef SB_TMDBTOP_H
#define SB_TMDBTOP_H
#include "core/net.h"
#include <stddef.h>
int  tmdbtop_is(const char *url);
/* the address of today's list of a kind ("movie", "tv", "anime") */
void tmdbtop_path(const char *kind, char *out, size_t cap);
void tmdbtop_fetch(const char *url, NetCb cb, void *ud);
#endif
