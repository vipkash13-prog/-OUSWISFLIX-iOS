#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/* OUSWISFLIX: Live TV's full guide (see xtguide.h). Nothing here prints a link: the log says what happened
   ("[guide] the server's guide: 12 MB, 3400 channels…"), never where. Nothing big is read, parsed, sorted or written on
   the drawing thread: the reading and the files are a worker's, the drawing thread only swaps in what is ready. */
#include "core/xtguide.h"
#include "core/xtream.h"
#include "core/net.h"
#include "core/store.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/mtrans.h"
#include "core/aichain.h"
#include "core/json.h"
#include "cJSON.h"
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include "platform/plat.h"

#define DAY_S (24 * 3600)
#define KEEP_DAYS 3                 /* today and the next two days */
#define MAXREC 1500000              /* programmes kept at most (16 bytes each while it is made) */
#define MAXTMP (240L << 20)         /* their words at most, on the TV while it is made */
#define T_MAX 150
#define D_MAX 420
#define NPROG 16                    /* XtEpg's room */

static double mono(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }
static void low_priority(void) { plat_thread_background(5); } /* (OUSWISFLIX, iPhone: the platform's own way) */ /* (the screen's thread always first) */
static unsigned h32(const char *s) { unsigned h = 2166136261u; for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u; return h; }
static unsigned long long h64(const char *s) { unsigned long long h = 1469598103934665603ULL; for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; } return h; }
static unsigned pow2(unsigned n) { unsigned c = 16; while (c < n) c <<= 1; return c; }
static void fpath(const char *dir, const char *key, const char *name, char *out, size_t cap) { snprintf(out, cap, "%s/xt_%s_%s", dir, key, name); }
static void cut_utf8(char *s, size_t max) { size_t n = strlen(s); if (n <= max) return; n = max; while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--; s[n] = 0; }

/* ---- a map of strings to numbers (the worker's) ---- */
typedef struct { char **k; int *v; unsigned mask; int n; } SMap;
static void sm_free(SMap *m) { if (m->k) for (unsigned i = 0; i <= m->mask; i++) free(m->k[i]); free(m->k); free(m->v); memset(m, 0, sizeof *m); }
static int sm_init(SMap *m, unsigned n) { memset(m, 0, sizeof *m); m->mask = pow2(n * 2 + 16) - 1; m->k = calloc((size_t)m->mask + 1, sizeof(char *)); m->v = calloc((size_t)m->mask + 1, sizeof(int)); if (!m->k || !m->v) { sm_free(m); return 0; } return 1; }
static int sm_get(const SMap *m, const char *k) { if (!m->k || !*k) return -1; unsigned h = h32(k) & m->mask; while (m->k[h]) { if (!strcmp(m->k[h], k)) return m->v[h]; h = (h + 1) & m->mask; } return -1; }
static int sm_grow(SMap *m) {
  SMap b; if (!sm_init(&b, (m->mask + 1))) return 0;
  for (unsigned i = 0; i <= m->mask; i++) if (m->k[i]) { unsigned h = h32(m->k[i]) & b.mask; while (b.k[h]) h = (h + 1) & b.mask; b.k[h] = m->k[i]; b.v[h] = m->v[i]; b.n++; }
  free(m->k); free(m->v); *m = b; return 1; }
static int sm_put(SMap *m, const char *k, int v) { /* the first kept: 1 when it went in */
  if (!m->k || !*k) return 0; if ((unsigned)(m->n + 1) * 2 > m->mask && !sm_grow(m)) return 0;
  unsigned h = h32(k) & m->mask; while (m->k[h]) { if (!strcmp(m->k[h], k)) return 0; h = (h + 1) & m->mask; }
  m->k[h] = strdup(k); if (!m->k[h]) return 0; m->v[h] = v; m->n++; return 1; }

/* ---- a channel's name as the guides write it: "NL | NPO 1 HD" and "NPO 1" are one ("npo1") ---- */
static int drop_word(const char *w) { static const char *const D[] = { "hd", "fhd", "uhd", "sd", "4k", "8k", "hevc", "h265", "h264", "1080p", "720p", "1080", "720", "2160p", "50fps", "60fps", "raw", "backup", "vip", "multi", "hq", "lq" };
  for (size_t i = 0; i < sizeof D / sizeof D[0]; i++) if (!strcmp(w, D[i])) return 1; return 0; }
static void norm_name(const char *in, char *out, size_t cap) {
  out[0] = 0; if (!in) return; const unsigned char *p = (const unsigned char *)in;
  { const unsigned char *q = p; while (*q == ' ' || *q == '|' || *q == '[' || *q == '(' || *q == '#' || *q == '*') q++; const unsigned char *a = q; while (isalpha(*q)) q++; size_t L = (size_t)(q - a);
    while (*q == ' ') q++; if (L >= 2 && L <= 4 && (*q == '|' || *q == ':' || *q == ']' || *q == ')' || *q == '-')) { while (*q && (*q == '|' || *q == ':' || *q == ']' || *q == ')' || *q == '-' || *q == ' ')) q++; if (*q) p = q; } } /* (the country before the name: "NL |", "|UK|", "[AR]", "FR:") */
  size_t o = 0; char w[64]; size_t wl = 0;
  for (;; p++) { unsigned char c = *p; int part = c >= 0x80 || isalnum(c);
    if (part && wl + 1 < sizeof w) { w[wl++] = (char)(c < 0x80 ? tolower(c) : c); continue; }
    if (part) continue;
    if (wl) { w[wl] = 0; if (!drop_word(w) && o + wl + 1 < cap) { memcpy(out + o, w, wl); o += wl; } wl = 0; }
    if (!c) break; }
  out[o] = 0; }
static void lower_id(const char *in, char *out, size_t cap) { size_t i = 0; for (; in[i] && i + 1 < cap; i++) out[i] = (char)tolower((unsigned char)in[i]); out[i] = 0; while (i && out[i - 1] == ' ') out[--i] = 0; }

/* ---- XMLTV's times: "20261224183000 +0300" ---- */
static long days_from_civil(int y, int m, int d) { y -= m <= 2; long era = (y >= 0 ? y : y - 399) / 400; long yoe = y - era * 400; long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; return era * 146097 + doe - 719468; }
static time_t xml_time(const char *s) {
  int Y = 0, M = 0, D = 0, h = 0, mi = 0, se = 0; if (strlen(s) < 12 || sscanf(s, "%4d%2d%2d%2d%2d", &Y, &M, &D, &h, &mi) != 5) return 0;
  if (isdigit((unsigned char)s[12]) && isdigit((unsigned char)s[13])) se = (s[12] - '0') * 10 + (s[13] - '0');
  long off = 0; const char *z = strpbrk(s + 12, "+-"); if (z && strlen(z) >= 5 && isdigit((unsigned char)z[1])) { int oh = (z[1] - '0') * 10 + (z[2] - '0'), om = (z[3] - '0') * 10 + (z[4] - '0'); off = (oh * 3600L + om * 60L) * (*z == '-' ? -1 : 1); }
  if (M < 1 || M > 12 || D < 1 || D > 31) return 0;
  return (time_t)(days_from_civil(Y, M, D) * 86400L + h * 3600L + mi * 60L + se - off); }

/* ---- the files: "guide.idx" (a channel's place in "guide.dat", by its number) and "guide.dat" (each guide channel's
   programmes, in time order): made together, a stamp in both ---- */
