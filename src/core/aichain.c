#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/* OUSWISFLIX: the AI chain (see aichain.h). */
#include "sbkeys.h"
#include "core/aichain.h"
#include "core/net.h"
#include "core/json.h"
#include "core/store.h"
#include "core/httpd.h"
#include "core/app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>

#ifndef SB_GROQ_BASE
#define SB_GROQ_BASE "https://api.groq.com"
#endif
#ifndef SB_OPENROUTER_BASE
#define SB_OPENROUTER_BASE "https://openrouter.ai"
#endif
#ifndef SB_DEEPSEEK_BASE
#define SB_DEEPSEEK_BASE "https://api.deepseek.com"
#endif

/* each one's models, the best for Arabic first; one that is gone (404) is left for the visit, one whose allowance is
   spent rests alone and the next takes the request. OpenRouter: free models only (":free", and its own free router) */
static const char *const GROQ_M[] = { "openai/gpt-oss-120b", "llama-3.3-70b-versatile", "openai/gpt-oss-20b" };
static const char *const OR_M[] = { "z-ai/glm-5.3:free", "nvidia/nemotron-3-ultra-550b-a55b:free", "openrouter/free" };
static const char *const DS_M[] = { "deepseek-v4-pro", "deepseek-flash", "deepseek-chat" };
typedef struct { const char *name, *base, *path, *check, *file; const char *const *m; int nm; } Prov;
static const Prov P[AI_NALT] = {
  { "groq", SB_GROQ_BASE, "/openai/v1/chat/completions", "/openai/v1/models", "groq.key", GROQ_M, 3 },
  { "openrouter", SB_OPENROUTER_BASE, "/api/v1/chat/completions", "/api/v1/key", "openrouter.key", OR_M, 3 },
  { "deepseek", SB_DEEPSEEK_BASE, "/chat/completions", "/models", "deepseek.key", DS_M, 3 } };
static double rest[AI_NALT], mrest[AI_NALT][4]; static unsigned char gone[AI_NALT][4];

/* ---- the keys ---- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_once_t once = PTHREAD_ONCE_INIT;
static char key[AI_NALT][224], builtin[AI_NALT][224], path[AI_NALT][600]; static unsigned gen;
static void strip_ws(const char *in, char *out, size_t cap) { size_t o = 0; for (; *in && o + 1 < cap; in++) if (!isspace((unsigned char)*in)) out[o++] = *in; out[o] = 0; }
static int key_ok(const char *k) { size_t n = strlen(k); if (n < 20 || n > 190) return 0; for (const char *p = k; *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return 0; return 1; }
static void unscramble(const unsigned char *s, const unsigned char *pad, int n, char *out, size_t cap) { size_t i = 0; for (; (int)i < n && i + 1 < cap; i++) out[i] = (char)(s[i] ^ pad[i % 32]); out[i] = 0; }
/* the server thread: a key is kept once its own service answers it */
static int key_from_phone(int w, const char *raw) {
  if (w < 0 || w >= AI_NALT) return 0; char k[220]; strip_ws(raw, k, sizeof k); if (!key_ok(k)) return 0;
  char url[300], hd[260]; snprintf(url, sizeof url, "%s%s", P[w].base, P[w].check); snprintf(hd, sizeof hd, "Authorization: Bearer %s", k);
  size_t len = 0; int st = 0; unsigned char *b = net_fetch_sync_hdr(url, hd, &len, &st, 15000); free(b); memset(hd, 0, sizeof hd);
  fprintf(stderr, "[ai] a %s key from the phone: %s\n", P[w].name, st == 200 ? "checked, kept" : "refused"); if (st != 200) { memset(k, 0, sizeof k); return 0; }
  FILE *f = fopen(path[w], "wb"); if (!f) return 0; int ok = fwrite(k, 1, strlen(k), f) == strlen(k); if (fclose(f) != 0) ok = 0; if (!ok) return 0;
  pthread_mutex_lock(&mu); snprintf(key[w], sizeof key[w], "%s", k); gen++; rest[w] = 0; pthread_mutex_unlock(&mu); memset(k, 0, sizeof k); return 1; }
