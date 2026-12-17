/* tests/ioscrash: the iPhone's crash record (src/phone/ios/ios_crash.m) as the Mac writes it (Darwin too, arm64), with
   the real kept log (core/applog.c) and the real reader (core/crashrep.c, included here for its own parts). Each case
   runs in a child that dies of it: a bad write (SIGSEGV: the log's handler writes the signal line, the iOS one the
   rest), a trap (SIGTRAP: the iOS handler alone) and an Objective-C exception nobody caught (then the runtime's abort).
   The next start must find the record, name it by the app's own code, give the network and what played, keep its
   addresses through the scrub and seal it. Also: a session ended with its exit line (no report, nothing said) and one
   killed (no exit line: said at the next start). Nothing is sent: every network call aborts. tests/ioscrash/run.sh */
#include "core/crashrep.c"
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
extern void ios_crash_start(const char *dataDir);
extern void throw_objc(void);

/* what the rest of the app gives these files */
Uint32 SDL_GetTicks(void) { return 100000; }
void SDL_Delay(Uint32 ms) { usleep(ms * 1000); }
void plat_thread_background(int nice) { (void)nice; } /* (the reports' sending thread, since SHARE 56) */

/* (Share logs lists the addons since SHARE 40: none here) */
cJSON *sb_addons(void) { return NULL; } int sb_addon_on(const cJSON *a) { (void)a; return 0; } const char *sb_host_class(const char *u) { (void)u; return "hosted"; }
int net_post_sync(const char *url, const char *const *h, const void *b, size_t n, int t) { (void)url; (void)h; (void)b; (void)n; (void)t; printf("FAIL: something was sent\n"); abort(); }
unsigned net_send(const char *m, const char *u, const char *h, const void *b, size_t n, int t, NetCb cb, void *ud) { (void)m; (void)u; (void)h; (void)b; (void)n; (void)t; (void)cb; (void)ud; printf("FAIL: something was sent\n"); abort(); }
int net_init(const char *ca) { (void)ca; return 0; }
const char *store_get(const char *k, const char *d) { (void)k; return d; }
void store_set(const char *k, const char *v) { (void)k; (void)v; }
const char *update_current(void) { return "1.2.0"; }
const char *i18n_lang(void) { return "en"; }
const char *plat_device_name(void) { return "iOS 17.4 iPhone"; }
const char *plat_asset_dir(void) { return "."; }
unsigned long plat_luna_subscribe(const char *u, const char *p, PlatLunaCb cb, void *ud) { (void)u; (void)p; (void)cb; (void)ud; return 0; }
int sb_signed_in(void) { return 0; }
int scrobble_state(void) { return 0; }
const char *ios_form(void) { return "phone"; }

static int *volatile bad = (int *)8;
__attribute__((noinline)) void crash_here(void) { *bad = 1; }
__attribute__((noinline)) void trap_here(void) { __builtin_trap(); }
__attribute__((noinline, disable_tail_calls)) static void via(void (*f)(void), int n) { if (n) via(f, n - 1); else f(); } /* (a few calls deep: a stack to walk) */
static void session(const char *dir) { ios_crash_start(dir); applog_start(dir); }
static void before(void) { /* a session's lines as the app writes them, through the log's thread (time-stamped) */
  fprintf(stderr, "[start] 16384 MB of RAM\n[ctx] net wifi, online\n[mem] app 212 MB \xc2\xb7 TV free 900 MB \xc2\xb7 home\n[ctx] playing film \xc2\xb7 mkv \xc2\xb7 HDR10 / EAC3 \xc2\xb7 torrent\n"); usleep(400000); }

static int fails;
static void ok(int c, const char *what) { if (!c) { fails++; printf("FAIL %s\n", what); } else printf("ok   %s\n", what); }
static char *file(const char *dir, const char *name) { char p[1200]; snprintf(p, sizeof p, "%s/%s", dir, name); return read_file(p, NULL); }
static void check_crash(const char *d, int signo, int objc) {
  session(d);
  char *t = file(d, "crash/pending.txt"); ok(t != NULL, "the next start kept the crash for a report"); if (!t) return;
  pthread_mutex_lock(&mu); ok(meta_load(), "its meta"); pthread_mutex_unlock(&mu);
  char want[40]; snprintf(want, sizeof want, "[crash] signal %d\n", signo); const char *r = strstr(t, want); ok(r != NULL, want);
  printf("---- the record, as kept\n%s----\n", r ? r : t);
  ok(r && strstr(r, "\n[crash] version 1.2.0 build ") && strstr(r, " addr 0x") && strstr(r, " pc 0x") && strstr(r, " lr 0x"), "the version line, right after it");
  const char *st = r ? strstr(r, "[crash] stack 0x") : NULL; int n = 0; for (const char *q = st; q && *q && *q != '\n'; q++) n += *q == 'x'; ok(n >= 3, "three calls or more on the stack");
  ok(r && strstr(r, "\n[crash] map ") && strstr(r, " r-xp 0 00:00 0 StremioOrigin uuid ") && strstr(r, " slide "), "the program's map line (range, UUID, slide)");
  ok(r && strstr(r, "\n[crash] end"), "the end line");
  if (objc) { ok(strstr(t, "[crash] objc SBTestException\n") != NULL, "the exception's name"); ok(strstr(t, "[objc] reason: bad link") != NULL, "its reason"); }
  ok(!strncmp(sig, "StremioOrigin+0x", 16), "named by the app's own code"); printf("SIG %s\n", sig);
  char ctx[600]; crash_context(t, ctx, sizeof ctx); printf("---- the report's context\n%s----\n", ctx);
  ok(strstr(ctx, "network wifi, online") != NULL, "the network in its context"); ok(strstr(ctx, "playing film") != NULL, "what played"); ok(strstr(ctx, "screen home") != NULL, "the screen");
  char *s = logscrub_share(t); const char *m = strstr(t, "[crash] map "); size_t ml = m ? strcspn(m, "\n") : 0;
  ok(s && m && strstr(s, m) && memmem(s, strlen(s), m, ml), "the scrub keeps the map line whole"); ok(s && st && memmem(s, strlen(s), st, strcspn(st, "\n")), "and the stack");
  if (objc) ok(s && !strstr(s, "secret") && !strstr(s, "0123456789abcdef0123"), "the reason's link and key scrubbed");
  free(s);
  char code[5]; char *body = make_body(code); ok(body && strlen(body) > 176, "sealed as a report"); free(body); free(t); }