typedef struct { int32_t sid; uint32_t off, len, n; } GEnt;
typedef struct { char m[4]; uint32_t stamp, built, n, nServer, nExt, nProg, nHid, from, until; } GHead;
typedef struct Gd { int refs, fd; GHead h; GEnt *e; } Gd;
static pthread_mutex_t gmu = PTHREAD_MUTEX_INITIALIZER;
static Gd *G;                                  /* the guide in use (the account in use's) */
static void gd_free(Gd *g) { if (!g) return; if (g->fd >= 0) close(g->fd); free(g->e); free(g); }
static Gd *gd_get(void) { pthread_mutex_lock(&gmu); Gd *g = G; if (g) g->refs++; pthread_mutex_unlock(&gmu); return g; }
static void gd_put(Gd *g) { if (!g) return; pthread_mutex_lock(&gmu); int z = --g->refs == 0; pthread_mutex_unlock(&gmu); if (z) gd_free(g); }
static Gd *gd_load(const char *dir, const char *key) {
  char pi[760], pd[760]; fpath(dir, key, "guide.idx", pi, sizeof pi); fpath(dir, key, "guide.dat", pd, sizeof pd);
  FILE *f = fopen(pi, "rb"); if (!f) return NULL; Gd *g = calloc(1, sizeof *g); if (!g) { fclose(f); return NULL; } g->fd = -1; g->refs = 1;
  if (fread(&g->h, sizeof g->h, 1, f) != 1 || memcmp(g->h.m, "XTG2", 4) || g->h.n > 400000) { fclose(f); gd_free(g); return NULL; }
  g->e = malloc(sizeof(GEnt) * (g->h.n ? g->h.n : 1)); if (!g->e || fread(g->e, sizeof(GEnt), g->h.n, f) != g->h.n) { fclose(f); gd_free(g); return NULL; } fclose(f);
  g->fd = open(pd, O_RDONLY); if (g->fd < 0) { gd_free(g); return NULL; } char m[8]; uint32_t st = 0;
  if (pread(g->fd, m, 4, 0) != 4 || memcmp(m, "XTD2", 4) || pread(g->fd, &st, 4, 4) != 4 || st != g->h.stamp) { gd_free(g); return NULL; } /* (one made with another: neither kept) */
  return g; }
static const GEnt *gd_find(const Gd *g, int sid) { int a = 0, b = (int)g->h.n - 1; while (a <= b) { int m = (a + b) / 2; if (g->e[m].sid == sid) return &g->e[m]; if (g->e[m].sid < sid) a = m + 1; else b = m - 1; } return NULL; }

/* ---- the worker's mailbox: a guide made or read, for the drawing thread's next frame ---- */
static pthread_mutex_t mbx = PTHREAD_MUTEX_INITIALIZER;
static struct { Gd *g; unsigned gen; int done, failed; char why[160]; } MB;
static volatile unsigned jobGen;               /* changes with the account: a guide made for another one is dropped */

