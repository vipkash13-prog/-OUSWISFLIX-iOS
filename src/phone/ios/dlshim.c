/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* The libraries the app asks for by name (see dlshim.h), answered from the ones linked into it; the torrent engine
   from the app's Frameworks folder. A library left out of a build (tools/ios/build.sh says which) answers "not
   there", and the app does what it does without it. */
#include <stddef.h>
#include <string.h>
#include <curl/curl.h>
#include <stdint.h>
extern int _NSGetExecutablePath(char *buf, uint32_t *bufsize);
#undef dlopen
#undef dlsym
#undef dlclose
extern void *sys_dlopen(const char *path, int mode) __asm("_dlopen");
extern void *sys_dlsym(void *handle, const char *symbol) __asm("_dlsym");
extern int sys_dlclose(void *handle) __asm("_dlclose");
typedef struct { const char *name; void *fn; } Sym;
#define S(f) { #f, (void *)(size_t)&f }
static const Sym CURL_T[] = { S(curl_easy_init), S(curl_easy_setopt), S(curl_easy_perform), S(curl_easy_getinfo), S(curl_easy_cleanup), S(curl_easy_reset), S(curl_slist_append), S(curl_slist_free_all),
  S(curl_global_init), S(curl_share_init), S(curl_share_setopt), S(curl_version_info), S(curl_ws_send), S(curl_ws_recv), S(curl_easy_strerror), S(curl_easy_pause), S(curl_easy_duphandle), { NULL, NULL } };
#ifdef SB_HAVE_PREV
extern const void *sbd_prev_get(void); extern const void *sbd_get(void); extern const void *sbd_sub_get(void); /* (one library: the seek previews' decoders, the player's converter and the picture subtitles' decoders, tools/dts/sbdts.c) */
static const Sym PREV_T[] = { S(sbd_prev_get), S(sbd_get), S(sbd_sub_get), { NULL, NULL } };
#endif
#ifdef SB_HAVE_DL
extern const void *sbdl_get(void);
static const Sym DL_T[] = { S(sbdl_get), { NULL, NULL } };
#endif
static const Sym *const ALL[] = { CURL_T,
#ifdef SB_HAVE_PREV
  PREV_T,
#endif
#ifdef SB_HAVE_DL
  DL_T,
#endif
};
#define NALL (sizeof ALL / sizeof ALL[0])
static void *find(const Sym *t, const char *n) { for (; t->name; t++) if (!strcmp(t->name, n)) return t->fn; return NULL; }
void *sb_ios_dlopen(const char *path, int mode) {
  if (!path) return sys_dlopen(path, mode);
  if (strstr(path, "libcurl")) return (void *)CURL_T;
  if (strstr(path, "libsbengine")) { /* the torrent engine: a library of its own inside the app (its C++ runtime inside it), as on Android */
    char p[1400]; uint32_t n = sizeof p - 64; if (_NSGetExecutablePath(p, &n)) return NULL; char *sl = strrchr(p, '/'); if (!sl) return NULL;
    strcpy(sl, "/Frameworks/sbengine.framework/sbengine"); return sys_dlopen(p, mode); }
  if (strstr(path, "libsbprev") || strstr(path, "libsbdts")) {
#ifdef SB_HAVE_PREV
    return (void *)PREV_T;
#else
    return NULL;
#endif
  }
  if (strstr(path, "libsbdl")) {
#ifdef SB_HAVE_DL
    return (void *)DL_T;
#else
    return NULL;
#endif
  }
  return sys_dlopen(path, mode);
}
void *sb_ios_dlsym(void *handle, const char *symbol) {
  if (!symbol) return NULL;
  for (unsigned i = 0; i < NALL; i++) if (handle == (void *)ALL[i]) return find(ALL[i], symbol);
  for (unsigned i = 0; i < NALL; i++) { void *f = find(ALL[i], symbol); if (f) return f; } /* (asked of "everything loaded": the built-in ones first) */
  return sys_dlsym(handle, symbol);
}
int sb_ios_dlclose(void *handle) { for (unsigned i = 0; i < NALL; i++) if (handle == (void *)ALL[i]) return 0; return sys_dlclose(handle); }
