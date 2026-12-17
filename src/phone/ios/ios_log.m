/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* What the logs need from iOS (core/applog.c keeps the log; this adds where things happened):
   - a crash: ios_crash.m writes its record ("[crash] signal N", version, stack, map, end);
   - a freeze: the main loop counts its frames (ios_beat); a watch thread sees it stand still for 4 s while the app is
     in front, says so, and asks the main thread where it is (a signal: its handler writes the calls, tagged [freeze]);
     again at 12 s and 30 s if it stays stuck, and how long it lasted once it moves again;
   - the network, as LG and Android say it ("[ctx] net wifi, online"), on each change;
   - the app's own end ("[exit] ..."), when iOS ends it in front of the viewer or the Mac asks it to: a session with
     neither its exit line nor a crash record was ended by the system (in the back, or for memory). */
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <Network/Network.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "phone/ios/ios.h"

volatile unsigned ios_beat;
extern const char *ios_log_path(void);
extern void ios_where(const char *tag, int sig, void *addr, void *uc);

static pthread_t mainThread;
static void on_freeze_sig(int sig, siginfo_t *si, void *uc) { (void)sig; (void)si; ios_where("[freeze]", 0, NULL, uc); }
static void *freeze_watch(void *a) { (void)a; unsigned last = ios_beat; double still = 0; int told = 0;
  for (;;) { usleep(500000);
    if (!ios_active()) { last = ios_beat; still = 0; told = 0; continue; } /* out of sight: nothing is drawn on purpose */
    unsigned b = ios_beat;
    if (b != last) { if (told) fprintf(stderr, "[freeze] drawing again after %.1f s\n", still); last = b; still = 0; told = 0; continue; }
    still += 0.5;
    if ((told == 0 && still >= 4) || (told == 1 && still >= 12) || (told == 2 && still >= 30)) { told++;
      int fd = open(ios_log_path(), O_WRONLY | O_APPEND | O_CREAT, 0644); if (fd >= 0) { char m[80]; int n = snprintf(m, sizeof m, "[freeze] nothing drawn for %d s\n", (int)still); if (n > 0 && write(fd, m, (size_t)n) < 0) {} close(fd); }
      pthread_kill(mainThread, SIGUSR2); } }
  return NULL; }
void ios_freeze_watch_start(void) { static int on; if (on) return; on = 1; mainThread = pthread_self(); if (!getenv("SB_IOS_FREEZEWATCH")) return; /* (off: the shared watchdog owns SIGUSR2 now) */
  struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_freeze_sig; sa.sa_flags = SA_SIGINFO | SA_RESTART; sigemptyset(&sa.sa_mask); sigaction(SIGUSR2, &sa, NULL);
  { pthread_t t; if (!pthread_create(&t, NULL, freeze_watch, NULL)) pthread_detach(t); } } /* (the shared watchdog in core/applog.c covers freezes now, as on Android; this older one (4 s, its lines counted as a crash) only on request) */

/* the form the crash reports name (X-SB-Form): an iPad is a tablet. Read once on the main thread, at start */
static int pad = -1;
const char *ios_form(void) { if (pad < 0 && NSThread.isMainThread) pad = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad; return pad == 1 ? "tablet" : "phone"; }

/* the network as iOS tells it (NWPathMonitor, iOS 12 on; answered at once, then on each change): one line when it
   changes, the words LG and Android use (<wifi|mobile|ethernet|other|none>, <online|no internet>), for a crash
   report's context and Share logs */
void ios_net_watch_start(void) { static nw_path_monitor_t m; if (m) return; ios_form();
  m = nw_path_monitor_create(); if (!m) return;
  nw_path_monitor_set_queue(m, dispatch_queue_create("sb.net", DISPATCH_QUEUE_SERIAL));
  nw_path_monitor_set_update_handler(m, ^(nw_path_t p) { static char last[48]; char now[48];
    nw_path_status_t st = nw_path_get_status(p); int on = st == nw_path_status_satisfied;
    const char *k = nw_path_uses_interface_type(p, nw_interface_type_wifi) ? "wifi" : nw_path_uses_interface_type(p, nw_interface_type_cellular) ? "mobile" : nw_path_uses_interface_type(p, nw_interface_type_wired) ? "ethernet" : on ? "other" : "none";
    snprintf(now, sizeof now, "%s, %s", k, on ? "online" : "no internet");
    if (strcmp(now, last)) { snprintf(last, sizeof last, "%s", now); { extern void crashrep_set_net(const char *); crashrep_set_net(now); } } }); /* (crashrep_set_net writes the "[ctx] net" line itself, once a change) */ /* (Share logs' header says it too) */
  nw_path_monitor_start(m);
  /* iOS ending the app while it is in front (the app switcher's swipe, a restart): its exit line, taken into the kept
     log before the process goes (the log's thread writes it within a moment) */
  [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationWillTerminateNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n;
    fprintf(stderr, "[exit] iOS ended the app (applicationWillTerminate)\n"); fflush(stderr); usleep(150000); }];
}
