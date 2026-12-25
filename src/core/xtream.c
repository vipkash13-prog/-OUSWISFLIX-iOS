/* OUSWISFLIX: Live TV from the user's own Xtream Codes account (see xtream.h). Nothing here is ever printed with its
   address, user name or password: the log says what happened ("[xtream] 1248 channels"), never where.
   Nothing here reads, parses or sorts a big list on the drawing thread (see xtream.h). */
#include "core/xtream.h"
#include "core/xtguide.h"
#include "core/logcreds.h"
#include "core/json.h"
#include "core/addons.h"
#include "core/tmdb.h"
#include "core/store.h"
#include "core/httpd.h"
#include "core/i18n.h"
#include "core/app.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <time.h>
#include <sys/resource.h>
#include "platform/plat.h"

#define MAXACC 8
#define REFRESH_S (6 * 3600)
typedef struct { char name[96], server[300], user[128], pass[128], epg[700]; } Acc; /* (epg: the account's own guide link, from the phone; "" none) */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; /* the accounts (the phone page's Save runs on the server's thread) */
static Acc acc[MAXACC]; static int nacc, active = -1; static char accPath[600];
static cJSON *extra; /* per account, on this TV: favourites, recent, hidden categories; and the code (hashed) */
static unsigned gen, addonGen, accGen; static int inited; /* (accGen: an account or the code changed, from the phone or here) */

static double now_s(void) { return app_now(); }
static unsigned fnv(const char *s) { unsigned h = 2166136261u; for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u; return h; }
static void acc_key(int i, char *out, size_t cap) { char t[600]; snprintf(t, sizeof t, "%s|%s", acc[i].server, acc[i].user); snprintf(out, cap, "a%08x", fnv(t)); }
static const char *cur_key(void) { static char k[16]; if (active < 0 || active >= nacc) return ""; acc_key(active, k, sizeof k); return k; }

/* ---- the accounts file (this TV only, readable by the app alone) ---- */
static void save_locked(void) {
  cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "accounts");
  for (int i = 0; i < nacc; i++) { cJSON *e = cJSON_CreateObject(); cJSON_AddStringToObject(e, "name", acc[i].name); cJSON_AddStringToObject(e, "server", acc[i].server); cJSON_AddStringToObject(e, "user", acc[i].user); cJSON_AddStringToObject(e, "pass", acc[i].pass); if (acc[i].epg[0]) cJSON_AddStringToObject(e, "epg", acc[i].epg); cJSON_AddItemToArray(a, e); }
  cJSON_AddNumberToObject(o, "active", active);
  if (extra) cJSON_AddItemToObject(o, "extra", cJSON_Duplicate(extra, 1));
  char *s = cJSON_PrintUnformatted(o); cJSON_Delete(o); if (!s) return;
  char tmp[640]; snprintf(tmp, sizeof tmp, "%s.tmp", accPath); FILE *f = fopen(tmp, "wb");
  if (f) { size_t n = strlen(s); int ok = fwrite(s, 1, n, f) == n; if (fclose(f) != 0) ok = 0; chmod(tmp, 0600); if (ok) rename(tmp, accPath); else remove(tmp); }
  free(s); }
static void load_file(void) {
  FILE *f = fopen(accPath, "rb"); if (!f) return; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  if (n <= 0 || n > 4 << 20) { fclose(f); return; } char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return; }
  size_t got = fread(b, 1, (size_t)n, f); fclose(f); b[got] = 0; cJSON *o = cJSON_Parse(b); free(b); if (!o) return;
  const cJSON *e; nacc = 0; cJSON_ArrayForEach(e, js_arr(o, "accounts")) { if (nacc >= MAXACC) break; Acc *x = &acc[nacc]; snprintf(x->name, sizeof x->name, "%s", js_str(e, "name", "")); snprintf(x->server, sizeof x->server, "%s", js_str(e, "server", "")); snprintf(x->user, sizeof x->user, "%s", js_str(e, "user", "")); snprintf(x->pass, sizeof x->pass, "%s", js_str(e, "pass", "")); snprintf(x->epg, sizeof x->epg, "%s", js_str(e, "epg", "")); if (x->server[0] && x->user[0]) { logcreds_add(x->user); logcreds_add(x->pass); nacc++; } }
  active = (int)js_num(o, "active", nacc ? 0 : -1); if (active >= nacc) active = nacc ? 0 : -1;
  cJSON *x = cJSON_DetachItemFromObject(o, "extra"); if (cJSON_IsObject(x)) { cJSON_Delete(extra); extra = x; } else cJSON_Delete(x);
  cJSON_Delete(o); }
static cJSON *xnode(const char *what) { /* this account's list of something (created when missing) */
  if (!extra) extra = cJSON_CreateObject(); const char *k = cur_key(); if (!*k) return NULL;
  cJSON *a = cJSON_GetObjectItem(extra, k); if (!cJSON_IsObject(a)) { cJSON_DeleteItemFromObject(extra, k); a = cJSON_AddObjectToObject(extra, k); }
  cJSON *l = cJSON_GetObjectItem(a, what); if (!cJSON_IsArray(l)) { cJSON_DeleteItemFromObject(a, what); l = cJSON_AddArrayToObject(a, what); } return l; }

/* ---- addresses ---- */
static void enc(const char *s, char *out, size_t cap) { addon_urlenc(s, out, cap); }
static int api_url(const Acc *a, const char *action, const char *more, char *out, size_t cap) {
  char u[400], p[400]; enc(a->user, u, sizeof u); enc(a->pass, p, sizeof p);
  return snprintf(out, cap, "%s/player_api.php?username=%s&password=%s%s%s%s", a->server, u, p, action && *action ? "&action=" : "", action ? action : "", more ? more : "") < (int)cap; }
static void norm_server(const char *in, char *out, size_t cap) {
  char t[300]; size_t o = 0; for (const char *p = in; *p && o + 1 < sizeof t; p++) if (!isspace((unsigned char)*p)) t[o++] = *p; t[o] = 0;
  char *q = strstr(t, "/player_api.php"); if (q) *q = 0; q = strstr(t, "/get.php"); if (q) *q = 0;
  size_t n = strlen(t); while (n && t[n - 1] == '/') t[--n] = 0;
  if (strncasecmp(t, "http://", 7) && strncasecmp(t, "https://", 8)) snprintf(out, cap, "http://%s", t); else snprintf(out, cap, "%s", t); }
static void host_of(const char *server, char *out, size_t cap) { const char *h = strstr(server, "://"); h = h ? h + 3 : server; size_t k = strcspn(h, ":/"); if (k >= cap) k = cap - 1; memcpy(out, h, k); out[k] = 0; }
static void media_url(const char *kind, int id, const char *ext, char *out, size_t cap) {
  if (active < 0) { out[0] = 0; return; } const Acc *a = &acc[active]; char u[400], p[400]; enc(a->user, u, sizeof u); enc(a->pass, p, sizeof p);
  snprintf(out, cap, "%s/%s/%s/%s/%d.%s", a->server, kind, u, p, id, ext && *ext ? ext : "mp4"); }
/* OUSWISFLIX: a channel's own address ("ts" or "m3u8"), for the second channel of two at once (screens/dualview.c) */
int xt_live_url(int sid, const char *ext, char *out, size_t cap) { if (!out || !cap) return 0; out[0] = 0; if (sid <= 0) return 0; media_url("live", sid, ext, out, cap); return out[0] != 0; }

/* ---- small readers (a field may come as a number or a string) ---- */
static const char *jstr(const cJSON *o, const char *k, char *buf, size_t cap) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k); if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
  if (cJSON_IsNumber(v)) { if (v->valuedouble == (double)(long long)v->valuedouble) snprintf(buf, cap, "%lld", (long long)v->valuedouble); else snprintf(buf, cap, "%.1f", v->valuedouble); return buf; } return ""; }
static long jnum(const cJSON *o, const char *k) { char b[32]; const char *s = jstr(o, k, b, sizeof b); return *s ? atol(s) : 0; }
static int b64v(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1; }
static void b64dec(const char *in, char *out, size_t cap) {
  size_t o = 0; int acc_ = 0, bits = 0, any = 0;
  for (const char *p = in; *p && o + 1 < cap; p++) { int v = b64v((unsigned char)*p); if (v < 0) { if (*p == '=' || isspace((unsigned char)*p)) continue; snprintf(out, cap, "%s", in); return; } any = 1; acc_ = (acc_ << 6) | v; bits += 6; if (bits >= 8) { bits -= 8; out[o++] = (char)((acc_ >> bits) & 0xff); } }
  out[o] = 0; if (!any) snprintf(out, cap, "%s", in); }

/* ---- adult categories ---- */
static int adult_name(const char *n) {
  static const char *const W[] = { "adult", "xxx", "18+", "+18", "porn", "for adults", "\xd9\x84\xd9\x84\xd9\x83\xd8\xa8\xd8\xa7\xd8\xb1", "\xd9\x83\xd8\xa8\xd8\xa7\xd8\xb1" }; /* للكبار، كبار */
  char l[128]; size_t i = 0; for (; n[i] && i + 1 < sizeof l; i++) l[i] = (char)tolower((unsigned char)n[i]); l[i] = 0;
  for (size_t k = 0; k < sizeof W / sizeof W[0]; k++) if (strstr(l, W[k])) return 1; return 0; }

static volatile int phoneAdded;
static pthread_mutex_t pqmu = PTHREAD_MUTEX_INITIALIZER; typedef struct { char k[24], g[12]; int show; } PQe; static PQe PQ[128]; static int npq;
void xt_use(int i);
void xt_want(void);

/* ---- the TV's copy of the lists: small files, one line a title (written by the worker as the server's answer
   arrives, never held whole) ---- */
#define DAY_S (24 * 3600)
static void fpath(const char *dir, const char *key, const char *name, char *out, size_t cap) { snprintf(out, cap, "%s/xt_%s_%s", dir, key, name); }
static const char *const OLDF[] = { "live_streams.json", "vod_streams.json", "series.json" }; /* (an earlier build kept the whole answers) */
static const char *const KEEPF[] = { "info.json", "live_categories.json", "vod_categories.json", "series_categories.json", "live.tsv", "vod.tsv", "series.tsv" };
static void cache_clear(const char *key) { char p[760]; for (size_t i = 0; i < sizeof KEEPF / sizeof KEEPF[0]; i++) { fpath(store_data_dir(), key, KEEPF[i], p, sizeof p); remove(p); } for (size_t i = 0; i < 3; i++) { fpath(store_data_dir(), key, OLDF[i], p, sizeof p); remove(p); } }
static long file_age(const char *p) { struct stat sb; if (stat(p, &sb) != 0) return -1; long a = (long)(time(NULL) - sb.st_mtime); return a < 0 ? 0 : a; }
static char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) return NULL; fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET);
  if (L < 0 || L > (256L << 20)) { fclose(f); return NULL; } char *b = malloc((size_t)L + 1); if (!b) { fclose(f); return NULL; }
  size_t got = fread(b, 1, (size_t)L, f); fclose(f); b[got] = 0; if (n) *n = got; return b; }
static int split_tabs(char *line, char **f, int max) { int n = 0; char *p = line; while (n < max) { f[n++] = p; char *t = strchr(p, '\t'); if (!t) break; *t = 0; p = t + 1; } for (int i = n; i < max; i++) f[i] = ""; return n; }

/* ---- a JSON list read as it arrives: each element (an object) handed over with the fields asked for, nested values
   skipped; a piece at a time, so 75 MB of films never sits in memory ---- */
#define XS_MAXF 10
#define XS_VAL 720
typedef struct XScan {
  const char *const *want; int nwant;
  char val[XS_MAXF][XS_VAL]; int has[XS_MAXF];
  int depth, inStr, esc, uni, un, expectKey, target, prim, cl, kl; unsigned uv, hi; char key[40];
  void (*rec)(struct XScan *x, void *ud); void *ud; long nrec;
} XScan;
static void xs_init(XScan *x, const char *const *want, int nwant, void (*rec)(XScan *, void *), void *ud) { memset(x, 0, sizeof *x); x->want = want; x->nwant = nwant; x->rec = rec; x->ud = ud; x->target = -2; }
static void xs_put(XScan *x, unsigned char c) { if (x->target == -1) { if (x->kl < (int)sizeof x->key - 1) x->key[x->kl++] = (char)c; } else if (x->target >= 0 && x->cl < XS_VAL - 1) x->val[x->target][x->cl++] = (char)c; }
static void xs_putu(XScan *x, unsigned cp) {
  if (cp < 0x20) { xs_put(x, ' '); return; } if (cp < 0x80) { xs_put(x, (unsigned char)cp); return; }
  if (cp < 0x800) { xs_put(x, (unsigned char)(0xC0 | (cp >> 6))); xs_put(x, (unsigned char)(0x80 | (cp & 0x3F))); return; }
  if (cp < 0x10000) { xs_put(x, (unsigned char)(0xE0 | (cp >> 12))); xs_put(x, (unsigned char)(0x80 | ((cp >> 6) & 0x3F))); xs_put(x, (unsigned char)(0x80 | (cp & 0x3F))); return; }
  xs_put(x, (unsigned char)(0xF0 | (cp >> 18))); xs_put(x, (unsigned char)(0x80 | ((cp >> 12) & 0x3F))); xs_put(x, (unsigned char)(0x80 | ((cp >> 6) & 0x3F))); xs_put(x, (unsigned char)(0x80 | (cp & 0x3F))); }
static void xs_close_val(XScan *x, int prim) {
  if (x->target >= 0) { char *v = x->val[x->target]; v[x->cl] = 0; if (prim && !strcmp(v, "null")) v[0] = 0; x->has[x->target] = 1; }
  x->target = -2; x->prim = 0; }
