/* OUSWISFLIX: Home's daily Top 10 rows (see tmdbtop.h) */
#include "core/tmdbtop.h"
#include "core/tmdb.h"
#include "core/app.h"
#include "core/stremio.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PFX "tmdbtop:"
#define TOPN 10
#define ASKN 16 /* (some of TMDB's titles have no IMDb id, which the cards and the streams go by: a few more asked) */
int tmdbtop_is(const char *url) { return url && !strncmp(url, PFX, strlen(PFX)); }
void tmdbtop_path(const char *kind, char *out, size_t cap) {
  char day[16]; time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); strftime(day, sizeof day, "%Y-%m-%d", &tm);
  snprintf(out, cap, PFX "%s/%s", kind, day); }

typedef struct { char imdb[24], name[200], poster[200], bg[200], ov[1200], year[8]; int tid, done; } Ent;
typedef struct { NetCb cb; void *ud; char kind[8]; int tv, pend, n; Ent e[ASKN]; } Ask;
typedef struct { Ask *a; int i; } One;

static int lastSt; /* (TMDB's last answer to the list, for the log: why a row is not there) */
static void fallback(Ask *a) { /* OUSWISFLIX (the owner's rule): no key or no answer from TMDB: no row at all; never another list, never an addon's */
  fprintf(stderr, "[top10] %s: TMDB gave nothing (%s, answer %d): the row stays out\n", a->kind, tmdb_has_key() ? "a key is there" : "no TMDB key", lastSt);
  a->cb(200, (const unsigned char *)"{\"metas\":[]}", 12, a->ud); free(a); }
static void finish(Ask *a) {
  cJSON *o = cJSON_CreateObject(), *metas = cJSON_AddArrayToObject(o, "metas"); cJSON_AddNumberToObject(o, "cacheMaxAge", 3 * 3600); int got = 0;
  for (int i = 0; i < a->n && got < TOPN; i++) { Ent *e = &a->e[i]; if (strncmp(e->imdb, "tt", 2)) continue;
    int dup = 0; for (int j = 0; j < i && !dup; j++) dup = !strcmp(a->e[j].imdb, e->imdb); if (dup) continue;
    cJSON *m = cJSON_CreateObject(); cJSON_AddStringToObject(m, "id", e->imdb); cJSON_AddStringToObject(m, "type", a->tv ? "series" : "movie"); cJSON_AddStringToObject(m, "name", e->name);
    if (e->poster[0]) cJSON_AddStringToObject(m, "poster", e->poster); if (e->bg[0]) cJSON_AddStringToObject(m, "background", e->bg);
    if (e->ov[0]) cJSON_AddStringToObject(m, "description", e->ov); if (e->year[0]) cJSON_AddStringToObject(m, "releaseInfo", e->year);
    cJSON_AddItemToArray(metas, m); got++; }
  fprintf(stderr, "[top10] %s: %d titles of today\n", a->kind, got);
  if (got < 5) { cJSON_Delete(o); fallback(a); return; }
  char *s = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  a->cb(200, (const unsigned char *)(s ? s : "{\"metas\":[]}"), s ? strlen(s) : 12, a->ud); free(s); free(a); }
static void on_ids(int st, const unsigned char *b, size_t len, void *ud) {
  One *k = ud; Ask *a = k->a; Ent *e = &a->e[k->i]; free(k);
  cJSON *d = st == 200 && b ? cJSON_ParseWithLength((const char *)b, len) : NULL; const char *im = cJSON_GetStringValue(cJSON_GetObjectItem(d, "imdb_id"));
  if (im) snprintf(e->imdb, sizeof e->imdb, "%s", im); cJSON_Delete(d); e->done = 1;
  if (--a->pend <= 0) finish(a); }
static void on_list(int st, const unsigned char *b, size_t len, void *ud) {
  Ask *a = ud; lastSt = st; cJSON *d = st == 200 && b ? cJSON_ParseWithLength((const char *)b, len) : NULL; const cJSON *r;
  cJSON_ArrayForEach(r, cJSON_GetObjectItem(d, "results")) { if (a->n >= ASKN) break;
    int id = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(r, "id")); const char *pp = cJSON_GetStringValue(cJSON_GetObjectItem(r, "poster_path"));
    if (id <= 0 || !pp) continue; Ent *e = &a->e[a->n]; memset(e, 0, sizeof *e); e->tid = id;
    const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(r, a->tv ? "name" : "title")), *bp = cJSON_GetStringValue(cJSON_GetObjectItem(r, "backdrop_path")), *ov = cJSON_GetStringValue(cJSON_GetObjectItem(r, "overview")), *dt = cJSON_GetStringValue(cJSON_GetObjectItem(r, a->tv ? "first_air_date" : "release_date"));
    snprintf(e->name, sizeof e->name, "%s", nm ? nm : ""); snprintf(e->poster, sizeof e->poster, "https://image.tmdb.org/t/p/w342%s", pp);
    if (bp) snprintf(e->bg, sizeof e->bg, "https://image.tmdb.org/t/p/w1280%s", bp); if (ov) snprintf(e->ov, sizeof e->ov, "%s", ov);
    if (dt && strlen(dt) >= 4) snprintf(e->year, sizeof e->year, "%.4s", dt); a->n++; }
  cJSON_Delete(d);
  if (!a->n) { fallback(a); return; }
  a->pend = a->n; int asked = 0;
  for (int i = 0; i < a->n; i++) { One *k = calloc(1, sizeof *k); char p[96]; if (!k) { a->pend--; continue; } k->a = a; k->i = i;
    snprintf(p, sizeof p, "/%s/%d/external_ids", a->tv ? "tv" : "movie", a->e[i].tid);
    if (tmdb_request(p, on_ids, k)) asked++; else { free(k); a->pend--; } }
  if (!asked) fallback(a); }
void tmdbtop_fetch(const char *url, NetCb cb, void *ud) {
  Ask *a = calloc(1, sizeof *a); if (!a) { cb(0, NULL, 0, ud); return; } a->cb = cb; a->ud = ud;
  const char *p = url + strlen(PFX); size_t kl = strcspn(p, "/"); if (kl >= sizeof a->kind) kl = sizeof a->kind - 1; memcpy(a->kind, p, kl); a->kind[kl] = 0;
  a->tv = strcmp(a->kind, "movie") != 0; const char *lang = app_rtl() ? "ar" : "en-US"; char path[320];
  if (!strcmp(a->kind, "anime")) snprintf(path, sizeof path, "/discover/tv?language=%s&with_genres=16&with_original_language=ja&sort_by=popularity.desc&vote_count.gte=20&include_adult=false&page=1", lang);
  else snprintf(path, sizeof path, "/trending/%s/day?language=%s", a->tv ? "tv" : "movie", lang);
  if (!tmdb_has_key() || !tmdb_request(path, on_list, a)) fallback(a); }
