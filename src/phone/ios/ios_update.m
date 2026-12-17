/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* Updates on iOS (core/update.c asks through the platform's one job, as on Android): an iOS app cannot install its
   own new version. The check, the notice, What's new and the page are the app's own, as everywhere; "Install" hands
   the new package's address to the tool that can install it: the installer on the phone when there is one (found by
   its link scheme), else the browser, which downloads it for the tool that put the app on the phone. Answers go back
   as the Android side's do: {"statusText":"upd:confirm"}, {"returnValue":false,"errorText":"upd:..."}. */
#import <UIKit/UIKit.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "platform/plat.h"
#include "phone/ios/ios.h"

static struct { unsigned long id; PlatLunaCb cb; void *ud; } job; static char answers[4][160]; static int na; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static double leftAt; static id backObs;
static void say(const char *json) { pthread_mutex_lock(&mu); if (na < 4) snprintf(answers[na++], sizeof answers[0], "%s", json); pthread_mutex_unlock(&mu); }
typedef struct { const char *probe, *fmt; } Route; /* an installer on the phone: its link that takes a package's address */
static const Route ROUTES[] = { { "apple-magnifier://", "apple-magnifier://install?url=%@" }, { "sidestore://", "sidestore://install?url=%@" }, { "altstore://", "altstore://install?url=%@" } };
unsigned long plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb, void *ud) {
  if (!uri || !strstr(uri, "/install")) return 0; unsigned long id = 0;
  @autoreleasepool { cJSON *j = cJSON_Parse(payload); const cJSON *u = cJSON_GetObjectItemCaseSensitive(j, "ipkUrl");
    if (cJSON_IsString(u) && u->valuestring[0]) { NSString *pkg = @(u->valuestring); NSURL *go = nil; UIApplication *app = UIApplication.sharedApplication;
      for (unsigned i = 0; i < sizeof ROUTES / sizeof ROUTES[0] && !go; i++) if ([app canOpenURL:[NSURL URLWithString:@(ROUTES[i].probe)]]) go = [NSURL URLWithString:[NSString stringWithFormat:@(ROUTES[i].fmt), pkg]];
      if (!go) go = [NSURL URLWithString:pkg];
      if (go) { static unsigned long next = 1; id = next++; job.id = id; job.cb = cb; job.ud = ud; na = 0; leftAt = 0; unsigned long mine = id;
        fprintf(stderr, "[update] handed to %s\n", go.scheme.UTF8String);
        [app openURL:go options:@{} completionHandler:^(BOOL ok) { if (job.id != mine) return; if (ok) { say("{\"statusText\":\"upd:confirm\"}"); leftAt = CACurrentMediaTime(); } else say("{\"returnValue\":false,\"errorText\":\"upd:installer\"}"); }];
        /* back in the app with the old version still running: it was not installed */
        if (!backObs) backObs = [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { (void)n;
          if (job.id && leftAt > 0 && CACurrentMediaTime() - leftAt > 2) { leftAt = 0; say("{\"returnValue\":false,\"errorText\":\"upd:cancelled\"}"); } }]; } }
    cJSON_Delete(j); }
  return id;
}
void plat_luna_cancel(unsigned long handle) { if (handle && handle == job.id) { job.id = 0; leftAt = 0; } }
void plat_luna_pump(void) { /* (called once a frame by the app's tick: the frames are kept to the screen's refresh here) */
  extern void ios_frame_pace(void); ios_frame_pace();
  if (!job.id) return;
  for (int i = 0; i < 4 && job.id; i++) { char b[160]; pthread_mutex_lock(&mu); int has = na > 0; if (has) { snprintf(b, sizeof b, "%s", answers[0]); memmove(answers[0], answers[1], sizeof answers[0] * 3); na--; } pthread_mutex_unlock(&mu);
    if (!has) break; if (job.cb) job.cb(b, job.ud); }
}