static void xs_feed(XScan *x, const unsigned char *p, size_t n) {
  for (size_t i = 0; i < n; i++) { unsigned char c = p[i];
    if (x->inStr) {
      if (x->uni) { int h = isdigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : 0; x->uv = (x->uv << 4) | (unsigned)h;
        if (++x->un == 4) { x->uni = 0; unsigned cp = x->uv; if (cp >= 0xD800 && cp < 0xDC00) x->hi = cp; else if (cp >= 0xDC00 && cp < 0xE000) { if (x->hi) xs_putu(x, 0x10000 + ((x->hi - 0xD800) << 10) + (cp - 0xDC00)); x->hi = 0; } else { x->hi = 0; if (x->depth == 2) xs_putu(x, cp); } } continue; }
      if (x->esc) { x->esc = 0; if (c == 'u') { x->uni = 1; x->un = 0; x->uv = 0; } else if (x->depth == 2) xs_put(x, c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f' ? ' ' : c); continue; }
      if (c == '\\') { x->esc = 1; continue; }
      if (c == '"') { x->inStr = 0; if (x->depth == 2 && !x->expectKey) xs_close_val(x, 0); continue; }
      if (x->depth == 2) xs_put(x, c == '\t' || c == '\n' || c == '\r' ? ' ' : c); continue; }
    switch (c) {
      case '"': x->inStr = 1; if (x->depth == 2) { if (x->expectKey) { x->target = -1; x->kl = 0; } else { x->prim = 0; x->cl = 0; } } break;
      case '{': case '[': x->depth++; if (x->depth == 2 && c == '{') { memset(x->has, 0, sizeof x->has); x->expectKey = 1; x->target = -2; } else if (x->depth == 3) { x->target = -2; x->prim = 0; } break;
      case '}': case ']': if (x->depth == 2) { if (x->prim) xs_close_val(x, 1); if (c == '}') { x->nrec++; x->rec(x, x->ud); } } if (x->depth > 0) x->depth--; break;
      case ':': if (x->depth == 2 && x->expectKey) { x->key[x->kl] = 0; x->expectKey = 0; x->target = -2; for (int k = 0; k < x->nwant; k++) if (!strcmp(x->key, x->want[k])) { x->target = k; x->val[k][0] = 0; } x->cl = 0; x->prim = 1; } break;
      case ',': if (x->depth == 2) { if (x->prim) xs_close_val(x, 1); x->expectKey = 1; x->target = -2; } break;
      default: if (x->depth == 2 && !x->expectKey && x->prim && !isspace(c)) xs_put(x, c); break; } } }
static const char *xs_v(const XScan *x, int k) { return k < x->nwant && x->has[k] ? x->val[k] : ""; }

/* the fields kept, per list, and the line written for each title */
static const char *const W_LIVE[] = { "stream_id", "num", "category_id", "epg_channel_id", "name", "stream_icon" };
static const char *const W_VOD[] = { "stream_id", "category_id", "added", "container_extension", "releasedate", "rating", "name", "stream_icon", "year" };
static const char *const W_SER[] = { "series_id", "category_id", "last_modified", "container_extension", "releaseDate", "rating", "name", "cover", "release_date", "year" };
typedef struct { FILE *f; char *buf; size_t len, cap; int kind; long n; } Out;
static void out_line(Out *o, const char *s) {
  size_t L = strlen(s); if (o->f) { fwrite(s, 1, L, o->f); o->n++; return; }
  if (o->len + L + 1 > o->cap) { size_t nc = o->cap ? o->cap * 2 : 1 << 16; while (nc < o->len + L + 1) nc *= 2; char *nb = realloc(o->buf, nc); if (!nb) return; o->buf = nb; o->cap = nc; }
  memcpy(o->buf + o->len, s, L); o->len += L; o->buf[o->len] = 0; o->n++; }
static void year4(const char *a, const char *b, const char *c, char *out) { const char *s[3] = { a, b, c }; out[0] = 0; for (int i = 0; i < 3; i++) if (strlen(s[i]) >= 4 && isdigit((unsigned char)s[i][0])) { memcpy(out, s[i], 4); out[4] = 0; return; } }
static void on_rec(XScan *x, void *ud) {
  Out *o = ud; char line[2400];
  if (o->kind == XT_LIVE) { int sid = atoi(xs_v(x, 0)); if (sid <= 0) return;
    snprintf(line, sizeof line, "%d\t%d\t%.15s\t%.47s\t%.200s\t%.600s\n", sid, atoi(xs_v(x, 1)), xs_v(x, 2), xs_v(x, 3), xs_v(x, 4), xs_v(x, 5)); out_line(o, line); return; }
  int id = atoi(xs_v(x, 0)); if (id <= 0) return; char y[8]; year4(xs_v(x, 4), x->nwant > 8 ? xs_v(x, 8) : "", xs_v(x, o->kind == XT_SER ? 9 : 8), y);
  char ext[8]; snprintf(ext, sizeof ext, "%s", xs_v(x, 3)); for (char *e = ext; *e; e++) if (!isalnum((unsigned char)*e)) { *e = 0; break; }
  snprintf(line, sizeof line, "%d\t%.15s\t%ld\t%s\t%s\t%.7s\t%.300s\t%.600s\n", id, xs_v(x, 1), atol(xs_v(x, 2)), ext, y, xs_v(x, 5), xs_v(x, 6), xs_v(x, 7)); out_line(o, line); }
static void scan_init(XScan *x, int kind, Out *o) {
  o->kind = kind; if (kind == XT_LIVE) xs_init(x, W_LIVE, 6, on_rec, o); else if (kind == XT_VOD) xs_init(x, W_VOD, 9, on_rec, o); else xs_init(x, W_SER, 10, on_rec, o); }
/* one title's line, read back */
typedef struct { int id; const char *cat, *ext, *year, *rating, *name, *icon; long added; } VRec;
static int plainify(char *s);
static int vrec(char *line, VRec *r) { char *f[8]; size_t L = strlen(line); while (L && (line[L - 1] == '\n' || line[L - 1] == '\r')) line[--L] = 0; if (split_tabs(line, f, 8) < 8) return 0;
  r->id = atoi(f[0]); r->cat = f[1]; r->added = atol(f[2]); r->ext = f[3]; r->year = f[4]; r->rating = f[5]; r->name = f[6]; r->icon = f[7]; plainify(f[6]); return r->id > 0; }

/* ---- names in decorated letters ("𝐒𝐏𝐎𝐑𝐓𝐒", "ˢᴾᴼᴿᵀˢ", "SP⚽RTS", "Ⓑⓔⓘⓝ"): the app's fonts have none of them, and a
   letter no font has was dropped (a gap: "SP  RTS"). Each becomes the plain letter it looks like, in place (never longer) ---- */
static int u8dec(const unsigned char *p, uint32_t *cp) {
  if (p[0] < 0x80) { *cp = p[0]; return 1; }
  if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { *cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F); return 2; }
  if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) { *cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F); return 3; }
  if ((p[0] & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) { *cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) | ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F); return 4; }
  *cp = p[0]; return 1; }
static int plain_of(uint32_t c) { /* the plain letter or digit a decorated one stands for; 0: none */
  if (c >= 0xFF01 && c <= 0xFF5E) return (int)(c - 0xFEE0);                                  /* fullwidth */
  if (c >= 0x1D400 && c <= 0x1D6A3) { int k = (int)((c - 0x1D400) % 52); return k < 26 ? 'A' + k : 'a' + k - 26; } /* bold, italic, script, fraktur, double-struck, sans, mono */
  if (c >= 0x1D7CE && c <= 0x1D7FF) return '0' + (int)((c - 0x1D7CE) % 10);
  if (c >= 0x24B6 && c <= 0x24CF) return 'A' + (int)(c - 0x24B6); if (c >= 0x24D0 && c <= 0x24E9) return 'a' + (int)(c - 0x24D0); /* circled */
  if (c == 0x24EA || c == 0x24FF) return '0'; if (c >= 0x2460 && c <= 0x2468) return '1' + (int)(c - 0x2460); if (c >= 0x2776 && c <= 0x277E) return '1' + (int)(c - 0x2776);
  if (c >= 0x1F130 && c <= 0x1F149) return 'A' + (int)(c - 0x1F130); if (c >= 0x1F150 && c <= 0x1F169) return 'A' + (int)(c - 0x1F150); if (c >= 0x1F170 && c <= 0x1F189) return 'A' + (int)(c - 0x1F170); /* squared, negative circled / squared */
  if (c >= 0x2080 && c <= 0x2089) return '0' + (int)(c - 0x2080); if (c >= 0x2074 && c <= 0x2079) return '4' + (int)(c - 0x2074);
  static const struct { unsigned c; char p; } T1[] = { /* small capitals, modifier and super/subscript letters, letterlike forms */
    {0x2070,'0'},{0xB9,'1'},{0xB2,'2'},{0xB3,'3'},
    {0x1D00,'A'},{0x299,'B'},{0x1D04,'C'},{0x1D05,'D'},{0x1D07,'E'},{0xA730,'F'},{0x262,'G'},{0x29C,'H'},{0x26A,'I'},{0x1D0A,'J'},{0x1D0B,'K'},{0x29F,'L'},{0x1D0D,'M'},{0x274,'N'},{0x1D0F,'O'},{0x1D18,'P'},{0x1EB,'Q'},{0x280,'R'},{0xA731,'S'},{0x1D1B,'T'},{0x1D1C,'U'},{0x1D20,'V'},{0x1D21,'W'},{0x28F,'Y'},{0x1D22,'Z'},
    {0x1D2C,'A'},{0x1D2E,'B'},{0x1D30,'D'},{0x1D31,'E'},{0x1D33,'G'},{0x1D34,'H'},{0x1D35,'I'},{0x1D36,'J'},{0x1D37,'K'},{0x1D38,'L'},{0x1D39,'M'},{0x1D3A,'N'},{0x1D3C,'O'},{0x1D3E,'P'},{0x1D3F,'R'},{0x1D40,'T'},{0x1D41,'U'},{0x2C7D,'V'},{0x1D42,'W'},
    {0x1D43,'a'},{0x1D47,'b'},{0x1D9C,'c'},{0x1D48,'d'},{0x1D49,'e'},{0x1DA0,'f'},{0x1D4D,'g'},{0x2B0,'h'},{0x2071,'i'},{0x2B2,'j'},{0x1D4F,'k'},{0x2E1,'l'},{0x1D50,'m'},{0x207F,'n'},{0x1D52,'o'},{0x1D56,'p'},{0x2B3,'r'},{0x2E2,'s'},{0x1D57,'t'},{0x1D58,'u'},{0x1D5B,'v'},{0x2B7,'w'},{0x2E3,'x'},{0x2B8,'y'},{0x1DBB,'z'},
    {0x2090,'a'},{0x2091,'e'},{0x2092,'o'},{0x2093,'x'},{0x2095,'h'},{0x2096,'k'},{0x2097,'l'},{0x2098,'m'},{0x2099,'n'},{0x209A,'p'},{0x209B,'s'},{0x209C,'t'},
    {0x2102,'C'},{0x210A,'g'},{0x210B,'H'},{0x210C,'H'},{0x210D,'H'},{0x2110,'I'},{0x2111,'I'},{0x2112,'L'},{0x2115,'N'},{0x2119,'P'},{0x211A,'Q'},{0x211B,'R'},{0x211C,'R'},{0x211D,'R'},{0x2124,'Z'},{0x2128,'Z'},{0x212C,'B'},{0x212D,'C'},{0x212F,'e'},{0x2130,'E'},{0x2131,'F'},{0x2133,'M'},{0x2134,'o'} };
  for (size_t i = 0; i < sizeof T1 / sizeof T1[0]; i++) if (T1[i].c == c) return T1[i].p;
  return 0; }
