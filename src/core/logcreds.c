/* OUSWISFLIX: a link's user name and password hidden from every log line (logcreds.h) */
#include "logcreds.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NSEC 32
static char sec[NSEC][128]; static int nsec, secNext;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static const char ELL[] = "\xe2\x80\xa6"; /* … */

void logcreds_add(const char *s) {
  if (!s) { return; } size_t n = strlen(s); if (n < 3 || n >= sizeof sec[0]) return;
  pthread_mutex_lock(&mu);
  for (int i = 0; i < nsec; i++) if (!strcmp(sec[i], s)) { pthread_mutex_unlock(&mu); return; }
  int at = nsec < NSEC ? nsec++ : (secNext++ % NSEC); memcpy(sec[at], s, n + 1);
  pthread_mutex_unlock(&mu);
}

typedef struct { char *p; size_t n, cap; } B;
static void put(B *b, const char *s, size_t n) {
  if (b->n + n + 1 > b->cap) { size_t c = (b->cap ? b->cap * 2 : 256); while (c < b->n + n + 1) c *= 2; char *q = realloc(b->p, c); if (!q) return; b->p = q; b->cap = c; }
  memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0; }
static int url_end(char c) { return !c || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '"' || c == '\'' || c == '<' || c == '>' || c == '`'; }
static int scheme_ch(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '.' || c == '-'; }
/* (under mu) the part [s, s+n) is one of the accounts' user names or passwords */
static int is_secret(const char *s, size_t n) { for (int i = 0; i < nsec; i++) if (strlen(sec[i]) == n && !memcmp(sec[i], s, n)) return 1; return 0; }
/* (under mu) one of them appears inside [s, s+n) */
static int has_secret(const char *s, size_t n) { for (int i = 0; i < nsec; i++) { size_t l = strlen(sec[i]); for (size_t k = 0; l && k + l <= n; k++) if (!memcmp(s + k, sec[i], l)) return 1; } return 0; }
static int seg_is(const char *s, size_t n, const char *w) { return strlen(w) == n && !strncasecmp(s, w, n); }
/* a query with a user name or a password in it */
static int query_creds(const char *q, size_t n) {
  static const char *K[] = { "username=", "password=", "user=", "pass=", "passwd=", "pwd=", "login=" };
  for (size_t i = 0; i < n; i++) { if (i && q[i - 1] != '&' && q[i - 1] != ';') continue;
    for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) { size_t l = strlen(K[k]); if (i + l <= n && !strncasecmp(q + i, K[k], l)) return 1; } }
  return 0; }

/* one link [u, u+n) ("scheme://..."), written hidden */
static void one_url(B *b, const char *u, size_t n) {
  const char *ss = strstr(u, "://"); size_t i = (size_t)(ss - u) + 3; put(b, u, i);
  /* the authority: "user:pass@" before the host */
  size_t a = i; while (a < n && u[a] != '/' && u[a] != '?' && u[a] != '#') a++;
  const char *at = NULL; for (size_t k = i; k < a; k++) if (u[k] == '@') at = u + k;
  if (at) { put(b, ELL, 3); put(b, at, (size_t)(u + a - at)); } else put(b, u + i, a - i);
  /* the path, part by part */
  size_t pe = a; while (pe < n && u[pe] != '?' && u[pe] != '#') pe++;
  size_t segS[64], segL[64]; int ns = 0;
  for (size_t k = a; k < pe && ns < 64;) { if (u[k] == '/') { k++; continue; } size_t s0 = k; while (k < pe && u[k] != '/') k++; segS[ns] = s0; segL[ns] = k - s0; ns++; }
  char hide[64] = { 0 };
  for (int s = 0; s < ns; s++) {
    if (is_secret(u + segS[s], segL[s])) hide[s] = 1;
    /* Xtream's links: /live/<user>/<pass>/<id>.ts, /movie/..., /series/..., /timeshift/<user>/<pass>/... */
    if (ns - s - 1 >= 3 && (seg_is(u + segS[s], segL[s], "live") || seg_is(u + segS[s], segL[s], "movie") || seg_is(u + segS[s], segL[s], "series") || seg_is(u + segS[s], segL[s], "timeshift"))) { hide[s + 1] = hide[s + 2] = 1; }
  }
  size_t k = a; int s = 0;
  while (k < pe) {
    if (s < ns && k == segS[s]) { if (hide[s]) put(b, ELL, 3); else put(b, u + k, segL[s]); k += segL[s]; s++; }
    else { put(b, u + k, 1); k++; }
  }
  if (pe >= n) return;
  /* the query (and what follows it): hidden whole when it carries a user name or a password */
  if (u[pe] == '?') { size_t qe = pe + 1; while (qe < n && u[qe] != '#') qe++;
    if (query_creds(u + pe + 1, qe - pe - 1) || has_secret(u + pe + 1, qe - pe - 1)) { put(b, "?", 1); put(b, ELL, 3); put(b, u + qe, n - qe); return; } }
  if (has_secret(u + pe, n - pe)) { put(b, u + pe, 1); put(b, ELL, 3); return; }
  put(b, u + pe, n - pe);
}

char *logcreds_line(const char *line) {
  if (!line || !strstr(line, "://")) return NULL;
  B b = { 0 }; const char *p = line;
  pthread_mutex_lock(&mu);
  for (;;) {
    const char *ss = strstr(p, "://"); if (!ss) { put(&b, p, strlen(p)); break; }
    const char *st = ss; while (st > p && scheme_ch(st[-1])) st--;
    if (st == ss) { put(&b, p, (size_t)(ss + 3 - p)); p = ss + 3; continue; } /* (no scheme before it: not a link) */
    put(&b, p, (size_t)(st - p));
    const char *en = ss + 3; while (!url_end(*en)) en++;
    one_url(&b, st, (size_t)(en - st)); p = en;
  }
  pthread_mutex_unlock(&mu);
  if (!b.p) { b.p = malloc(1); if (b.p) b.p[0] = 0; }
  return b.p;
}