/* ---- reading a guide as it arrives ---- */
enum { X_TEXT, X_LT, X_NAME, X_ATTRS, X_ANAME, X_AEQ, X_AVAL, X_BANG, X_COMMENT, X_CDATA, X_PI, X_DECL };
#define NNAMES 4
typedef struct Rec { int32_t slot; uint32_t st, off; uint16_t len, pad; } Rec;
typedef struct Pass {
  /* the tokenizer */
  int st, closing, selfc; char tag[24]; int tl; char an[16]; int anl; char av[600]; int avl; char q; char bang[8]; int bl; int tail; int ent; char eb[12]; int el;
  /* where it is */
  int inChan, inProg, cap; char lang[8]; char txt[1800]; int txl;
  char cid[200], names[NNAMES][120]; int nnames;
  char pch[200]; time_t pst, pen; char title[T_MAX + 8], desc[D_MAX + 8]; int hasT, tAr, hasD, dAr;
  /* what it keeps */
  const SMap *E, *N;                           /* the channels' guide numbers and names wanted */
  SMap T, NM;                                  /* the guide's channels kept (their number → a slot), and their names → slot */
  int slot0, nslot;                            /* slots of this pass: slot0 … slot0 + nslot - 1 */
  time_t from, until; FILE *tf; uint32_t *toff; Rec **rec; int *nrec, *caprec; int full; long bytes, kept, seen, chans;
  volatile unsigned *genp; unsigned g; int dead;
} Pass;
static int has_ar(const char *s) { for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (*p >= 0xd8 && *p <= 0xdb) return 1; return 0; }
static void put_txt(Pass *x, const char *s, int n) { if (!x->cap) return; for (int i = 0; i < n && x->txl < (int)sizeof x->txt - 1; i++) { char c = s[i]; x->txt[x->txl++] = c == '\n' || c == '\r' || c == '\t' ? ' ' : c; } }
static void put_cp(Pass *x, unsigned cp, int attr) { char b[4]; int n = 0;
  if (cp < 0x20) { b[n++] = ' '; } else if (cp < 0x80) b[n++] = (char)cp; else if (cp < 0x800) { b[n++] = (char)(0xC0 | (cp >> 6)); b[n++] = (char)(0x80 | (cp & 0x3F)); }
  else if (cp < 0x10000) { b[n++] = (char)(0xE0 | (cp >> 12)); b[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[n++] = (char)(0x80 | (cp & 0x3F)); }
  else { b[n++] = (char)(0xF0 | (cp >> 18)); b[n++] = (char)(0x80 | ((cp >> 12) & 0x3F)); b[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[n++] = (char)(0x80 | (cp & 0x3F)); }
  if (attr) { for (int i = 0; i < n && x->avl < (int)sizeof x->av - 1; i++) x->av[x->avl++] = b[i]; } else put_txt(x, b, n); }
static void ent_done(Pass *x, int attr) { /* "&amp;", "&#233;", "&#x627;" */
  x->eb[x->el] = 0; unsigned cp = 0; const char *e = x->eb;
  if (!strcmp(e, "amp")) cp = '&'; else if (!strcmp(e, "lt")) cp = '<'; else if (!strcmp(e, "gt")) cp = '>'; else if (!strcmp(e, "quot")) cp = '"'; else if (!strcmp(e, "apos")) cp = '\'';
  else if (e[0] == '#') cp = (unsigned)(e[1] == 'x' || e[1] == 'X' ? strtoul(e + 2, NULL, 16) : strtoul(e + 1, NULL, 10));
  if (cp && cp < 0x110000) put_cp(x, cp, attr); x->ent = 0; x->el = 0; }
static int still(const Pass *x) { return !x->genp || *x->genp == x->g; }
static int slot_of(Pass *x, const char *idl, int make) { int s = sm_get(&x->T, idl); if (s >= 0 || !make) return s; s = x->slot0 + x->nslot; if (!sm_put(&x->T, idl, s)) return -1; x->nslot++; return s; }
static void on_channel(Pass *x) {
  char idl[200]; lower_id(x->cid, idl, sizeof idl); if (!*idl) return; x->chans++;
  int want = sm_get(x->E, idl) >= 0; char nn[120];
  for (int i = 0; i < x->nnames && !want; i++) { norm_name(x->names[i], nn, sizeof nn); if (*nn && sm_get(x->N, nn) >= 0) want = 1; }
  if (!want) return; int s = slot_of(x, idl, 1); if (s < 0) return;
  for (int i = 0; i < x->nnames; i++) { norm_name(x->names[i], nn, sizeof nn); if (*nn) sm_put(&x->NM, nn, s); } }
static void on_prog(Pass *x) {
  x->seen++; if (x->full || !x->pch[0] || x->pen <= x->pst || x->pen <= x->from || x->pst >= x->until || !x->hasT) return;
  char idl[200]; lower_id(x->pch, idl, sizeof idl); int s = slot_of(x, idl, sm_get(x->E, idl) >= 0); if (s < 0) return;
  if (*x->nrec >= MAXREC || x->bytes > MAXTMP) { x->full = 1; return; }
  if (*x->nrec >= *x->caprec) { int nc = *x->caprec ? *x->caprec * 2 : 65536; if (nc > MAXREC) nc = MAXREC; Rec *nr = realloc(*x->rec, sizeof(Rec) * (size_t)nc); if (!nr) { x->full = 1; return; } *x->rec = nr; *x->caprec = nc; }
  cut_utf8(x->title, T_MAX); cut_utf8(x->desc, D_MAX); uint16_t tl = (uint16_t)strlen(x->title), dl = (uint16_t)(x->hasD ? strlen(x->desc) : 0);
  uint32_t st = (uint32_t)x->pst, en = (uint32_t)x->pen; unsigned char hd[12]; memcpy(hd, &st, 4); memcpy(hd + 4, &en, 4); memcpy(hd + 8, &tl, 2); memcpy(hd + 10, &dl, 2);
  if (fwrite(hd, 1, 12, x->tf) != 12 || fwrite(x->title, 1, tl, x->tf) != tl || (dl && fwrite(x->desc, 1, dl, x->tf) != dl)) { x->full = 1; return; }
  Rec *r = &(*x->rec)[(*x->nrec)++]; r->slot = s; r->st = st; r->off = *x->toff; r->len = (uint16_t)(12 + tl + dl); r->pad = 0; *x->toff += r->len; x->bytes += r->len; x->kept++; }
static void tag_open(Pass *x) { /* the name of a tag that opens is known; its attributes come next */
  x->tag[x->tl] = 0;
  if (!strcmp(x->tag, "channel")) { x->inChan = 1; x->cid[0] = 0; x->nnames = 0; }
  else if (!strcmp(x->tag, "programme")) { x->inProg = 1; x->pch[0] = 0; x->pst = x->pen = 0; x->hasT = x->hasD = x->tAr = x->dAr = 0; x->title[0] = x->desc[0] = 0; }
  else if (x->inChan && !strcmp(x->tag, "display-name")) { x->cap = 3; x->txl = 0; x->lang[0] = 0; }
  else if (x->inProg && !strcmp(x->tag, "title")) { x->cap = 1; x->txl = 0; x->lang[0] = 0; }
  else if (x->inProg && !strcmp(x->tag, "desc")) { x->cap = 2; x->txl = 0; x->lang[0] = 0; } }
static void attr(Pass *x) {
  x->an[x->anl] = 0; x->av[x->avl] = 0;
  if (!strcmp(x->tag, "channel") && !strcmp(x->an, "id")) snprintf(x->cid, sizeof x->cid, "%.199s", x->av);
  else if (!strcmp(x->tag, "programme")) { if (!strcmp(x->an, "channel")) snprintf(x->pch, sizeof x->pch, "%.199s", x->av); else if (!strcmp(x->an, "start")) x->pst = xml_time(x->av); else if (!strcmp(x->an, "stop")) x->pen = xml_time(x->av); }
  else if (x->cap && !strcmp(x->an, "lang")) snprintf(x->lang, sizeof x->lang, "%.7s", x->av); }
static void text_end(Pass *x, int which) {
  x->txt[x->txl] = 0; char *t = x->txt; while (*t == ' ') t++; size_t n = strlen(t); while (n && t[n - 1] == ' ') t[--n] = 0; int ar = !strncasecmp(x->lang, "ar", 2) || has_ar(t);
  if (which == 3) { if (*t && x->nnames < NNAMES) snprintf(x->names[x->nnames++], sizeof x->names[0], "%s", t); }
  else if (which == 1) { if (*t && (!x->hasT || (ar && !x->tAr))) { snprintf(x->title, sizeof x->title, "%.*s", T_MAX + 6, t); x->hasT = 1; x->tAr = ar; } } /* (an Arabic one, when the guide has one) */
  else if (which == 2) { if (*t && (!x->hasD || (ar && !x->dAr))) { snprintf(x->desc, sizeof x->desc, "%.*s", D_MAX + 6, t); x->hasD = 1; x->dAr = ar; } }
  x->cap = 0; x->txl = 0; }
static void tag_close(Pass *x, const char *name) {
  if (!strcmp(name, "display-name") && x->cap == 3) text_end(x, 3);
  else if (!strcmp(name, "title") && x->cap == 1) text_end(x, 1);
  else if (!strcmp(name, "desc") && x->cap == 2) text_end(x, 2);
  else if (!strcmp(name, "channel") && x->inChan) { on_channel(x); x->inChan = 0; }
  else if (!strcmp(name, "programme") && x->inProg) { on_prog(x); x->inProg = 0; x->cap = 0; } }
static int name_ch(int c) { return isalnum(c) || c == '-' || c == '_' || c == ':' || c == '.'; }
static void xml_feed(Pass *x, const unsigned char *p, size_t n) {
  for (size_t i = 0; i < n; i++) { int c = p[i];
    switch (x->st) {
      case X_TEXT: if (c == '<') { x->st = X_LT; x->closing = x->selfc = 0; x->tl = 0; break; }
        if (!x->cap) break;
        if (x->ent) { if (c == ';') ent_done(x, 0); else if (x->el < (int)sizeof x->eb - 1) x->eb[x->el++] = (char)c; else { x->ent = 0; x->el = 0; } break; }
        if (c == '&') { x->ent = 1; x->el = 0; break; } { char ch = (char)c; put_txt(x, &ch, 1); } break;
      case X_LT: if (c == '/') { x->closing = 1; x->st = X_NAME; break; } if (c == '!') { x->st = X_BANG; x->bl = 0; break; } if (c == '?') { x->st = X_PI; x->tail = 0; break; }
        x->st = X_NAME; /* fall through */
      case X_NAME: if (name_ch(c)) { if (x->tl < (int)sizeof x->tag - 1) x->tag[x->tl++] = (char)c; break; }
        x->tag[x->tl] = 0; if (!x->closing) tag_open(x);
        if (c == '>') { if (x->closing) tag_close(x, x->tag); x->st = X_TEXT; break; }
        if (c == '/') x->selfc = 1; x->st = X_ATTRS; break;
      case X_ATTRS: if (c == '>') { if (x->closing) tag_close(x, x->tag); else if (x->selfc) tag_close(x, x->tag); x->st = X_TEXT; break; }
        if (c == '/') { x->selfc = 1; break; } if (isspace(c)) break; x->selfc = 0; x->anl = 0; x->an[x->anl++] = (char)c; x->st = X_ANAME; break;
      case X_ANAME: if (c == '=') { x->st = X_AEQ; break; } if (isspace(c)) break; if (c == '>') { x->st = X_TEXT; break; } if (x->anl < (int)sizeof x->an - 1) x->an[x->anl++] = (char)c; break;
      case X_AEQ: if (c == '"' || c == '\'') { x->q = (char)c; x->avl = 0; x->ent = 0; x->st = X_AVAL; } else if (c == '>') x->st = X_TEXT; break;
      case X_AVAL: if (c == x->q && !x->ent) { attr(x); x->st = X_ATTRS; break; }
        if (x->ent) { if (c == ';') ent_done(x, 1); else if (x->el < (int)sizeof x->eb - 1) x->eb[x->el++] = (char)c; else { x->ent = 0; x->el = 0; } if (c == x->q) { attr(x); x->st = X_ATTRS; } break; }
        if (c == '&') { x->ent = 1; x->el = 0; break; } if (x->avl < (int)sizeof x->av - 1) x->av[x->avl++] = (char)c; break;
      case X_BANG: x->bang[x->bl++] = (char)c; x->bang[x->bl] = 0;
        if (x->bl == 2 && !strcmp(x->bang, "--")) { x->st = X_COMMENT; x->tail = 0; break; }
        if (x->bl == 7 && !strcmp(x->bang, "[CDATA[")) { x->st = X_CDATA; x->tail = 0; break; }
        if (strncmp(x->bang, "--", (size_t)(x->bl < 2 ? x->bl : 2)) && strncmp(x->bang, "[CDATA[", (size_t)x->bl)) { x->st = c == '>' ? X_TEXT : X_DECL; } break;
      case X_COMMENT: if (c == '>' && x->tail >= 2) { x->st = X_TEXT; break; } x->tail = c == '-' ? x->tail + 1 : 0; break;
      case X_CDATA: if (c == '>' && x->tail >= 2) { x->st = X_TEXT; if (x->cap && x->txl >= 2) x->txl -= 2; break; } x->tail = c == ']' ? x->tail + 1 : 0; { char ch = (char)c; put_txt(x, &ch, 1); } break;
      case X_PI: if (c == '>' && x->tail) { x->st = X_TEXT; break; } x->tail = c == '?'; break;
      case X_DECL: if (c == '>') x->st = X_TEXT; break; } } }

/* the bytes as they come: a gzip file opened on the way (an external guide is often one), else as they are */
typedef struct { Pass *x; z_stream z; int checked, gz, zbad; unsigned char first[2]; int nf; long in; double t0, lastLog; } Feed;
static void feed_plain(Feed *f, const unsigned char *p, size_t n) {
  if (!f->gz) { xml_feed(f->x, p, n); return; } if (f->zbad) return;
  unsigned char out[65536]; f->z.next_in = (unsigned char *)p; f->z.avail_in = (uInt)n;
  while (f->z.avail_in) { f->z.next_out = out; f->z.avail_out = sizeof out; int r = inflate(&f->z, Z_NO_FLUSH); size_t got = sizeof out - f->z.avail_out; if (got) xml_feed(f->x, out, got);
    if (r == Z_STREAM_END) { if (f->z.avail_in) { inflateReset(&f->z); continue; } break; } /* (a file of several members) */
    if (r != Z_OK && r != Z_BUF_ERROR) { f->zbad = 1; break; } if (r == Z_BUF_ERROR && !got) break; } }
static int sink(const unsigned char *p, size_t n, void *ud) {
  Feed *f = ud; if (!still(f->x)) { f->x->dead = 1; return 0; } if (!p || !n) return 1; f->in += (long)n;
  if (!f->checked) { while (n && f->nf < 2) { f->first[f->nf++] = *p++; n--; } if (f->nf < 2) return 1; f->checked = 1;
    f->gz = f->first[0] == 0x1f && f->first[1] == 0x8b; if (f->gz && inflateInit2(&f->z, 15 + 32) != Z_OK) f->zbad = 1; feed_plain(f, f->first, 2); }
  if (n) feed_plain(f, p, n);
  double t = mono(); if (t - f->lastLog > 30) { f->lastLog = t; fprintf(stderr, "[guide] still reading: %ld MB, %ld programmes kept (%.0f s)\n", f->in >> 20, f->x->kept, t - f->t0); }
  return 1; }
/* one guide read: 1 when it came (its HTTP status in *st) */
static int read_guide(Pass *x, const char *url, int *st, long *mb, double *secs) {
  Feed *f = calloc(1, sizeof *f); if (!f) return 0; f->x = x; f->t0 = f->lastLog = mono();
  *st = net_stream_sync(url, 40 * 60 * 1000, sink, f); if (f->gz && !f->zbad) inflateEnd(&f->z); else if (f->gz) inflateEnd(&f->z);
  *mb = f->in >> 20; *secs = mono() - f->t0; int ok = *st == 200 && f->in > 0 && !f->zbad; free(f); return ok; }

/* ---- making the guide (the worker) ---- */
typedef struct { unsigned g; char key[16], dir[600], srv[1400], ext[1400]; void *snap; time_t from, until; int force; } Job;
static int rec_cmp(const void *a, const void *b) { const Rec *x = a, *y = b; if (x->slot != y->slot) return x->slot < y->slot ? -1 : 1; if (x->st != y->st) return x->st < y->st ? -1 : 1; return x->off < y->off ? -1 : x->off > y->off; }
static int ent_cmp(const void *a, const void *b) { const GEnt *x = a, *y = b; return x->sid < y->sid ? -1 : x->sid > y->sid; }
static void mb_post(unsigned g, Gd *gd, int failed, const char *why) { pthread_mutex_lock(&mbx); if (g == jobGen) { if (MB.g) gd_free(MB.g); MB.g = gd; MB.gen = g; MB.done = 1; MB.failed = failed; snprintf(MB.why, sizeof MB.why, "%s", why ? why : ""); gd = NULL; } pthread_mutex_unlock(&mbx); gd_free(gd); }
static void *maker(void *arg) {
  Job *J = arg; low_priority(); double t0 = mono();
  int nch = xt_snap_n(J->snap), nHid = 0, *slotOf = malloc(sizeof(int) * (size_t)(nch ? nch : 1)); char *src = calloc((size_t)(nch ? nch : 1), 1); /* src: 1 the server's, 2 the link's */
  char tp[760], pi[760], pd[760], t1[780], t2[780]; fpath(J->dir, J->key, "guide.tmp", tp, sizeof tp); fpath(J->dir, J->key, "guide.idx", pi, sizeof pi); fpath(J->dir, J->key, "guide.dat", pd, sizeof pd);
  snprintf(t1, sizeof t1, "%s.new", pi); snprintf(t2, sizeof t2, "%s.new", pd);
  FILE *tf = slotOf && src ? fopen(tp, "wb") : NULL; Rec *rec = NULL; int nrec = 0, caprec = 0; uint32_t toff = 0; int nslot = 0, *slotN = NULL; int failed = 1; char why[160] = "";
  if (!tf) { snprintf(why, sizeof why, "no room on the TV"); goto out; }
  for (int i = 0; i < nch; i++) { slotOf[i] = -1; if (xt_snap_hidden(J->snap, i)) nHid++; }
  int nServer = 0, nExt = 0;
  for (int pass = 0; pass < 2; pass++) {
    const char *url = pass ? J->ext : J->srv; if (!*url) continue;
    SMap E, N; if (!sm_init(&E, 4096) || !sm_init(&N, 4096)) { sm_free(&E); sm_free(&N); break; } int wanted = 0; char b[200];
    for (int i = 0; i < nch; i++) { if (slotOf[i] >= 0 || xt_snap_hidden(J->snap, i)) continue; const XtCh *c = xt_snap_ch(J->snap, i); wanted++;
      if (c->epg && *c->epg) { lower_id(c->epg, b, sizeof b); sm_put(&E, b, i); } norm_name(c->name, b, sizeof b); sm_put(&N, b, i); }
    if (!wanted) { sm_free(&E); sm_free(&N); break; }
    Pass *x = calloc(1, sizeof *x); if (!x) { sm_free(&E); sm_free(&N); break; }
    x->E = &E; x->N = &N; sm_init(&x->T, 4096); sm_init(&x->NM, 4096); x->slot0 = nslot; x->from = J->from; x->until = J->until; x->tf = tf; x->toff = &toff; x->rec = &rec; x->nrec = &nrec; x->caprec = &caprec; x->genp = &jobGen; x->g = J->g;
    int st = 0; long mb = 0; double secs = 0; int ok = read_guide(x, url, &st, &mb, &secs);
    nslot += x->nslot; int *ns = realloc(slotN, sizeof(int) * (size_t)(nslot ? nslot : 1)); if (ns) { slotN = ns; for (int s = nslot - x->nslot; s < nslot; s++) slotN[s] = 0; }
    for (int r = 0; r < nrec && slotN; r++) if (rec[r].slot >= x->slot0) slotN[rec[r].slot]++;
    int got = 0, byNum = 0, byName = 0;
    if (ok && slotN) for (int i = 0; i < nch; i++) { if (slotOf[i] >= 0 || xt_snap_hidden(J->snap, i)) continue; const XtCh *c = xt_snap_ch(J->snap, i); int s = -1;
      if (c->epg && *c->epg) { lower_id(c->epg, b, sizeof b); s = sm_get(&x->T, b); if (s >= 0 && !slotN[s]) s = -1; if (s >= 0) byNum++; } /* by the guide number the server gives with it */
      if (s < 0) { norm_name(c->name, b, sizeof b); s = sm_get(&x->NM, b); if (s >= 0 && !slotN[s]) s = -1; if (s >= 0) byName++; } /* else by its name */
      if (s >= 0) { slotOf[i] = s; src[i] = (char)(pass + 1); got++; } }
    fprintf(stderr, "[guide] %s: %s (HTTP %d), %ld MB in %.0f s; %ld guide channels, %ld programmes of which %ld kept (today and the next two days); %d channels found it (%d by their guide number, %d by their name)%s\n",
            pass ? "the account's own guide link" : "the server's full guide", ok ? "read" : x->dead ? "stopped" : "not read", st, mb, secs, x->chans, x->seen, x->kept, got, byNum, byName, x->full ? "; the most kept reached" : "");
    if (pass) nExt = got; else nServer = got;
    int dead = x->dead; sm_free(&x->T); sm_free(&x->NM); free(x); sm_free(&E); sm_free(&N); if (dead) { snprintf(why, sizeof why, "another account"); goto out; } }
  if (fclose(tf) != 0) { tf = NULL; snprintf(why, sizeof why, "no room on the TV"); goto out; } tf = NULL;
  if (jobGen != J->g) { snprintf(why, sizeof why, "another account"); goto out; }
  /* each guide channel's programmes in time order, one after another; then a channel's place by its number */
  qsort(rec, (size_t)nrec, sizeof(Rec), rec_cmp);
  { FILE *in = fopen(tp, "rb"), *od = fopen(t2, "wb"); uint32_t stamp = (uint32_t)time(NULL) ^ (uint32_t)(mono() * 1000); uint32_t *sOff = calloc((size_t)(nslot ? nslot : 1), 4), *sLen = calloc((size_t)(nslot ? nslot : 1), 4), *sN = calloc((size_t)(nslot ? nslot : 1), 4);
    if (!in || !od || !sOff || !sLen || !sN) { if (in) fclose(in); if (od) fclose(od); free(sOff); free(sLen); free(sN); snprintf(why, sizeof why, "no room on the TV"); goto out; }
    int okw = fwrite("XTD2", 1, 4, od) == 4 && fwrite(&stamp, 4, 1, od) == 1; uint32_t at = 8; long pos = 0; unsigned char buf[12 + T_MAX + D_MAX + 16]; long nProg = 0;
    for (int r = 0; r < nrec && okw; r++) { const Rec *R = &rec[r]; if (r && R->slot == rec[r - 1].slot && R->st == rec[r - 1].st) continue; /* (the same programme twice) */
      if ((long)R->off != pos && fseek(in, (long)R->off, SEEK_SET) != 0) break; if (R->len > sizeof buf || fread(buf, 1, R->len, in) != R->len) break; pos = (long)R->off + R->len;
      if (!sLen[R->slot]) sOff[R->slot] = at; if (fwrite(buf, 1, R->len, od) != R->len) { okw = 0; break; } at += R->len; sLen[R->slot] += R->len; sN[R->slot]++; nProg++;
      if ((r & 8191) == 0 && jobGen != J->g) { okw = 0; break; } }
    fclose(in); if (fclose(od) != 0) okw = 0;
    GEnt *ents = malloc(sizeof(GEnt) * (size_t)(nch ? nch : 1)); int ne = 0;
    if (okw && ents) for (int i = 0; i < nch; i++) if (slotOf[i] >= 0 && sN[slotOf[i]]) { GEnt *e = &ents[ne++]; e->sid = xt_snap_ch(J->snap, i)->sid; e->off = sOff[slotOf[i]]; e->len = sLen[slotOf[i]]; e->n = sN[slotOf[i]]; }
    if (ents) qsort(ents, (size_t)ne, sizeof(GEnt), ent_cmp);
    GHead h; memset(&h, 0, sizeof h); memcpy(h.m, "XTG2", 4); h.stamp = stamp; h.built = (uint32_t)time(NULL); h.n = (uint32_t)ne; h.nProg = (uint32_t)nProg; h.nHid = (uint32_t)nHid; h.from = (uint32_t)J->from; h.until = (uint32_t)J->until;
    { int s1 = 0, s2 = 0; for (int i = 0; i < nch; i++) if (slotOf[i] >= 0 && sN[slotOf[i]]) { if (src[i] == 1) s1++; else if (src[i] == 2) s2++; } h.nServer = (uint32_t)s1; h.nExt = (uint32_t)s2; } (void)nServer; (void)nExt;
    FILE *oi = okw && ents ? fopen(t1, "wb") : NULL; if (oi) { okw = fwrite(&h, sizeof h, 1, oi) == 1 && (ne == 0 || fwrite(ents, sizeof(GEnt), (size_t)ne, oi) == (size_t)ne); if (fclose(oi) != 0) okw = 0; } else okw = 0;
    free(ents); free(sOff); free(sLen); free(sN);
    if (!okw || jobGen != J->g) { remove(t1); remove(t2); snprintf(why, sizeof why, okw ? "another account" : "no room on the TV"); goto out; }
    chmod(t1, 0600); chmod(t2, 0600); rename(t2, pd); rename(t1, pi); failed = 0;
    fprintf(stderr, "[guide] made: %d channels have a schedule (%u from the server's guide, %u from the account's own link), %ld programmes, %d channels of hidden categories left out (their guide never read) (%.0f s, off the screen)\n",
            ne, h.nServer, h.nExt, nProg, nHid, mono() - t0); }
out:
  if (tf) fclose(tf); remove(tp); free(rec); free(slotN); free(slotOf); free(src);
  if (!failed) { Gd *gd = gd_load(J->dir, J->key); mb_post(J->g, gd, gd == NULL, gd ? "" : "its files couldn't be read"); }
  else { fprintf(stderr, "[guide] not made (%s)\n", why); mb_post(J->g, NULL, 1, why); }
  xt_snap_drop(J->snap); free(J); return NULL; }
typedef struct { unsigned g; char key[16], dir[600]; } LoadJob;
static void *loader(void *arg) { LoadJob *L = arg; low_priority(); Gd *g = gd_load(L->dir, L->key); mb_post(L->g, g, 0, "loaded"); free(L); return NULL; }

/* ---- a channel's programmes read from the TV's copy (a worker), handed back on a later frame ---- */
typedef struct { int sid, n; XtProg p[NPROG]; } Got;
static pthread_mutex_t qmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t qcv = PTHREAD_COND_INITIALIZER;
static int ask[256], nask; static Got *got; static int ngot, capgot; static int readerOn;
static void *reader(void *arg) { (void)arg; low_priority();
  for (;;) { pthread_mutex_lock(&qmu); while (!nask) pthread_cond_wait(&qcv, &qmu); int sid = ask[--nask]; pthread_mutex_unlock(&qmu); /* (the latest asked first: what is on screen now) */
    Gd *g = gd_get(); Got r; memset(&r, 0, sizeof r); r.sid = sid;
    const GEnt *e = g ? gd_find(g, sid) : NULL;
    if (e && e->len && e->len < (8u << 20)) { unsigned char *b = malloc(e->len); if (b && pread(g->fd, b, e->len, e->off) == (ssize_t)e->len) { time_t now = time(NULL); size_t p = 0;
        while (p + 12 <= e->len && r.n < NPROG) { uint32_t st, en; uint16_t tl, dl; memcpy(&st, b + p, 4); memcpy(&en, b + p + 4, 4); memcpy(&tl, b + p + 8, 2); memcpy(&dl, b + p + 10, 2); if (p + 12 + tl + dl > e->len) break;
          if ((time_t)en > now - 1800) { XtProg *q = &r.p[r.n++]; q->st = (time_t)st; q->en = (time_t)en; snprintf(q->title, sizeof q->title, "%.*s", (int)tl, (const char *)b + p + 12); snprintf(q->desc, sizeof q->desc, "%.*s", (int)dl, (const char *)b + p + 12 + tl); }
          p += 12 + tl + dl; } } free(b); }
    gd_put(g);
    pthread_mutex_lock(&qmu); if (ngot >= capgot) { int nc = capgot ? capgot * 2 : 32; Got *ng = realloc(got, sizeof(Got) * (size_t)nc); if (ng) { got = ng; capgot = nc; } } if (ngot < capgot) got[ngot++] = r; pthread_mutex_unlock(&qmu); } return NULL; }
static void reader_start(void) { if (readerOn) return; readerOn = 1; pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 * 1024); if (pthread_create(&th, &at, reader, NULL) == 0) pthread_detach(th); else readerOn = 0; pthread_attr_destroy(&at); }
int xtg_want(int sid) {
  if (sid <= 0) return 0; pthread_mutex_lock(&gmu); int has = G && gd_find(G, sid) != NULL; pthread_mutex_unlock(&gmu); if (!has) return 0; reader_start();
  pthread_mutex_lock(&qmu); int dup = 0; for (int i = 0; i < nask; i++) if (ask[i] == sid) dup = 1;
  if (!dup) { if (nask >= (int)(sizeof ask / sizeof ask[0])) { memmove(ask, ask + 1, sizeof(int) * (size_t)(nask - 1)); nask--; } ask[nask++] = sid; pthread_cond_signal(&qcv); }
  pthread_mutex_unlock(&qmu); return 1; }
int xtg_channels(void) { pthread_mutex_lock(&gmu); int n = G ? (int)G->h.n : -1; pthread_mutex_unlock(&gmu); return n; }

/* ---- the drawing thread: once a day, in the background ---- */
static struct { int on, loading, loaded, making, force, linkChanged; char key[16]; double madeTry, catsAt, startAt; unsigned g; } B;
static void ar_digits(const char *s, char *out, size_t cap) { if (!app_rtl()) { snprintf(out, cap, "%s", s); return; } size_t o = 0; for (; *s && o + 3 < cap; s++) { if (*s >= '0' && *s <= '9') { out[o++] = (char)0xd9; out[o++] = (char)(0xa0 + (*s - '0')); } else out[o++] = *s; } out[o] = 0; }
int xtg_status(char *out, size_t cap) {
  out[0] = 0; pthread_mutex_lock(&gmu); int has = G != NULL; GHead h; if (has) h = G->h; pthread_mutex_unlock(&gmu);
  if (B.making && !has) { snprintf(out, cap, "%s", T("The full guide is being read in the background")); return 1; } if (!has) return 0;
  char n[24], d[40]; snprintf(n, sizeof n, "%u", h.n); ar_digits(n, d, sizeof d); long age = (long)(time(NULL) - (time_t)h.built); char a[24], ad[40]; snprintf(a, sizeof a, "%ld", age < 0 ? 0 : age / 3600); ar_digits(a, ad, sizeof ad);
  snprintf(out, cap, "%s", age < 3600 ? T1("{n} channels have a schedule, read less than an hour ago", "n", d) : T2("{n} channels have a schedule, read {h} hours ago", "n", d, "h", ad)); return 1; }
static void start_load(void) { LoadJob *L = calloc(1, sizeof *L); if (!L) return; L->g = B.g; snprintf(L->key, sizeof L->key, "%s", B.key); snprintf(L->dir, sizeof L->dir, "%s", store_data_dir()); B.loading = 1;
  pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024); if (pthread_create(&th, &at, loader, L) == 0) pthread_detach(th); else { free(L); B.loading = 0; B.loaded = 1; } pthread_attr_destroy(&at); }