static int round_o(uint32_t c) { return c == 0x26BD || c == 0x2B55 || c == 0x26AA || c == 0x26AB || c == 0x25EF || c == 0x25CB || c == 0x25CF || c == 0x1F534 || c == 0x1F535 || c == 0x1F3C0 || c == 0x1F3D0 || c == 0x1F7E0 || c == 0x1F7E1 || c == 0x1F7E2; } /* a ball or a ring standing for an O, inside a word */
static int is_az(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int plainify(char *s) { /* 1: a letter changed */
  if (!s) return 0; unsigned char *r = (unsigned char *)s, *w = r; int prev = 0, any = 0;
  while (*r) { uint32_t c; int n = u8dec(r, &c); int p = c >= 0x80 ? plain_of(c) : 0;
    if (!p && round_o(c) && is_az(prev)) { const unsigned char *q = r + n; uint32_t d; int m = u8dec(q, &d); if (d == 0xFE0F || d == 0xFE0E) { q += m; m = u8dec(q, &d); } int nx = d < 0x80 ? (int)d : plain_of(d); if (is_az(nx)) p = (prev >= 'A' && prev <= 'Z') ? 'O' : 'o'; }
    if (p) { *w++ = (unsigned char)p; r += n; prev = p; any = 1; uint32_t d; int m = u8dec(r, &d); if (d == 0xFE0F || d == 0xFE0E) r += m; continue; } /* (an emoji's variation sign goes with it) */
    memmove(w, r, (size_t)n); w += n; r += n; prev = c < 0x80 ? (int)c : 0; }
  *w = 0; return any; }

/* ---- the lists in use: one snapshot, made by the worker, swapped in on the drawing thread; whoever reads it from
   another thread holds a reference ---- */
typedef struct Snap {
  int refs; Acc a; char key[16], dir[600];
  XtCat *cats[3]; int ncats[3]; int *shown[3], nshown[3];
  XtCh *chs; int nchs; int *byCat, *catAt; int *sidH; unsigned sidMask; char *pool;
  XtInfo info; time_t updAt; int nplain;
} Snap;
static void snap_free(Snap *s) { if (!s) return; for (int k = 0; k < 3; k++) { free(s->cats[k]); free(s->shown[k]); } free(s->chs); free(s->byCat); free(s->catAt); free(s->sidH); free(s->pool); free(s); }
typedef struct Idx { int refs, kind, ncat; char path[760]; char (*cid)[16]; uint32_t **off; int *cnt, *cap; int *h; unsigned hmask; uint32_t *recent; int nrecent; long n; } Idx;
static void idx_free(Idx *x) { if (!x) return; for (int i = 0; i < x->ncat; i++) free(x->off[i]); free(x->off); free(x->cid); free(x->cnt); free(x->cap); free(x->h); free(x->recent); free(x); }
static pthread_mutex_t rmu = PTHREAD_MUTEX_INITIALIZER; /* the references, and S / IX as other threads take them */
static Snap *S; static Idx *IX[2];
static Snap *sget(void) { pthread_mutex_lock(&rmu); Snap *s = S; if (s) s->refs++; pthread_mutex_unlock(&rmu); return s; }
static void sput(Snap *s) { if (!s) return; pthread_mutex_lock(&rmu); int z = --s->refs == 0; pthread_mutex_unlock(&rmu); if (z) snap_free(s); }
static Idx *iget(int v) { pthread_mutex_lock(&rmu); Idx *x = IX[v]; if (x) x->refs++; pthread_mutex_unlock(&rmu); return x; }
static void iput(Idx *x) { if (!x) return; pthread_mutex_lock(&rmu); int z = --x->refs == 0; pthread_mutex_unlock(&rmu); if (z) idx_free(x); }
static unsigned shash(const char *s) { return fnv(s); }
static unsigned pow2(unsigned n) { unsigned c = 16; while (c < n) c <<= 1; return c; }

static int read_cats(const char *path, XtCat **out) {
  size_t n = 0; char *b = slurp(path, &n); if (!b) return -1; cJSON *j = cJSON_Parse(b); free(b); if (!cJSON_IsArray(j)) { cJSON_Delete(j); return -1; }
  int N = cJSON_GetArraySize(j), k = 0; XtCat *c = calloc((size_t)(N ? N : 1), sizeof *c); if (!c) { cJSON_Delete(j); return -1; } const cJSON *e; char t[64];
  cJSON_ArrayForEach(e, j) { XtCat *x = &c[k]; snprintf(x->id, sizeof x->id, "%s", jstr(e, "category_id", t, sizeof t)); snprintf(x->name, sizeof x->name, "%s", jstr(e, "category_name", t, sizeof t)); if (!x->id[0]) continue; plainify(x->name); x->adult = adult_name(x->name); x->n = -1; k++; }
  cJSON_Delete(j); *out = c; return k; }
/* made from the TV's files (the worker): NULL when they are not all there */
static Snap *snap_build(const Acc *a, const char *key, const char *dir) {
  char p[760]; Snap *s = calloc(1, sizeof *s); if (!s) return NULL; s->refs = 1; s->a = *a; snprintf(s->key, sizeof s->key, "%s", key); snprintf(s->dir, sizeof s->dir, "%s", dir);
  static const char *const CF[3] = { "live_categories.json", "vod_categories.json", "series_categories.json" };
  for (int k = 0; k < 3; k++) { fpath(dir, key, CF[k], p, sizeof p); int n = read_cats(p, &s->cats[k]); if (n < 0) { snap_free(s); return NULL; } s->ncats[k] = n; s->shown[k] = calloc((size_t)(n ? n : 1), sizeof(int)); }
  fpath(dir, key, "info.json", p, sizeof p); { char *b = slurp(p, NULL); cJSON *j = b ? cJSON_Parse(b) : NULL; free(b); const cJSON *u = js_obj(j, "user_info"); char t[64];
    if (u) { s->info.has = 1; snprintf(s->info.status, sizeof s->info.status, "%s", jstr(u, "status", t, sizeof t)); s->info.exp = jnum(u, "exp_date"); s->info.active = (int)jnum(u, "active_cons"); s->info.maxc = (int)jnum(u, "max_connections"); } cJSON_Delete(j); }
  fpath(dir, key, "live.tsv", p, sizeof p); { struct stat sb; if (stat(p, &sb) == 0) s->updAt = sb.st_mtime; }
  size_t len = 0; s->pool = slurp(p, &len); if (!s->pool) { snap_free(s); return NULL; }
  long lines = 0; for (size_t i = 0; i < len; i++) if (s->pool[i] == '\n') lines++;
  s->chs = calloc((size_t)(lines ? lines : 1), sizeof(XtCh)); if (!s->chs) { snap_free(s); return NULL; }
  int nc = s->ncats[XT_LIVE]; unsigned cm = pow2((unsigned)nc * 2) - 1; int *ch = malloc(sizeof(int) * (cm + 1)); if (!ch) { snap_free(s); return NULL; } for (unsigned i = 0; i <= cm; i++) ch[i] = -1;
  for (int i = 0; i < nc; i++) { unsigned h = shash(s->cats[XT_LIVE][i].id) & cm; while (ch[h] >= 0) h = (h + 1) & cm; ch[h] = i; }
  for (int i = 0; i < nc; i++) s->cats[XT_LIVE][i].n = 0;
  char *p0 = s->pool; while (*p0) { char *nl = strchr(p0, '\n'); if (nl) *nl = 0; char *f[6]; split_tabs(p0, f, 6); XtCh *c = &s->chs[s->nchs];
    c->sid = atoi(f[0]); if (c->sid > 0) { c->num = atoi(f[1]); if (c->num <= 0) c->num = s->nchs + 1; snprintf(c->cat, sizeof c->cat, "%s", f[2]); c->epg = f[3]; c->name = f[4]; s->nplain += plainify(f[4]); c->icon = f[5]; c->ci = -1;
      unsigned h = shash(c->cat) & cm; while (ch[h] >= 0) { if (!strcmp(s->cats[XT_LIVE][ch[h]].id, c->cat)) { c->ci = ch[h]; break; } h = (h + 1) & cm; } if (c->ci >= 0) s->cats[XT_LIVE][c->ci].n++; s->nchs++; }
    if (!nl) break; p0 = nl + 1; }
  free(ch);
  s->catAt = calloc((size_t)nc + 2, sizeof(int)); s->byCat = malloc(sizeof(int) * (size_t)(s->nchs ? s->nchs : 1)); if (!s->catAt || !s->byCat) { snap_free(s); return NULL; }
  for (int i = 0; i < nc; i++) s->catAt[i + 1] = s->catAt[i] + s->cats[XT_LIVE][i].n; { int *fill = calloc((size_t)nc + 1, sizeof(int)); if (fill) { for (int i = 0; i < s->nchs; i++) { int ci = s->chs[i].ci; if (ci >= 0) s->byCat[s->catAt[ci] + fill[ci]++] = i; } free(fill); } }
  s->sidMask = pow2((unsigned)s->nchs * 2) - 1; s->sidH = calloc((size_t)s->sidMask + 1, sizeof(int)); if (!s->sidH) { snap_free(s); return NULL; }
  for (int i = 0; i < s->nchs; i++) { unsigned h = ((unsigned)s->chs[i].sid * 2654435761u) & s->sidMask; while (s->sidH[h]) { if (s->chs[s->sidH[h] - 1].sid == s->chs[i].sid) break; h = (h + 1) & s->sidMask; } if (!s->sidH[h]) s->sidH[h] = i + 1; }
  return s; }

/* a full list's index (the worker): where each category's titles are in the file, how many, the newest hundred */
static int idx_slot(Idx *x, const char *cid, int make) {
  unsigned h = shash(cid) & x->hmask; while (x->h[h] >= 0) { if (!strcmp(x->cid[x->h[h]], cid)) return x->h[h]; h = (h + 1) & x->hmask; }
  if (!make || x->ncat >= (int)(x->hmask / 2)) return -1; int i = x->ncat++; snprintf(x->cid[i], sizeof x->cid[i], "%s", cid); x->h[h] = i; return i; }
typedef struct { long added; uint32_t off; } AddOff;
static int by_add_desc(const void *a, const void *b) { long x = ((const AddOff *)a)->added, y = ((const AddOff *)b)->added; return x < y ? 1 : x > y ? -1 : 0; }
static Idx *idx_build(const char *path, int kind, volatile unsigned *genp, unsigned g) {
  FILE *f = fopen(path, "rb"); if (!f) return NULL; Idx *x = calloc(1, sizeof *x); if (!x) { fclose(f); return NULL; }
  x->refs = 1; x->kind = kind; snprintf(x->path, sizeof x->path, "%s", path); x->hmask = 8191; x->h = malloc(sizeof(int) * 8192); x->cid = calloc(4096, sizeof *x->cid); x->off = calloc(4096, sizeof *x->off); x->cnt = calloc(4096, sizeof(int)); x->cap = calloc(4096, sizeof(int));
  if (!x->h || !x->cid || !x->off || !x->cnt || !x->cap) { fclose(f); idx_free(x); return NULL; } for (int i = 0; i < 8192; i++) x->h[i] = -1;
  size_t nadd = 0, capAdd = 0; AddOff *ad = NULL; char line[4096]; uint32_t off = 0;
  while (fgets(line, sizeof line, f)) { size_t L = strlen(line); uint32_t here = off; off += (uint32_t)L;
    if (L && line[L - 1] != '\n') { int c; while ((c = fgetc(f)) != EOF) { off++; if (c == '\n') break; } } /* (a line too long: never one the worker writes) */
    if (genp && *genp != g) { free(ad); fclose(f); idx_free(x); return NULL; }
    char *t1 = strchr(line, '\t'); if (!t1) continue; char *t2 = strchr(t1 + 1, '\t'); if (!t2) continue; char cid[16]; size_t cl = (size_t)(t2 - t1 - 1); if (cl > 15) cl = 15; memcpy(cid, t1 + 1, cl); cid[cl] = 0;
    long added = atol(t2 + 1); int sl = idx_slot(x, cid, 1); if (sl < 0) continue;
    if (x->cnt[sl] >= x->cap[sl]) { int nc = x->cap[sl] ? x->cap[sl] * 2 : 64; uint32_t *no = realloc(x->off[sl], sizeof(uint32_t) * (size_t)nc); if (!no) continue; x->off[sl] = no; x->cap[sl] = nc; }
    x->off[sl][x->cnt[sl]++] = here; x->n++;
    if (nadd >= capAdd) { size_t nc = capAdd ? capAdd * 2 : 4096; AddOff *na = realloc(ad, sizeof *ad * nc); if (!na) continue; ad = na; capAdd = nc; } ad[nadd].added = added; ad[nadd].off = here; nadd++; }
  fclose(f);
  if (nadd) { qsort(ad, nadd, sizeof *ad, by_add_desc); x->nrecent = nadd < 200 ? (int)nadd : 200; x->recent = malloc(sizeof(uint32_t) * (size_t)x->nrecent); if (x->recent) for (int i = 0; i < x->nrecent; i++) x->recent[i] = ad[i].off; else x->nrecent = 0; }
  free(ad); return x; }

/* ---- the worker's mailbox: what it made, for the drawing thread to take on its next frame ---- */
static pthread_mutex_t bmu = PTHREAD_MUTEX_INITIALIZER;
static struct { unsigned g; Snap *snap; int snapServer; Idx *idx[2]; double idxSecs[2]; int hasInfo; XtInfo info; int done, failed; } MB;
static volatile unsigned loadGen;
static int loading; static double loadStartedAt;
typedef struct { unsigned g; Acc a; char key[16], dir[600]; int force; } LoadArg;
static int still(const LoadArg *L) { return L->g == loadGen; }
static int fetch_file(const LoadArg *L, const char *action, const char *name, int wantArray) {
  char url[1200], p[760], t[780]; if (!api_url(&L->a, action, NULL, url, sizeof url)) return 0; size_t len = 0; int st = 0;
  unsigned char *b = net_fetch_sync(url, &len, &st, 60000); if (!b || st != 200) { free(b); return 0; }
  cJSON *j = cJSON_Parse((const char *)b); int ok = wantArray ? cJSON_IsArray(j) : cJSON_IsObject(js_obj(j, "user_info")); cJSON_Delete(j);
  if (ok) { fpath(L->dir, L->key, name, p, sizeof p); snprintf(t, sizeof t, "%s.tmp", p); FILE *f = fopen(t, "wb"); if (f) { int w = fwrite(b, 1, len, f) == len; if (fclose(f) != 0) w = 0; chmod(t, 0600); if (w) rename(t, p); else { remove(t); ok = 0; } } else ok = 0; }
  free(b); return ok; }
typedef struct { XScan x; Out o; const LoadArg *L; volatile int *dead; } StreamCtx;
static int stream_sink(const unsigned char *p, size_t n, void *ud) { StreamCtx *c = ud; if (c->L && !still(c->L)) return 0; if (c->dead && *c->dead) return 0; if (p && n) xs_feed(&c->x, p, n); return 1; }
/* a whole list from the server into a file of lines, as it arrives (a 10-minute limit); 1 when it came */
static int fetch_lines(const LoadArg *L, const char *action, int kind, const char *name) {
  char url[1200], p[760], t[780]; if (!api_url(&L->a, action, NULL, url, sizeof url)) return 0; fpath(L->dir, L->key, name, p, sizeof p); snprintf(t, sizeof t, "%s.tmp", p);
  StreamCtx *c = calloc(1, sizeof *c); if (!c) return 0; c->L = L; c->o.f = fopen(t, "wb"); if (!c->o.f) { free(c); return 0; } scan_init(&c->x, kind, &c->o);
  int st = net_stream_sync(url, 600000, stream_sink, c); int w = fclose(c->o.f) == 0; chmod(t, 0600); long n = c->o.n; free(c);
  if (st == 200 && w && still(L)) { rename(t, p); return n >= 0 ? 1 : 0; } remove(t); if (still(L)) fprintf(stderr, "[xtream] the server didn't send its %s list (HTTP %d)\n", kind == XT_LIVE ? "channel" : kind == XT_VOD ? "film" : "series", st); return 0; }
static void mb_snap(const LoadArg *L, Snap *s, int server) { pthread_mutex_lock(&bmu); if (L->g == loadGen) { Snap *old = MB.snap; MB.g = L->g; MB.snap = s; MB.snapServer = server; s = old; } pthread_mutex_unlock(&bmu); if (s) snap_free(s); }
static void mb_idx(const LoadArg *L, int v, Idx *x, double secs) { pthread_mutex_lock(&bmu); if (L->g == loadGen) { Idx *old = MB.idx[v]; MB.g = L->g; MB.idx[v] = x; MB.idxSecs[v] = secs; x = old; } pthread_mutex_unlock(&bmu); if (x) idx_free(x); }
static void mb_info(const LoadArg *L) { char p[760]; fpath(L->dir, L->key, "info.json", p, sizeof p); char *b = slurp(p, NULL); cJSON *j = b ? cJSON_Parse(b) : NULL; free(b); const cJSON *u = js_obj(j, "user_info"); char t[64];
  if (u) { XtInfo in; memset(&in, 0, sizeof in); in.has = 1; snprintf(in.status, sizeof in.status, "%s", jstr(u, "status", t, sizeof t)); in.exp = jnum(u, "exp_date"); in.active = (int)jnum(u, "active_cons"); in.maxc = (int)jnum(u, "max_connections");
    pthread_mutex_lock(&bmu); if (L->g == loadGen) { MB.g = L->g; MB.info = in; MB.hasInfo = 1; } pthread_mutex_unlock(&bmu); } cJSON_Delete(j); }
static double mono(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }
static void low_priority(void) { plat_thread_background(5); } /* (OUSWISFLIX, iPhone: the platform's own way) */ /* (the screen's thread always first) */
static void *loader(void *arg) {
  LoadArg *L = arg; char p[760]; low_priority();
  for (size_t i = 0; i < 3; i++) { fpath(L->dir, L->key, OLDF[i], p, sizeof p); remove(p); } /* (an earlier build's whole answers: tens of MB) */
  Snap *s = snap_build(&L->a, L->key, L->dir); int had = s != NULL; if (s) mb_snap(L, s, 0);
  fpath(L->dir, L->key, "live.tsv", p, sizeof p); long age = file_age(p);
  if (still(L) && (L->force || !had || age < 0 || age > REFRESH_S)) {
    int ok = fetch_file(L, NULL, "info.json", 0);
    ok = fetch_file(L, "get_live_categories", "live_categories.json", 1) && ok; ok = fetch_file(L, "get_vod_categories", "vod_categories.json", 1) && ok; ok = fetch_file(L, "get_series_categories", "series_categories.json", 1) && ok;
    if (still(L)) ok = fetch_lines(L, "get_live_streams", XT_LIVE, "live.tsv") && ok;
    if (still(L)) { Snap *s2 = snap_build(&L->a, L->key, L->dir); if (s2) mb_snap(L, s2, 1); else if (!had) { pthread_mutex_lock(&bmu); if (L->g == loadGen) MB.failed = 1; pthread_mutex_unlock(&bmu); } }
    (void)ok; }
  else if (still(L)) { if (fetch_file(L, NULL, "info.json", 0)) mb_info(L); }
  /* the full lists of films and series, for search, the counts and "Recently added": in the background, once a day */
  for (int v = 0; v < 2 && still(L); v++) { const char *nm = v ? "series.tsv" : "vod.tsv"; fpath(L->dir, L->key, nm, p, sizeof p); long a2 = file_age(p);
    if (a2 >= 0) { double t0 = mono(); Idx *x = idx_build(p, v ? XT_SER : XT_VOD, &loadGen, L->g); if (x) mb_idx(L, v, x, mono() - t0); }
    if (still(L) && (L->force || a2 < 0 || a2 > DAY_S)) { double t0 = mono(); if (fetch_lines(L, v ? "get_series" : "get_vod_streams", v ? XT_SER : XT_VOD, nm) && still(L)) { Idx *x = idx_build(p, v ? XT_SER : XT_VOD, &loadGen, L->g); if (x) mb_idx(L, v, x, mono() - t0); } } }
  pthread_mutex_lock(&bmu); if (L->g == loadGen) { MB.g = L->g; MB.done = 1; } pthread_mutex_unlock(&bmu);
  free(L); return NULL; }

/* ---- the drawing thread's side ---- */
static time_t updAt; static int unlocked; /* (unlocked: the code was given: the adult categories open until the app closes) */
static void flags_now(void) { /* hidden, locked: kept on each category, so a list of 57,000 channels never asks per channel */
  if (!S) return; for (int k = 0; k < 3; k++) { S->nshown[k] = 0; for (int i = 0; i < S->ncats[k]; i++) { XtCat *c = &S->cats[k][i]; c->hid = xt_cat_hidden(k, c->id); c->shut = c->hid || (c->adult && !unlocked); if (!c->hid) S->shown[k][S->nshown[k]++] = i; } } }
static void apply_counts(void) {
  if (!S) return; for (int v = 0; v < 2; v++) { int k = v ? XT_SER : XT_VOD; Idx *x = IX[v]; for (int i = 0; i < S->ncats[k]; i++) { XtCat *c = &S->cats[k][i]; if (!x) { c->n = -1; continue; } int sl = idx_slot(x, c->id, 0); c->n = sl >= 0 ? x->cnt[sl] : 0; } } }
static void lru_clear(void); static void ext_clear(void);
static void drop_lists(void) {
  pthread_mutex_lock(&rmu); Snap *s = S; S = NULL; Idx *a = IX[0], *b = IX[1]; IX[0] = IX[1] = NULL; pthread_mutex_unlock(&rmu); sput(s); iput(a); iput(b); lru_clear(); ext_clear();
  pthread_mutex_lock(&bmu); if (MB.snap) snap_free(MB.snap); for (int v = 0; v < 2; v++) if (MB.idx[v]) idx_free(MB.idx[v]); memset(&MB, 0, sizeof MB); pthread_mutex_unlock(&bmu); }
static void start_load(int force) {
  if (active < 0 || active >= nacc) return; LoadArg *L = calloc(1, sizeof *L); if (!L) return; L->g = ++loadGen; L->a = acc[active]; snprintf(L->key, sizeof L->key, "%s", cur_key()); snprintf(L->dir, sizeof L->dir, "%s", store_data_dir()); L->force = force;
  loading = 1; loadStartedAt = now_s(); pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 * 1024);
  if (pthread_create(&th, &at, loader, L) == 0) pthread_detach(th); else { free(L); loading = 0; } pthread_attr_destroy(&at); }
static void take_mail(void) {
  pthread_mutex_lock(&bmu); if (MB.g != loadGen) { pthread_mutex_unlock(&bmu); return; } Snap *s = MB.snap; int server = MB.snapServer; MB.snap = NULL; Idx *x[2] = { MB.idx[0], MB.idx[1] }; double secs[2] = { MB.idxSecs[0], MB.idxSecs[1] }; MB.idx[0] = MB.idx[1] = NULL;
  int hasInfo = MB.hasInfo; XtInfo in = MB.info; MB.hasInfo = 0; int done = MB.done, failed = MB.failed; MB.done = MB.failed = 0; pthread_mutex_unlock(&bmu);
  int changed = 0;
  if (s) { pthread_mutex_lock(&rmu); Snap *old = S; S = s; pthread_mutex_unlock(&rmu); sput(old); updAt = s->updAt; changed = 1;
    fprintf(stderr, "[xtream] %d channels in %d categories; %d film and %d series categories (%s); %d channel names in decorated letters shown plain\n", s->nchs, s->ncats[0], s->ncats[1], s->ncats[2], server ? "from the server" : "the TV's copy", s->nplain); }
  for (int v = 0; v < 2; v++) if (x[v]) { pthread_mutex_lock(&rmu); Idx *old = IX[v]; IX[v] = x[v]; pthread_mutex_unlock(&rmu); iput(old); changed = 1;
    fprintf(stderr, "[xtream] the %s' full list: %ld titles in %d categories (%.1f s, off the screen)\n", v ? "series" : "films", x[v]->n, x[v]->ncat, secs[v]); }
  if (hasInfo && S) { S->info = in; changed = 1; }
  if (changed) { flags_now(); apply_counts(); gen++; if (s) xt_cats_page_update(); } /* (OUSWISFLIX: the phone's page of the categories shown, as they are now) */
  if (failed) fprintf(stderr, "[xtream] the account's lists could not be read\n");
  if (done) loading = 0; }
static int frameWatch; static double lastFrame;
void xt_watch_frames(void) { frameWatch = 1; }

