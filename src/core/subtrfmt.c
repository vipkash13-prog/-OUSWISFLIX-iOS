/* OUSWISFLIX: the plain parts of the subtitles' machine translation into Arabic (see subtrfmt.h) */
#include "core/subtrfmt.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

int subtrfmt_has_arabic(const char *s) { for (const unsigned char *p = (const unsigned char *)s; p && *p; p++) if (*p >= 0xd8 && *p <= 0xdb) return 1; return 0; }
int subtrfmt_worth(const char *t) { for (const unsigned char *p = (const unsigned char *)t; p && *p; p++) if (isalpha(*p) || (*p >= 0xc3 && *p != 0xe2 && *p < 0xf0)) return 1; return 0; } /* (ASCII letters, or a letter of another script: not Latin-1's signs (0xc2) nor the punctuation and symbols (0xe2: ♪, …)) */

char *subtrfmt_clean(const char *t) {
  size_t n = t ? strlen(t) : 0; char *o = malloc(n + 1); if (!o) return NULL; size_t k = 0; int tag = 0, br = 0, sp = 0;
  for (size_t i = 0; i < n; i++) { char c = t[i];
    if (c == '<') { tag = 1; continue; } if (tag) { if (c == '>') tag = 0; continue; }
    if (c == '{') { br = 1; continue; } if (br) { if (c == '}') br = 0; continue; }
    if (c == '\\' && i + 1 < n && (t[i + 1] == 'N' || t[i + 1] == 'n')) { c = '\n'; i++; } /* (SubStation's line break) */
    if (c == '\r') continue;
    if (c == '\n') { while (k && o[k - 1] == ' ') k--; if (k && o[k - 1] != '\n') o[k++] = '\n'; sp = 0; continue; }
    if (c == ' ' || c == '\t') { if (k && o[k - 1] != '\n') sp = 1; continue; }
    if (sp) { o[k++] = ' '; sp = 0; } o[k++] = c; }
  while (k && (o[k - 1] == '\n' || o[k - 1] == ' ')) k--;
  o[k] = 0; return o; }

char *subtrfmt_request(const char *const *lines, int n) {
  cJSON *arr = cJSON_CreateArray(); if (!arr) return NULL;
  for (int i = 0; i < n; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(lines[i] ? lines[i] : ""));
  char *list = cJSON_PrintUnformatted(arr); cJSON_Delete(arr); if (!list) return NULL;
  size_t cap = strlen(list) + 1200; char *pr = malloc(cap); if (!pr) { free(list); return NULL; }
  snprintf(pr, cap, "You translate film, TV and anime subtitles into Arabic for Arabic viewers: natural, clear Modern Standard Arabic, as Arabic streaming services subtitle. "
    "Below is a JSON array of %d subtitle lines, in the order they are spoken. Reply with a JSON array of exactly %d strings: the Arabic translation of each line, one for one and in the same order. "
    "Never merge, split, skip or reorder lines, and add no notes. Keep a line break (\\n) inside a line where the original has one. Keep people's and places' names, written in Arabic letters as Arabic viewers know them. "
    "A line that is only a sound or music mark stays as it is.\n\n%s", n, n, list);
  free(list);
  cJSON *rq = cJSON_CreateObject(), *cs = cJSON_AddArrayToObject(rq, "contents"), *c = cJSON_CreateObject(), *ps = cJSON_AddArrayToObject(c, "parts"), *p = cJSON_CreateObject();
  cJSON_AddItemToArray(cs, c); cJSON_AddItemToArray(ps, p); cJSON_AddStringToObject(p, "text", pr); free(pr);
  cJSON *gc = cJSON_AddObjectToObject(rq, "generationConfig"); cJSON_AddNumberToObject(gc, "temperature", 0.2); cJSON_AddStringToObject(gc, "responseMimeType", "application/json");
  cJSON *sc = cJSON_AddObjectToObject(gc, "responseSchema"); cJSON_AddStringToObject(sc, "type", "ARRAY"); cJSON_AddStringToObject(cJSON_AddObjectToObject(sc, "items"), "type", "STRING");
  char *body = cJSON_PrintUnformatted(rq); cJSON_Delete(rq); return body; }