static void init(void) {
#ifdef SBK_GROQ_API_KEY_LEN
  unscramble(SBK_GROQ_API_KEY, SBK_GROQ_API_KEY_PAD, SBK_GROQ_API_KEY_LEN, builtin[AI_GROQ], sizeof builtin[AI_GROQ]);
#endif
#ifdef SBK_OPENROUTER_API_KEY_LEN
  unscramble(SBK_OPENROUTER_API_KEY, SBK_OPENROUTER_API_KEY_PAD, SBK_OPENROUTER_API_KEY_LEN, builtin[AI_OPENROUTER], sizeof builtin[AI_OPENROUTER]);
#endif
  builtin[AI_DEEPSEEK][0] = 0; /* (paid: never in a build) */
  for (int w = 0; w < AI_NALT; w++) { if (!key_ok(builtin[w])) builtin[w][0] = 0; snprintf(path[w], sizeof path[w], "%s/%s", store_data_dir(), P[w].file);
    char own[220] = ""; FILE *f = fopen(path[w], "rb"); if (f) { char t[220]; size_t n = fread(t, 1, sizeof t - 1, f); t[n] = 0; fclose(f); strip_ws(t, own, sizeof own); }
    pthread_mutex_lock(&mu); snprintf(key[w], sizeof key[w], "%s", key_ok(own) ? own : builtin[w]); pthread_mutex_unlock(&mu); }
  httpd_set_aikey_handler(key_from_phone);
  char said[3][16]; for (int w = 0; w < AI_NALT; w++) snprintf(said[w], sizeof said[w], "%s", key[w][0] ? strcmp(key[w], builtin[w]) ? "your own" : "the app's" : "none");
  fprintf(stderr, "[ai] after Gemini: Groq key: %s; OpenRouter key: %s; DeepSeek key: %s\n", said[0], said[1], said[2]); }
void ai_init(void) { pthread_once(&once, init); }
static int get_key(int w, char *out, size_t cap) { pthread_mutex_lock(&mu); snprintf(out, cap, "%s", key[w]); pthread_mutex_unlock(&mu); return out[0] != 0; }
int ai_alt_any(void) { ai_init(); int a = 0; pthread_mutex_lock(&mu); for (int w = 0; w < AI_NALT; w++) a |= key[w][0] != 0; pthread_mutex_unlock(&mu); return a; }
static int model_now(int w, double now) { for (int m = 0; m < P[w].nm; m++) if (!gone[w][m] && now >= mrest[w][m]) return m; return -1; }
int ai_alt_ready(void) { ai_init(); double now = app_now(); for (int w = 0; w < AI_NALT; w++) { char k[224]; if (get_key(w, k, sizeof k) && now >= rest[w] && model_now(w, now) >= 0) { memset(k, 0, sizeof k); return 1; } memset(k, 0, sizeof k); } return 0; }
int ai_alt_own(int w) { ai_init(); if (w < 0 || w >= AI_NALT) return 0; pthread_mutex_lock(&mu); int o = key[w][0] && strcmp(key[w], builtin[w]) != 0; pthread_mutex_unlock(&mu); return o; }
int ai_alt_builtin(int w) { ai_init(); return w >= 0 && w < AI_NALT && builtin[w][0] != 0; }
void ai_alt_clear(int w) { ai_init(); if (w < 0 || w >= AI_NALT) return; remove(path[w]); pthread_mutex_lock(&mu); snprintf(key[w], sizeof key[w], "%s", builtin[w]); gen++; pthread_mutex_unlock(&mu); rest[w] = 0; }
unsigned ai_alt_generation(void) { pthread_mutex_lock(&mu); unsigned g = gen; pthread_mutex_unlock(&mu); return g; }