/* ---- answers to the addon's requests: made by two workers, handed back on a later frame ---- */
typedef struct Job { unsigned id; NetCb cb; void *ud; char *body; int st, ready; volatile int dead; struct Job *next; } Job;
static Job *jobs; static unsigned jobSeq; static pthread_mutex_t jmu = PTHREAD_MUTEX_INITIALIZER;
static Job *job_new(NetCb cb, void *ud) { Job *j = calloc(1, sizeof *j); if (!j) return NULL; pthread_mutex_lock(&jmu); j->id = 0x80000000u | (++jobSeq & 0x7fffffffu); j->cb = cb; j->ud = ud; j->next = jobs; jobs = j; pthread_mutex_unlock(&jmu); return j; }
static void job_answer(Job *j, int st, cJSON *o) { if (!j) { cJSON_Delete(o); return; } char *b = o ? cJSON_PrintUnformatted(o) : NULL; cJSON_Delete(o); pthread_mutex_lock(&jmu); j->st = st; j->body = b; j->ready = 1; pthread_mutex_unlock(&jmu); }
void xt_tick(void) {
  if (!inited) return;
  { extern int player_open(void); static int wasP; double t = mono(); int po = player_open(); /* (the player opening or closing: its own business, not the lists') */
    if (frameWatch && lastFrame > 0 && !po && !wasP && t - lastFrame > 3.0) fprintf(stderr, "[xtream] the screen stopped for %d ms\n", (int)((t - lastFrame) * 1000)); lastFrame = t; wasP = po; }
  if (phoneAdded) { int what = phoneAdded; phoneAdded = 0; if (what == 1) { xt_use(active); } if (what == 3) { xtg_link_changed(); fprintf(stderr, "[xtream] the account's own guide link was %s from the phone\n", xt_acc_epg_set() ? "kept" : "removed"); } gen++; accGen++; }
  { pthread_mutex_lock(&pqmu); int n = npq; PQe q[128]; if (n) memcpy(q, PQ, sizeof(PQe) * (size_t)n); npq = 0; pthread_mutex_unlock(&pqmu); /* (the phone's ticks, in the order they came) */
    for (int i = 0; i < n; i++) { if (q[i].g[0]) xt_group_show(q[i].g, q[i].show); else xt_cat_hide(XT_LIVE, q[i].k, !q[i].show); } if (n) { xt_cats_page_update(); fprintf(stderr, "[xtream] the categories shown, from the phone: %d changes\n", n); } }
  take_mail(); xtg_tick();
  { static double firstAt; double nw = now_s(); if (!firstAt) firstAt = nw; if (!S && !loading && xt_has() && nw - firstAt > 30 && app_idle() > 5) start_load(0); } /* (the lists in the background, long after Home is up, the remote at rest) */
  if (S && !loading && updAt > 0 && time(NULL) - updAt > REFRESH_S && now_s() - loadStartedAt > 600) start_load(0);
  for (;;) { Job *pick = NULL; pthread_mutex_lock(&jmu); Job **pp = NULL; for (Job **q = &jobs; *q; q = &(*q)->next) if ((*q)->ready) { pick = *q; pp = q; } if (pick) *pp = pick->next; pthread_mutex_unlock(&jmu); /* (answers in the order asked: the list is newest first) */
    if (!pick) break; if (!pick->dead && pick->cb) pick->cb(pick->st, (const unsigned char *)(pick->body ? pick->body : ""), pick->body ? strlen(pick->body) : 0, pick->ud); free(pick->body); free(pick); } }
void xt_cancel(unsigned id) { pthread_mutex_lock(&jmu); for (Job *j = jobs; j; j = j->next) if (j->id == id) j->dead = 1; pthread_mutex_unlock(&jmu); }

/* ---- a category of films or series asked of the server (until the full list is on the TV): kept in memory, a few ---- */
#define NLRU 12
typedef struct { int kind; char key[16], cid[24]; char *buf; uint32_t *off; int n; unsigned use; } CatList;
static CatList lru[NLRU]; static unsigned lruUse; static pthread_mutex_t lmu = PTHREAD_MUTEX_INITIALIZER;
static void lru_clear(void) { pthread_mutex_lock(&lmu); for (int i = 0; i < NLRU; i++) { free(lru[i].buf); free(lru[i].off); memset(&lru[i], 0, sizeof lru[i]); } pthread_mutex_unlock(&lmu); }
static int lru_find(int kind, const char *key, const char *cid) { for (int i = 0; i < NLRU; i++) if (lru[i].buf && lru[i].kind == kind && !strcmp(lru[i].key, key) && !strcmp(lru[i].cid, cid)) return i; return -1; }
/* the films' file extensions, by id (a stream's address needs it): from the lines answered */
#define NEXT 65536
static struct { int id; char ext[6]; } EXT[NEXT];
static void ext_clear(void) { pthread_mutex_lock(&lmu); memset(EXT, 0, sizeof EXT); pthread_mutex_unlock(&lmu); }
static void ext_put(int id, const char *e) { if (id <= 0 || !*e) return; unsigned h = ((unsigned)id * 2654435761u) & (NEXT - 1); for (int k = 0; k < 16; k++, h = (h + 1) & (NEXT - 1)) if (!EXT[h].id || EXT[h].id == id) { EXT[h].id = id; snprintf(EXT[h].ext, sizeof EXT[h].ext, "%s", e); return; } }
static int ext_get(int id, char *out, size_t cap) { int ok = 0; pthread_mutex_lock(&lmu); unsigned h = ((unsigned)id * 2654435761u) & (NEXT - 1); for (int k = 0; k < 16; k++, h = (h + 1) & (NEXT - 1)) { if (!EXT[h].id) break; if (EXT[h].id == id) { snprintf(out, cap, "%s", EXT[h].ext); ok = 1; break; } } pthread_mutex_unlock(&lmu); return ok; }

static cJSON *meta_of_rec(const VRec *r, int series) {
  cJSON *m = cJSON_CreateObject(); char id[32]; snprintf(id, sizeof id, "%s%d", series ? "xts:" : "xtv:", r->id); cJSON_AddStringToObject(m, "id", id); cJSON_AddStringToObject(m, "type", series ? "series" : "movie");
  cJSON_AddStringToObject(m, "name", r->name); if (r->icon[0]) cJSON_AddStringToObject(m, "poster", r->icon); cJSON_AddStringToObject(m, "posterShape", "poster");
  if (r->year[0]) cJSON_AddStringToObject(m, "releaseInfo", r->year); if (r->rating[0] && atof(r->rating) > 0) cJSON_AddStringToObject(m, "imdbRating", r->rating); return m; }
static cJSON *meta_of_ch(const XtCh *c) { cJSON *m = cJSON_CreateObject(); char id[32]; snprintf(id, sizeof id, "xtl:%d", c->sid); cJSON_AddStringToObject(m, "id", id); cJSON_AddStringToObject(m, "type", "tv"); cJSON_AddStringToObject(m, "name", c->name); if (c->icon[0]) { cJSON_AddStringToObject(m, "poster", c->icon); cJSON_AddStringToObject(m, "logo", c->icon); } cJSON_AddStringToObject(m, "posterShape", "square"); return m; }
static void urldec(const char *in, char *out, size_t cap) { size_t o = 0; for (const char *p = in; *p && o + 1 < cap; p++) { if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) { char h[3] = { p[1], p[2], 0 }; out[o++] = (char)strtol(h, NULL, 16); p += 2; } else out[o++] = *p == '+' ? ' ' : *p; } out[o] = 0; }
static void lower(const char *in, char *out, size_t cap) { size_t i = 0; for (; in[i] && i + 1 < cap; i++) out[i] = (char)tolower((unsigned char)in[i]); out[i] = 0; }
/* a line taken into the answer (the categories shut left out); 1 when it went in */
typedef struct { cJSON *metas; int v, got, seen, skip, max; const char *q; const Snap *s; } Pick;
static int shut_cat(const Snap *s, int kind, const char *cid) { for (int i = 0; i < s->ncats[kind]; i++) if (s->cats[kind][i].shut && !strcmp(s->cats[kind][i].id, cid)) return 1; return 0; }
static int any_shut(const Snap *s, int kind) { for (int i = 0; i < s->ncats[kind]; i++) if (s->cats[kind][i].shut) return 1; return 0; }
static int take_line(Pick *pk, char *line, int checkShut) {
  VRec r; if (!vrec(line, &r)) return 0; if (checkShut && shut_cat(pk->s, pk->v ? XT_SER : XT_VOD, r.cat)) return 0;
  if (pk->q && *pk->q) { char l[320]; lower(r.name, l, sizeof l); if (!strstr(l, pk->q)) return 0; }
  if (pk->seen++ < pk->skip) return 0; if (!pk->v) { pthread_mutex_lock(&lmu); ext_put(r.id, r.ext); pthread_mutex_unlock(&lmu); }
  cJSON_AddItemToArray(pk->metas, meta_of_rec(&r, pk->v)); pk->got++; return 1; }
static void page_from_file(Pick *pk, const char *path, const uint32_t *off, int n, int checkShut) {
  FILE *f = fopen(path, "rb"); if (!f) return; char line[4096];
  for (int i = pk->skip; i < n && pk->got < pk->max; i++) { if (fseek(f, (long)off[i], SEEK_SET) != 0 || !fgets(line, sizeof line, f)) continue; int sk = pk->skip; pk->skip = 0; pk->seen = 0; take_line(pk, line, checkShut); pk->skip = sk; }
  fclose(f); }
/* a category asked of the server (the worker): its lines into memory, kept among the last few */
static int fetch_cat(const Snap *s, int kind, const char *cid, volatile int *dead) {
  char more[64], cidE[64], url[1200]; enc(cid, cidE, sizeof cidE); snprintf(more, sizeof more, "&category_id=%s", cidE);
  if (!api_url(&s->a, kind == XT_SER ? "get_series" : "get_vod_streams", more, url, sizeof url)) return 0;
  StreamCtx *c = calloc(1, sizeof *c); if (!c) return 0; c->dead = dead; scan_init(&c->x, kind, &c->o); double t0 = mono();
  int st = net_stream_sync(url, 120000, stream_sink, c); Out o = c->o; free(c);
  if (st != 200 || !o.buf) { free(o.buf); if (st != -1) fprintf(stderr, "[xtream] a category didn't come (HTTP %d)\n", st); return 0; }
  uint32_t *off = malloc(sizeof(uint32_t) * (size_t)(o.n ? o.n : 1)); int n = 0; if (!off) { free(o.buf); return 0; }
  for (size_t i = 0, at = 0; i < o.len; i++) if (o.buf[i] == '\n') { off[n++] = (uint32_t)at; at = i + 1; }
  pthread_mutex_lock(&lmu); int slot = lru_find(kind, s->key, cid); if (slot < 0) { slot = 0; for (int i = 1; i < NLRU; i++) if (lru[i].use < lru[slot].use) slot = i; }
  free(lru[slot].buf); free(lru[slot].off); lru[slot].kind = kind; snprintf(lru[slot].key, sizeof lru[slot].key, "%s", s->key); snprintf(lru[slot].cid, sizeof lru[slot].cid, "%s", cid); lru[slot].buf = o.buf; lru[slot].off = off; lru[slot].n = n; lru[slot].use = ++lruUse; pthread_mutex_unlock(&lmu);
  fprintf(stderr, "[xtream] a %s category came from the server: %d titles (%.1f s, off the screen)\n", kind == XT_SER ? "series" : "film", n, mono() - t0); return 1; }
static int page_from_lru(Pick *pk, int kind, const char *key, const char *cid) {
  pthread_mutex_lock(&lmu); int i = lru_find(kind, key, cid); if (i < 0) { pthread_mutex_unlock(&lmu); return 0; } lru[i].use = ++lruUse;
  char line[4096]; for (int q = pk->skip; q < lru[i].n && pk->got < pk->max; q++) { const char *a = lru[i].buf + lru[i].off[q]; const char *e = strchr(a, '\n'); size_t L = e ? (size_t)(e - a) : strlen(a); if (L >= sizeof line) L = sizeof line - 1; memcpy(line, a, L); line[L] = 0;
    pthread_mutex_unlock(&lmu); int sk = pk->skip; pk->skip = 0; pk->seen = 0; take_line(pk, line, 0); pk->skip = sk; pthread_mutex_lock(&lmu); i = lru_find(kind, key, cid); if (i < 0) break; }
  pthread_mutex_unlock(&lmu); return 1; }

typedef struct Task { Job *j; char cid[96], extra[400]; struct Task *next; } Task;
static Task *tq, *tqEnd; static pthread_mutex_t tmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t tcv = PTHREAD_COND_INITIALIZER;
static void answer_catalog(Job *j, const char *cid, const char *extraStr) {
  char search[200] = "", q[200] = ""; int skip = 0;
  if (extraStr && *extraStr) { char ex[400]; snprintf(ex, sizeof ex, "%s", extraStr); char *sv = NULL; for (char *t = strtok_r(ex, "&", &sv); t; t = strtok_r(NULL, "&", &sv)) { char *eq = strchr(t, '='); if (!eq) continue; *eq = 0; if (!strcmp(t, "search")) urldec(eq + 1, search, sizeof search); else if (!strcmp(t, "skip")) skip = atoi(eq + 1); } }
  lower(search, q, sizeof q);
  cJSON *o = cJSON_CreateObject(), *metas = cJSON_AddArrayToObject(o, "metas"); cJSON_AddNumberToObject(o, "cacheMaxAge", 1800);
  int kind = -1; char cat[32] = "";
  if (!strncmp(cid, "xtq_", 4)) kind = atoi(cid + 4); else if (!strncmp(cid, "xtc_", 4)) { kind = atoi(cid + 4); const char *u = strchr(cid + 4, '_'); if (u) snprintf(cat, sizeof cat, "%s", u + 1); }
  if (kind < 0 || kind > 2) { job_answer(j, 404, o); return; }
  if (!strcmp(cat, "all")) cat[0] = 0;
  Snap *s = sget(); if (!s) { job_answer(j, 200, o); return; } double t0 = mono();
  Pick pk = { metas, kind == XT_SER, 0, 0, skip, 100, q, s }; const char *how = "";
  if (kind == XT_LIVE) { int a = 0, b = s->nchs; const int *ix = NULL; if (*cat) { a = b = 0; for (int i = 0; i < s->ncats[0]; i++) if (!strcmp(s->cats[0][i].id, cat)) { a = s->catAt[i]; b = s->catAt[i + 1]; ix = s->byCat; } }
    for (int k = a; k < b && pk.got < 100; k++) { const XtCh *c = &s->chs[ix ? ix[k] : k]; if (c->ci >= 0 && s->cats[0][c->ci].shut) continue; if (*q) { char l[256]; lower(c->name, l, sizeof l); if (!strstr(l, q)) continue; } if (pk.seen++ < skip) continue; cJSON_AddItemToArray(metas, meta_of_ch(c)); pk.got++; } how = "channels"; }
  else { int v = kind == XT_SER; Idx *x = iget(v);
    if (*q) { if (x) { FILE *f = fopen(x->path, "rb"); char line[4096]; int sh = any_shut(s, kind); if (f) { while (pk.got < 100 && fgets(line, sizeof line, f)) { if (j->dead) break; take_line(&pk, line, sh); } fclose(f); } how = "search, the full list"; }
      else { pthread_mutex_lock(&lmu); int ids[NLRU], nl = 0; for (int i = 0; i < NLRU; i++) if (lru[i].buf && lru[i].kind == kind && !strcmp(lru[i].key, s->key)) ids[nl++] = i; char cids[NLRU][24]; for (int i = 0; i < nl; i++) snprintf(cids[i], 24, "%s", lru[ids[i]].cid); pthread_mutex_unlock(&lmu);
        pk.max = 100; for (int i = 0; i < nl && pk.got < 100; i++) { Pick p2 = pk; p2.skip = 0; p2.seen = 0; p2.q = q; pthread_mutex_lock(&lmu); int li = lru_find(kind, s->key, cids[i]); char line[4096]; for (int r = 0; li >= 0 && r < lru[li].n && p2.got < 100; r++) { const char *aa = lru[li].buf + lru[li].off[r]; const char *e = strchr(aa, '\n'); size_t L = e ? (size_t)(e - aa) : strlen(aa); if (L >= sizeof line) L = sizeof line - 1; memcpy(line, aa, L); line[L] = 0; take_line(&p2, line, 0); } pthread_mutex_unlock(&lmu); pk.got = p2.got; }
        how = "search, the categories opened (the full list is still coming)"; } }
    else if (!*cat) { if (x) { page_from_file(&pk, x->path, x->recent, x->nrecent, any_shut(s, kind)); how = "the newest"; } }
    else { int sl = x ? idx_slot(x, cat, 0) : -1;
      if (x && sl >= 0) { page_from_file(&pk, x->path, x->off[sl], x->cnt[sl], 0); how = "a category, the full list"; }
      else if (page_from_lru(&pk, kind, s->key, cat)) how = "a category, kept";
      else if (!j->dead && fetch_cat(s, kind, cat, &j->dead)) { page_from_lru(&pk, kind, s->key, cat); how = "a category, from the server"; } }
    iput(x); }
  sput(s);
  if (!j->dead) fprintf(stderr, "[xtream] a %s list answered: %d titles (%s, %.2f s on a worker)\n", kind == XT_LIVE ? "channel" : kind == XT_SER ? "series" : "film", pk.got, how, mono() - t0);
  job_answer(j, 200, o); }
