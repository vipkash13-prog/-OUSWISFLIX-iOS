#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/* OUSWISFLIX: the subtitles machine-translated into Arabic while the film plays (see subtr.h). Gemini's free tier
   allows a few requests a minute per model: a batch of up to 30 lines every 4.5 s keeps well ahead of the film (a
   90-minute film, about 1,200 lines, takes about three minutes), the lines nearest the playhead first. A model that
   says enough for now rests and the next one takes over; the key never goes in an address and is never printed. */
#include "core/subtr.h"
#include "core/subtrfmt.h"
#include "core/mtrans.h"
#include "core/aichain.h"
#include "core/net.h"
#include "core/store.h"
#include "core/app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>

typedef struct { char *src, *ar; double s, e; unsigned char st, tries; } Ln; /* st: 0 to do, 1 asked, 2 in Arabic, 3 left as it is */
static Ln *L; static int nL, on, state, why, busy, doneN, batchMax = 30, failStreak, model, curModel, firstSaid;
static unsigned tok, gen; static double nextAt, modRest[8]; static unsigned char modGone[8];
static char path[700];
static int bIdx[64], bN;
/* OUSWISFLIX: a film's own track (lines that keep coming as the file is read): what is already in Arabic is kept by
   line, per track, on the device, so the list can grow and be begun again without asking twice */
typedef struct { char *src, *ar; } Memo;
static Memo *M; static int nM, capM; static char memoKey[260], memoPath[700];
static unsigned long long h64(const char *s) { unsigned long long h = 1469598103934665603ULL; for (; s && *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; } return h; }
static const char *memo_get(const char *src) { for (int i = 0; i < nM; i++) if (!strcmp(M[i].src, src)) return M[i].ar; return NULL; }
static void memo_add(const char *src, const char *ar, int save) {
  if (!memoKey[0] || !src || !*src || !ar || !*ar || memo_get(src)) return;
  if (nM == capM) { int nc = capM ? capM * 2 : 256; Memo *nm = realloc(M, sizeof *M * (size_t)nc); if (!nm) return; M = nm; capM = nc; }
  M[nM].src = strdup(src); M[nM].ar = strdup(ar); if (!M[nM].src || !M[nM].ar) { free(M[nM].src); free(M[nM].ar); return; } nM++;
  if (!save) return; FILE *f = fopen(memoPath, "ab"); if (!f) return; /* a line each: source, a tab, Arabic (their line breaks as \n) */
  for (int k = 0; k < 2; k++) { for (const char *p = k ? ar : src; *p; p++) { if (*p == '\n') fputs("\\n", f); else if (*p == '\\') fputs("\\\\", f); else if (*p == '\t') fputc(' ', f); else fputc(*p, f); } fputc(k ? '\n' : '\t', f); }
  fclose(f); }
static void unesc(char *s) { char *w = s; for (char *r = s; *r; r++) { if (*r == '\\' && r[1] == 'n') { *w++ = '\n'; r++; } else if (*r == '\\' && r[1] == '\\') { *w++ = '\\'; r++; } else *w++ = *r; } *w = 0; }
static void memo_open(const char *key) {
  if (key && !strcmp(key, memoKey)) return; for (int i = 0; i < nM; i++) { free(M[i].src); free(M[i].ar); } nM = 0; memoKey[0] = 0; if (!key || !*key) return;
  snprintf(memoKey, sizeof memoKey, "%s", key); snprintf(memoPath, sizeof memoPath, "%s/cache/st/m_%016llx.txt", store_data_dir(), h64(key));
  FILE *f = fopen(memoPath, "rb"); if (!f) return; char line[8192];
  while (fgets(line, sizeof line, f)) { size_t L = strlen(line); if (L && line[L - 1] == '\n') line[--L] = 0; char *tab = strchr(line, '\t'); if (!tab) continue; *tab = 0; unesc(line); unesc(tab + 1); memo_add(line, tab + 1, 0); }
  fclose(f); }
int subtr_busy(void) { return on && busy; }
static const char *const MODELS[] = { "gemini-2.5-flash-lite", "gemini-2.0-flash", "gemini-flash-latest", "gemini-2.5-flash" };
#define NMOD ((int)(sizeof MODELS / sizeof *MODELS))
#define GAP 4.5
#define MAXCH 2400

int subtr_on(void) { return on; }
unsigned subtr_gen(void) { return gen; }
int subtr_state(void) { return on ? state : 0; }
int subtr_done(void) { return on ? doneN : 0; }
int subtr_total(void) { return on ? nL : 0; }
int subtr_why(void) { return why; }
const char *subtr_text(int i) { return on && i >= 0 && i < nL && L[i].st == 2 ? L[i].ar : NULL; }

