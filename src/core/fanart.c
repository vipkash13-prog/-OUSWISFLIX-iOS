/* OUSWISFLIX: Fanart.tv, after TMDB: a title's logo in the app's language and its backdrop when TMDB has none.
   The key: one added from the phone (kept on the TV, fanart.key) before the app's own (the build's FANART_API_KEY,
   scrambled in sbkeys.h); a key is checked against Fanart.tv before it is kept. Never printed. */
#include "sbkeys.h"
#include "platform/plat.h"
#include "core/fanart.h"
#include "core/httpd.h"
#include "core/store.h"
#include "core/json.h"
#include "core/net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>

#define API "https://webservice.fanart.tv/v3"
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static char key[96], builtin[96], keyPath[600];
static unsigned gen;

static void strip_ws(const char *in, char *out, size_t cap) { size_t o = 0; for (; *in && o + 1 < cap; in++) if (!isspace((unsigned char)*in)) out[o++] = *in; out[o] = 0; }
static int key_ok(const char *k) { size_t n = strlen(k); if (n < 16 || n > 80) return 0; for (const char *p = k; *p; p++) if (!isalnum((unsigned char)*p)) return 0; return 1; }
static cJSON *get(const char *path, const char *k, int *st) {
  char url[700]; snprintf(url, sizeof url, API "%s%sapi_key=%s", path, strchr(path, '?') ? "&" : "?", k);
  size_t len = 0; unsigned char *b = net_fetch_sync_hdr(url, NULL, &len, st, 12000);
  cJSON *j = b ? cJSON_Parse((const char *)b) : NULL; free(b); return j;
}
/* the page's Save (the server thread): kept only once Fanart.tv answers it (a well-known film: The Matrix) */
static int key_from_phone(const char *raw) {
  char k[200]; strip_ws(raw, k, sizeof k); if (!key_ok(k)) return 0;
  int st = 0; cJSON *j = get("/movies/603", k, &st); int ok = st == 200 && j && cJSON_IsObject(j); cJSON_Delete(j);
  if (!ok) return 0;
  FILE *f = fopen(keyPath, "wb"); if (!f) return 0; int w = fwrite(k, 1, strlen(k), f) == strlen(k); if (fclose(f) != 0) w = 0; if (!w) return 0;
  pthread_mutex_lock(&mu); snprintf(key, sizeof key, "%s", k); gen++; pthread_mutex_unlock(&mu);
  return 1;
}
static void init(void) {
  snprintf(keyPath, sizeof keyPath, "%s/fanart.key", store_data_dir());
#ifdef SBK_FANART_API_KEY_LEN
  for (int i = 0; i < SBK_FANART_API_KEY_LEN && i + 1 < (int)sizeof builtin; i++) builtin[i] = (char)(SBK_FANART_API_KEY[i] ^ SBK_FANART_API_KEY_PAD[i % 32]);
#endif
  if (!key_ok(builtin)) builtin[0] = 0;
  char own[200] = ""; FILE *f = fopen(keyPath, "rb"); if (f) { char t[200]; size_t n = fread(t, 1, sizeof t - 1, f); t[n] = 0; fclose(f); strip_ws(t, own, sizeof own); }
  pthread_mutex_lock(&mu); snprintf(key, sizeof key, "%s", key_ok(own) ? own : builtin); pthread_mutex_unlock(&mu); /* the user's own key first, else the app's */
  httpd_set_fanart_handler(key_from_phone);
}
void fanart_init(void) { pthread_once(&once, init); }
int fanart_has_key(void) { fanart_init(); pthread_mutex_lock(&mu); int h = key[0] != 0; pthread_mutex_unlock(&mu); return h; }
int fanart_builtin(void) { fanart_init(); return builtin[0] != 0; }
int fanart_own_key(void) { fanart_init(); pthread_mutex_lock(&mu); int o = key[0] && strcmp(key, builtin) != 0; pthread_mutex_unlock(&mu); return o; }
unsigned fanart_generation(void) { pthread_mutex_lock(&mu); unsigned g = gen; pthread_mutex_unlock(&mu); return g; }
void fanart_key_clear(void) { fanart_init(); remove(keyPath); pthread_mutex_lock(&mu); snprintf(key, sizeof key, "%s", builtin); gen++; pthread_mutex_unlock(&mu); }

/* the best of a list: the language asked ("" any; "00" or none counts as textless), the most liked */
static const char *pick(const cJSON *list, const char *lang) {
  const cJSON *x, *b = NULL;
  cJSON_ArrayForEach(x, list) { const char *l = js_str(x, "lang", ""); if (*lang && strcmp(l, lang)) continue; const char *u = js_str(x, "url", ""); if (strncmp(u, "https://", 8) && strncmp(u, "http://", 7)) continue;
    if (!b || atoi(js_str(x, "likes", "0")) > atoi(js_str(b, "likes", "0"))) b = x; }
  return b ? js_str(b, "url", "") : "";
}
static const char *pick_bg(const cJSON *list, const char *lang) { const char *u = pick(list, "00"); if (!*u) u = pick(list, ""); if (!*u) u = pick(list, lang); return u; } /* a backdrop: textless first */
int fanart_art(const char *kind, const char *id, const char *lang, char *logo, size_t lcap, char *bg, size_t bcap) {
  if (logo && lcap) logo[0] = 0; if (bg && bcap) bg[0] = 0;
  fanart_init(); char k[96]; pthread_mutex_lock(&mu); snprintf(k, sizeof k, "%s", key); pthread_mutex_unlock(&mu);
  if (!k[0] || !id || !*id) return 0;
  int tv = !strcmp(kind, "tv"); char p[96]; snprintf(p, sizeof p, "/%s/%s", tv ? "tv" : "movies", id);
  int st = 0; cJSON *j = get(p, k, &st); if (!j || st != 200) { cJSON_Delete(j); return 0; }
  const char *l = "";
  if (logo && lcap) { l = pick(js_arr(j, tv ? "hdtvlogo" : "hdmovielogo"), lang); if (!*l) l = pick(js_arr(j, tv ? "clearlogo" : "movielogo"), lang); snprintf(logo, lcap, "%s", l); } /* a logo in the app's language only: none, the name in it is shown */
  if (bg && bcap) snprintf(bg, bcap, "%s", pick_bg(js_arr(j, tv ? "showbackground" : "moviebackground"), lang));
  cJSON_Delete(j); return 1;
}
int fanart_key_try(const char *raw) { fanart_init(); return key_from_phone(raw); } /* OUSWISFLIX: the phone's own Keys page (blocking: a worker thread) */