/* ---- one request through the chain ---- */
typedef struct { char who[24]; char *gbody, *oprompt, *osys; double temp; int maxTok, json, timeout; NetCb cb; void *ud;
  int gst; unsigned char *gresp; size_t glen; int w, m; char gfrom[24]; } Job;
static void job_free(Job *j) { if (!j) return; free(j->gbody); free(j->oprompt); free(j->osys); free(j->gresp); free(j); }
/* Gemini's request read once: its words (the system's apart), how warm, how long, and whether JSON is asked (its schema
   then written into the question: the others are given the same shape to answer in) */
static int read_request(Job *j) {
  cJSON *rq = cJSON_Parse(j->gbody); if (!rq) return 0; size_t cap = 256, n = 0; char *t = malloc(cap); if (!t) { cJSON_Delete(rq); return 0; } t[0] = 0;
  const cJSON *c; cJSON_ArrayForEach(c, cJSON_GetObjectItem(rq, "contents")) { const cJSON *p; cJSON_ArrayForEach(p, cJSON_GetObjectItem(c, "parts")) { const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(p, "text")); if (!s) continue;
      size_t L = strlen(s); if (n + L + 3 > cap) { cap = (n + L + 3) * 2; char *nt = realloc(t, cap); if (!nt) { free(t); cJSON_Delete(rq); return 0; } t = nt; } if (n) { memcpy(t + n, "\n\n", 2); n += 2; } memcpy(t + n, s, L); n += L; t[n] = 0; } }
  const cJSON *si = cJSON_GetObjectItem(rq, "systemInstruction"); if (!si) si = cJSON_GetObjectItem(rq, "system_instruction");
  const char *ss = si ? cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(si, "parts"), 0), "text")) : NULL; if (ss) j->osys = strdup(ss);
  const cJSON *gc = cJSON_GetObjectItem(rq, "generationConfig"); j->temp = cJSON_IsNumber(cJSON_GetObjectItem(gc, "temperature")) ? cJSON_GetObjectItem(gc, "temperature")->valuedouble : 0.3;
  j->maxTok = cJSON_IsNumber(cJSON_GetObjectItem(gc, "maxOutputTokens")) ? cJSON_GetObjectItem(gc, "maxOutputTokens")->valueint : 0;
  const char *mt = cJSON_GetStringValue(cJSON_GetObjectItem(gc, "responseMimeType")); j->json = mt && strstr(mt, "json") != NULL;
  if (j->json) { char *sc = cJSON_GetObjectItem(gc, "responseSchema") ? cJSON_PrintUnformatted(cJSON_GetObjectItem(gc, "responseSchema")) : NULL; size_t L = (sc ? strlen(sc) : 0) + 200;
    char *nt = realloc(t, n + L); if (nt) { t = nt; snprintf(t + n, L, "\n\nReply with valid JSON only: no code fences, no other words.%s%s", sc ? " Its shape (this JSON schema): " : "", sc ? sc : ""); } free(sc); }
  j->oprompt = t; cJSON_Delete(rq); return 1; }
/* the answer's text alone: no thinking, no code fences; JSON asked: from its first bracket to its last */
static char *answer_text(const char *s, int json) {
  if (!s) return NULL; const char *e = strstr(s, "</think>"); if (e) s = e + 8; while (*s && isspace((unsigned char)*s)) s++;
  char *t = strdup(s); if (!t) return NULL;
  if (json) { char *a = strpbrk(t, "[{"); if (a) { char close = *a == '[' ? ']' : '}'; char *b = strrchr(a, close); if (b) { b[1] = 0; memmove(t, a, strlen(a) + 1); } } }
  else if (!strncmp(t, "```", 3)) { char *nl = strchr(t, '\n'); char *end = nl ? strstr(nl, "```") : NULL; if (nl && end) { *end = 0; memmove(t, nl + 1, strlen(nl + 1) + 1); } }
  size_t L = strlen(t); while (L && isspace((unsigned char)t[L - 1])) t[--L] = 0; if (!L) { free(t); return NULL; } return t; }