static void stop(int w, const char *what) { state = -1; why = w; fprintf(stderr, "[subtr] stopped (%s): %d of %d lines in Arabic, the rest as they are\n", what, doneN, nL); }
static void put(int idx, char *text, void *ud) { (void)ud; if (idx < 0 || idx >= nL || L[idx].st == 2 || !subtrfmt_worth(L[idx].src)) { free(text); return; } L[idx].ar = text; L[idx].st = 2; doneN++; }
static void prune(const char *dir) { /* the oldest go once there are many (each a few tens of KB) */
  DIR *d = opendir(dir); if (!d) return; struct { char n[64]; time_t m; } f[400]; int k = 0; struct dirent *e;
  while ((e = readdir(d)) && k < 400) { if (e->d_name[0] == '.' || strlen(e->d_name) >= 64) continue; char p[800]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); struct stat st; if (stat(p, &st)) continue; snprintf(f[k].n, 64, "%s", e->d_name); f[k].m = st.st_mtime; k++; }
  closedir(d); if (k <= 150) return;
  for (int a = 1; a < k; a++) for (int b = a; b > 0 && f[b - 1].m > f[b].m; b--) { char t[64]; time_t m = f[b].m; memcpy(t, f[b].n, 64); memcpy(f[b].n, f[b - 1].n, 64); f[b].m = f[b - 1].m; memcpy(f[b - 1].n, t, 64); f[b - 1].m = m; }
  for (int i = 0; i < k - 100; i++) { char p[800]; snprintf(p, sizeof p, "%s/%s", dir, f[i].n); remove(p); } }

void subtr_end(void) {
  if (on) fprintf(stderr, "[subtr] off: %d of %d lines in Arabic\n", doneN, nL);
  for (int i = 0; i < nL; i++) { free(L[i].src); free(L[i].ar); } free(L); L = NULL; nL = 0;
  on = 0; state = 0; why = 0; busy = 0; doneN = 0; bN = 0; failStreak = 0; firstSaid = 0; batchMax = 30; tok++; gen++; }

static void begin(const Cue *cues, int n, const char *key);
void subtr_begin(const Cue *cues, int n) { begin(cues, n, NULL); }
void subtr_begin_keyed(const Cue *cues, int n, const char *key) { begin(cues, n, key); }
static void begin(const Cue *cues, int n, const char *key) {
  subtr_end(); if (!cues || n <= 0) return;
  L = calloc((size_t)n, sizeof *L); if (!L) return; nL = n;
  unsigned long long h = 1469598103934665603ULL; int worth = 0;
  for (int i = 0; i < n; i++) { L[i].src = subtrfmt_clean(cues[i].t ? cues[i].t : ""); if (!L[i].src) L[i].src = strdup("");
    L[i].s = cues[i].s; L[i].e = cues[i].e; if (!subtrfmt_worth(L[i].src) || subtrfmt_has_arabic(L[i].src)) L[i].st = 3; else worth++;
    for (const char *p = L[i].src; p && *p; p++) { h ^= (unsigned char)*p; h *= 1099511628211ULL; } h ^= 0x0a; h *= 1099511628211ULL; }
  on = 1; state = 1; why = 0; gen++;
  char dir[600]; snprintf(dir, sizeof dir, "%s/cache", store_data_dir()); mkdir(dir, 0700); snprintf(dir, sizeof dir, "%s/cache/st", store_data_dir()); mkdir(dir, 0700); prune(dir);
  snprintf(path, sizeof path, "%s/%016llx_%d.txt", dir, h, n);
  memo_open(key); /* (a film's own track: its lines in Arabic so far, by line) */
  FILE *f = fopen(path, "rb"); int kept = 0;
  if (f) { fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET); if (sz > 0 && sz < 4000000) { char *b = malloc((size_t)sz); if (b) { size_t r = fread(b, 1, (size_t)sz, f); kept = subtrfmt_parse(b, r, put, NULL); free(b); } } fclose(f); }
  if (key) for (int i = 0; i < n; i++) if (!L[i].st) { const char *a = memo_get(L[i].src); if (a) { L[i].ar = strdup(a); if (L[i].ar) { L[i].st = 2; doneN++; kept++; } } }
  char k[128]; if (!mtrans_key_get(k, sizeof k) && !ai_alt_any()) { fprintf(stderr, "[subtr] on: %d lines, %d to translate, %d kept on the device\n", n, worth, kept); if (doneN < worth) stop(1, "no Gemini key"); return; } /* (OUSWISFLIX: or another one after it: core/aichain.c) */
  fprintf(stderr, "[subtr] on: %d lines, %d to translate, %d kept on the device\n", n, worth, kept);
  if (doneN >= worth) { state = 2; fprintf(stderr, "[subtr] every line in Arabic (from the device)\n"); } }

static int pick_model(double now, double *soonest) { *soonest = 0; int any = 0;
  for (int i = 0; i < NMOD; i++) { int m = (model + i) % NMOD; if (modGone[m]) continue; any = 1; if (now >= modRest[m]) return m; if (!*soonest || modRest[m] < *soonest) *soonest = modRest[m]; }
  return any ? -1 : -2; }
static void unask(void) { for (int i = 0; i < bN; i++) if (bIdx[i] < nL && L[bIdx[i]].st == 1) L[bIdx[i]].st = 0; bN = 0; }

