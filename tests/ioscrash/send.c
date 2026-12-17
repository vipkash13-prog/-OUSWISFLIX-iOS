/* tests/ioscrash/send.c: the iPhone's crash report and one Share logs, built as the iPhone build makes them, captured.
   A child crashes (SIGSEGV, as tests/ioscrash/test.c's "segv"); the next start finds its record and, with crash reports
   agreed to, sends the report (to <relay>/r); then the viewer shares the logs with a reason (to <relay>/l). The network
   calls send nothing: each request's path (after the placeholder address in inc-send/sbkeys.h), headers and body go to
   files in $SB_SEND_OUT, and the call answers 200. The text before it is sealed goes there too (plain-N.txt), to be
   read before anything leaves. tests/ioscrash/send.sh builds it, and with --send posts the captured requests once. */
#include "core/crashrep.c"
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
extern void ios_crash_start(const char *dataDir);
extern char *logseal_seal_real(const char *code, const unsigned char devPub[65], const char *text, size_t len);

static const char *outDir(void) { const char *o = getenv("SB_SEND_OUT"); return o && *o ? o : "."; }
static void put(const char *name, const void *b, size_t n) { char p[1200]; snprintf(p, sizeof p, "%s/%s", outDir(), name); FILE *f = fopen(p, "wb"); if (!f) { printf("FAIL cannot write %s\n", p); abort(); } fwrite(b, 1, n, f); fclose(f); }
static int nseal, ncap;
/* the text as it is sealed: kept to be read, then sealed by the real code */
char *logseal_seal(const char *code, const unsigned char devPub[65], const char *text, size_t len) {
  char nm[32]; snprintf(nm, sizeof nm, "plain-%d.txt", ++nseal); put(nm, text, len); return logseal_seal_real(code, devPub, text, len); }

/* what the rest of the app gives these files */
static Uint32 ticks = 100000;
Uint32 SDL_GetTicks(void) { return ticks; }
void SDL_Delay(Uint32 ms) { usleep(ms * 1000); }

/* (Share logs lists the addons since SHARE 40: none here) */
cJSON *sb_addons(void) { return NULL; } int sb_addon_on(const cJSON *a) { (void)a; return 0; } const char *sb_host_class(const char *u) { (void)u; return "hosted"; }
int net_post_sync(const char *url, const char *const *h, const void *b, size_t n, int t) { (void)t;
  const char *base = "https://relay.placeholder.invalid"; size_t bl = strlen(base);
  if (strncmp(url, base, bl)) { printf("FAIL a request to an address that is not the placeholder\n"); abort(); }
  const char *path = url + bl; char tag[8]; snprintf(tag, sizeof tag, "%s", path[0] == '/' && path[1] ? path + 1 : "x");
  char nm[64], hd[4096]; size_t k = 0; int nh = 0; hd[0] = 0; for (int i = 0; h && h[i]; i++, nh++) k += (size_t)snprintf(hd + k, sizeof hd - k, "%s\n", h[i]);
  snprintf(nm, sizeof nm, "req-%s.path", tag); put(nm, path, strlen(path));
  snprintf(nm, sizeof nm, "req-%s.hdr", tag); put(nm, hd, k);
  snprintf(nm, sizeof nm, "req-%s.body", tag); put(nm, b, n);
  ncap++; printf("captured POST %s: %d header lines, %zu bytes\n", path, nh, n); return 200; }
unsigned net_send(const char *m, const char *u, const char *h, const void *b, size_t n, int t, NetCb cb, void *ud) { (void)m; (void)h; (void)b; (void)n; (void)t;
  printf("FAIL the old way was taken (net_send %s)\n", u); put("req-netsend.txt", u, strlen(u)); if (cb) cb(0, (const unsigned char *)"", 0, ud); return 1; }
int net_init(const char *ca) { (void)ca; return 0; }
const char *store_get(const char *k, const char *d) { if (!strcmp(k, "crashReports")) return "true"; return d; } /* (crash reports agreed to) */
void store_set(const char *k, const char *v) { (void)k; (void)v; }
const char *update_current(void) { return "1.2.0"; }
const char *i18n_lang(void) { return "en"; }
const char *plat_device_name(void) { return "iOS 17.4 iPhone"; } /* (src/phone/ios/plat_phone_ios.m's form: system, version, kind) */
const char *plat_asset_dir(void) { return "."; }
unsigned long plat_luna_subscribe(const char *u, const char *p, PlatLunaCb cb, void *ud) { (void)u; (void)p; (void)cb; (void)ud; return 0; }
int sb_signed_in(void) { return 0; } /* (sign-in blocked) */
int scrobble_state(void) { return 0; }
const char *ios_form(void) { return "phone"; }

static int *volatile bad = (int *)8;
__attribute__((noinline)) void crash_here(void) { *bad = 1; }
__attribute__((noinline, disable_tail_calls)) static void via(void (*f)(void), int n) { if (n) via(f, n - 1); else f(); }
static void session(const char *dir) { ios_crash_start(dir); applog_start(dir); }
static void before(void) {
  fprintf(stderr, "[start] 16384 MB of RAM\n[ctx] net wifi, online\n[mem] app 212 MB \xc2\xb7 TV free 900 MB \xc2\xb7 home\n[ctx] playing film \xc2\xb7 mkv \xc2\xb7 HDR10 / EAC3 \xc2\xb7 torrent\n"); usleep(400000); }

static int fails;
static void ok(int c, const char *what) { if (!c) { fails++; printf("FAIL %s\n", what); } else printf("ok   %s\n", what); }
static void next_start(const char *d) {
  session(d); fflush(stderr); usleep(300000);
  ok(pending(), "the next start kept the crash for a report");
  crashrep_start(); /* (a crash at its start: sent before the window) */
  if (!done) { ticks += 10000; crashrep_tick(); } /* (else once the app runs) */
  for (int i = 0; i < 200 && !done; i++) usleep(20000);
  ok(done && !pending(), "the report was sent and dropped");
  int had = ncap; usleep(1500000); /* (a moment in the app, then Share logs) */
  fprintf(stderr, "[ui] settings\n"); applog_share_about("other", "settings"); ok(applog_share_start(), "Share logs started");
  char o[16] = ""; int st = 0; for (int i = 0; i < 500 && !(st = applog_share_state(o, sizeof o)); i++) usleep(20000);
  ok(st == 1 && strlen(o) == 4 && ncap == had + 1, "Share logs went to the relay"); printf("SHARE CODE %s\n", o);
  fflush(stderr); usleep(400000); }

static int child(const char *self, const char *mode, const char *dir) {
  pid_t pid; char *av[] = { (char *)self, (char *)mode, (char *)dir, NULL }; if (posix_spawn(&pid, self, NULL, NULL, av, environ)) return -1;
  int st = 0; waitpid(pid, &st, 0); return WIFSIGNALED(st) ? WTERMSIG(st) : 1000 + WEXITSTATUS(st); }
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc == 3 && !strcmp(argv[1], "segv")) { session(argv[2]); before(); via(crash_here, 3); return 2; }
  if (argc == 3 && !strcmp(argv[1], "next")) { next_start(argv[2]); return fails ? 1 : 0; }
  if (argc != 2) { fprintf(stderr, "usage: %s <data dir>\n", argv[0]); return 2; }
  int got = child(argv[0], "segv", argv[1]); ok(got == SIGSEGV, "the child crashed (SIGSEGV)");
  ok(child(argv[0], "next", argv[1]) == 1000, "the next start: the report and Share logs");
  printf(fails ? "%d failed\n" : "all ok\n", fails); return fails ? 1 : 0; }