static void start_make(void) {
  Job *J = calloc(1, sizeof *J); if (!J) return; J->g = B.g; snprintf(J->key, sizeof J->key, "%s", B.key); snprintf(J->dir, sizeof J->dir, "%s", store_data_dir());
  if (!xt_guide_urls(J->srv, sizeof J->srv, J->ext, sizeof J->ext)) { free(J); return; } J->snap = xt_snap_take(); if (!J->snap) { free(J); return; }
  time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm); tm.tm_hour = tm.tm_min = tm.tm_sec = 0; tm.tm_isdst = -1; J->from = mktime(&tm); J->until = J->from + KEEP_DAYS * DAY_S;
  B.making = 1; B.madeTry = app_now(); B.force = 0; B.linkChanged = 0; B.catsAt = 0;
  fprintf(stderr, "[guide] reading the full guide in the background (the server's%s; %d channels, the hidden categories' left out)\n", J->ext[0] ? ", then the account's own link" : "", xt_snap_n(J->snap));
  pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 512 * 1024); if (pthread_create(&th, &at, maker, J) == 0) pthread_detach(th); else { xt_snap_drop(J->snap); free(J); B.making = 0; } pthread_attr_destroy(&at); }
static void tr_tick(void);
void xtg_account_changed(void) { B.key[0] = 0; } /* (the next frame sees the key change) */
void xtg_link_changed(void) { B.linkChanged = 1; B.madeTry = 0; }
void xtg_cats_changed(int more) { if (more) B.catsAt = app_now(); }
void xtg_refresh(void) { B.force = 1; B.madeTry = 0; }
void xtg_tick(void) {
  if (!B.on) { B.on = 1; B.startAt = app_now(); if (getenv("SB_GUIDE_NOW")) B.force = 1; } /* (tests only: read once the lists are in, the remote moving or not) */
  const char *k = xt_key();
  if (strcmp(k, B.key)) { /* another account (or none): its own files */
    pthread_mutex_lock(&mbx); jobGen++; B.g = jobGen; if (MB.g) gd_free(MB.g); memset(&MB, 0, sizeof MB); pthread_mutex_unlock(&mbx);
    pthread_mutex_lock(&gmu); Gd *old = G; G = NULL; pthread_mutex_unlock(&gmu); gd_put(old);
    snprintf(B.key, sizeof B.key, "%s", k); B.loading = B.loaded = B.making = 0; B.madeTry = 0; if (*k) start_load(); }
  { pthread_mutex_lock(&mbx); int done = MB.done && MB.gen == B.g; Gd *g = done ? MB.g : NULL; int failed = MB.failed; char why[160]; snprintf(why, sizeof why, "%s", MB.why); if (done) { MB.g = NULL; MB.done = 0; } pthread_mutex_unlock(&mbx);
    if (done) { int wasLoad = B.loading; B.loading = 0; B.loaded = 1; if (!wasLoad) B.making = 0;
      if (g) { pthread_mutex_lock(&gmu); Gd *old = G; G = g; pthread_mutex_unlock(&gmu); gd_put(old);
        if (wasLoad) fprintf(stderr, "[guide] the TV's copy: %u channels have a schedule (read %ld h ago)\n", g->h.n, (long)(time(NULL) - (time_t)g->h.built) / 3600);
        xt_epg_forget(); } (void)failed; (void)why; } }
  { pthread_mutex_lock(&qmu); int n = ngot; Got *a = NULL; if (n) { a = malloc(sizeof(Got) * (size_t)n); if (a) memcpy(a, got, sizeof(Got) * (size_t)n); ngot = 0; } pthread_mutex_unlock(&qmu);
    for (int i = 0; a && i < n; i++) xt_epg_fill(a[i].sid, a[i].p, a[i].n); free(a); }
  /* once a day, the lists in, the remote at rest a while (Live TV opened or not); now, asked from Settings */
  if (*B.key && B.loaded && !B.making && !B.loading && xt_ready() && app_now() - B.startAt > 60 && (B.force || app_idle() > 8) && (B.madeTry == 0 || app_now() - B.madeTry > 900)) {
    pthread_mutex_lock(&gmu); long age = G ? (long)(time(NULL) - (time_t)G->h.built) : -1; time_t until = G ? (time_t)G->h.until : 0; pthread_mutex_unlock(&gmu);
    int stale = age < 0 || age > DAY_S || time(NULL) + 2 * DAY_S > until; /* (a day old, or the days kept running out) */
    if (B.force || B.linkChanged || stale || (B.catsAt > 0 && app_now() - B.catsAt > 300)) start_make(); }
  tr_tick(); }