static void check_clean(const char *d, int killed) { /* killed: 1 in front while a film played (since LG's d7fc6d64: kept for a report, a kill the system did not explain), 2 after "[life] behind" (Home, swiped away: never a report) */
  session(d); fflush(stderr); usleep(400000);
  char *p = file(d, "crash/pending.meta"); ok(p == NULL, killed == 1 ? "a kill while playing in front, memory not low: no report (since SHARE 42 a kill needs low memory)" : "no report"); free(p);
  char *t = file(d, "applog.log"); ok(t && (strstr(t, "ended without its exit line or a crash record: iOS ended it") != NULL) == (killed != 0), killed ? "the next start says iOS ended it" : "nothing said at the next start"); /* (out of sight too: said, but no report) */ free(t); }
void applog_line(const char *l);

static int child(const char *self, const char *mode, const char *dir) {
  pid_t pid; char *av[] = { (char *)self, (char *)mode, (char *)dir, NULL }; if (posix_spawn(&pid, self, NULL, NULL, av, environ)) return -1;
  if (!strcmp(mode, "killed") || !strcmp(mode, "behind")) { usleep(900000); kill(pid, SIGKILL); }
  int st = 0; waitpid(pid, &st, 0); return WIFSIGNALED(st) ? WTERMSIG(st) : 1000 + WEXITSTATUS(st); }
int main(int argc, char **argv) {
  if (argc == 3) { const char *m = argv[1], *d = argv[2];
    if (!strcmp(m, "segv")) { session(d); before(); via(crash_here, 3); }
    if (!strcmp(m, "trap")) { session(d); before(); via(trap_here, 3); }
    if (!strcmp(m, "objc")) { session(d); before(); via(throw_objc, 3); }
    if (!strcmp(m, "exit")) { session(d); before(); fprintf(stderr, "[exit] after 3 frames\n"); exit(0); }
    if (!strcmp(m, "killed")) { session(d); before(); for (;;) pause(); }
    if (!strcmp(m, "behind")) { session(d); before(); applog_line("[life] behind (out of sight)"); for (;;) pause(); } /* (as main.c's bg_watch writes it when iOS sends the app behind) */
    if (!strncmp(m, "check-", 6)) { setvbuf(stdout, NULL, _IONBF, 0);
      if (!strcmp(m, "check-segv")) check_crash(d, SIGSEGV, 0); else if (!strcmp(m, "check-trap")) check_crash(d, SIGTRAP, 0); else if (!strcmp(m, "check-objc")) check_crash(d, SIGABRT, 1);
      else check_clean(d, !strcmp(m, "check-killed") ? 1 : !strcmp(m, "check-behind") ? 2 : 0);
      return fails ? 1 : 0; }
    return 2; }
  const char *cases[6] = { "segv", "trap", "objc", "exit", "killed", "behind" }; const int dies[6] = { SIGSEGV, SIGTRAP, SIGABRT, 1000, SIGKILL, SIGKILL };
  for (int i = 0; i < 6; i++) { char d[1100]; snprintf(d, sizeof d, "%s/sbioscrash.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp"); if (!mkdtemp(d)) return 1;
    printf("== %s\n", cases[i]); int got = child(argv[0], cases[i], d);
    if (got != dies[i]) { fails++; printf("FAIL the child ended with %d, not %d\n", got, dies[i]); } else printf("ok   the child ended as it should (%d)\n", got);
    char m[16]; snprintf(m, sizeof m, "check-%s", cases[i]); if (child(argv[0], m, d) != 1000) { fails++; printf("FAIL %s\n", m); } }
  printf(fails ? "%d failed\n" : "all ok\n", fails); return fails ? 1 : 0; }
