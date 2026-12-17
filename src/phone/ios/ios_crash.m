/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* A crash's own record in the kept log, as LG and Android write theirs (core/applog.c keeps the log; core/crashrep.c
   finds the record at the next start and sends it once the viewer agrees; Share logs shows it):
     [crash] signal N                     (applog's own handler writes it for SEGV, BUS, ILL, ABRT, FPE; this one for TRAP)
     [crash] version V build B addr A pc P lr L
     [crash] stack R1 R2 ...              (the return addresses, walked along the frame pointers)
     [crash] map LO-HI r-xp 0 00:00 0 NAME uuid U slide S   (each of the app's own programs: atos -o NAME -l 0xLO R1 ...)
     [crash] end
   then the default handler and the signal again, so iOS writes its own report too. An Objective-C exception nobody
   caught: "[crash] objc <name>", "[objc] reason ..." and its calls, then the runtime's abort and its record. In the handler only
   write(2): every line it needs was made at start or as each program loaded. B is the first 12 of the app's UUID
   (tools/ios/build.sh writes the whole UUID as the build's id: Share logs and the reports' X-SB-Build say the same). */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <sys/ucontext.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#ifndef SB_VERSION
#define SB_VERSION "?"
#endif

static char logPath[1200]; static struct sigaction oldAct[6]; static const int SIGS[6] = { SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGFPE, SIGTRAP };
static char maps[6144]; static volatile size_t mapsLen; static char buildHex[13] = "?"; /* "map ..." lines, one per program of the app's own, made as each loads */
static pthread_mutex_t mapMu = PTHREAD_MUTEX_INITIALIZER;
static NSUncaughtExceptionHandler *oldExc;

/* each program as it loads (the torrent engine comes later, opened by name): its code's range, UUID and slide. The
   app and what it carries (.app/: libVLC, the engine); the system's own are named by the system in its report */
static void on_image(const struct mach_header *mh, intptr_t slide) {
  Dl_info di; if (!mh || mh->magic != MH_MAGIC_64 || !dladdr(mh, &di) || !di.dli_fname) return;
  const char *nm = di.dli_fname, *app = strstr(nm, ".app/"); int main = mh == _dyld_get_image_header(0); if (!app && !main) return;
  const struct load_command *lc = (const void *)((const struct mach_header_64 *)mh + 1); unsigned long size = 0; const uint8_t *uu = NULL;
  for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
    if (lc->cmd == LC_SEGMENT_64 && !strcmp(((const struct segment_command_64 *)lc)->segname, "__TEXT")) size = (unsigned long)((const struct segment_command_64 *)lc)->vmsize;
    else if (lc->cmd == LC_UUID) uu = ((const struct uuid_command *)lc)->uuid; }
  char u[40] = "?"; if (uu) snprintf(u, sizeof u, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", uu[0], uu[1], uu[2], uu[3], uu[4], uu[5], uu[6], uu[7], uu[8], uu[9], uu[10], uu[11], uu[12], uu[13], uu[14], uu[15]);
  const char *base = app ? app + 5 : strrchr(nm, '/') ? strrchr(nm, '/') + 1 : nm; char l[600];
  int n = snprintf(l, sizeof l, "map %lx-%lx r-xp 0 00:00 0 %s uuid %s slide %lx\n", (unsigned long)mh, (unsigned long)mh + size, base, u, (unsigned long)slide);
  pthread_mutex_lock(&mapMu);
  if (main && uu) snprintf(buildHex, sizeof buildHex, "%02x%02x%02x%02x%02x%02x", uu[0], uu[1], uu[2], uu[3], uu[4], uu[5]);
  if (n > 0 && strchr(base, ' ') == NULL && mapsLen + (size_t)n < sizeof maps) { memcpy(maps + mapsLen, l, (size_t)n); __sync_synchronize(); mapsLen += (size_t)n; } /* (a name with a space would not read back: left out) */
  pthread_mutex_unlock(&mapMu); }

static char recB[32768]; static size_t recN; static int recOn; /* a record gathered whole, then written in one go: nothing else written to the log at that moment (the system's own exception text, the log's thread) can land inside it */
static void raw(int fd, const char *s, size_t n) { if (recOn) { if (recN + n < sizeof recB) { memcpy(recB + recN, s, n); recN += n; } return; } while (n) { ssize_t w = write(fd, s, n); if (w <= 0) return; s += w; n -= (size_t)w; } }
static void put(int fd, const char *s) { raw(fd, s, strlen(s)); }
static void rec_flush(int fd) { recOn = 0; const char *s = recB; size_t n = recN; recN = 0; while (n) { ssize_t w = write(fd, s, n); if (w <= 0) return; s += w; n -= (size_t)w; } }
static void hex(char *o, unsigned long v) { char t[20]; int n = 0; do { t[n++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v); *o++ = '0'; *o++ = 'x'; while (n) *o++ = t[--n]; *o = 0; }
static void dec(char *o, int v) { char t[12]; int n = 0; if (v < 0) v = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *o++ = t[--n]; *o = 0; }
/* a code address without its pointer signature (the system's own code signs the return addresses it keeps: xpaclri,
   a no-op on a processor without it) */
static unsigned long nopac(unsigned long p) {
#if defined(__aarch64__)
  register unsigned long x30 __asm__("x30") = p; __asm__ volatile("hint #7" : "+r"(x30)); return x30;
#else
  return p;
#endif
}
/* where the thread was (a crash, or a freeze the watch asked about): the version and build, the fault address, the
   code and its caller, the return addresses along its frame pointers (each frame inside the thread's own stack and
   above the last: a broken chain ends the walk), and where the app's programs were loaded. sig: the signal line too */
static const char *recHead; /* a first line before the record (a freeze: "[crash] freeze main") */
void ios_where(const char *tag, int sig, void *addr, void *ucv) {
  int fd = open(logPath, O_WRONLY | O_APPEND | O_CREAT, 0644); if (fd < 0) return; recN = 0; recOn = 1; if (recHead) { put(fd, recHead); recHead = NULL; } char b[24]; unsigned long pc = 0, lr = 0, fp = 0;
  if (sig) { put(fd, tag); put(fd, " signal "); dec(b, sig); put(fd, b); put(fd, "\n"); }
  ucontext_t *uc = ucv;
#if defined(__aarch64__)
  if (uc && uc->uc_mcontext) { pc = (unsigned long)uc->uc_mcontext->__ss.__pc; lr = (unsigned long)uc->uc_mcontext->__ss.__lr; fp = (unsigned long)uc->uc_mcontext->__ss.__fp; }
#elif defined(__x86_64__)
  if (uc && uc->uc_mcontext) { pc = (unsigned long)uc->uc_mcontext->__ss.__rip; fp = (unsigned long)uc->uc_mcontext->__ss.__rbp; }
#endif
  put(fd, tag); put(fd, " version " SB_VERSION " build "); put(fd, buildHex);
  put(fd, " addr "); hex(b, (unsigned long)addr); put(fd, b); put(fd, " pc "); hex(b, nopac(pc)); put(fd, b); put(fd, " lr "); hex(b, nopac(lr)); put(fd, b); put(fd, "\n");
  put(fd, tag); put(fd, " stack");
  pthread_t me = pthread_self(); unsigned long hi = (unsigned long)pthread_get_stackaddr_np(me), lo = hi - (unsigned long)pthread_get_stacksize_np(me);
  for (int i = 0; i < 48 && fp >= lo && fp + 16 <= hi && !(fp & 7); i++) { const unsigned long *f = (const unsigned long *)fp; unsigned long ret = nopac(f[1]), next = f[0];
    if (!ret) break; put(fd, " "); hex(b, ret); put(fd, b); if (next <= fp) break; fp = next; }
  put(fd, "\n");
  size_t n = mapsLen; __sync_synchronize(); for (size_t i = 0; i < n;) { size_t e = i; while (e < n && maps[e] != '\n') e++; put(fd, tag); put(fd, " "); raw(fd, maps + i, e - i + (e < n)); if (0) break; i = e + 1; }
  put(fd, tag); put(fd, " end\n"); rec_flush(fd); close(fd); }

const char *ios_log_path(void) { return logPath; }
static void on_crash(int sig, siginfo_t *si, void *uc) {
  struct sigaction cur; int top = !sigaction(sig, NULL, &cur) && (cur.sa_flags & SA_SIGINFO) && cur.sa_sigaction == on_crash; /* (the log's own handler is not there for this one, TRAP, or the log never started: the signal line and the end are this one's) */
  ios_where("[crash]", sig, si ? si->si_addr : NULL, uc); /* (the whole record, its signal line too: the log's own handler leaves it to this one, applog_ext_crash) */
  for (int i = 0; i < 6; i++) if (SIGS[i] == sig) { struct sigaction *o = &oldAct[i];
      if (o->sa_flags & SA_SIGINFO) { if (o->sa_sigaction) o->sa_sigaction(sig, si, uc); } else if (o->sa_handler != SIG_DFL && o->sa_handler != SIG_IGN) o->sa_handler(sig); }
  if (top) { signal(sig, SIG_DFL); raise(sig); } } /* (else the log's handler does it once this returns) */
/* an Objective-C exception nobody caught: its name (a class: kept as it is), its reason (scrubbed as any line: it may
   hold a link) and its calls, then the end */
static void on_exception(NSException *e) {
  int fd = open(logPath, O_WRONLY | O_APPEND | O_CREAT, 0644);
  if (fd >= 0) { NSString *r = [[(e.reason ?: @"") componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet] componentsJoinedByString:@" "]; if (r.length > 300) r = [r substringToIndex:300];
    NSMutableString *s = [NSMutableString stringWithFormat:@"[crash] objc %@\n[objc] reason: %@\n", [e.name stringByReplacingOccurrencesOfString:@" " withString:@"_"] ?: @"?", r]; int n = 0;
    for (NSString *l in e.callStackSymbols) { if (n++ > 40) break; [s appendFormat:@"[crash] objc   %@\n", l]; }
    put(fd, s.UTF8String ?: "[crash] objc ?\n"); close(fd); }
  if (oldExc) oldExc(e); } /* (the runtime ends the app once this returns: SIGABRT, whose record follows, its calls from where it was thrown) */
extern int applog_ext_crash; extern void (*applog_ext_hang)(void *uc);
static void on_hang_ios(void *uc) { recHead = "[crash] freeze main\n"; ios_where("[crash]", 0, NULL, uc); } /* (the shared watchdog's freeze, written as a crash record with its calls: named like one) */
void ios_crash_start(const char *dataDir) { applog_ext_crash = 1; applog_ext_hang = on_hang_ios;
  static int on; if (on) return; on = 1; snprintf(logPath, sizeof logPath, "%s/applog.log", dataDir);
  _dyld_register_func_for_add_image(on_image); /* (the ones loaded already at once, then each as it comes) */
  struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_crash; sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&sa.sa_mask);
  for (int i = 0; i < 6; i++) sigaction(SIGS[i], &sa, &oldAct[i]);
  oldExc = NSGetUncaughtExceptionHandler(); NSSetUncaughtExceptionHandler(on_exception);
}