/* ---- "no broadcast", in the languages the guides come in ---- */
int xtg_no_broadcast(const char *s) {
  if (!s) return 0; char l[96]; size_t o = 0; const unsigned char *p = (const unsigned char *)s; while (*p && (*p == ' ' || *p == '-' || *p == '*' || *p == '.' || *p == '(' || *p == '[')) p++;
  for (; *p && o + 1 < sizeof l; p++) l[o++] = (char)(*p < 0x80 ? tolower(*p) : *p); l[o] = 0; while (o && strchr(" .!-*)]:", l[o - 1])) l[--o] = 0; if (!o || o > 60) return 0;
  static const char *const W[] = { "geen uitzending", "geen programma", "geen programma-informatie", "geen programma informatie", "geen informatie", "geen gegevens", "einde uitzending", "einde programma",
    "no broadcast", "no programme", "no program", "no programming", "no programmes", "no programs", "no information", "no info", "no epg", "no data", "no epg data", "no event", "no transmission", "off air", "closedown", "close down", "station closed", "end of transmission",
    "keine sendung", "kein programm", "keine informationen", "keine daten", "sendepause", "programmende", "sendeschluss", "pas de programme", "pas d'emission", "pas d'\xc3\xa9mission", "pas d'information", "fin des programmes", "fin des \xc3\xa9missions", "fin des emissions",
    "sin emisi\xc3\xb3n", "sin emision", "sin programaci\xc3\xb3n", "sin programacion", "sin informaci\xc3\xb3n", "fin de emisi\xc3\xb3n", "nessun programma", "nessuna informazione", "fine trasmissioni", "sem programa\xc3\xa7\xc3\xa3o", "sem emiss\xc3\xa3o", "fim de emiss\xc3\xa3o",
    "yay\xc4\xb1n yok", "program yok", "brak programu", "brak danych", "koniec programu", "ingen s\xc3\xa4ndning", "ingen sending", "ingen udsendelse", "ingen program", "ei l\xc3\xa4hetyst\xc3\xa4", "nincs ad\xc3\xa1s", "\xd0\xbd\xd0\xb5\xd1\x82 \xd0\xbf\xd0\xb5\xd1\x80\xd0\xb5\xd0\xb4\xd0\xb0\xd1\x87", "\xd0\xbd\xd0\xb5\xd1\x82 \xd0\xbf\xd1\x80\xd0\xbe\xd0\xb3\xd1\x80\xd0\xb0\xd0\xbc\xd0\xbc\xd1\x8b" };
  for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) if (!strcmp(l, W[i])) return 1; return 0; }