int subtrfmt_answer(const char *body, size_t len, const char *const *lines, int n, char **out) {
  if (!body || !len || n <= 0) return -1;
  cJSON *j = cJSON_ParseWithLength(body, len); if (!j) return -1;
  const cJSON *c = cJSON_GetArrayItem(cJSON_GetObjectItem(j, "candidates"), 0), *ps = cJSON_GetObjectItem(cJSON_GetObjectItem(c, "content"), "parts");
  size_t tl = 0; for (int i = 0; i < cJSON_GetArraySize(ps); i++) { const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(ps, i), "text")); if (s) tl += strlen(s); }
  char *txt = malloc(tl + 1); if (!txt) { cJSON_Delete(j); return -1; } txt[0] = 0;
  for (int i = 0; i < cJSON_GetArraySize(ps); i++) { const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(ps, i), "text")); if (s) strcat(txt, s); } /* (an answer may come in several parts) */
  cJSON_Delete(j);
  char *a = txt; while (*a && *a != '[') a++; /* (a stray word or a ```json fence before the list) */
  char *e = a + strlen(a); while (e > a && e[-1] != ']') e--;
  cJSON *arr = e > a ? cJSON_ParseWithLength(a, (size_t)(e - a)) : NULL; free(txt);
  if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != n) { cJSON_Delete(arr); return -1; }
  int ok = 1; for (int i = 0; i < n; i++) out[i] = NULL;
  for (int i = 0; i < n && ok; i++) { const char *s = cJSON_GetStringValue(cJSON_GetArrayItem(arr, i)); if (!s) { ok = 0; break; }
    char *cl = subtrfmt_clean(s); if (!cl) { ok = 0; break; }
    if (!*cl && subtrfmt_worth(lines[i])) { free(cl); ok = 0; break; }                                       /* (an empty line for words) */
    if (subtrfmt_worth(lines[i]) && !subtrfmt_has_arabic(cl) && !subtrfmt_has_arabic(lines[i])) { /* (words that came back untranslated: a name alone may) */
      int letters = 0; for (const char *q = lines[i]; *q; q++) if (isalpha((unsigned char)*q)) letters++;
      if (letters > 12) { free(cl); ok = 0; break; } }
    out[i] = cl; }
  cJSON_Delete(arr);
  if (!ok) { for (int i = 0; i < n; i++) { free(out[i]); out[i] = NULL; } return -1; }
  return n; }

char *subtrfmt_line(int idx, const char *text) {
  size_t n = strlen(text); char *o = malloc(n * 2 + 24); if (!o) return NULL; int k = sprintf(o, "%d\t", idx);
  for (const char *p = text; *p; p++) { if (*p == '\n') { o[k++] = '\\'; o[k++] = 'n'; } else if (*p == '\\') { o[k++] = '\\'; o[k++] = '\\'; } else if (*p != '\r') o[k++] = *p; }
  o[k++] = '\n'; o[k] = 0; return o; }

int subtrfmt_parse(const char *f, size_t len, void (*put)(int idx, char *text, void *ud), void *ud) {
  int got = 0; size_t i = 0;
  while (i < len) { size_t s = i; while (i < len && f[i] != '\n') i++; size_t e = i; i++;
    size_t t = s; int idx = 0, dig = 0; while (t < e && isdigit((unsigned char)f[t])) { idx = idx * 10 + (f[t] - '0'); t++; dig++; if (idx > 10000000) break; }
    if (!dig || t >= e || f[t] != '\t') continue;
    t++;
    char *o = malloc(e - t + 1); if (!o) break; size_t k = 0;
    for (size_t q = t; q < e; q++) { if (f[q] == '\\' && q + 1 < e) { q++; o[k++] = f[q] == 'n' ? '\n' : f[q]; } else o[k++] = f[q]; }
    o[k] = 0; if (!k) { free(o); continue; } put(idx, o, ud); got++; }
  return got; }