static void *worker(void *arg) { (void)arg; low_priority();
  for (;;) { pthread_mutex_lock(&tmu); while (!tq) pthread_cond_wait(&tcv, &tmu); Task *t = tq; tq = t->next; if (!tq) tqEnd = NULL; pthread_mutex_unlock(&tmu);
    if (t->j->dead) job_answer(t->j, 200, NULL); else answer_catalog(t->j, t->cid, t->extra); free(t); } return NULL; }
static void task_add(Job *j, const char *cid, const char *extra) {
  Task *t = calloc(1, sizeof *t); if (!t) { job_answer(j, 500, NULL); return; } t->j = j; snprintf(t->cid, sizeof t->cid, "%s", cid); snprintf(t->extra, sizeof t->extra, "%s", extra ? extra : "");
  pthread_mutex_lock(&tmu); if (tqEnd) tqEnd->next = t; else tq = t; tqEnd = t; pthread_cond_signal(&tcv); pthread_mutex_unlock(&tmu); }
static void workers_start(void) { for (int i = 0; i < 2; i++) { pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 * 1024); if (pthread_create(&th, &at, worker, NULL) == 0) pthread_detach(th); pthread_attr_destroy(&at); } }

static int check_and_add(const char *server, const char *user, const char *pass, const char *name) {
  Acc a; memset(&a, 0, sizeof a); norm_server(server, a.server, sizeof a.server);
  { const char *s = user; while (isspace((unsigned char)*s)) s++; snprintf(a.user, sizeof a.user, "%s", s); size_t n = strlen(a.user); while (n && isspace((unsigned char)a.user[n - 1])) a.user[--n] = 0; }
  snprintf(a.pass, sizeof a.pass, "%s", pass); snprintf(a.name, sizeof a.name, "%s", name ? name : "");
  if (strlen(a.server) < 10 || !a.user[0] || !a.pass[0]) return 400;
  char url[1200]; if (!api_url(&a, NULL, NULL, url, sizeof url)) return 400;
  size_t len = 0; int st = 0; unsigned char *b = net_fetch_sync(url, &len, &st, 15000);
  if (!b || st <= 0) { free(b); fprintf(stderr, "[xtream] an account's server didn't answer\n"); return 502; }
  cJSON *j = cJSON_Parse((const char *)b); free(b); const cJSON *u = js_obj(j, "user_info"); char t[32];
  int ok = u && (jnum(u, "auth") == 1 || !strcasecmp(jstr(u, "auth", t, sizeof t), "1")); const char *status = u ? jstr(u, "status", t, sizeof t) : "";
  if (ok && *status && strcasecmp(status, "Active")) ok = 0; cJSON_Delete(j);
  if (!ok) { fprintf(stderr, "[xtream] an account was refused by its server (HTTP %d)\n", st); return 401; }
  if (!a.name[0]) host_of(a.server, a.name, sizeof a.name);
  pthread_mutex_lock(&mu); int at = -1; for (int i = 0; i < nacc; i++) if (!strcmp(acc[i].server, a.server) && !strcmp(acc[i].user, a.user)) at = i;
  if (at >= 0) snprintf(a.epg, sizeof a.epg, "%s", acc[at].epg); /* (the same account again: its own guide link stays) */
  logcreds_add(a.user); logcreds_add(a.pass); if (at < 0 && nacc < MAXACC) at = nacc++; if (at >= 0) { acc[at] = a; active = at; save_locked(); } pthread_mutex_unlock(&mu);
  if (at < 0) return 507;
  fprintf(stderr, "[xtream] an account was checked and kept (%d on this TV)\n", nacc);
  return 204; }
/* (phoneAdded: the main thread loads the account the phone added) */
static int from_phone(const char *server, const char *user, const char *pass, const char *name) { int r = check_and_add(server, user, pass, name); if (r == 204) phoneAdded = 1; return r; }
static int pin_from_phone(const char *pin) {
  size_t n = strlen(pin); if (n < 4 || n > 8) return 400; for (size_t i = 0; i < n; i++) if (!isdigit((unsigned char)pin[i])) return 400;
  char h[32]; snprintf(h, sizeof h, "%08x", fnv(pin) ^ 0x5bd1e995u);
  pthread_mutex_lock(&mu); if (!extra) extra = cJSON_CreateObject(); cJSON_DeleteItemFromObject(extra, "pin"); cJSON_AddStringToObject(extra, "pin", h); save_locked(); pthread_mutex_unlock(&mu);
  phoneAdded = 2; return 204; }

/* OUSWISFLIX: the account's own guide link (the phone's page, the server's thread): kept for the account in use ("" removes it); never printed */
static int epg_from_phone(const char *url) {
  char u[700]; size_t o = 0; for (const char *p = url; *p && o + 1 < sizeof u; p++) if (!isspace((unsigned char)*p)) u[o++] = *p; u[o] = 0;
  if (*u && strncasecmp(u, "http://", 7) && strncasecmp(u, "https://", 8)) return 400; if (strlen(u) >= sizeof acc[0].epg) return 400;
  pthread_mutex_lock(&mu); if (active < 0 || active >= nacc) { pthread_mutex_unlock(&mu); return 404; } snprintf(acc[active].epg, sizeof acc[active].epg, "%s", u); save_locked(); pthread_mutex_unlock(&mu);
  memset(u, 0, sizeof u); phoneAdded = 3; return 204; }
/* the categories shown, from the phone's page: kept in order for the drawing thread (k: a category's id, or g: a country's code) */
static int cats_from_phone(const char *k, const char *g, int show) {
  if ((!k || !*k) && (!g || !*g)) return 400; if ((k && strlen(k) > 20) || (g && strlen(g) > 10)) return 400;
  pthread_mutex_lock(&pqmu); int ok = npq < 128; if (ok) { snprintf(PQ[npq].k, sizeof PQ[npq].k, "%s", k ? k : ""); snprintf(PQ[npq].g, sizeof PQ[npq].g, "%s", g ? g : ""); PQ[npq].show = show; npq++; } pthread_mutex_unlock(&pqmu); return ok ? 204 : 503; }
static void *test_add(void *arg) { char *c = arg, *f[4] = { c, NULL, NULL, NULL }; for (int i = 1; i < 4; i++) { char *b = f[i - 1] ? strchr(f[i - 1], '|') : NULL; if (b) { *b = 0; f[i] = b + 1; } }
  char nm[200] = ""; if (f[3]) urldec(f[3], nm, sizeof nm); if (f[1] && f[2]) { int r = from_phone(f[0], f[1], f[2], nm); fprintf(stderr, "[xtream] the test account: %d\n", r); } free(c); return NULL; }

void xt_init(void) {
  if (inited) return; inited = 1;
  snprintf(accPath, sizeof accPath, "%s/xtream.json", store_data_dir());
  pthread_mutex_lock(&mu); load_file(); pthread_mutex_unlock(&mu);
  httpd_set_xtream_handler(from_phone); httpd_set_xtpin_handler(pin_from_phone); httpd_set_xtepg_handler(epg_from_phone); httpd_set_xtcats_handler(cats_from_phone); workers_start();
  fprintf(stderr, "[xtream] %d account%s on this TV%s; nothing read from it as the app opens\n", nacc, nacc == 1 ? "" : "s", active >= 0 ? ", one in use" : "");
  if (active >= 0) addonGen++; /* (its lists: never as the app opens. Live TV opened, or the app at rest a while after Home: xt_want) */
  if (getenv("SB_XT_PHONE")) httpd_start(); /* tests only: the phone's pages open from the start (no card to scan) */
  const char *t = getenv("SB_XT_ADD"); /* tests only: "server|user|pass|name" (the name %-encoded), added as the phone's page would (checked first) */
  if (t && *t) { char *c = strdup(t); pthread_t th; if (c && pthread_create(&th, NULL, test_add, c) == 0) pthread_detach(th); else free(c); } }

/* ---- accounts ---- */
unsigned xt_gen(void) { return gen; }
unsigned xt_addon_gen(void) { return addonGen; }
unsigned xt_acc_gen(void) { return accGen; }
int xt_accounts(void) { return nacc; }
const char *xt_acc_name(int i) { return i >= 0 && i < nacc ? acc[i].name : ""; }
int xt_active(void) { return active; }
int xt_has(void) { return active >= 0 && active < nacc; }
int xt_ready(void) { return S != NULL; }
int xt_loading(void) { return loading; }
void xt_want(void) { if (xt_has() && !S && !loading) start_load(0); }
void xt_use(int i) { if (i < 0 || i >= nacc) return; pthread_mutex_lock(&mu); active = i; save_locked(); pthread_mutex_unlock(&mu); loadGen++; drop_lists(); addonGen++; gen++; start_load(0); }
void xt_remove(int i) {
  if (i < 0 || i >= nacc) return; char k[16]; acc_key(i, k, sizeof k); loadGen++; drop_lists(); cache_clear(k);
  pthread_mutex_lock(&mu); if (extra) cJSON_DeleteItemFromObject(extra, k); for (int q = i; q + 1 < nacc; q++) acc[q] = acc[q + 1]; nacc--; memset(&acc[nacc], 0, sizeof acc[nacc]);
  if (active == i) active = nacc ? 0 : -1; else if (active > i) active--; save_locked(); pthread_mutex_unlock(&mu);
  addonGen++; gen++; if (active >= 0) start_load(0); else loading = 0; fprintf(stderr, "[xtream] an account was removed (%d left)\n", nacc); }
void xt_refresh(void) { if (active >= 0 && !loading) start_load(1); xtg_refresh(); }
void xt_info(XtInfo *o) {
  if (S) *o = S->info; else memset(o, 0, sizeof *o);
  if (o->exp > 0) { long d = o->exp - (long)time(NULL); o->days = d > 0 ? (int)((d + 86399) / 86400) : 0; } else o->days = -1;
  o->updated = updAt; snprintf(o->name, sizeof o->name, "%s", xt_acc_name(active)); }

/* ---- lists (the drawing thread: each a few steps, whatever the account's size) ---- */
int xt_cat_hidden(int kind, const char *id) { const cJSON *h = xnode("hidden"), *e; char k[40]; snprintf(k, sizeof k, "%d:%s", kind, id); cJSON_ArrayForEach(e, h) if (cJSON_IsString(e) && !strcmp(e->valuestring, k)) return 1; return 0; }
static int hide_one(int kind, const char *id, int on) { /* 1: it changed */
  cJSON *h = xnode("hidden"); if (!h) return 0; char k[40]; snprintf(k, sizeof k, "%d:%s", kind, id); int i = 0, at = -1; const cJSON *e; cJSON_ArrayForEach(e, h) { if (cJSON_IsString(e) && !strcmp(e->valuestring, k)) at = i; i++; }
  if (on && at < 0) cJSON_AddItemToArray(h, cJSON_CreateString(k)); else if (!on && at >= 0) cJSON_DeleteItemFromArray(h, at); else return 0; return 1; }
static void hidden_log(void) { if (!S) return; int nh = 0; for (int i = 0; i < S->ncats[XT_LIVE]; i++) if (S->cats[XT_LIVE][i].hid) nh++; fprintf(stderr, "[xtream] channel categories shown: %d of %d (%d hidden)\n", S->ncats[XT_LIVE] - nh, S->ncats[XT_LIVE], nh); }
void xt_cat_hide(int kind, const char *id, int on) {
  if (!hide_one(kind, id, on)) return; pthread_mutex_lock(&mu); save_locked(); pthread_mutex_unlock(&mu); flags_now(); gen++; if (kind == XT_LIVE) { xtg_cats_changed(!on); hidden_log(); xt_cats_page_update(); } }
int xt_hidden_count(void) { const cJSON *h = xnode("hidden"); return h ? cJSON_GetArraySize(h) : 0; }
void xt_hidden_clear(void) { cJSON *h = xnode("hidden"); if (!h) return; while (cJSON_GetArraySize(h)) cJSON_DeleteItemFromArray(h, 0); pthread_mutex_lock(&mu); save_locked(); pthread_mutex_unlock(&mu); flags_now(); gen++; xtg_cats_changed(1); hidden_log(); xt_cats_page_update(); }

/* ---- OUSWISFLIX: a channel category's country (or language), from its name ("NL | Sport", "|UK| News", "AR: OSN",
   "ARABIC - MBC"): only the ones known; nothing is ever hidden by itself, the user alone chooses ---- */