/* ---- the guide in Arabic: what is on screen, translated a few at a time, kept on the TV ---- */
#define NTR 16384
#define NPEND 160
typedef struct { unsigned long long h; char *t; } TrE;
static TrE *tr; static int ntr; static char trPath[700]; static int trInit; static FILE *trF;
typedef struct { unsigned long long h; char *src; double at; int st, tries; double retryAt; } Pend; /* st 1 waiting, 2 asked */
static Pend pend[NPEND]; static int batch[20], nbatch; static int trBusy, trModel; static double trNext, trRest, modRest[8];
static const char *const MODELS[] = { "gemini-2.5-flash-lite", "gemini-2.0-flash", "gemini-flash-latest", "gemini-2.5-flash" };
#define NMOD ((int)(sizeof MODELS / sizeof *MODELS))
static pthread_mutex_t tmu = PTHREAD_MUTEX_INITIALIZER; static TrE *trLoaded; static int nLoaded, loadedReady;
static const char *tr_get(unsigned long long h) { if (!tr) return NULL; unsigned i = (unsigned)(h ^ (h >> 32)) & (NTR - 1); for (int k = 0; k < NTR; k++, i = (i + 1) & (NTR - 1)) { if (!tr[i].t) return NULL; if (tr[i].h == h) return tr[i].t; } return NULL; }
static int tr_put(unsigned long long h, const char *t) { if (!tr || ntr > NTR * 3 / 4 || !t || !*t) return 0; unsigned i = (unsigned)(h ^ (h >> 32)) & (NTR - 1);
  for (int k = 0; k < NTR; k++, i = (i + 1) & (NTR - 1)) { if (!tr[i].t) { tr[i].h = h; tr[i].t = strdup(t); if (!tr[i].t) return 0; ntr++; return 1; } if (tr[i].h == h) return 0; } return 0; }