/* Gemini's shape, so the caller reads it as it always did */
static char *gemini_shape(const char *text) {
  cJSON *r = cJSON_CreateObject(), *cs = cJSON_AddArrayToObject(r, "candidates"), *c = cJSON_CreateObject(), *ct = cJSON_AddObjectToObject(c, "content"), *ps = cJSON_AddArrayToObject(ct, "parts"), *p = cJSON_CreateObject();
  cJSON_AddItemToArray(cs, c); cJSON_AddItemToArray(ps, p); cJSON_AddStringToObject(p, "text", text); cJSON_AddStringToObject(ct, "role", "model"); cJSON_AddStringToObject(c, "finishReason", "STOP");
  char *s = cJSON_PrintUnformatted(r); cJSON_Delete(r); return s; }
static void finish(Job *j, int st, const unsigned char *b, size_t n) { NetCb cb = j->cb; void *ud = j->ud; job_free(j); if (cb) cb(st, b, n, ud); }
static void ask_next(Job *j);
static void on_alt(int st, const unsigned char *body, size_t len, void *ud) {
  Job *j = ud; int w = j->w, m = j->m; double now = app_now();
  if (st == 200) { cJSON *r = net_json(body); const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(r, "choices"), 0), "message"), "content"));
    char *t = answer_text(c, j->json); net_json_free(r);
    if (t) { char *g = gemini_shape(t); free(t);
      fprintf(stderr, "[ai] %s: answered by %s (%s)%s%s\n", j->who, P[w].name, P[w].m[m], j->gfrom[0] ? " after " : "", j->gfrom);
      if (g) { size_t gl = strlen(g); NetCb cb = j->cb; void *cud = j->ud; job_free(j); if (cb) cb(200, (const unsigned char *)g, gl, cud); free(g); return; } }
    fprintf(stderr, "[ai] %s: %s (%s): an empty answer\n", j->who, P[w].name, P[w].m[m]); mrest[w][m] = now + 60; ask_next(j); return; }
  fprintf(stderr, "[ai] %s: %s (%s): %d\n", j->who, P[w].name, P[w].m[m], st);
  if (st == 404) gone[w][m] = 1;                                                       /* that model is gone: the next */
  else if (st == 401 || st == 403 || st == 402) rest[w] = now + 3600;                 /* a key it refuses, or no credit left: that one rests */
  else if (st == 429) { int day = body && len && (memmem(body, len, "per day", 7) || memmem(body, len, "PerDay", 6) || memmem(body, len, "daily", 5)); mrest[w][m] = now + (day ? 3600 : 65); }
  else if (st == 400) mrest[w][m] = now + 600;                                         /* (a request it won't take: a while) */
  else mrest[w][m] = now + 30;                                                         /* busy, or no answer */
  ask_next(j); }