static const struct { const char *c, *ar, *en; } GRP[] = {
  { "AR", "\xd8\xb9\xd8\xb1\xd8\xa8\xd9\x8a", "Arabic" }, { "SA", "\xd8\xa7\xd9\x84\xd8\xb3\xd8\xb9\xd9\x88\xd8\xaf\xd9\x8a\xd8\xa9", "Saudi Arabia" }, { "AE", "\xd8\xa7\xd9\x84\xd8\xa5\xd9\x85\xd8\xa7\xd8\xb1\xd8\xa7\xd8\xaa", "UAE" },
  { "KW", "\xd8\xa7\xd9\x84\xd9\x83\xd9\x88\xd9\x8a\xd8\xaa", "Kuwait" }, { "QA", "\xd9\x82\xd8\xb7\xd8\xb1", "Qatar" }, { "BH", "\xd8\xa7\xd9\x84\xd8\xa8\xd8\xad\xd8\xb1\xd9\x8a\xd9\x86", "Bahrain" }, { "OM", "\xd8\xb9\xd9\x8f\xd9\x85\xd8\xa7\xd9\x86", "Oman" },
  { "EG", "\xd9\x85\xd8\xb5\xd8\xb1", "Egypt" }, { "MA", "\xd8\xa7\xd9\x84\xd9\x85\xd8\xba\xd8\xb1\xd8\xa8", "Morocco" }, { "DZ", "\xd8\xa7\xd9\x84\xd8\xac\xd8\xb2\xd8\xa7\xd8\xa6\xd8\xb1", "Algeria" }, { "TN", "\xd8\xaa\xd9\x88\xd9\x86\xd8\xb3", "Tunisia" },
  { "LY", "\xd9\x84\xd9\x8a\xd8\xa8\xd9\x8a\xd8\xa7", "Libya" }, { "LB", "\xd9\x84\xd8\xa8\xd9\x86\xd8\xa7\xd9\x86", "Lebanon" }, { "SY", "\xd8\xb3\xd9\x88\xd8\xb1\xd9\x8a\xd8\xa7", "Syria" }, { "IQ", "\xd8\xa7\xd9\x84\xd8\xb9\xd8\xb1\xd8\xa7\xd9\x82", "Iraq" },
  { "JO", "\xd8\xa7\xd9\x84\xd8\xa3\xd8\xb1\xd8\xaf\xd9\x86", "Jordan" }, { "PS", "\xd9\x81\xd9\x84\xd8\xb3\xd8\xb7\xd9\x8a\xd9\x86", "Palestine" }, { "SD", "\xd8\xa7\xd9\x84\xd8\xb3\xd9\x88\xd8\xaf\xd8\xa7\xd9\x86", "Sudan" }, { "YE", "\xd8\xa7\xd9\x84\xd9\x8a\xd9\x85\xd9\x86", "Yemen" },
  { "NL", "\xd9\x87\xd9\x88\xd9\x84\xd9\x86\xd8\xaf\xd8\xa7", "Netherlands" }, { "BE", "\xd8\xa8\xd9\x84\xd8\xac\xd9\x8a\xd9\x83\xd8\xa7", "Belgium" }, { "UK", "\xd8\xa8\xd8\xb1\xd9\x8a\xd8\xb7\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "United Kingdom" }, { "GB", "\xd8\xa8\xd8\xb1\xd9\x8a\xd8\xb7\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "United Kingdom" },
  { "US", "\xd8\xa3\xd9\x85\xd8\xb1\xd9\x8a\xd9\x83\xd8\xa7", "United States" }, { "USA", "\xd8\xa3\xd9\x85\xd8\xb1\xd9\x8a\xd9\x83\xd8\xa7", "United States" }, { "CA", "\xd9\x83\xd9\x86\xd8\xaf\xd8\xa7", "Canada" }, { "FR", "\xd9\x81\xd8\xb1\xd9\x86\xd8\xb3\xd8\xa7", "France" },
  { "DE", "\xd8\xa3\xd9\x84\xd9\x85\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "Germany" }, { "AT", "\xd8\xa7\xd9\x84\xd9\x86\xd9\x85\xd8\xb3\xd8\xa7", "Austria" }, { "CH", "\xd8\xb3\xd9\x88\xd9\x8a\xd8\xb3\xd8\xb1\xd8\xa7", "Switzerland" }, { "IT", "\xd8\xa5\xd9\x8a\xd8\xb7\xd8\xa7\xd9\x84\xd9\x8a\xd8\xa7", "Italy" },
  { "ES", "\xd8\xa5\xd8\xb3\xd8\xa8\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "Spain" }, { "PT", "\xd8\xa7\xd9\x84\xd8\xa8\xd8\xb1\xd8\xaa\xd8\xba\xd8\xa7\xd9\x84", "Portugal" }, { "BR", "\xd8\xa7\xd9\x84\xd8\xa8\xd8\xb1\xd8\xa7\xd8\xb2\xd9\x8a\xd9\x84", "Brazil" }, { "MX", "\xd8\xa7\xd9\x84\xd9\x85\xd9\x83\xd8\xb3\xd9\x8a\xd9\x83", "Mexico" },
  { "LAT", "\xd8\xa3\xd9\x85\xd8\xb1\xd9\x8a\xd9\x83\xd8\xa7 \xd8\xa7\xd9\x84\xd9\x84\xd8\xa7\xd8\xaa\xd9\x8a\xd9\x86\xd9\x8a\xd8\xa9", "Latin America" }, { "TR", "\xd8\xaa\xd8\xb1\xd9\x83\xd9\x8a\xd8\xa7", "Turkey" }, { "GR", "\xd8\xa7\xd9\x84\xd9\x8a\xd9\x88\xd9\x86\xd8\xa7\xd9\x86", "Greece" },
  { "AL", "\xd8\xa3\xd9\x84\xd8\xa8\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "Albania" }, { "EXYU", "\xd9\x8a\xd9\x88\xd8\xba\xd8\xb3\xd9\x84\xd8\xa7\xd9\x81\xd9\x8a\xd8\xa7 \xd8\xa7\xd9\x84\xd8\xb3\xd8\xa7\xd8\xa8\xd9\x82\xd8\xa9", "Ex-Yugoslavia" }, { "RO", "\xd8\xb1\xd9\x88\xd9\x85\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "Romania" },
  { "BG", "\xd8\xa8\xd9\x84\xd8\xba\xd8\xa7\xd8\xb1\xd9\x8a\xd8\xa7", "Bulgaria" }, { "HU", "\xd8\xa7\xd9\x84\xd9\x85\xd8\xac\xd8\xb1", "Hungary" }, { "PL", "\xd8\xa8\xd9\x88\xd9\x84\xd9\x86\xd8\xaf\xd8\xa7", "Poland" }, { "CZ", "\xd8\xa7\xd9\x84\xd8\xaa\xd8\xb4\xd9\x8a\xd9\x83", "Czechia" },
  { "RU", "\xd8\xb1\xd9\x88\xd8\xb3\xd9\x8a\xd8\xa7", "Russia" }, { "UA", "\xd8\xa3\xd9\x88\xd9\x83\xd8\xb1\xd8\xa7\xd9\x86\xd9\x8a\xd8\xa7", "Ukraine" }, { "SE", "\xd8\xa7\xd9\x84\xd8\xb3\xd9\x88\xd9\x8a\xd8\xaf", "Sweden" }, { "NO", "\xd8\xa7\xd9\x84\xd9\x86\xd8\xb1\xd9\x88\xd9\x8a\xd8\xac", "Norway" },
  { "DK", "\xd8\xa7\xd9\x84\xd8\xaf\xd9\x86\xd9\x85\xd8\xa7\xd8\xb1\xd9\x83", "Denmark" }, { "FI", "\xd9\x81\xd9\x86\xd9\x84\xd9\x86\xd8\xaf\xd8\xa7", "Finland" }, { "IE", "\xd8\xa3\xd9\x8a\xd8\xb1\xd9\x84\xd9\x86\xd8\xaf\xd8\xa7", "Ireland" },
  { "IN", "\xd8\xa7\xd9\x84\xd9\x87\xd9\x86\xd8\xaf", "India" }, { "PK", "\xd8\xa8\xd8\xa7\xd9\x83\xd8\xb3\xd8\xaa\xd8\xa7\xd9\x86", "Pakistan" }, { "AF", "\xd8\xa3\xd9\x81\xd8\xba\xd8\xa7\xd9\x86\xd8\xb3\xd8\xaa\xd8\xa7\xd9\x86", "Afghanistan" }, { "IR", "\xd8\xa5\xd9\x8a\xd8\xb1\xd8\xa7\xd9\x86", "Iran" },
  { "KU", "\xd9\x83\xd8\xb1\xd8\xaf\xd9\x8a", "Kurdish" }, { "AZ", "\xd8\xa3\xd8\xb0\xd8\xb1\xd8\xa8\xd9\x8a\xd8\xac\xd8\xa7\xd9\x86", "Azerbaijan" }, { "AU", "\xd8\xa3\xd8\xb3\xd8\xaa\xd8\xb1\xd8\xa7\xd9\x84\xd9\x8a\xd8\xa7", "Australia" },
  { "AFR", "\xd8\xa3\xd9\x81\xd8\xb1\xd9\x8a\xd9\x82\xd9\x8a\xd8\xa7", "Africa" }, { "CN", "\xd8\xa7\xd9\x84\xd8\xb5\xd9\x8a\xd9\x86", "China" }, { "PH", "\xd8\xa7\xd9\x84\xd9\x81\xd9\x84\xd8\xa8\xd9\x8a\xd9\x86", "Philippines" } };
static const struct { const char *w, *c; } GRW[] = { { "ARABIC", "AR" }, { "ARAB", "AR" }, { "KSA", "SA" }, { "UAE", "AE" }, { "NETHERLANDS", "NL" }, { "NEDERLAND", "NL" }, { "HOLLAND", "NL" }, { "DUTCH", "NL" }, { "BELGIUM", "BE" }, { "TURKEY", "TR" }, { "TURKISH", "TR" },
  { "FRANCE", "FR" }, { "FRENCH", "FR" }, { "GERMANY", "DE" }, { "GERMAN", "DE" }, { "ITALY", "IT" }, { "ITALIAN", "IT" }, { "SPAIN", "ES" }, { "SPANISH", "ES" }, { "PORTUGAL", "PT" }, { "INDIA", "IN" }, { "INDIAN", "IN" }, { "KURDISH", "KU" }, { "KURD", "KU" },
  { "PERSIAN", "IR" }, { "IRAN", "IR" }, { "ALBANIA", "AL" }, { "GREECE", "GR" }, { "GREEK", "GR" }, { "POLAND", "PL" }, { "POLISH", "PL" }, { "RUSSIA", "RU" }, { "RUSSIAN", "RU" }, { "SWEDEN", "SE" }, { "LATINO", "LAT" }, { "AFRICA", "AFR" }, { "EX-YU", "EXYU" }, { "EXYU", "EXYU" } };
int xt_cat_group(const char *name, char *code, size_t cap) {
  if (code && cap) code[0] = 0; if (!name) return 0; const unsigned char *p = (const unsigned char *)name; while (*p && (*p == ' ' || *p == '|' || *p == '[' || *p == '(' || *p == '#' || *p == '*' || *p == '.')) p++;
  char w[16]; size_t n = 0; int upper = 1; while (*p && (isalpha(*p) || (*p == '-' && n)) && n + 1 < sizeof w) { if (islower(*p)) upper = 0; w[n++] = (char)toupper(*p); p++; } w[n] = 0; if (n < 2 || isalnum(*p)) return 0;
  const unsigned char *q = p; while (*q == ' ') q++; int sep = *q == '|' || *q == ':' || *q == ']' || *q == ')' || *q == '-' || *q == '/' || (q[0] == 0xc2 && q[1] == 0xbb); /* (also »)*/
  if (!sep && !(q > p && upper && *q)) return 0; /* ("NL Sport": a space alone only after capitals) */
  const char *c = NULL; for (size_t i = 0; i < sizeof GRW / sizeof GRW[0] && !c; i++) if (!strcmp(w, GRW[i].w)) c = GRW[i].c;
  if (!c && upper && n <= 4) for (size_t i = 0; i < sizeof GRP / sizeof GRP[0] && !c; i++) if (!strcmp(w, GRP[i].c)) c = GRP[i].c;
  if (!c) { char *d = strchr(w, '-'); if (d && d > w && upper) { *d = 0; for (size_t i = 0; i < sizeof GRP / sizeof GRP[0] && !c; i++) if (!strcmp(w, GRP[i].c)) c = GRP[i].c; } } /* ("NL-Sport") */
  if (!c) return 0; if (code && cap) snprintf(code, cap, "%s", !strcmp(c, "GB") ? "UK" : !strcmp(c, "USA") ? "US" : c); return 1; }
const char *xt_group_name(const char *code) { for (size_t i = 0; i < sizeof GRP / sizeof GRP[0]; i++) if (!strcmp(GRP[i].c, code)) return app_rtl() ? GRP[i].ar : GRP[i].en; return code; }
/* a whole country shown or hidden, saved once */
void xt_group_show(const char *code, int show) {
  if (!S || !code || !*code) return; int ch = 0; char g[12];
  for (int i = 0; i < S->ncats[XT_LIVE]; i++) { const XtCat *c = &S->cats[XT_LIVE][i]; if (xt_cat_group(c->name, g, sizeof g) && !strcmp(g, code)) ch += hide_one(XT_LIVE, c->id, !show); }
  if (!ch) return; pthread_mutex_lock(&mu); save_locked(); pthread_mutex_unlock(&mu); flags_now(); gen++; xtg_cats_changed(show); fprintf(stderr, "[xtream] a whole country's categories %s: %d\n", show ? "shown" : "hidden", ch); hidden_log(); xt_cats_page_update(); }
/* the phone's page of the categories shown: the countries, then every channel category, as the TV has them now */
void xt_cats_page_update(void) {
  cJSON *o = cJSON_CreateObject(), *gs = cJSON_AddArrayToObject(o, "g"), *cs = cJSON_AddArrayToObject(o, "c"); char g[12]; int ng = 0; char seen[64][12];
  for (int i = 0; S && i < S->ncats[XT_LIVE]; i++) { const XtCat *c = &S->cats[XT_LIVE][i]; int has = xt_cat_group(c->name, g, sizeof g);
    cJSON *e = cJSON_CreateObject(); cJSON_AddStringToObject(e, "k", c->id); cJSON_AddStringToObject(e, "n", c->name); cJSON_AddStringToObject(e, "g", has ? g : ""); cJSON_AddNumberToObject(e, "h", c->hid); cJSON_AddItemToArray(cs, e);
    if (has) { int dup = 0; for (int k = 0; k < ng; k++) if (!strcmp(seen[k], g)) dup = 1; if (!dup && ng < 64) { snprintf(seen[ng++], 12, "%s", g); cJSON *x = cJSON_CreateObject(); cJSON_AddStringToObject(x, "c", g); cJSON_AddStringToObject(x, "n", xt_group_name(g)); cJSON_AddItemToArray(gs, x); } } }
  char *t = cJSON_PrintUnformatted(o); cJSON_Delete(o); httpd_set_xtcats_data(t ? t : "{}"); free(t); }
int xt_pin_set(void) { return extra && cJSON_IsString(cJSON_GetObjectItem(extra, "pin")); }
int xt_pin_ok(const char *pin) { if (!xt_pin_set()) return 0; char h[32]; snprintf(h, sizeof h, "%08x", fnv(pin) ^ 0x5bd1e995u); int ok = !strcmp(h, cJSON_GetObjectItem(extra, "pin")->valuestring); if (ok) { unlocked = 1; flags_now(); gen++; } return ok; }
void xt_pin_clear(void) { if (!extra) return; cJSON_DeleteItemFromObject(extra, "pin"); pthread_mutex_lock(&mu); save_locked(); pthread_mutex_unlock(&mu); unlocked = 0; flags_now(); gen++; }
void xt_lock_again(void) { unlocked = 0; flags_now(); gen++; }
static const XtCat *cat_by_id(int kind, const char *id) { if (!S) return NULL; for (int i = 0; i < S->ncats[kind]; i++) if (!strcmp(S->cats[kind][i].id, id)) return &S->cats[kind][i]; return NULL; }
int xt_cat_adult(int kind, const char *id) { const XtCat *c = cat_by_id(kind, id); return c && c->adult; }
int xt_cat_locked(int kind, const char *id) { return xt_cat_adult(kind, id) && !unlocked; } /* (no code set: they stay shut; Settings › Live TV sets one) */
int xt_ncat(int kind) { return S && kind >= 0 && kind < 3 ? S->nshown[kind] : 0; }
const XtCat *xt_cat(int kind, int i) { return S && kind >= 0 && kind < 3 && i >= 0 && i < S->nshown[kind] ? &S->cats[kind][S->shown[kind][i]] : NULL; }
int xt_count(int kind) { if (!S || kind < 0 || kind > 2) return 0; int n = 0; for (int i = 0; i < S->ncats[kind]; i++) { const XtCat *c = &S->cats[kind][i]; if (c->shut) continue; if (c->n < 0) return -1; n += c->n; } return n; }
int xt_nch(void) { return S ? S->nchs : 0; }
int xt_ncat_all(int kind) { return S && kind >= 0 && kind < 3 ? S->ncats[kind] : 0; }
const XtCat *xt_cat_all(int kind, int i) { return S && kind >= 0 && kind < 3 && i >= 0 && i < S->ncats[kind] ? &S->cats[kind][i] : NULL; }
static const XtCh NOCH = { 0, 0, -1, "", "", "", "" };
const XtCh *xt_ch(int i) { return S && i >= 0 && i < S->nchs ? &S->chs[i] : &NOCH; } /* (never NULL: a list made before new lists came in) */
static int ch_open(const XtCh *c) { return c->ci < 0 || !S->cats[XT_LIVE][c->ci].shut; }
int xt_ch_by_sid(int sid) { if (!S || sid <= 0) return -1; unsigned h = ((unsigned)sid * 2654435761u) & S->sidMask; while (S->sidH[h]) { int i = S->sidH[h] - 1; if (S->chs[i].sid == sid) return i; h = (h + 1) & S->sidMask; } return -1; }
int xt_ch_by_num(int num) { if (!S) return -1; for (int i = 0; i < S->nchs; i++) if (S->chs[i].num == num && ch_open(&S->chs[i])) return i; return -1; }
static int sid_list(const char *what, int *out, int max) { if (!S) return 0; const cJSON *l = xnode(what), *e; int n = 0; cJSON_ArrayForEach(e, l) { if (n >= max) break; int i = xt_ch_by_sid((int)e->valuedouble); if (i >= 0 && ch_open(&S->chs[i])) out[n++] = i; } return n; }
int xt_ch_in_cat(const char *cat, int *out, int max) {
  if (!S) return 0; if (!strcmp(cat, "__fav")) return sid_list("fav", out, max); if (!strcmp(cat, "__rec")) return sid_list("recent", out, max);
  int n = 0; if (!*cat) { for (int i = 0; i < S->nchs && n < max; i++) if (ch_open(&S->chs[i])) out[n++] = i; return n; }
  for (int c = 0; c < S->ncats[XT_LIVE]; c++) if (!strcmp(S->cats[XT_LIVE][c].id, cat)) { if (S->cats[XT_LIVE][c].shut) return 0; for (int k = S->catAt[c]; k < S->catAt[c + 1] && n < max; k++) out[n++] = S->byCat[k]; return n; }
  return 0; }
void xt_ch_item(const XtCh *c, Item *it) { memset(it, 0, sizeof *it); snprintf(it->id, sizeof it->id, "xtl:%d", c->sid); snprintf(it->type, sizeof it->type, "tv"); snprintf(it->name, sizeof it->name, "%s", c->name); snprintf(it->logo, sizeof it->logo, "%s", c->icon); snprintf(it->poster, sizeof it->poster, "%s", c->icon); it->shape = 2; }
void xt_ch_livech(const XtCh *c, LiveCh *lc) { memset(lc, 0, sizeof *lc); snprintf(lc->id, sizeof lc->id, "xtl:%d", c->sid); snprintf(lc->type, sizeof lc->type, "tv"); snprintf(lc->name, sizeof lc->name, "%s", c->name); snprintf(lc->logo, sizeof lc->logo, "%s", c->icon); snprintf(lc->poster, sizeof lc->poster, "%s", c->icon); }
int xt_sid_of(const char *id) { return id && !strncmp(id, "xtl:", 4) ? atoi(id + 4) : 0; }
int xt_fav(int sid) { const cJSON *l = xnode("fav"), *e; cJSON_ArrayForEach(e, l) if ((int)e->valuedouble == sid) return 1; return 0; }
static void sid_put(const char *what, int sid, int on, int front, int max) {
  cJSON *l = xnode(what); if (!l) return; int i = 0; const cJSON *e; cJSON_ArrayForEach(e, l) { if ((int)e->valuedouble == sid) { cJSON_DeleteItemFromArray(l, i); break; } i++; }
  if (on) { if (front) cJSON_InsertItemInArray(l, 0, cJSON_CreateNumber(sid)); else cJSON_AddItemToArray(l, cJSON_CreateNumber(sid)); } while (cJSON_GetArraySize(l) > max) cJSON_DeleteItemFromArray(l, cJSON_GetArraySize(l) - 1);
  pthread_mutex_lock(&mu); save_locked(); pthread_mutex_unlock(&mu); gen++; }
void xt_fav_set(int sid, int on) { sid_put("fav", sid, on, 0, 200); }
void xt_recent_add(int sid) { sid_put("recent", sid, 1, 1, 30); }
int xt_nfav(void) { int t[200]; return sid_list("fav", t, 200); }
int xt_nrecent(void) { int t[30]; return sid_list("recent", t, 30); }

/* ---- the guide: the short request per channel first (get_short_epg); the TV's copy of the full guide (core/xtguide.c)
   for a channel it leaves without one (asked at the same time: it shows meanwhile, the short one's taken over it) ---- */
#define NEPG 96
typedef struct { int sid; XtEpg e; XtProg sp[16], lp[16]; int ns, nl, shortDone, locWait, locDone; } EpgSlot;
static EpgSlot epg[NEPG]; static int epgNext, epgInFlight;
static EpgSlot *epg_slot(int sid) { for (int i = 0; i < NEPG; i++) if (epg[i].sid == sid) return &epg[i]; return NULL; }
static void epg_settle(EpgSlot *s) {
  if (s->shortDone && s->ns) { memcpy(s->e.p, s->sp, sizeof(XtProg) * (size_t)s->ns); s->e.n = s->ns; s->e.state = 1; }
  else if (s->locDone && s->nl) { memcpy(s->e.p, s->lp, sizeof(XtProg) * (size_t)s->nl); s->e.n = s->nl; s->e.state = 1; }
  else if (!s->shortDone || (s->locWait && !s->locDone)) { s->e.n = 0; s->e.state = 0; }
  else { s->e.n = 0; s->e.state = -1; }
  s->e.at = now_s(); gen++; }
static void on_epg(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len; int sid = (int)(intptr_t)ud; epgInFlight--; EpgSlot *s = epg_slot(sid); if (!s) return;
  cJSON *j = st == 200 ? net_json(b) : NULL; const cJSON *l = js_arr(j, "epg_listings"), *e; s->ns = 0; char t[64];
  cJSON_ArrayForEach(e, l) { if (s->ns >= 16) break; XtProg *p = &s->sp[s->ns]; char raw[1200];
    p->st = (time_t)jnum(e, "start_timestamp"); p->en = (time_t)jnum(e, "stop_timestamp"); if (p->en <= p->st) continue;
    snprintf(raw, sizeof raw, "%s", jstr(e, "title", t, sizeof t)); b64dec(raw, p->title, sizeof p->title);
    snprintf(raw, sizeof raw, "%s", jstr(e, "description", t, sizeof t)); b64dec(raw, p->desc, sizeof p->desc); s->ns++; }
  s->shortDone = 1; if (j) net_json_free(j); epg_settle(s); }
/* the TV's copy's programmes for a channel (core/xtguide.c, from its worker) */
void xt_epg_fill(int sid, const XtProg *p, int n) {
  EpgSlot *s = epg_slot(sid); if (!s) return; if (n > 16) n = 16; if (n < 0) n = 0; if (n) memcpy(s->lp, p, sizeof(XtProg) * (size_t)n); s->nl = n; s->locDone = 1; s->locWait = 0;
  { static int logged; if (n && logged < 3 && !(s->shortDone && s->ns)) { logged++; fprintf(stderr, "[xtream] a channel's schedule from the TV's copy of the full guide (%d programmes; the short request: %s)\n", n, s->shortDone ? "none" : "not answered yet"); } }
  epg_settle(s); }
/* a new copy of the full guide came: the channels it had none for are asked again */
void xt_epg_forget(void) { for (int i = 0; i < NEPG; i++) if (epg[i].sid && epg[i].e.state == -1) epg[i].sid = 0; gen++; }
const XtEpg *xt_epg(int sid) {
  if (active < 0 || sid <= 0) return NULL; EpgSlot *s = epg_slot(sid);
  if (s && now_s() - s->e.at < (s->e.state == 0 ? 30 : 600)) return &s->e; /* (asked: a while; known: 10 minutes) */
  if (epgInFlight >= 4) return s ? &s->e : NULL;
  if (!s) { s = &epg[epgNext]; epgNext = (epgNext + 1) % NEPG; memset(s, 0, sizeof *s); s->sid = sid; }
  s->ns = s->nl = 0; s->shortDone = s->locDone = 0; s->locWait = xtg_want(sid); /* (the TV's copy asked at once, beside the short one) */
  char more[48], url[1200]; snprintf(more, sizeof more, "&stream_id=%d&limit=16", sid);
  if (!api_url(&acc[active], "get_short_epg", more, url, sizeof url)) { s->shortDone = 1; epg_settle(s); return &s->e; }
  s->e.state = 0; s->e.at = now_s(); if (net_get_timeout(url, 20000, on_epg, (void *)(intptr_t)sid)) epgInFlight++; else { s->shortDone = 1; epg_settle(s); }
  return &s->e; }
const XtProg *xt_now(int sid, float *pr) { const XtEpg *e = xt_epg(sid); time_t t = time(NULL); if (pr) *pr = 0; if (!e || e->state != 1) return NULL;
  for (int i = 0; i < e->n; i++) if (e->p[i].st <= t && t < e->p[i].en) { if (pr) *pr = (float)(t - e->p[i].st) / (float)(e->p[i].en - e->p[i].st); return &e->p[i]; } return NULL; }
const XtProg *xt_next(int sid) { const XtEpg *e = xt_epg(sid); time_t t = time(NULL); if (!e || e->state != 1) return NULL; for (int i = 0; i < e->n; i++) if (e->p[i].st > t) return &e->p[i]; return NULL; }

/* ---- OUSWISFLIX: for the full guide (core/xtguide.c): the account's key, its two links, the channels ---- */
const char *xt_key(void) { return cur_key(); }
int xt_guide_urls(char *srv, size_t scap, char *ext, size_t ecap) {
  srv[0] = ext[0] = 0; if (active < 0 || active >= nacc) return 0; pthread_mutex_lock(&mu); Acc a = acc[active]; pthread_mutex_unlock(&mu);
  char u[400], p[400]; enc(a.user, u, sizeof u); enc(a.pass, p, sizeof p); snprintf(srv, scap, "%s/xmltv.php?username=%s&password=%s", a.server, u, p);
  snprintf(ext, ecap, "%s", a.epg); memset(&a, 0, sizeof a); memset(p, 0, sizeof p); return 1; }
void *xt_snap_take(void) { return sget(); }
void xt_snap_drop(void *s) { sput((Snap *)s); }
int xt_snap_n(void *s) { return s ? ((Snap *)s)->nchs : 0; }
const XtCh *xt_snap_ch(void *s, int i) { Snap *x = s; return x && i >= 0 && i < x->nchs ? &x->chs[i] : &NOCH; }
int xt_snap_hidden(void *s, int i) { Snap *x = s; if (!x || i < 0 || i >= x->nchs) return 1; int ci = x->chs[i].ci; return ci >= 0 && x->cats[XT_LIVE][ci].hid; }
int xt_acc_epg_set(void) { if (active < 0 || active >= nacc) return 0; pthread_mutex_lock(&mu); int h = acc[active].epg[0] != 0; pthread_mutex_unlock(&mu); return h; }
void xt_acc_epg_clear(void) { if (active < 0 || active >= nacc) return; pthread_mutex_lock(&mu); acc[active].epg[0] = 0; save_locked(); pthread_mutex_unlock(&mu); accGen++; xtg_link_changed(); fprintf(stderr, "[xtream] the account's own guide link was removed\n"); }

/* ---- the addon ---- */
static char addonBase[40];
static const char *base_now(void) { snprintf(addonBase, sizeof addonBase, "xtream://%s", cur_key()); return addonBase; }
int xt_addon_is(const char *url) { return url && !strncmp(url, "xtream://", 9); }
const struct cJSON *xt_addon_entry(void) {
  static cJSON *e; static unsigned eg = ~0u; if (!xt_has()) return NULL; if (e && eg == addonGen) return e; cJSON_Delete(e); eg = addonGen;
  e = cJSON_CreateObject(); char tu[80]; snprintf(tu, sizeof tu, "%s/manifest.json", base_now()); cJSON_AddStringToObject(e, "transportUrl", tu);
  cJSON *m = cJSON_AddObjectToObject(e, "manifest"); cJSON_AddStringToObject(m, "id", XT_ADDON_ID); cJSON_AddStringToObject(m, "version", "1.0.0"); cJSON_AddStringToObject(m, "name", T("Live TV"));
  cJSON *ty = cJSON_AddArrayToObject(m, "types"), *px = cJSON_AddArrayToObject(m, "idPrefixes"); static const char *const TY[3] = { "movie", "series", "tv" }, *const PX[3] = { "xtv:", "xts:", "xtl:" };
  for (int i = 0; i < 3; i++) { cJSON_AddItemToArray(ty, cJSON_CreateString(TY[i])); cJSON_AddItemToArray(px, cJSON_CreateString(PX[i])); }
  cJSON *rs = cJSON_AddArrayToObject(m, "resources"); cJSON_AddItemToArray(rs, cJSON_CreateString("catalog"));
  static const char *const RN[2] = { "meta", "stream" }; for (int r = 0; r < 2; r++) { cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "name", RN[r]); cJSON_AddItemToObject(o, "types", cJSON_Duplicate(ty, 1)); cJSON_AddItemToObject(o, "idPrefixes", cJSON_Duplicate(px, 1)); cJSON_AddItemToArray(rs, o); }
  cJSON *cs = cJSON_AddArrayToObject(m, "catalogs"); static const char *const CN[3] = { "Live TV films", "Live TV series", "Live TV channels" };
  for (int i = 0; i < 3; i++) { cJSON *c = cJSON_CreateObject(); cJSON_AddStringToObject(c, "type", TY[i]); char id[16]; snprintf(id, sizeof id, "xtq_%d", i == 0 ? XT_VOD : i == 1 ? XT_SER : XT_LIVE); cJSON_AddStringToObject(c, "id", id); cJSON_AddStringToObject(c, "name", T(CN[i]));
    cJSON *ex = cJSON_AddArrayToObject(c, "extra"), *s = cJSON_CreateObject(); cJSON_AddStringToObject(s, "name", "search"); cJSON_AddTrueToObject(s, "isRequired"); cJSON_AddItemToArray(ex, s); cJSON_AddItemToArray(cs, c); }
  return e; }
int xt_board_defs(CatalogDef *out, int max, int kind) {
  int n = 0; const char *ty = kind == XT_SER ? "series" : "movie"; if (!xt_has() || !S) return 0;
  #define DEF(T_, ID_) do { CatalogDef *d = &out[n++]; memset(d, 0, sizeof *d); snprintf(d->title, sizeof d->title, "%s", T_); snprintf(d->type, sizeof d->type, "%s", ty); snprintf(d->path, sizeof d->path, "%s/catalog/%s/%s", base_now(), ty, ID_); d->skip = 1; snprintf(d->key, sizeof d->key, "xt%s", ID_); snprintf(d->url, sizeof d->url, "%s.json", d->path); } while (0)
  if (n < max && IX[kind == XT_SER] && IX[kind == XT_SER]->nrecent) { char id[24]; snprintf(id, sizeof id, "xtc_%d_all", kind); DEF(T(kind == XT_SER ? "Recently added series" : "Recently added films"), id); }
  for (int i = 0; i < S->ncats[kind] && n < max; i++) { const XtCat *c = &S->cats[kind][i]; if (!c->n || c->shut) continue; char id[40]; snprintf(id, sizeof id, "xtc_%d_%s", kind, c->id); DEF(c->name, id); } /* (n -1: not counted yet, it shows) */
  #undef DEF
  fprintf(stderr, "[xtream] the %s page: %d rows\n", kind == XT_SER ? "series" : "films", n); return n; }

typedef struct { Job *j; cJSON *meta; int series; } MetaCtx;
static void on_tmdb_story(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len; MetaCtx *c = ud; cJSON *t = st == 200 ? net_json(b) : NULL; const char *ov = js_str(t, "overview", ""), *nm = js_str(t, c->series ? "name" : "title", "");
  if (*ov) { cJSON_DeleteItemFromObject(c->meta, "description"); cJSON_AddStringToObject(c->meta, "description", ov); }
  (void)nm; if (t) net_json_free(t); cJSON *o = cJSON_CreateObject(); cJSON_AddItemToObject(o, "meta", c->meta); cJSON_AddNumberToObject(o, "cacheMaxAge", 3600); job_answer(c->j, 200, o); free(c); }
static void meta_done(Job *j, cJSON *meta, const char *tmdb, int series) {
  if (tmdb && atoi(tmdb) > 0 && tmdb_has_key() && strcmp(i18n_lang(), "en")) { MetaCtx *c = malloc(sizeof *c); char p[96]; snprintf(p, sizeof p, "/%s/%d?language=%s", series ? "tv" : "movie", atoi(tmdb), i18n_lang());
    if (c) { c->j = j; c->meta = meta; c->series = series; if (tmdb_request(p, on_tmdb_story, c)) return; free(c); } }
  cJSON *o = cJSON_CreateObject(); cJSON_AddItemToObject(o, "meta", meta); cJSON_AddNumberToObject(o, "cacheMaxAge", 3600); job_answer(j, 200, o); }
static void add_list(cJSON *m, const char *key, const char *csv) { if (!csv || !*csv) return; cJSON *a = cJSON_AddArrayToObject(m, key); char t[600]; snprintf(t, sizeof t, "%s", csv); for (char *p = strtok(t, ","); p; p = strtok(NULL, ",")) { while (*p == ' ') p++; size_t n = strlen(p); while (n && p[n - 1] == ' ') p[--n] = 0; if (*p) cJSON_AddItemToArray(a, cJSON_CreateString(p)); } }
typedef struct { Job *j; int id, series; char want[64]; int stream; } InfoCtx;
#define NSI 6
static struct { int sid; cJSON *j; } seriesInfo[NSI]; static int siNext;
static cJSON *si_get(int sid) { for (int i = 0; i < NSI; i++) if (seriesInfo[i].sid == sid && seriesInfo[i].j) return seriesInfo[i].j; return NULL; }
static void si_put(int sid, cJSON *j) { for (int i = 0; i < NSI; i++) if (seriesInfo[i].sid == sid) { cJSON_Delete(seriesInfo[i].j); seriesInfo[i].j = j; return; } cJSON_Delete(seriesInfo[siNext].j); seriesInfo[siNext].sid = sid; seriesInfo[siNext].j = j; siNext = (siNext + 1) % NSI; }
static void series_streams(Job *j, int sid, int season, int ep);
static void movie_stream(Job *j, int vid, const char *ext);
static void meta_series(Job *j, int sid, const cJSON *r) {
  char b[64]; const cJSON *in = js_obj(r, "info"); 
  cJSON *m = cJSON_CreateObject(); char id[32]; snprintf(id, sizeof id, "xts:%d", sid); cJSON_AddStringToObject(m, "id", id); cJSON_AddStringToObject(m, "type", "series");
  const char *nm = jstr(in, "name", b, sizeof b); cJSON_AddStringToObject(m, "name", nm);
  { const char *c = jstr(in, "cover", b, sizeof b); if (*c) cJSON_AddStringToObject(m, "poster", c); }
  { const cJSON *bp = cJSON_GetObjectItem(in, "backdrop_path"); const char *bg = cJSON_IsArray(bp) && cJSON_GetArraySize(bp) && cJSON_IsString(cJSON_GetArrayItem(bp, 0)) ? cJSON_GetArrayItem(bp, 0)->valuestring : cJSON_IsString(bp) ? bp->valuestring : ""; if (bg && *bg) cJSON_AddStringToObject(m, "background", bg); }
  { const char *p = jstr(in, "plot", b, sizeof b); if (*p) cJSON_AddStringToObject(m, "description", p); }
  { const char *d = jstr(in, "releaseDate", b, sizeof b); if (strlen(d) >= 4) { char y[8]; snprintf(y, sizeof y, "%.4s", d); cJSON_AddStringToObject(m, "releaseInfo", y); } }
  { const char *rt = jstr(in, "rating", b, sizeof b); if (*rt && atof(rt) > 0) cJSON_AddStringToObject(m, "imdbRating", rt); }
  add_list(m, "genres", jstr(in, "genre", b, sizeof b)); add_list(m, "cast", jstr(in, "cast", b, sizeof b)); add_list(m, "director", jstr(in, "director", b, sizeof b));
  cJSON *vids = cJSON_AddArrayToObject(m, "videos"); const cJSON *eps = js_obj(r, "episodes"), *season;
  cJSON_ArrayForEach(season, eps) { const cJSON *e; cJSON_ArrayForEach(e, season) { int s = (int)jnum(e, "season"); if (s <= 0) s = atoi(season->string ? season->string : "1"); int en = (int)jnum(e, "episode_num"); char vid[64]; snprintf(vid, sizeof vid, "xts:%d:%d:%d", sid, s, en);
      cJSON *v = cJSON_CreateObject(); cJSON_AddStringToObject(v, "id", vid); cJSON_AddNumberToObject(v, "season", s); cJSON_AddNumberToObject(v, "episode", en); cJSON_AddStringToObject(v, "title", jstr(e, "title", b, sizeof b));
      const cJSON *ei = js_obj(e, "info"); const char *th = jstr(ei, "movie_image", b, sizeof b); if (*th) cJSON_AddStringToObject(v, "thumbnail", th); const char *pl = jstr(ei, "plot", b, sizeof b); if (*pl) cJSON_AddStringToObject(v, "overview", pl);
      const char *rd = jstr(ei, "releasedate", b, sizeof b); if (*rd) cJSON_AddStringToObject(v, "released", rd); cJSON_AddItemToArray(vids, v); } }
  char tm[32]; snprintf(tm, sizeof tm, "%s", jstr(in, "tmdb", b, sizeof b)); if (!*tm) snprintf(tm, sizeof tm, "%s", jstr(in, "tmdb_id", b, sizeof b));
  meta_done(j, m, tm, 1); }
static void meta_movie(Job *j, int vid, const cJSON *r) {
  char b[64]; const cJSON *in = js_obj(r, "info"), *md = js_obj(r, "movie_data"); 
  cJSON *m = cJSON_CreateObject(); char id[32]; snprintf(id, sizeof id, "xtv:%d", vid); cJSON_AddStringToObject(m, "id", id); cJSON_AddStringToObject(m, "type", "movie");
  const char *nm = jstr(md, "name", b, sizeof b); if (!*nm) nm = jstr(in, "name", b, sizeof b); cJSON_AddStringToObject(m, "name", nm);
  { const char *c = jstr(in, "cover_big", b, sizeof b); if (!*c) c = jstr(in, "movie_image", b, sizeof b); if (*c) cJSON_AddStringToObject(m, "poster", c); }
  { const cJSON *bp = cJSON_GetObjectItem(in, "backdrop_path"); const char *bg = cJSON_IsArray(bp) && cJSON_GetArraySize(bp) && cJSON_IsString(cJSON_GetArrayItem(bp, 0)) ? cJSON_GetArrayItem(bp, 0)->valuestring : cJSON_IsString(bp) ? bp->valuestring : ""; if (bg && *bg) cJSON_AddStringToObject(m, "background", bg); }
  { const char *p = jstr(in, "plot", b, sizeof b); if (!*p) p = jstr(in, "description", b, sizeof b); if (*p) cJSON_AddStringToObject(m, "description", p); }
  { const char *d = jstr(in, "releasedate", b, sizeof b); if (strlen(d) >= 4) { char y[8]; snprintf(y, sizeof y, "%.4s", d); cJSON_AddStringToObject(m, "releaseInfo", y); } }
  { long s = jnum(in, "duration_secs"); if (s > 0) { char rt[24]; snprintf(rt, sizeof rt, "%ld min", (s + 59) / 60); cJSON_AddStringToObject(m, "runtime", rt); } }
  { const char *rt = jstr(in, "rating", b, sizeof b); if (*rt && atof(rt) > 0) cJSON_AddStringToObject(m, "imdbRating", rt); }
  add_list(m, "genres", jstr(in, "genre", b, sizeof b)); add_list(m, "cast", jstr(in, "cast", b, sizeof b)); add_list(m, "director", jstr(in, "director", b, sizeof b));
  char tm[32]; snprintf(tm, sizeof tm, "%s", jstr(in, "tmdb_id", b, sizeof b)); meta_done(j, m, tm, 0); }
static void on_info(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len; InfoCtx *c = ud; cJSON *r = st == 200 ? net_json(b) : NULL;
  if (!r || !cJSON_IsObject(r)) { if (r) net_json_free(r); job_answer(c->j, 404, NULL); free(c); return; }
  if (c->series) { cJSON *keep = cJSON_Duplicate(r, 1); si_put(c->id, keep);
    if (c->stream) { int s = 0, e = 0; sscanf(c->want, "%d:%d", &s, &e); series_streams(c->j, c->id, s, e); } else meta_series(c->j, c->id, r); }
  else if (c->stream) { char b[32]; const char *ext = jstr(js_obj(r, "movie_data"), "container_extension", b, sizeof b); char e2[8]; snprintf(e2, sizeof e2, "%s", *ext ? ext : "mp4"); movie_stream(c->j, c->id, e2); }
  else meta_movie(c->j, c->id, r);
  net_json_free(r); free(c); }
static void ask_info(Job *j, int id, int series, const char *want, int stream) {
  if (active < 0) { job_answer(j, 404, NULL); return; } char more[48], url[1200]; snprintf(more, sizeof more, series ? "&series_id=%d" : "&vod_id=%d", id);
  if (!api_url(&acc[active], series ? "get_series_info" : "get_vod_info", more, url, sizeof url)) { job_answer(j, 404, NULL); return; }
  InfoCtx *c = calloc(1, sizeof *c); if (!c) { job_answer(j, 500, NULL); return; } c->j = j; c->id = id; c->series = series; c->stream = stream; snprintf(c->want, sizeof c->want, "%s", want ? want : "");
  if (!net_get_timeout(url, 30000, on_info, c)) { free(c); job_answer(j, 502, NULL); } }
static cJSON *stream_obj(const char *url, const char *title);
static void movie_stream(Job *j, int vid, const char *ext) { char url[1400]; cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "streams"); media_url("movie", vid, ext, url, sizeof url); cJSON_AddItemToArray(a, stream_obj(url, T("Live TV"))); job_answer(j, 200, o); }
static cJSON *stream_obj(const char *url, const char *title) { cJSON *s = cJSON_CreateObject(); cJSON_AddStringToObject(s, "url", url); cJSON_AddStringToObject(s, "name", "OUSWISFLIX"); cJSON_AddStringToObject(s, "title", title); cJSON *bh = cJSON_AddObjectToObject(s, "behaviorHints"); cJSON_AddTrueToObject(bh, "notWebReady"); cJSON_AddStringToObject(bh, "bingeGroup", "ouswisflix-xtream"); return s; }
static void series_streams(Job *j, int sid, int season, int ep) {
  const cJSON *r = si_get(sid); if (!r) { char w[32]; snprintf(w, sizeof w, "%d:%d", season, ep); ask_info(j, sid, 1, w, 1); return; }
  cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "streams"); const cJSON *eps = js_obj(r, "episodes"), *sn; char b[64];
  cJSON_ArrayForEach(sn, eps) { const cJSON *e; cJSON_ArrayForEach(e, sn) { int s = (int)jnum(e, "season"); if (s <= 0) s = atoi(sn->string ? sn->string : "0"); if (s != season || (int)jnum(e, "episode_num") != ep) continue;
      int eid = (int)jnum(e, "id"); char url[1400]; media_url("series", eid, jstr(e, "container_extension", b, sizeof b), url, sizeof url); cJSON_AddItemToArray(a, stream_obj(url, T("Live TV"))); goto done; } }
  done: job_answer(j, 200, o); }
