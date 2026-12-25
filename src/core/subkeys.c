/* OUSWISFLIX: SubDL's and Subsource's keys (see subkeys.h). */
#include "core/subkeys.h"
#include "core/net.h"
#include "core/store.h"
#include "core/httpd.h"
#include "sbkeys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_once_t once = PTHREAD_ONCE_INIT;
static char key[2][160], builtin[2][160], path[2][600]; static unsigned gen;
static const char *const FILE_OF[2] = { "subdl.key", "subsource.key" };
static void strip_ws(const char *in, char *out, size_t cap) { size_t o = 0; for (; *in && o + 1 < cap; in++) if (!isspace((unsigned char)*in)) out[o++] = *in; out[o] = 0; }
static int key_ok(const char *k) { size_t n = strlen(k); if (n < 8 || n > 150) return 0; for (const char *p = k; *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return 0; return 1; }
/* the server thread: a key is kept once its source answers it (a request that finds nothing still says the key is good) */
static int checked(int w, const char *k) {
  char url[400], hd[220]; size_t len = 0; int st = 0; unsigned char *b;
  if (w == SK_SUBDL) { snprintf(url, sizeof url, "https://api.subdl.com/api/v1/subtitles?api_key=%s&imdb_id=tt0133093&type=movie&subs_per_page=1", k); b = net_fetch_sync(url, &len, &st, 15000); }
  else { snprintf(hd, sizeof hd, "X-API-Key: %s", k); b = net_fetch_sync_hdr("https://api.subsource.net/api/v1/movies/search?searchType=imdb&imdb=tt0133093", hd, &len, &st, 15000); }
  int ok = st == 200 && b && (w != SK_SUBDL || strstr((const char *)b, "\"status\":true") != NULL); /* (SubDL: 200 with "status": false for a wrong key) */
  free(b); return ok; }
static int key_from_phone(int w, const char *raw) {
  if (w < 0 || w > 1) return 0; char k[200]; strip_ws(raw, k, sizeof k); if (!key_ok(k) || !checked(w, k)) return 0;
  FILE *f = fopen(path[w], "wb"); if (!f) return 0; int ok = fwrite(k, 1, strlen(k), f) == strlen(k); if (fclose(f) != 0) ok = 0; if (!ok) return 0;
  pthread_mutex_lock(&mu); snprintf(key[w], sizeof key[w], "%s", k); gen++; pthread_mutex_unlock(&mu); return 1; }
static void unscramble(const unsigned char *s, const unsigned char *pad, int n, char *out, size_t cap) { size_t i = 0; for (; (int)i < n && i + 1 < cap; i++) out[i] = (char)(s[i] ^ pad[i % 32]); out[i] = 0; }
static void init(void) {
#ifdef SBK_SUBDL_API_KEY_LEN
  unscramble(SBK_SUBDL_API_KEY, SBK_SUBDL_API_KEY_PAD, SBK_SUBDL_API_KEY_LEN, builtin[0], sizeof builtin[0]);
#endif
#ifdef SBK_SUBSOURCE_API_KEY_LEN
  unscramble(SBK_SUBSOURCE_API_KEY, SBK_SUBSOURCE_API_KEY_PAD, SBK_SUBSOURCE_API_KEY_LEN, builtin[1], sizeof builtin[1]);
#endif
  for (int w = 0; w < 2; w++) { if (!key_ok(builtin[w])) builtin[w][0] = 0; snprintf(path[w], sizeof path[w], "%s/%s", store_data_dir(), FILE_OF[w]);
    char own[200] = ""; FILE *f = fopen(path[w], "rb"); if (f) { char t[200]; size_t n = fread(t, 1, sizeof t - 1, f); t[n] = 0; fclose(f); strip_ws(t, own, sizeof own); }
    pthread_mutex_lock(&mu); snprintf(key[w], sizeof key[w], "%s", key_ok(own) ? own : builtin[w]); pthread_mutex_unlock(&mu); }
  httpd_set_subkey_handler(key_from_phone);
  fprintf(stderr, "[subs] SubDL key: %s; Subsource key: %s\n", key[0][0] ? strcmp(key[0], builtin[0]) ? "your own" : "the app's" : "none", key[1][0] ? strcmp(key[1], builtin[1]) ? "your own" : "the app's" : "none"); }
void subkeys_init(void) { pthread_once(&once, init); }
int subkeys_get(int w, char *out, unsigned cap) { subkeys_init(); if (w < 0 || w > 1 || !out || !cap) return 0; pthread_mutex_lock(&mu); snprintf(out, cap, "%s", key[w]); pthread_mutex_unlock(&mu); return out[0] != 0; }
int subkeys_own(int w) { subkeys_init(); if (w < 0 || w > 1) return 0; pthread_mutex_lock(&mu); int o = key[w][0] && strcmp(key[w], builtin[w]) != 0; pthread_mutex_unlock(&mu); return o; }
int subkeys_builtin(int w) { subkeys_init(); return w >= 0 && w < 2 && builtin[w][0] != 0; }
void subkeys_clear(int w) { subkeys_init(); if (w < 0 || w > 1) return; remove(path[w]); pthread_mutex_lock(&mu); snprintf(key[w], sizeof key[w], "%s", builtin[w]); gen++; pthread_mutex_unlock(&mu); }
unsigned subkeys_generation(void) { pthread_mutex_lock(&mu); unsigned g = gen; pthread_mutex_unlock(&mu); return g; }
int subkeys_try(int which, const char *raw) { subkeys_init(); return key_from_phone(which, raw); } /* OUSWISFLIX: the phone's own Keys page (blocking: a worker thread) */