static void ask_next(Job *j) {
  double now = app_now();
  for (int w = 0; w < AI_NALT; w++) { char k[224]; if (!get_key(w, k, sizeof k) || now < rest[w]) continue; int m = model_now(w, now); if (m < 0) { memset(k, 0, sizeof k); continue; }
    if (!j->oprompt && !read_request(j)) { memset(k, 0, sizeof k); break; }
    cJSON *rq = cJSON_CreateObject(); cJSON_AddStringToObject(rq, "model", P[w].m[m]); cJSON *ms = cJSON_AddArrayToObject(rq, "messages");
    if (j->osys) { cJSON *s = cJSON_CreateObject(); cJSON_AddStringToObject(s, "role", "system"); cJSON_AddStringToObject(s, "content", j->osys); cJSON_AddItemToArray(ms, s); }
    cJSON *u = cJSON_CreateObject(); cJSON_AddStringToObject(u, "role", "user"); cJSON_AddStringToObject(u, "content", j->oprompt); cJSON_AddItemToArray(ms, u);
    cJSON_AddNumberToObject(rq, "temperature", j->temp); if (j->maxTok > 0) cJSON_AddNumberToObject(rq, "max_tokens", j->maxTok);
    if (w == AI_GROQ && !strncmp(P[w].m[m], "openai/gpt-oss", 14)) cJSON_AddStringToObject(rq, "reasoning_effort", "low"); /* (its thinking short: the TV waits) */
    char *body = cJSON_PrintUnformatted(rq); cJSON_Delete(rq); if (!body) { memset(k, 0, sizeof k); break; }
    char url[300], hd[260]; snprintf(url, sizeof url, "%s%s", P[w].base, P[w].path); snprintf(hd, sizeof hd, "Authorization: Bearer %s", k); memset(k, 0, sizeof k);
    j->w = w; j->m = m; unsigned id = net_post_hdr_t(url, body, "application/json", hd, j->timeout, on_alt, j); memset(hd, 0, sizeof hd); free(body);
    if (id) return; mrest[w][m] = now + 30; }
  /* none of the others could take it: Gemini's own failure back to the caller (it rests its model, or waits) */
  if (j->gfrom[0] || j->gst) fprintf(stderr, "[ai] %s: none of the others answered\n", j->who);
  int st = j->gst ? j->gst : 503; unsigned char *b = j->gresp; size_t n = j->glen; j->gresp = NULL; finish(j, st, b, n); free(b); }
/* Gemini's answer: one with text goes back as it is; a refusal, a spent allowance, a key it won't take, no answer in
   time: the others, the same request */
static void on_gemini(int st, const unsigned char *body, size_t len, void *ud) {
  Job *j = ud;
  if (st == 200) { cJSON *r = net_json(body); const cJSON *c = cJSON_GetArrayItem(cJSON_GetObjectItem(r, "candidates"), 0); int text = 0; const cJSON *p;
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(cJSON_GetObjectItem(c, "content"), "parts")) { const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(p, "text")); if (s && *s && !cJSON_IsTrue(cJSON_GetObjectItem(p, "thought"))) text = 1; }
    net_json_free(r); if (text || !ai_alt_ready()) { finish(j, st, body, len); return; }
    snprintf(j->gfrom, sizeof j->gfrom, "Gemini refused"); }
  else if (st == 404 || !ai_alt_ready()) { finish(j, st, body, len); return; }           /* (a model gone: the caller asks its next one) */
  else snprintf(j->gfrom, sizeof j->gfrom, "Gemini %d", st);
  j->gst = st == 200 ? 503 : st; if (body && len) { j->gresp = malloc(len + 1); if (j->gresp) { memcpy(j->gresp, body, len); j->gresp[len] = 0; j->glen = len; } }
  ask_next(j); }
unsigned ai_post(const char *who, const char *geminiUrl, const char *geminiHdr, const char *geminiBody, int timeoutMs, NetCb cb, void *ud) {
  ai_init(); if (!geminiBody) return 0; Job *j = calloc(1, sizeof *j); if (!j) return 0; j->gbody = strdup(geminiBody); if (!j->gbody) { free(j); return 0; }
  snprintf(j->who, sizeof j->who, "%s", who ? who : "?"); j->timeout = timeoutMs > 0 ? timeoutMs : 30000; j->cb = cb; j->ud = ud;
  if (geminiUrl && geminiHdr) { unsigned id = net_post_hdr_t(geminiUrl, geminiBody, "application/json", geminiHdr, timeoutMs, on_gemini, j); if (id) return id; snprintf(j->gfrom, sizeof j->gfrom, "Gemini not asked"); }
  if (!ai_alt_ready()) { job_free(j); return 0; }
  ask_next(j); return 1; }
int ai_key_try(int which, const char *raw) { ai_init(); return key_from_phone(which, raw); } /* OUSWISFLIX: the phone's own Keys page (blocking: a worker thread) */
