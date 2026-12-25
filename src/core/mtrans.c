#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/* OUSWISFLIX: machine translation into Arabic of the words no source has in Arabic (descriptions, episode names).
   Asked only for what is on screen: mtrans_ar(text) gives the translation once it is in (from the device's store, or
   from the service), else the text itself and the text is queued (the latest asked first). Gemini (Google AI Studio)
   first, with the user's key from the phone before the build's own (GEMINI_API_KEY); MyMemory (no key, short texts,
   a small daily allowance) when Gemini has no key or is resting. Every translation is kept on the device. Never
   printed: the key goes in a header, never in an address. */
#include "sbkeys.h"
#include "platform/plat.h"
#include "core/mtrans.h"
#include "core/net.h"
#include "core/httpd.h"
#include "core/store.h"
#include "core/json.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/aichain.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>
#include <sys/stat.h>

#define NMT 700
#define GAP 1.3            /* seconds between two requests (the free tier's per-minute limit) */
#define GAP_GEM 1.5        /* OUSWISFLIX: a model that says enough for now rests alone; the next model takes the texts meanwhile */
typedef struct { unsigned long long h; int st, tries, noGem; char *src, *dst; double at, retryAt, qAt; } Mt; /* st: 0 free, 1 queued, 2 asked, 3 done, 4 failed */
static Mt tab[NMT];
static int busy, model, curModel; static double nextAt, gemRest, mmRest;
static char dir[600];
static const char *const MODELS[] = { "gemini-2.5-flash-lite", "gemini-2.0-flash", "gemini-flash-latest", "gemini-2.5-flash" };
#define NMOD ((int)(sizeof MODELS / sizeof *MODELS))
/* OUSWISFLIX: each model has its own free allowance (by the minute and by the day): one spent rests alone (a minute, or
   an hour when its day's is spent), and the next model takes the texts meanwhile; never one spent model stopping all */
static double modRest[8]; static unsigned char modGone[8];
static int gem_model(double now) { for (int i = 0; i < NMOD; i++) { int k = (model + i) % NMOD; if (!modGone[k] && now >= modRest[k]) return k; } return -1; }