/* ---- OUSWISFLIX: a film's or series' IMDb number (the subtitle sources find titles by it): the TMDB number the
   server gives in its info, then TMDB's own page for it (the drawing thread; a few dozen kept) ---- */
#define NIM 64
static struct { char key[24], tt[16]; int st, tmdb; double at; } IM[NIM]; static int imNext; /* st: 1 asking, 2 found, 3 none */
static int im_find(const char *key) { for (int i = 0; i < NIM; i++) if (IM[i].st && !strcmp(IM[i].key, key)) return i; return -1; }
static void im_none(int i, const char *why) { IM[i].st = 3; fprintf(stderr, "[xtream] no IMDb number for a %s (%s): the subtitles by its own number\n", IM[i].key[2] == 's' ? "series" : "film", why); }
static void on_im_tmdb(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len; int i = (int)(intptr_t)ud; if (i < 0 || i >= NIM || IM[i].st != 1) return; cJSON *t = st == 200 ? net_json(b) : NULL;
  const char *tt = js_str(t, "imdb_id", ""); if (!*tt) tt = js_str(js_obj(t, "external_ids"), "imdb_id", "");
  if (!strncmp(tt, "tt", 2) && strlen(tt) < sizeof IM[i].tt) { snprintf(IM[i].tt, sizeof IM[i].tt, "%s", tt); IM[i].st = 2; fprintf(stderr, "[xtream] a %s's IMDb number, from its TMDB number (%.1f s)\n", IM[i].key[2] == 's' ? "series" : "film", now_s() - IM[i].at); }
  else im_none(i, st == 200 ? "TMDB has none" : "TMDB didn't answer"); if (t) net_json_free(t); }