static void on_answer(int st, const unsigned char *body, size_t len, void *ud) {
  if ((unsigned)(uintptr_t)ud != tok || !on) return; busy = 0; double now = app_now(); int cm = curModel;
  if (st == 200) {
    const char *src[64]; char *out[64]; for (int i = 0; i < bN; i++) src[i] = L[bIdx[i]].src;
    if (subtrfmt_answer((const char *)body, len, src, bN, out) == bN) {
      FILE *f = fopen(path, "ab");
      for (int i = 0; i < bN; i++) { Ln *l = &L[bIdx[i]]; free(l->ar); l->ar = out[i]; l->st = 2; doneN++; memo_add(l->src, l->ar, 1); if (f) { char *w = subtrfmt_line(bIdx[i], out[i]); if (w) { fputs(w, f); free(w); } } }
      if (f) fclose(f);
      gen++; failStreak = 0; if (!firstSaid) { firstSaid = 1; fprintf(stderr, "[subtr] first lines in Arabic (%s): \"%.60s\"\n", MODELS[cm], L[bIdx[0]].ar); }
      fprintf(stderr, "[subtr] %d of %d lines in Arabic\n", doneN, nL); bN = 0; return; }
    fprintf(stderr, "[subtr] %s: an answer that doesn't match the %d lines sent\n", MODELS[cm], bN);
    if (bN > 4) { batchMax = bN / 2 > 4 ? bN / 2 : 4; unask(); return; } /* (smaller batches from now on) */
    for (int i = 0; i < bN; i++) { Ln *l = &L[bIdx[i]]; if (l->st != 1) continue; l->tries++; l->st = l->tries >= 2 ? 3 : 0; } bN = 0; return; } /* (twice: left as it is) */
  fprintf(stderr, "[subtr] gemini %s: %d\n", MODELS[cm], st); unask(); nextAt = now + 0.5; /* (the next model at once: each has its own allowance) */
  if (st == 404 || st == 400) { modGone[cm] = 1; model = (cm + 1) % NMOD; double s; if (pick_model(now, &s) == -2) stop(3, "no model answers"); return; } /* (that model is gone, or doesn't take this request: the next) */
  if (st == 401 || st == 403) { stop(2, "the key refused"); return; }
  if (st == 429) { int day = body && len && memmem(body, len, "PerDay", 6) != NULL; modRest[cm] = now + (day ? 3600 : 65); model = (cm + 1) % NMOD; return; } /* (its allowance spent: it rests, the next model meanwhile) */
  modRest[cm] = now + 15; model = (cm + 1) % NMOD; nextAt = now + 3; if (++failStreak >= 8) stop(3, "no answers"); } /* (busy, or no network: a while, then again) */

void subtr_tick(double t) {
  if (!on || state != 1 || busy) return; double now = app_now(); if (now < nextAt) return;
  int start = -1; for (int i = 0; i < nL; i++) if (!L[i].st && L[i].e >= t - 2) { start = i; break; } /* the lines just ahead first */
  if (start < 0) for (int i = 0; i < nL; i++) if (!L[i].st) { start = i; break; }                   /* then the ones before */
  if (start < 0) { int left = 0; for (int i = 0; i < nL; i++) if (L[i].st == 1) left = 1; if (!left) { state = 2; fprintf(stderr, "[subtr] every line done: %d of %d in Arabic\n", doneN, nL); } return; }
  double soon; char key[128]; int hasG = mtrans_key_get(key, sizeof key), gm = hasG ? pick_model(now, &soon) : -2, alt = gm < 0 && ai_alt_ready(); /* OUSWISFLIX: Gemini resting or no key: the others (core/aichain.c) */
  if (!alt) { if (!hasG && !ai_alt_any()) { stop(1, "no Gemini key"); return; } if (gm == -2 && hasG) { stop(3, "no model answers"); return; } if (gm < 0) { nextAt = gm == -2 ? now + 20 : soon; return; } }
  const char *src[64]; int chars = 0; bN = 0;
  for (int i = start; i < nL && bN < batchMax && bN < 64; i++) { if (L[i].st) continue; int c = (int)strlen(L[i].src); if (bN && chars + c > MAXCH) break; bIdx[bN] = i; src[bN] = L[i].src; bN++; chars += c; }
  char *body = subtrfmt_request(src, bN); if (!body) { bN = 0; nextAt = now + GAP; return; }
  for (int i = 0; i < bN; i++) L[bIdx[i]].st = 1;
  char url[300] = "", hd[220] = ""; if (gm >= 0) { snprintf(url, sizeof url, "%s/v1beta/models/%s:generateContent", mtrans_gemini_base(), MODELS[gm]); curModel = gm; snprintf(hd, sizeof hd, "x-goog-api-key: %s", key); } memset(key, 0, sizeof key);
  busy = 1; nextAt = now + GAP; if (!ai_post("subtr", gm >= 0 ? url : NULL, gm >= 0 ? hd : NULL, body, 45000, on_answer, (void *)(uintptr_t)tok)) { busy = 0; unask(); } memset(hd, 0, sizeof hd); free(body); }