static void *tr_loader(void *arg) { (void)arg; low_priority(); FILE *f = fopen(trPath, "rb"); TrE *a = NULL; int n = 0, cap = 0;
  if (f) { struct stat sb; if (fstat(fileno(f), &sb) == 0 && sb.st_size > (8L << 20)) { fclose(f); f = NULL; remove(trPath); } } /* (grown too big: begun again) */
  if (f) { char line[2400]; while (fgets(line, sizeof line, f)) { char *t = strchr(line, '\t'); if (!t) continue; *t++ = 0; size_t L = strlen(t); while (L && (t[L - 1] == '\n' || t[L - 1] == '\r')) t[--L] = 0; if (!L) continue;
      if (n >= cap) { int nc = cap ? cap * 2 : 1024; TrE *na = realloc(a, sizeof(TrE) * (size_t)nc); if (!na) break; a = na; cap = nc; } a[n].h = strtoull(line, NULL, 16); a[n].t = strdup(t); if (a[n].t) n++; } fclose(f); }
  pthread_mutex_lock(&tmu); trLoaded = a; nLoaded = n; loadedReady = 1; pthread_mutex_unlock(&tmu); return NULL; }
static void tr_init(void) {
  if (trInit) return; trInit = 1; tr = calloc(NTR, sizeof(TrE)); char d[640]; snprintf(d, sizeof d, "%s/cache", store_data_dir()); mkdir(d, 0700); snprintf(trPath, sizeof trPath, "%s/cache/xtguide_ar.tsv", store_data_dir());
  pthread_t th; if (pthread_create(&th, NULL, tr_loader, NULL) == 0) pthread_detach(th); else loadedReady = 1; }
static void tr_keep(unsigned long long h, const char *t) { /* in memory and on the TV */
  char c[1600]; size_t o = 0; for (const char *p = t; *p && o + 1 < sizeof c; p++) c[o++] = *p == '\n' || *p == '\r' || *p == '\t' ? ' ' : *p; c[o] = 0;
  char *s = c; while (*s == ' ' || *s == '"') s++; size_t L = strlen(s); while (L && (s[L - 1] == ' ' || s[L - 1] == '"')) s[--L] = 0; if (!L || !has_ar(s)) return;
  if (!tr_put(h, s)) return; if (!trF) trF = fopen(trPath, "ab"); if (trF) { fprintf(trF, "%016llx\t%s\n", h, s); fflush(trF); } }