static void on_im_info(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len; int i = (int)(intptr_t)ud; if (i < 0 || i >= NIM || IM[i].st != 1) return; cJSON *r = st == 200 ? net_json(b) : NULL; char bb[64];
  const cJSON *in = js_obj(r, "info"); int series = IM[i].key[2] == 's';
  char tm[32]; snprintf(tm, sizeof tm, "%s", jstr(in, series ? "tmdb" : "tmdb_id", bb, sizeof bb)); if (!*tm) snprintf(tm, sizeof tm, "%s", jstr(in, series ? "tmdb_id" : "tmdb", bb, sizeof bb));
  const char *own = jstr(in, "imdb_id", bb, sizeof bb); /* (a server that gives it itself) */
  if (!strncmp(own, "tt", 2) && strlen(own) < sizeof IM[i].tt) { snprintf(IM[i].tt, sizeof IM[i].tt, "%s", own); IM[i].st = 2; }
  else if (atoi(tm) <= 0) im_none(i, "the server gives no TMDB number");
  else if (!tmdb_has_key()) im_none(i, "no TMDB key");
  else { char p[64]; snprintf(p, sizeof p, series ? "/tv/%d/external_ids" : "/movie/%d", atoi(tm)); IM[i].tmdb = atoi(tm); if (!tmdb_request(p, on_im_tmdb, (void *)(intptr_t)i)) im_none(i, "TMDB not asked"); }
  if (r) net_json_free(r); }
int xt_sub_id(const char *type, const char *vid, char *outType, size_t tcap, char *outVid, size_t vcap) {
  if (!vid || (strncmp(vid, "xtv:", 4) && strncmp(vid, "xts:", 4))) return -1; int series = vid[2] == 's', id = atoi(vid + 4), se = 0, ep = 0;
  if (series) { const char *c = strchr(vid + 4, ':'); if (c) sscanf(c + 1, "%d:%d", &se, &ep); }
  char key[24]; snprintf(key, sizeof key, "%s:%d", series ? "xts" : "xtv", id); int i = im_find(key);
  if (i >= 0 && IM[i].st == 2) { snprintf(outType, tcap, "%s", series ? "series" : "movie"); if (series && ep > 0) snprintf(outVid, vcap, "%s:%d:%d", IM[i].tt, se, ep); else snprintf(outVid, vcap, "%s", IM[i].tt); (void)type; return 1; }
  if (i >= 0) return IM[i].st == 1 ? 0 : -1;
  if (active < 0 || id <= 0) return -1; i = imNext; imNext = (imNext + 1) % NIM; memset(&IM[i], 0, sizeof IM[i]); snprintf(IM[i].key, sizeof IM[i].key, "%s", key); IM[i].st = 1; IM[i].at = now_s();
  char more[48], url[1200]; snprintf(more, sizeof more, series ? "&series_id=%d" : "&vod_id=%d", id);
  if (!api_url(&acc[active], series ? "get_series_info" : "get_vod_info", more, url, sizeof url) || !net_get_timeout(url, 15000, on_im_info, (void *)(intptr_t)i)) { im_none(i, "the server not asked"); return -1; }
  return 0; }
static void answer_stream(Job *j, const char *id) { { char t1[16], t2[64]; xt_sub_id(NULL, id, t1, sizeof t1, t2, sizeof t2); } /* (its IMDb number on its way before it plays: the subtitles ask by it) */
  cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "streams"); char url[1400];
  if (!strncmp(id, "xtl:", 4)) { int sid = atoi(id + 4); media_url("live", sid, "ts", url, sizeof url); cJSON_AddItemToArray(a, stream_obj(url, T("Live TV"))); media_url("live", sid, "m3u8", url, sizeof url); cJSON_AddItemToArray(a, stream_obj(url, "HLS")); job_answer(j, 200, o); return; }
  if (!strncmp(id, "xtv:", 4)) { int vid = atoi(id + 4); char e[8]; cJSON_Delete(o); if (ext_get(vid, e, sizeof e)) movie_stream(j, vid, e); else ask_info(j, vid, 0, NULL, 1); return; } /* (its file's extension: from its list, else from its page on the server) */
  if (!strncmp(id, "xts:", 4)) { int sid = 0, s = 0, e = 0; if (sscanf(id + 4, "%d:%d:%d", &sid, &s, &e) == 3) { cJSON_Delete(o); series_streams(j, sid, s, e); return; } }
  job_answer(j, 200, o); }
unsigned xt_addon_get(const char *url, NetCb cb, void *ud) {
  Job *j = job_new(cb, ud); if (!j) return 0;
  const char *p = url + 9; p = strchr(p, '/'); if (!p) { job_answer(j, 404, NULL); return j->id; } p++;
  char path[1200]; snprintf(path, sizeof path, "%s", p); char *qm = strchr(path, '?'); if (qm) *qm = 0;
  size_t L = strlen(path); if (L > 5 && !strcmp(path + L - 5, ".json")) path[L - 5] = 0;
  char *parts[5] = { 0 }; int np = 0; for (char *t = strtok(path, "/"); t && np < 5; t = strtok(NULL, "/")) parts[np++] = t;
  char a1[400] = "", a2[400] = "", a3[600] = ""; if (np > 1) urldec(parts[1], a1, sizeof a1); if (np > 2) urldec(parts[2], a2, sizeof a2); if (np > 3) snprintf(a3, sizeof a3, "%s", parts[3]);
  if (np == 1 && !strcmp(parts[0], "manifest")) { const cJSON *e = xt_addon_entry(); job_answer(j, e ? 200 : 404, e ? cJSON_Duplicate(cJSON_GetObjectItem(e, "manifest"), 1) : NULL); return j->id; }
  if (np >= 3 && !strcmp(parts[0], "catalog")) { (void)a1; xt_want(); task_add(j, a2, a3); return j->id; } /* (a worker makes it: never on the drawing thread) */
  if (np >= 3 && !strcmp(parts[0], "meta")) { if (!strncmp(a2, "xtv:", 4)) ask_info(j, atoi(a2 + 4), 0, NULL, 0); else if (!strncmp(a2, "xts:", 4)) { int sid = atoi(a2 + 4); const cJSON *r = si_get(sid); if (r) meta_series(j, sid, r); else ask_info(j, sid, 1, NULL, 0); }
    else if (!strncmp(a2, "xtl:", 4)) { int i = xt_ch_by_sid(atoi(a2 + 4)); cJSON *o = cJSON_CreateObject(); if (i >= 0) cJSON_AddItemToObject(o, "meta", meta_of_ch(&S->chs[i])); job_answer(j, i >= 0 ? 200 : 404, o); } else job_answer(j, 404, NULL); return j->id; }
  if (np >= 3 && !strcmp(parts[0], "stream")) { fprintf(stderr, "[xtream] streams asked for %s\n", a2); answer_stream(j, a2); return j->id; }
  if (np >= 1 && !strcmp(parts[0], "subtitles")) { cJSON *o = cJSON_CreateObject(); cJSON_AddArrayToObject(o, "subtitles"); job_answer(j, 200, o); return j->id; }
  job_answer(j, 404, NULL); return j->id; }
int xt_acc_try(const char *server, const char *user, const char *pass, const char *name) { xt_init(); return from_phone(server, user, pass, name); } /* OUSWISFLIX, iPhone: the account typed on the phone itself (blocking: a worker thread); 204 = added */