/* ---- the key: the user's own (from the phone, gemini.key) first, else the build's ---- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_once_t once = PTHREAD_ONCE_INIT;
static char key[128], builtin[128], keyPath[600]; static unsigned gen;
/* OUSWISFLIX: Google's address, or the emulator test's stand-in in the emulator's build only (tools/build.sh SB_GEMINI_TESTBUILD) */
const char *mtrans_gemini_base(void) { return SB_GEMINI_BASE; }
static void strip_ws(const char *in, char *out, size_t cap) { size_t o = 0; for (; *in && o + 1 < cap; in++) if (!isspace((unsigned char)*in)) out[o++] = *in; out[o] = 0; }
static int key_ok(const char *k) { size_t n = strlen(k); if (n < 20 || n > 100) return 0; for (const char *p = k; *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return 0; return 1; }
static int key_from_phone(const char *raw) { /* the server thread: kept once Google answers it */
  char k[200]; strip_ws(raw, k, sizeof k); if (!key_ok(k)) return 0;
  char hd[220]; snprintf(hd, sizeof hd, "x-goog-api-key: %s", k); size_t len = 0; int st = 0;
  char mu_[400]; snprintf(mu_, sizeof mu_, "%s/v1beta/models?pageSize=1", SB_GEMINI_BASE); unsigned char *b = net_fetch_sync_hdr(mu_, hd, &len, &st, 12000); free(b);
  if (st != 200) return 0;
  FILE *f = fopen(keyPath, "wb"); if (!f) return 0; int w = fwrite(k, 1, strlen(k), f) == strlen(k); if (fclose(f) != 0) w = 0; if (!w) return 0;
  pthread_mutex_lock(&mu); snprintf(key, sizeof key, "%s", k); gen++; pthread_mutex_unlock(&mu); return 1;
}
static void init(void) {
  snprintf(keyPath, sizeof keyPath, "%s/gemini.key", store_data_dir());
  snprintf(dir, sizeof dir, "%s/cache", store_data_dir()); mkdir(dir, 0700); snprintf(dir, sizeof dir, "%s/cache/mt", store_data_dir()); mkdir(dir, 0700);
#ifdef SBK_GEMINI_API_KEY_LEN
  for (int i = 0; i < SBK_GEMINI_API_KEY_LEN && i + 1 < (int)sizeof builtin; i++) builtin[i] = (char)(SBK_GEMINI_API_KEY[i] ^ SBK_GEMINI_API_KEY_PAD[i % 32]);
#endif
  if (!key_ok(builtin)) builtin[0] = 0;
  char own[200] = ""; FILE *f = fopen(keyPath, "rb"); if (f) { char t[200]; size_t n = fread(t, 1, sizeof t - 1, f); t[n] = 0; fclose(f); strip_ws(t, own, sizeof own); }
  pthread_mutex_lock(&mu); snprintf(key, sizeof key, "%s", key_ok(own) ? own : builtin); pthread_mutex_unlock(&mu);
  httpd_set_gemini_handler(key_from_phone);
  ai_init(); /* OUSWISFLIX: the AI after Gemini: its keys and their phone pages beside Gemini's */
}
void mtrans_init(void) { pthread_once(&once, init); }
int mtrans_has_key(void) { mtrans_init(); pthread_mutex_lock(&mu); int h = key[0] != 0; pthread_mutex_unlock(&mu); return h; }
int mtrans_builtin(void) { mtrans_init(); return builtin[0] != 0; }
int mtrans_own_key(void) { mtrans_init(); pthread_mutex_lock(&mu); int o = key[0] && strcmp(key, builtin) != 0; pthread_mutex_unlock(&mu); return o; }
unsigned mtrans_generation(void) { pthread_mutex_lock(&mu); unsigned g = gen; pthread_mutex_unlock(&mu); return g; }
int mtrans_key_get(char *out, unsigned cap) { mtrans_init(); if (!out || !cap) return 0; pthread_mutex_lock(&mu); snprintf(out, cap, "%s", key); pthread_mutex_unlock(&mu); return out[0] != 0; }
void mtrans_key_clear(void) { mtrans_init(); remove(keyPath); pthread_mutex_lock(&mu); snprintf(key, sizeof key, "%s", builtin); gen++; pthread_mutex_unlock(&mu); gemRest = 0; }

/* ---- the store on the device ---- */
static unsigned long long fnv(const char *s) { unsigned long long h = 1469598103934665603ULL; for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; } return h; }
static void path_of(const Mt *m, char *out, size_t cap) { snprintf(out, cap, "%s/%016llx_%zu.txt", dir, m->h, strlen(m->src)); }
static char *load(const Mt *m) { char p[700]; path_of(m, p, sizeof p); FILE *f = fopen(p, "rb"); if (!f) return NULL; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  if (n <= 0 || n > 20000) { fclose(f); return NULL; } char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; } size_t r = fread(b, 1, (size_t)n, f); fclose(f); b[r] = 0; return b; }
static void save(const Mt *m) { char p[700]; path_of(m, p, sizeof p); FILE *f = fopen(p, "wb"); if (!f) return; fwrite(m->dst, 1, strlen(m->dst), f); fclose(f); }

static int has_arabic(const char *s) { for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (*p == 0xd8 || *p == 0xd9 || *p == 0xda || *p == 0xdb) return 1; return 0; }
static int has_letters(const char *s) { for (; *s; s++) if (isalpha((unsigned char)*s)) return 1; return 0; }
static void clean(char *s) { /* the answer: no quotes or spaces round it */
  size_t n = strlen(s); while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
  char *a = s; while (*a && isspace((unsigned char)*a)) a++; if (a != s) memmove(s, a, strlen(a) + 1);
  n = strlen(s); if (n >= 2 && s[0] == '"' && s[n - 1] == '"') { memmove(s, s + 1, n - 2); s[n - 2] = 0; } }