static int has_letters(const char *s) { for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (isalpha(*p) || *p >= 0xc0) return 1; return 0; }
static const char *NOB = "\xd9\x84\xd8\xa7 \xd9\x8a\xd9\x88\xd8\xac\xd8\xaf \xd8\xa8\xd8\xab"; /* لا يوجد بث */
const char *xtg_ar(const char *s) {
  if (!s || !*s || strcmp(i18n_lang(), "ar")) return s;
  if (xtg_no_broadcast(s)) { static int said; if (!said) { said = 1; fprintf(stderr, "[guide] \"no broadcast\" in another language shown as \xc2\xab%s\xc2\xbb\n", NOB); } return NOB; }
  if (has_ar(s) || !has_letters(s) || strlen(s) > 1500) return s; /* (Arabic already: it stays as it is) */
  tr_init(); unsigned long long h = h64(s); const char *t = tr_get(h); if (t) return t;
  double now = app_now(); Pend *e = NULL, *fr = NULL, *old = NULL;
  for (int i = 0; i < NPEND; i++) { Pend *p = &pend[i]; if (!p->st) { if (!fr) fr = p; continue; } if (p->h == h) { e = p; break; } if (p->st == 1 && (!old || p->at < old->at)) old = p; }
  if (!e) { e = fr ? fr : old; if (!e) return s; free(e->src); memset(e, 0, sizeof *e); e->h = h; e->src = strdup(s); if (!e->src) return s; e->st = 1; }
  e->at = now; return s; }
static int curModel;
static void tr_cb(int st, const unsigned char *body, size_t len, void *ud) {
  (void)ud; trBusy = 0; int cm = curModel; int asked = 0, came = 0;
  cJSON *arr = NULL;
  if (st == 200) { cJSON *j = net_json(body); const cJSON *c = cJSON_GetArrayItem(cJSON_GetObjectItem(j, "candidates"), 0); const cJSON *p = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(c, "content"), "parts"), 0); const char *tx = cJSON_GetStringValue(cJSON_GetObjectItem(p, "text"));
    if (tx) { const char *a = strchr(tx, '['), *b = strrchr(tx, ']'); if (a && b && b > a) { char *cp = strndup(a, (size_t)(b - a + 1)); if (cp) { arr = cJSON_Parse(cp); free(cp); } } } net_json_free(j); }
  else { fprintf(stderr, "[guide] translation: gemini %s: %d\n", MODELS[cm], st);
    if (st == 404) modRest[cm] = app_now() + 86400; else if (st == 429 || st == 503 || st == 0) { int day = st == 429 && body && len && memmem(body, len, "PerDay", 6); modRest[cm] = app_now() + (day ? 3600 : st == 429 ? 65 : 30); }
    else if (st == 400 || st == 401 || st == 403) trRest = app_now() + 3600; trModel = (cm + 1) % NMOD; }
  for (int k = 0; k < nbatch; k++) { Pend *p = &pend[batch[k]]; if (p->st != 2) continue; asked++; /* (in the order they were sent) */
    const cJSON *v = arr ? cJSON_GetArrayItem(arr, k) : NULL; const char *t = cJSON_GetStringValue(v);
    if (t && has_ar(t)) { tr_keep(p->h, t); free(p->src); memset(p, 0, sizeof *p); came++; continue; }
    if (st == 200) { p->tries++; if (p->tries >= 3) { free(p->src); memset(p, 0, sizeof *p); continue; } p->retryAt = app_now() + 40.0 * p->tries; } p->st = 1; }
  nbatch = 0; cJSON_Delete(arr); if (st == 200) fprintf(stderr, "[guide] translation: %d of %d in Arabic (gemini %s)\n", came, asked, MODELS[cm]); }
static void tr_tick(void) {
  if (!trInit) return;
  if (loadedReady == 1) { pthread_mutex_lock(&tmu); TrE *a = trLoaded; int n = nLoaded; trLoaded = NULL; loadedReady = 2; pthread_mutex_unlock(&tmu); for (int i = 0; i < n; i++) { tr_put(a[i].h, a[i].t); free(a[i].t); } free(a); if (n) fprintf(stderr, "[guide] %d translations on the TV\n", n); }
  double now = app_now(); if (trBusy || now < trNext) return;
  int any = 0; for (int i = 0; i < NPEND; i++) if (pend[i].st == 1 && now >= pend[i].retryAt) { any = 1; break; } if (!any) return;
  char key[160]; int hasG = mtrans_key_get(key, sizeof key) && now >= trRest, gm = -1; /* OUSWISFLIX: Gemini resting or no key: the others (core/aichain.c) */
  if (hasG) for (int i = 0; i < NMOD; i++) { int m = (trModel + i) % NMOD; if (now >= modRest[m]) { gm = m; break; } }
  int alt = gm < 0 && ai_alt_ready();
  if (!hasG && !alt) { /* no Gemini key: one at a time through the app's other translation (MyMemory) */
    for (int i = 0; i < NPEND; i++) { Pend *p = &pend[i]; if (p->st != 1 || now - p->at > 2.0) continue; const char *t = mtrans_ar(p->src); if (t && t != p->src && has_ar(t)) { tr_keep(p->h, t); free(p->src); memset(p, 0, sizeof *p); } }
    trNext = now + 1.0; return; }
  if (gm < 0 && !alt) { trNext = now + 5; return; }
  /* what is on screen now first (asked in the last two seconds), then the rest: twenty at most */
  cJSON *list = cJSON_CreateArray(); int n = 0; size_t chars = 0;
  for (int pass = 0; pass < 2 && n < 20; pass++) for (int i = 0; i < NPEND && n < 20; i++) { Pend *p = &pend[i]; if (p->st != 1 || now < p->retryAt) continue; int onScreen = now - p->at < 2.0; if (pass == 0 ? !onScreen : onScreen) continue; size_t L = strlen(p->src); if (n && chars + L > 6000) continue;
      cJSON_AddItemToArray(list, cJSON_CreateString(p->src)); p->st = 2; batch[n] = i; n++; chars += L; }
  if (!n) { cJSON_Delete(list); return; } nbatch = n;
  char *items = cJSON_PrintUnformatted(list); cJSON_Delete(list); if (!items) { for (int i = 0; i < NPEND; i++) if (pend[i].st == 2) pend[i].st = 1; nbatch = 0; return; }
  size_t pl = strlen(items) + 800; char *pr = malloc(pl); if (!pr) { free(items); return; }
  snprintf(pr, pl, "You translate TV guide (EPG) programme titles and descriptions into natural Modern Standard Arabic. Keep the names of football teams, clubs, players, people, films and series as Arabic viewers know them (their known Arabic name, else written in Arabic letters as said). A text that is already Arabic stays as it is. A text saying there is no broadcast or no programme becomes \xd9\x84\xd8\xa7 \xd9\x8a\xd9\x88\xd8\xac\xd8\xaf \xd8\xa8\xd8\xab. Reply with a JSON array of the translations only, one for each text, in the same order, nothing else.\n\n%s", items); free(items);
  cJSON *rq = cJSON_CreateObject(), *cs = cJSON_AddArrayToObject(rq, "contents"), *c = cJSON_CreateObject(), *ps = cJSON_AddArrayToObject(c, "parts"), *pp = cJSON_CreateObject(); cJSON_AddItemToArray(cs, c); cJSON_AddItemToArray(ps, pp);
  cJSON_AddStringToObject(pp, "text", pr); free(pr); cJSON *gc = cJSON_AddObjectToObject(rq, "generationConfig"); cJSON_AddNumberToObject(gc, "temperature", 0.2);
  char *body = cJSON_PrintUnformatted(rq); cJSON_Delete(rq); if (!body) return;
  char url[400] = "", hd[220] = ""; if (gm >= 0) { snprintf(url, sizeof url, "%s/v1beta/models/%s:generateContent", mtrans_gemini_base(), MODELS[gm]); snprintf(hd, sizeof hd, "x-goog-api-key: %s", key); curModel = gm; } memset(key, 0, sizeof key);
  trBusy = 1; trNext = now + 2.0; if (!ai_post("guide", gm >= 0 ? url : NULL, gm >= 0 ? hd : NULL, body, 40000, tr_cb, NULL)) { trBusy = 0; for (int i = 0; i < NPEND; i++) if (pend[i].st == 2) pend[i].st = 1; nbatch = 0; }
  memset(hd, 0, sizeof hd); free(body); }