static Mt *cur; static unsigned arrived;
/* OUSWISFLIX: one text that came back without Arabic: asked again in a while (3 tries), never left English for the whole visit */
static void failed(Mt *m) { m->tries++; m->st = m->tries < 3 ? 1 : 4; m->retryAt = app_now() + 45.0 * m->tries; m->qAt = m->retryAt; }
unsigned mtrans_arrived(void) { return arrived; }
static void done(Mt *m, const char *t) { if (!m) return; if (t && *t && has_arabic(t)) { free(m->dst); m->dst = strdup(t); clean(m->dst); m->st = 3; save(m); arrived++; } else failed(m); }
static void gem_cb(int st, const unsigned char *body, size_t len, void *ud) {
  (void)ud; Mt *m = cur; cur = NULL; busy = 0; if (!m || m->st != 2) return;
  if (st == 200) { cJSON *j = net_json(body); const cJSON *c = cJSON_GetArrayItem(cJSON_GetObjectItem(j, "candidates"), 0); const cJSON *p = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(c, "content"), "parts"), 0);
    m->noGem = 1; done(m, cJSON_GetStringValue(cJSON_GetObjectItem(p, "text"))); if (m->st == 3) m->noGem = 0; net_json_free(j); return; } /* (no Arabic from it: the next try by MyMemory) */
  int cm = curModel; fprintf(stderr, "[mtrans] gemini %s: %d\n", MODELS[cm], st);
  if (st == 404) { modGone[cm] = 1; model = (cm + 1) % NMOD; m->st = 1; return; }    /* that model is gone: the next one */
  if (st == 429 || st == 503 || st == 0) { int day = st == 429 && body && len && memmem(body, len, "PerDay", 6); modRest[cm] = app_now() + (day ? 3600 : st == 429 ? 65 : 30); model = (cm + 1) % NMOD; m->st = 1; return; } /* that model's allowance spent, or busy: it rests, the next model meanwhile (then MyMemory) */
  if (st == 400 || st == 401 || st == 403) { gemRest = app_now() + 3600; m->st = 1; return; } /* a key it refuses */
  m->noGem = 1; failed(m);
}
static void mm_cb(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len; (void)ud; Mt *m = cur; cur = NULL; busy = 0; if (!m || m->st != 2) return;
  cJSON *j = st == 200 ? net_json(body) : NULL; int rs = (int)js_num(j, "responseStatus", 0); fprintf(stderr, "[mtrans] mymemory: %d %d\n", st, rs);
  if (rs == 200) done(m, js_str(js_obj(j, "responseData"), "translatedText", ""));
  else { if (st == 429 || rs == 429 || rs == 403) { mmRest = app_now() + 3600; m->st = 1; } else if (st == 0) m->st = 1; else { m->noGem = 0; failed(m); } } /* (its allowance spent: the text waits, never given up) */
  net_json_free(j);
}
static void urlenc(const char *s, char *o, size_t cap) { size_t k = 0; for (; *s && k + 4 < cap; s++) { unsigned char c = (unsigned char)*s; if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') o[k++] = (char)c; else k += (size_t)snprintf(o + k, cap - k, "%%%02X", c); } o[k] = 0; }
static void pump(void) {
  double now = app_now(); if (busy || now < nextAt) return;
  Mt *b = NULL; for (int i = 0; i < NMT; i++) { Mt *m = &tab[i]; if (m->st != 1 || now < m->retryAt) continue; /* the latest asked first */
    if (!b) { b = m; continue; } int ms = now - m->at < 1.0, bs = now - b->at < 1.0; /* OUSWISFLIX: what is on screen now (asked this second) first, in the order it came: one asked every frame never keeps the others waiting */
    if (ms != bs ? ms : ms ? m->qAt < b->qAt : m->at > b->at) b = m; }
  if (!b) return;
  char k[128]; pthread_mutex_lock(&mu); snprintf(k, sizeof k, "%s", key); pthread_mutex_unlock(&mu);
  int gm = k[0] && now >= gemRest ? gem_model(now) : -1, alt = gm < 0 && ai_alt_ready(); /* OUSWISFLIX: Gemini resting or no key: the others (core/aichain.c) */
  if ((gm >= 0 || alt) && (!b->noGem || strlen(b->src) > 480 || now < mmRest)) {
    cJSON *rq = cJSON_CreateObject(), *cs = cJSON_AddArrayToObject(rq, "contents"), *c = cJSON_CreateObject(), *ps = cJSON_AddArrayToObject(c, "parts"), *p = cJSON_CreateObject(); cJSON_AddItemToArray(cs, c); cJSON_AddItemToArray(ps, p);
    size_t n = strlen(b->src) + 400; char *pr = malloc(n); if (!pr) { cJSON_Delete(rq); return; }
    snprintf(pr, n, "Translate this text from a film and TV catalogue (a description or an episode title) into natural Modern Standard Arabic. Keep people's names, transliterated as Arabic viewers know them. Reply with the Arabic translation only, nothing else.\n\n%s", b->src);
    cJSON_AddStringToObject(p, "text", pr); free(pr);
    cJSON *gc = cJSON_AddObjectToObject(rq, "generationConfig"); cJSON_AddNumberToObject(gc, "temperature", 0.2);
    char *body = cJSON_PrintUnformatted(rq); cJSON_Delete(rq); if (!body) return;
    char url[300] = "", hd[220] = ""; if (gm >= 0) { snprintf(url, sizeof url, "%s/v1beta/models/%s:generateContent", SB_GEMINI_BASE, MODELS[gm]); curModel = gm; snprintf(hd, sizeof hd, "x-goog-api-key: %s", k); }
    b->st = 2; cur = b; busy = 1; nextAt = now + GAP_GEM; if (!ai_post("mtrans", gm >= 0 ? url : NULL, gm >= 0 ? hd : NULL, body, 30000, gem_cb, NULL) && cur == b) { cur = NULL; busy = 0; b->st = 1; } memset(hd, 0, sizeof hd); free(body); return; }
  if (now >= mmRest && strlen(b->src) > 480) { b = NULL; for (int i = 0; i < NMT; i++) if (tab[i].st == 1 && now >= tab[i].retryAt && strlen(tab[i].src) <= 480 && (!b || tab[i].at > b->at)) b = &tab[i]; if (!b) return; } /* (a long one waits for Gemini: a short one goes meanwhile) */
  if (now >= mmRest && strlen(b->src) <= 480) { /* MyMemory: no key, short texts */
    char q[1600]; urlenc(b->src, q, sizeof q); char url[1800]; snprintf(url, sizeof url, "https://api.mymemory.translated.net/get?q=%s&langpair=en%%7Car", q);
    b->st = 2; cur = b; busy = 1; nextAt = now + GAP; net_get(url, mm_cb, NULL); return; }
  /* OUSWISFLIX: nothing can take it now (both resting): it waits for the first that can, never given up for the visit */
}

const char *mtrans_ar(const char *src) {
  if (!src || !*src || strcmp(i18n_lang(), "ar") || has_arabic(src) || !has_letters(src) || strlen(src) > 4000) return src;
  mtrans_init();
  unsigned long long h = fnv(src); Mt *e = NULL, *fr = NULL, *old = NULL;
  for (int i = 0; i < NMT; i++) { Mt *m = &tab[i]; if (!m->st) { if (!fr) fr = m; continue; } if (m->h == h && !strcmp(m->src, src)) { e = m; break; } if (m->st != 2 && (!old || m->at < old->at)) old = m; }
  double now = app_now();
  if (!e) { e = fr ? fr : old; if (!e) return src; free(e->src); free(e->dst); memset(e, 0, sizeof *e); e->h = h; e->src = strdup(src); if (!e->src) return src;
    char *t = load(e); if (t) { e->dst = t; e->st = 3; } else { e->st = 1; e->qAt = now; } }
  e->at = now; pump();
  return e->st == 3 && e->dst ? e->dst : src;
}
int mtrans_key_try(const char *raw) { mtrans_init(); return key_from_phone(raw); } /* OUSWISFLIX: the phone's own Keys page (blocking: a worker thread) */
