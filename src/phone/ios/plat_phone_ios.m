/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* The phone on iOS (iPhone and iPad): the platform calls (plat.h, mem.h) and the phone's own (pplat_*), over SDL's
   UIKit window. The twin of src/phone/android/plat_phone_android.c and MainActivity.java: the same calls, the same
   units (pixels, seconds, the same bit masks), so the screens above it are the Android app's, unchanged.
   SDL runs the app's loop on the main thread and turns UIKit's run loop each time it reads events, so everything
   here that touches UIKit is called on the thread UIKit wants. The video plane is in video_ios.m. */
#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreMotion/CoreMotion.h>
#import <UserNotifications/UserNotifications.h>
#import <VideoToolbox/VideoToolbox.h>
#import <Network/Network.h>
#import <QuartzCore/QuartzCore.h>
#import <GameController/GameController.h>
#import <OpenGLES/EAGL.h>
#import <objc/runtime.h>
#import <os/log.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <pthread.h>
#include <unistd.h>
#include <dirent.h>
#include <math.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include "platform/plat.h"
#include "platform/mem.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/video.h"
#include "core/applog.h"
#include "phone/phone.h"
#include "phone/ios/ios.h"

static char assetDir[1024], dataDir[1024], docsDir[1024];
static UIWindow *gWin; static UIViewController *gVC;
UIWindow *ios_window(void) { return gWin; }
UIViewController *ios_vc(void) { return gVC; }
const char *ios_docs_dir(void) { return docsDir; }

/* ---- stderr to the system log too (a cable and any log reader show it), line by line; core/applog.c then keeps its
   own scrubbed copy in the data folder, as on every platform ---- */
static int logPipe[2];
static void *log_thread(void *a) { (void)a; char buf[2048]; size_t n = 0; ssize_t r;
  while ((r = read(logPipe[0], buf + n, sizeof buf - 1 - n)) > 0) { n += (size_t)r; buf[n] = 0; char *s = buf, *e;
    while ((e = strchr(s, '\n'))) { *e = 0; os_log(OS_LOG_DEFAULT, "%{public}s", s); s = e + 1; }
    n = strlen(s); memmove(buf, s, n + 1); if (n >= sizeof buf - 1) { os_log(OS_LOG_DEFAULT, "%{public}s", buf); n = 0; } }
  return NULL; }

/* ---- the system's fonts for the scripts the bundled faces lack (Chinese, Japanese, Korean, Thai, Hebrew, the Indic
   scripts, emoji...): the text code finds a TV's fonts by the start of their names in one folder (ui/text.c), so a
   folder of links is made in the data folder, each named as that list expects and pointing at the iOS font that does
   the same job. iOS moves and renames its font files between versions: each is looked for by name under
   /System/Library/Fonts, whatever folder it is in. ---- */
typedef struct { const char *as; const char *names[6]; } FontLink;
static const FontLink FONTS[] = {
  { "NotoColorEmoji.ttc", { "AppleColorEmoji", NULL } },
  { "LG_Display_Dingbat.ttf", { "AppleSymbols", "Apple Symbols", NULL } },
  { "DroidSansFallback.ttc", { "PingFang", "STHeiti", NULL } },
  { "LG_Display_JP.ttc", { "HiraginoSans", "Hiragino", "HiraKakuProN", "\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xae\xe3\x83\x8e\xe8\xa7\x92\xe3\x82\xb4", NULL } },
  { "NanumGothic.ttc", { "AppleSDGothicNeo", NULL } },
  { "DroidSansThai.ttc", { "ThonburiUI", "Thonburi", NULL } },
  { "NotoSansKhmer.ttf", { "KhmerSangam", "Khmer Sangam", "NotoSansKhmer", NULL } },
  { "NotoSansLao.ttf", { "LaoSangam", "Lao Sangam", "NotoSansLao", NULL } },
  { "NotoSansMyanmar.ttc", { "NotoSansMyanmar", "MyanmarSangam", NULL } },
  { "NotoSansSinhala.ttc", { "SinhalaSangam", "Sinhala Sangam", "NotoSansSinhala", NULL } },
  { "LG_Display_Devanagari.ttc", { "KohinoorDevanagari", "Kohinoor.", "DevanagariSangam", NULL } },
  { "LG_Display_Bengali.ttc", { "KohinoorBangla", "BanglaSangam", NULL } },
  { "LG_Display_Tamil.ttc", { "TamilSangam", "Tamil Sangam", "NotoSansTamil", NULL } },
  { "LG_Display_Telugu.ttc", { "KohinoorTelugu", "TeluguSangam", NULL } },
  { "LG_Display_Gujarati.ttc", { "KohinoorGujarati", "GujaratiSangam", NULL } },
  { "LG_Display_Gurmukhi.ttc", { "MuktaMahee", "GurmukhiSangam", "GurmukhiMN", "Gurmukhi", NULL } },
  { "LG_Display_Kannada.ttc", { "NotoSansKannada", "KannadaSangam", NULL } },
  { "LG_Display_Malayalam.ttc", { "MalayalamSangam", "Malayalam Sangam", "NotoSansMalayalam", NULL } },
  { "LG_Display_Oriya.ttc", { "NotoSansOriya", "OriyaSangam", NULL } },
  { "DroidSansArmenian.ttc", { "NotoSansArmenian", "SFArmenian", NULL } },
  { "DroidSansGeorgian.ttf", { "SFGeorgian", "NotoSansGeorgian", NULL } },
  { "DroidSansHebrew.ttc", { "ArialHB", "SFHebrew", NULL } },
  { "DroidSansEthiopic.ttc", { "Kefa", "NotoSansEthiopic", NULL } },
  { "DroidNaskh.ttc", { "GeezaPro", "SFArabic", NULL } },
};
#define NFONT (sizeof FONTS / sizeof FONTS[0])
static char fontHit[NFONT][400]; static int fontRank[NFONT];
static void font_walk(const char *dir, int depth) {
  DIR *d = opendir(dir); if (!d) return; struct dirent *e;
  while ((e = readdir(d))) { if (e->d_name[0] == '.') continue; char p[700]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    struct stat st; if (stat(p, &st)) continue;
    if (S_ISDIR(st.st_mode)) { if (depth < 3) font_walk(p, depth + 1); continue; }
    const char *x = strrchr(e->d_name, '.'); if (!x || (strcasecmp(x, ".ttf") && strcasecmp(x, ".ttc") && strcasecmp(x, ".otf"))) continue;
    for (unsigned i = 0; i < NFONT; i++) for (int k = 0; k < 6 && FONTS[i].names[k]; k++) {
      if (strncmp(e->d_name, FONTS[i].names[k], strlen(FONTS[i].names[k]))) continue;
      int rank = k * 4 + (strcasestr(e->d_name, "Bold") || strcasestr(e->d_name, "Italic") ? 2 : 0) + (strcasestr(e->d_name, "UI") ? 0 : 1); /* the first name of the list, a regular face */
      if (!fontHit[i][0] || rank < fontRank[i]) { snprintf(fontHit[i], sizeof fontHit[i], "%s", p); fontRank[i] = rank; } break; } }
  closedir(d);
}
static void fonts_link(void) {
  char dir[1100]; snprintf(dir, sizeof dir, "%s/sysfonts", dataDir); mkdir(dir, 0755);
  { DIR *d = opendir(dir); struct dirent *e; if (d) { while ((e = readdir(d))) if (e->d_name[0] != '.') { char p[1400]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); unlink(p); } closedir(d); } } /* made afresh each start: an iOS update may have moved them */
  font_walk("/System/Library/Fonts", 0); int n = 0;
  for (unsigned i = 0; i < NFONT; i++) if (fontHit[i][0]) { char p[1400], as[96]; snprintf(as, sizeof as, "%s", FONTS[i].as);
    const char *x = strrchr(fontHit[i], '.'); char *ax = strrchr(as, '.'); if (x && ax) snprintf(ax, sizeof as - (size_t)(ax - as), "%s", x); /* (its real kind: a collection read as one) */
    snprintf(p, sizeof p, "%s/%s", dir, as); if (!symlink(fontHit[i], p)) n++; }
  fprintf(stderr, "[text] iOS fonts: %d of %d scripts' faces found under /System/Library/Fonts\n", n, (int)NFONT);
  setenv("SB_FONTDIR", dir, 0);
}

/* ---- the app's life as iOS tells it: in front or not (the tilt sensor and the freeze watch follow it) ---- */
static volatile int appActive = 1;
int ios_active(void) { return appActive; }
static CMMotionManager *motion; static volatile float gravX, gravY = -1, gravZ; static volatile float tiltX, tiltY; static volatile int heldNow = -1;
static void tilt_on(int on) {
  if (!motion) { motion = [CMMotionManager new]; motion.deviceMotionUpdateInterval = 1.0 / 50; }
  if (!on) { if (motion.deviceMotionActive) [motion stopDeviceMotionUpdates]; return; }
  if (!motion.deviceMotionAvailable || motion.deviceMotionActive) return;
  static NSOperationQueue *q; if (!q) { q = [NSOperationQueue new]; q.maxConcurrentOperationCount = 1; }
  [motion startDeviceMotionUpdatesToQueue:q withHandler:^(CMDeviceMotion *m, NSError *err) { if (!m) return;
    float gx = (float)m.gravity.x, gy = (float)m.gravity.y, gz = (float)m.gravity.z; gravX = gx; gravY = gy; gravZ = gz;
    /* how the phone is held, whatever the screen is locked to: 1 upright, 0 sideways, -1 flat (as Android's sensor says it) */
    if ((gx * gx + gy * gy) * 4 < gz * gz) heldNow = -1;
    else { float a = fabsf(atan2f(gx, -gy)) * 57.29578f; if (a <= 30) heldNow = 1; else if (a >= 60 && a <= 120) heldNow = 0; }
    /* the tilt on the screen's own x and y, -1..1, smoothed: the glass's light follows it */
    extern int ios_interface_orientation(void); int o = ios_interface_orientation(); float x, y;
    if (o == 3) { x = gy; y = -gx; } else if (o == 4) { x = -gy; y = gx; } else if (o == 2) { x = -gx; y = gy; } else { x = gx; y = -gy; }
    tiltX += (x - tiltX) * 0.15f; tiltY += (y - tiltY) * 0.15f; }];
}
static volatile int ifaceOrient = 1; /* 1 upright, 2 upside down, 3 sideways with the top to the left, 4 with the top to the right (read on the main thread, used by the sensor's) */
int ios_interface_orientation(void) { return ifaceOrient; }
static void orient_read(void) {
  UIInterfaceOrientation o = UIInterfaceOrientationPortrait;
  if (@available(iOS 13.0, *)) { UIWindowScene *sc = gWin.windowScene; if (sc) o = sc.interfaceOrientation; }
  ifaceOrient = o == UIInterfaceOrientationLandscapeRight ? 3 : o == UIInterfaceOrientationLandscapeLeft ? 4 : o == UIInterfaceOrientationPortraitUpsideDown ? 2 : 1;
}

/* ---- the keyboard's height, the taps on notifications, Back by a swipe from the screen's edge ---- */
static volatile float kbPx; static volatile int openDl;
static int fullOn; static int islHide; /* the Dynamic Island wide with a page's name: the clock and battery give way */ static float sysBright = -1, playerBright = -1;
static int is_pad(void) { return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad; }
/* a screen the player must not turn sideways: an iPad, or any window this large (a foldable open, the iPhone Duo's
   inner display, which ignores the app's orientations: asking it to turn every second never ends). Read from the
   window each time, never the device type or UIScreen: a fold resizes the app in the middle of a session */
static int no_turn(void) { if (is_pad()) return 1; if (!gWin) return 0; CGSize b = gWin.bounds.size; return fmin(b.width, b.height) >= 600; } /* an iPad: the player never turns it (it plays upright too, and in any window) */
int pplat_ipad(void) { return is_pad(); } /* (the words that name the device: ph_td) */
int pplat_tablet_device(void) { return no_turn(); } /* (phone.c: the player's iPad layout, whatever the window's size) */
static void ios_turn_landscape(int tries) API_AVAILABLE(ios(16.0));
static void push_back(void) { SDL_Event e; SDL_zero(e); e.type = SDL_KEYDOWN; e.key.state = SDL_PRESSED; e.key.keysym.sym = SDLK_AC_BACK; e.key.keysym.scancode = SDL_SCANCODE_AC_BACK; SDL_PushEvent(&e); e.type = SDL_KEYUP; e.key.state = SDL_RELEASED; SDL_PushEvent(&e); }

@interface SBGlue : NSObject <UNUserNotificationCenterDelegate, UIGestureRecognizerDelegate>
@end
@implementation SBGlue
- (void)keyboard:(NSNotification *)n {
  if ([n.name isEqualToString:UIKeyboardWillHideNotification]) { kbPx = 0; return; }
  NSValue *v = n.userInfo[UIKeyboardFrameEndUserInfoKey]; if (!v || !gWin) return;
  CGRect r = [gWin convertRect:v.CGRectValue fromWindow:nil]; if (@available(iOS 13.0, *)) { if (ios_scenes() && gWin.screen) r = [gWin convertRect:v.CGRectValue fromCoordinateSpace:gWin.screen.coordinateSpace]; } /* (scenes: the keyboard's frame is the screen's, the window anywhere on it) */ CGFloat h = gWin.bounds.size.height - r.origin.y; if (h < 0 || r.size.height <= 0) h = 0;
  kbPx = (float)(h * ios_draw_scale()); /* (a keyboard floating or split on an iPad covers what it covers: its top edge counts) */
}
- (void)active:(NSNotification *)n {
  appActive = [n.name isEqualToString:UIApplicationDidBecomeActiveNotification]; tilt_on(appActive); orient_read();
  /* the player's brightness is the player's: the phone's own while the app is not in front */
  if (fullOn && playerBright >= 0 && sysBright >= 0) UIScreen.mainScreen.brightness = appActive ? playerBright : sysBright;
  extern void ios_video_active(int on); ios_video_active(appActive);
  if (appActive && fullOn && !no_turn()) { if (@available(iOS 16.0, *)) ios_turn_landscape(0); else if (!UIInterfaceOrientationIsLandscape(UIApplication.sharedApplication.statusBarOrientation)) { [UIDevice.currentDevice setValue:@(UIInterfaceOrientationLandscapeRight) forKey:@"orientation"]; [UIViewController attemptRotationToDeviceOrientation]; } } /* (iOS 15: the older way, as the film's own turn below) */ /* (a film opened behind the lock screen, which holds the screen upright: sideways once the phone is open) */
}
- (void)turned:(NSNotification *)n { orient_read(); }
- (void)edge:(UIScreenEdgePanGestureRecognizer *)g {
  /* Back, as Android's own gesture: a swipe in from either side edge, on letting go */
  if (g.state != UIGestureRecognizerStateEnded) return; CGPoint t = [g translationInView:g.view], v = [g velocityInView:g.view];
  CGFloat dx = g.edges == UIRectEdgeLeft ? t.x : -t.x, vx = g.edges == UIRectEdgeLeft ? v.x : -v.x;
  if (dx > 44 || (dx > 16 && vx > 300)) push_back();
}
- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer *)o { return NO; }
- (void)tick:(CADisplayLink *)l { (void)l; }
/* a notification of the app's shown while it is open too; tapped, the downloads page opens */
- (void)userNotificationCenter:(UNUserNotificationCenter *)c willPresentNotification:(UNNotification *)n withCompletionHandler:(void (^)(UNNotificationPresentationOptions))done {
  if ([n.request.content.userInfo[@"progress"] boolValue]) { if (@available(iOS 14.0, *)) done(UNNotificationPresentationOptionList); else done(UNNotificationPresentationOptionNone); return; } /* (the downloads' running note: in the list, never over the app) */
  if (@available(iOS 14.0, *)) done(UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList); else done((UNNotificationPresentationOptions)(1 << 2)); }
- (void)userNotificationCenter:(UNUserNotificationCenter *)c didReceiveNotificationResponse:(UNNotificationResponse *)r withCompletionHandler:(void (^)(void))done {
  if ([r.notification.request.content.userInfo[@"openDownloads"] boolValue]) openDl = 1; done(); }
@end
static SBGlue *glue;
static EAGLContext *myGL; /* the app's own OpenGL context (see ios_gl_guard) */
void ios_vsync_start(void);
/* TEMPORARY (device tests): every finger as the app gets it (where, in points; how long it was held; how far it moved;
   how evenly its moves came), to see what "touch is off" is */
static int touch_watch(void *ud, SDL_Event *e) { (void)ud;
  if (e->type != SDL_FINGERDOWN && e->type != SDL_FINGERUP && e->type != SDL_FINGERMOTION) return 1;
  static float x0, y0, maxd; static Uint32 t0, lastMove, maxGap; static int moves; CGSize sz = gWin ? gWin.bounds.size : CGSizeMake(1, 1);
  float x = e->tfinger.x * (float)sz.width, y = e->tfinger.y * (float)sz.height; Uint32 t = e->tfinger.timestamp;
  if (e->type == SDL_FINGERDOWN) { x0 = x; y0 = y; t0 = t; maxd = 0; moves = 0; lastMove = t; maxGap = 0; fprintf(stderr, "[touch] down %.0f,%.0f (finger %lld)\n", x, y, (long long)e->tfinger.fingerId); }
  else if (e->type == SDL_FINGERMOTION) { float d = hypotf(x - x0, y - y0); if (d > maxd) maxd = d; if (t - lastMove > maxGap) maxGap = t - lastMove; lastMove = t; moves++; }
  else fprintf(stderr, "[touch] up %.0f,%.0f after %u ms, moved %.0f pt at most, %d moves (longest gap %u ms)\n", x, y, t - t0, maxd, moves, maxGap);
  return 1; }
/* ---- the drawing's resolution. A phone's screen has 2 or 3 pixels a point; the pages are laid out in points
   (phone_layout), so drawing them with fewer pixels changes only their sharpness. The drawing starts at the screen's
   own and follows what the phone keeps up with: frames that no longer fit the screen's refresh (8.3 ms at 120 Hz,
   16.7 at 60) for a second step it down a quarter, never under 2 pixels a point (Retina) unless the screen itself has
   fewer, nor under 1.5 on any; room to spare for four seconds steps it back up. A fast phone stays sharp, an old one
   stays smooth. ---- */
static float drawScale; /* 0: not set yet (the screen's own) */
float ios_draw_scale(void) { return drawScale > 0 ? drawScale : (float)UIScreen.mainScreen.nativeScale; }
static void draw_scale_set(float k) {
  UIView *v = gVC.view; if (!v || fabsf(k - ios_draw_scale()) < 0.01f) return;
  float was = ios_draw_scale(); drawScale = k; v.contentScaleFactor = k; [v setNeedsLayout]; [v layoutIfNeeded];
  SDL_Event e; SDL_zero(e); e.type = SDL_WINDOWEVENT; e.window.event = SDL_WINDOWEVENT_SIZE_CHANGED; e.window.windowID = 1; SDL_PushEvent(&e); /* (laid out again for the new size, as after a turn) */
  fprintf(stderr, "[ios] drawing at %.2f pixels a point (was %.2f): %.0fx%.0f\n", k, was, v.bounds.size.width * k, v.bounds.size.height * k);
}
static void draw_scale_watch(double workSec, double period) {
  static double ema, overAt, underAt, changedAt; double now = CACurrentMediaTime(); if (!gVC || !ios_active()) { overAt = underAt = 0; return; }
  ema = ema <= 0 ? workSec : ema * 0.9 + workSec * 0.1; if (now - changedAt < 1.5) return; /* (just changed: its own frames first) */
  float nat = (float)UIScreen.mainScreen.nativeScale, cur = ios_draw_scale(), floor = nat >= 2.5f ? 2.0f : nat < 1.5f ? nat : 1.5f;
  if (ema > period * 0.92) { underAt = 0; if (!overAt) overAt = now; else if (now - overAt > 1.0 && cur > floor + 0.01f) { draw_scale_set(fmaxf(floor, cur - 0.25f)); changedAt = now; overAt = 0; ema = 0; } }
  else if (ema < period * 0.55) { overAt = 0; if (!underAt) underAt = now; else if (now - underAt > 4.0 && cur < nat - 0.01f) { draw_scale_set(fminf(nat, cur + 0.25f)); changedAt = now; underAt = 0; ema = 0; } }
  else overAt = underAt = 0;
}

/* ---- plat.h ---- */
extern void ios_crash_start(const char *dataDir);
void plat_pre_init(const char *appId) { (void)appId;
  @autoreleasepool {
    setvbuf(stderr, NULL, _IOLBF, 0); if (pipe(logPipe) == 0) { dup2(logPipe[1], 2); pthread_t th; if (!pthread_create(&th, NULL, log_thread, NULL)) pthread_detach(th); }
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *sup = [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"StremioOrigin"];
    [fm createDirectoryAtPath:sup withIntermediateDirectories:YES attributes:nil error:nil];
    { NSURL *u = [NSURL fileURLWithPath:sup isDirectory:YES]; [u setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil]; } /* caches and the engine's window: never in a backup (the account brings the rest back) */
    snprintf(dataDir, sizeof dataDir, "%s", sup.fileSystemRepresentation);
    snprintf(assetDir, sizeof assetDir, "%s/assets", NSBundle.mainBundle.resourcePath.fileSystemRepresentation); /* read where they are: the bundle is files already (update.c finds appinfo.json beside this folder) */
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject; [fm createDirectoryAtPath:docs withIntermediateDirectories:YES attributes:nil error:nil];
    snprintf(docsDir, sizeof docsDir, "%s", docs.fileSystemRepresentation);
    ios_crash_start(dataDir); /* (before the log's own handlers: they hand a crash on to these, which add where it happened) */
    applog_start(dataDir);
    ios_net_watch_start(); /* (the network's first line in the kept log, then one on each change) */
    fonts_link();
    ios_scope_restore(); /* (a downloads folder picked outside the app: reachable again before anything is written there) */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight Portrait PortraitUpsideDown"); /* every way round: the pages lay out for the shape they get; films turn sideways in the player */
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
    if (getenv("SB_DEVLOG")) { setenv("SB_SLOWLOG", "1", 0); setenv("SB_SLOWMS", "12", 0); } /* (development only: where each slow frame's time goes) */
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "0");
  }
}
static NSArray *key_commands(void); static void key_command(UIKeyCommand *kc); /* (a hardware keyboard's shortcuts: below) */
void plat_post_window(SDL_Window *w) {
  @autoreleasepool {
    SDL_SysWMinfo info; SDL_VERSION(&info.version); if (!SDL_GetWindowWMInfo(w, &info) || info.subsystem != SDL_SYSWM_UIKIT) { fprintf(stderr, "[ios] no UIKit window\n"); return; }
    gWin = info.info.uikit.window; gVC = gWin.rootViewController; glue = [SBGlue new];
    /* development (device tests): SB_STORE_SET="key=value,key=value" sets settings at launch; each one's value before is logged, to put it back */
    { const char *ss = getenv("SB_STORE_SET"); if (ss && *ss) { extern const char *store_get(const char *, const char *); extern void store_set(const char *, const char *);
        char b[1024]; snprintf(b, sizeof b, "%s", ss); for (char *kv = strtok(b, ","); kv; kv = strtok(NULL, ",")) { char *eq = strchr(kv, '='); if (!eq) continue; *eq = 0;
          fprintf(stderr, "[dev] setting %s: was \"%s\", now \"%s\"\n", kv, store_get(kv, "(unset)"), eq + 1); store_set(kv, eq + 1); } } }
    /* "the screen" for the drawing: iOS's OpenGL has no screen of its own (framebuffer 0 is nothing), SDL draws into one
       it made for its view; the app returns to it after each offscreen picture (glass, blur) */
    myGL = [EAGLContext currentContext];
    { extern void gfx_set_screen_fbo(unsigned fbo); gfx_set_screen_fbo(info.info.uikit.framebuffer); fprintf(stderr, "[ios] the screen is framebuffer %u\n", info.info.uikit.framebuffer); }
    /* the app's drawing over the video plane: clear where the picture shows (video_ios.m puts its view under this one) */
    UIView *v = gVC.view; v.opaque = NO; v.layer.opaque = NO; v.backgroundColor = UIColor.clearColor; gWin.backgroundColor = UIColor.blackColor;
    /* the status bar and the home bar: there on the pages (drawn under, the insets keep the page clear), away in the
       player. SDL's view controller answers from the window's flags; these answer from the player's own switch */
    Class c = [gVC class];
    /* the ways the screen may turn: sideways while a film is open (as Android's sensor landscape), any way otherwise;
       answered here (SDL's answer does not follow the player, and iOS refused the turn to sideways) */
    class_replaceMethod(c, @selector(supportedInterfaceOrientations), imp_implementationWithBlock(^NSUInteger(id s) { (void)s;
      if (fullOn && !no_turn()) return UIInterfaceOrientationMaskLandscape;
      return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? UIInterfaceOrientationMaskAll : UIInterfaceOrientationMaskAllButUpsideDown; }), "Q@:");
    { Class d = [UIApplication.sharedApplication.delegate class]; /* the app's own answer too (iOS takes it over the plist's list): asked for every window; without it SpringBoard kept the plist's upright-and-sideways list and refused the turn */
      if (d) class_replaceMethod(d, @selector(application:supportedInterfaceOrientationsForWindow:), imp_implementationWithBlock(^NSUInteger(id s, UIApplication *a, UIWindow *w) { (void)s; (void)a; (void)w;
        if (fullOn && !no_turn()) return UIInterfaceOrientationMaskLandscape;
        return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? UIInterfaceOrientationMaskAll : UIInterfaceOrientationMaskAllButUpsideDown; }), "Q@:@@"); }
    class_replaceMethod(c, @selector(shouldAutorotate), imp_implementationWithBlock(^BOOL(id s) { (void)s; return YES; }), "B@:");
    class_replaceMethod(c, @selector(prefersStatusBarHidden), imp_implementationWithBlock(^BOOL(id s) { (void)s; return fullOn || islHide ? YES : NO; }), "B@:");
    class_replaceMethod(c, @selector(preferredStatusBarUpdateAnimation), imp_implementationWithBlock(^NSInteger(id s) { (void)s; return (NSInteger)UIStatusBarAnimationFade; }), "q@:"); /* (the clock and battery fade, as when the island widens) */
    class_replaceMethod(c, @selector(prefersHomeIndicatorAutoHidden), imp_implementationWithBlock(^BOOL(id s) { (void)s; return fullOn ? YES : NO; }), "B@:");
    /* OUSWISFLIX: in the player, a swipe down from the top is the player's own (it closes it); iOS's Notification Centre waits for a second swipe */
    class_replaceMethod(c, @selector(preferredScreenEdgesDeferringSystemGestures), imp_implementationWithBlock(^NSUInteger(id s) { (void)s; return fullOn ? (NSUInteger)UIRectEdgeTop : (NSUInteger)UIRectEdgeNone; }), "Q@:");
    class_replaceMethod(c, @selector(preferredStatusBarStyle), imp_implementationWithBlock(^NSInteger(id s) { (void)s; return (NSInteger)UIStatusBarStyleLightContent; }), "q@:");
    class_addMethod(c, @selector(sbKey:), imp_implementationWithBlock(^(id s, UIKeyCommand *kc) { (void)s; key_command(kc); }), "v@:@"); /* a hardware keyboard's shortcuts (below) */
    class_replaceMethod(c, @selector(keyCommands), imp_implementationWithBlock(^NSArray *(id s) { (void)s; return key_commands(); }), "@@:");
    [gVC setNeedsStatusBarAppearanceUpdate];
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    [nc addObserver:glue selector:@selector(keyboard:) name:UIKeyboardWillChangeFrameNotification object:nil];
    [nc addObserver:glue selector:@selector(keyboard:) name:UIKeyboardWillHideNotification object:nil];
    [nc addObserver:glue selector:@selector(active:) name:UIApplicationDidBecomeActiveNotification object:nil];
    [nc addObserver:glue selector:@selector(active:) name:UIApplicationWillResignActiveNotification object:nil];
    [nc addObserver:glue selector:@selector(turned:) name:UIApplicationDidChangeStatusBarOrientationNotification object:nil];
    [nc addObserver:glue selector:@selector(turned:) name:UIDeviceOrientationDidChangeNotification object:nil];
    /* (Back by a swipe from the edge is the phone's own: the page follows the finger, src/phone/phone.c. A UIKit edge gesture here took the finger halfway and jumped back) */
    UNUserNotificationCenter.currentNotificationCenter.delegate = glue;
    ios_vsync_start();
    if (getenv("SB_DEVLOG")) SDL_AddEventWatch(touch_watch, NULL); /* (development only: the touch log) */ /* (the frames paced by the screen's own refresh, at its fastest: 120 Hz where the panel has it) */
    fprintf(stderr, "[ios] %s\n", ios_scenes() ? "scenes: iPadOS's windows (the app's, the film's own, another screen's)" : "one window (no scenes)");
    fprintf(stderr, "[ios] screen %.0fx%.0f points x%.2f, up to %d Hz\n", UIScreen.mainScreen.bounds.size.width, UIScreen.mainScreen.bounds.size.height, UIScreen.mainScreen.nativeScale, (int)UIScreen.mainScreen.maximumFramesPerSecond);
    orient_read(); tilt_on(1);
    extern void ios_cover_show(void); ios_cover_show();
    extern void ios_freeze_watch_start(void); ios_freeze_watch_start();
  }
}
const char *plat_asset_dir(void) { return assetDir; }
const char *plat_data_dir(void) { return dataDir; }
void plat_window_size(int *w, int *h, Uint32 *flags) {
  SDL_DisplayMode m; if (SDL_GetCurrentDisplayMode(0, &m) == 0) { *w = m.w; *h = m.h; } else { *w = 390; *h = 844; }
  *flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI; /* not fullscreen: the status bar and the home bar stay, the page is drawn under them (the insets keep it clear) */
  SDL_GL_SetAttribute(SDL_GL_RETAINED_BACKING, 0); /* every frame is drawn whole: the last one need not be kept (a copy a frame saved) */
}
int plat_map_key(const SDL_KeyboardEvent *e) { switch (e->keysym.sym) { case SDLK_AC_BACK: case SDLK_ESCAPE: return K_BACK; case SDLK_RETURN: case SDLK_KP_ENTER: return K_OK;
    case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT; case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN; default: return K_NONE; } } /* (a hardware keyboard: what the phone's own key code (phone.c) leaves, typing in a field: its caret, Return, Esc) */
int plat_text_input(void) { return 1; }
static void machine(char *out, size_t cap) { size_t n = cap; out[0] = 0; if (sysctlbyname("hw.machine", out, &n, NULL, 0)) out[0] = 0; }
const char *plat_device_name(void) { static char n[160]; if (!n[0]) { @autoreleasepool { char m[64]; machine(m, sizeof m);
      snprintf(n, sizeof n, "%s %s %s%s%s", UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? "iPadOS" : "iOS", UIDevice.currentDevice.systemVersion.UTF8String, UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? "iPad" : "iPhone", m[0] ? " " : "", m); } } return n; } /* (the system, the kind of device and its model code, "iPad7,11": the owner wants models in the reports, 2026-12-02, as on Android; never anything of its owner's) */
int plat_mem_total_mb(void) { if (getenv("SB_MEMMB")) return atoi(getenv("SB_MEMMB")); return (int)(NSProcessInfo.processInfo.physicalMemory >> 20); }
/* what iOS will still give this app before it ends it (iOS 13 on); before that, the pages free or easily freed */
extern size_t os_proc_available_memory(void) __attribute__((weak_import));
int plat_mem_free_mb(void) {
  if (&os_proc_available_memory != NULL) { size_t a = os_proc_available_memory(); if (a) return (int)(a >> 20); }
  vm_statistics64_data_t vs; mach_msg_type_number_t n = HOST_VM_INFO64_COUNT; if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vs, &n) != KERN_SUCCESS) return -1;
  return (int)(((unsigned long long)(vs.free_count + vs.inactive_count) * (unsigned long long)vm_kernel_page_size) >> 20);
}
void plat_mem_self(int *rssMb, int *swapMb) { *rssMb = -1; *swapMb = 0; task_vm_info_data_t vi; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &n) == KERN_SUCCESS) *rssMb = (int)(vi.phys_footprint >> 20); } /* (the figure iOS itself judges the app by) */
void plat_thread_background(int nice) { (void)nice; }
int plat_lifecycle(const SDL_Event *e) { if (e->type == SDL_APP_DIDENTERFOREGROUND) return 1; if (e->type == SDL_APP_DIDENTERBACKGROUND) return -1; return 0; }
const char *plat_ui_locale(void) { static char loc[32]; if (!loc[0]) { @autoreleasepool { NSString *l = NSLocale.preferredLanguages.firstObject; if (l) snprintf(loc, sizeof loc, "%s", l.UTF8String); } } return loc[0] ? loc : NULL; }
char *plat_luna_call(const char *uri, const char *payload, int timeoutMs) { (void)uri; (void)payload; (void)timeoutMs; return NULL; }
unsigned long plat_luna_subscribe_app(const char *uri, const char *payload, PlatLunaCb cb, void *ud) { (void)uri; (void)payload; (void)cb; (void)ud; return 0; }
int plat_luna_send_app(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }
int plat_luna_send(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }
void plat_pointer_visible(int on) { (void)on; } /* (a TV's pointer: none on a phone) */
int plat_panel_lines(void) { CGRect r = UIScreen.mainScreen.nativeBounds; return (int)(r.size.width < r.size.height ? r.size.width : r.size.height); } /* the screen's short side, in pixels */

/* ---- the phone's part ---- */
float pplat_density(void) { return ios_draw_scale(); } /* pixels a point (of the drawing: see "the drawing's resolution"): a point is Android's dp */
void pplat_insets_lr(float *left, float *right) { *left = 0; *right = 0; if (!gWin) return; UIEdgeInsets s = gWin.safeAreaInsets; CGFloat k = ios_draw_scale(); *left = (float)(s.left * k); *right = (float)(s.right * k); } /* each side on its own: on a foldable they differ (a camera on one edge) */
void pplat_insets(float *top, float *bottom) { *top = 0; *bottom = 0; if (!gWin) return;
  UIEdgeInsets s = gWin.safeAreaInsets; CGFloat k = ios_draw_scale(); *top = (float)(s.top * k); *bottom = (float)(s.bottom * k); }
int pplat_hw_keyboard(void) { if (@available(iOS 14.0, *)) return GCKeyboard.coalescedKeyboard != nil; return 0; } /* a hardware keyboard attached (a Magic Keyboard, a Bluetooth one) */
float pplat_keyboard(void) { if (kbPx > 0 && kbPx < 160 * ios_draw_scale() && pplat_hw_keyboard()) return 0; return kbPx; } /* (a hardware keyboard: only iPadOS's small bar of suggestions shows, nothing rides on it) */
/* iOS's own pointer: away over a film playing with its controls away (SDL's pointer interaction asks SDL whether the
   pointer shows; it is asked again once told) */
void pplat_pointer_hide(int hide) { SDL_ShowCursor(hide ? SDL_DISABLE : SDL_ENABLE);
  if (@available(iOS 13.4, *)) { UIView *v = gVC.view; for (id<UIInteraction> i in v.interactions) if ([(NSObject *)i isKindOfClass:UIPointerInteraction.class]) [(UIPointerInteraction *)i invalidate]; } }
/* ---- a hardware keyboard's shortcuts: iPadOS lists them while ⌘ is held (UIKeyCommand on SDL's view controller, its
   keyCommands answered here). Each sends its key into the app as the keyboard's own would: SDL's press that lets go by
   itself, with the shortcut's modifiers; where the GameController keyboard already sent the same key, SDL drops the
   second. The titles in the app's language (T: assets/i18n) ---- */
extern int SDL_SendKeyboardKeyAutoRelease(SDL_Scancode scancode); /* (SDL's own, as its arrows' commands use it) */
static void key_command(UIKeyCommand *kc) { NSString *in = kc.input; SDL_Scancode sc = SDL_SCANCODE_UNKNOWN; if (!in) return;
  if ([in isEqualToString:UIKeyInputUpArrow]) sc = SDL_SCANCODE_UP; else if ([in isEqualToString:UIKeyInputDownArrow]) sc = SDL_SCANCODE_DOWN; else if ([in isEqualToString:UIKeyInputLeftArrow]) sc = SDL_SCANCODE_LEFT; else if ([in isEqualToString:UIKeyInputRightArrow]) sc = SDL_SCANCODE_RIGHT;
  else if ([in isEqualToString:UIKeyInputEscape]) sc = SDL_SCANCODE_ESCAPE; else if ([in isEqualToString:@" "]) sc = SDL_SCANCODE_SPACE; else if ([in isEqualToString:@"\t"]) sc = SDL_SCANCODE_TAB; else if ([in isEqualToString:@"\r"]) sc = SDL_SCANCODE_RETURN;
  else if (in.length == 1) { unichar ch = [in characterAtIndex:0]; if (ch >= 'a' && ch <= 'z') sc = (SDL_Scancode)(SDL_SCANCODE_A + (ch - 'a')); else if (ch >= '1' && ch <= '9') sc = (SDL_Scancode)(SDL_SCANCODE_1 + (ch - '1')); else if (ch == ',') sc = SDL_SCANCODE_COMMA; else if (ch == '[') sc = SDL_SCANCODE_LEFTBRACKET; }
  if (sc == SDL_SCANCODE_UNKNOWN) return; UIKeyModifierFlags f = kc.modifierFlags; SDL_Keymod m = SDL_GetModState(), w = m;
  if (f & UIKeyModifierCommand) w |= KMOD_LGUI; if (f & UIKeyModifierShift) w |= KMOD_LSHIFT; if (f & UIKeyModifierAlternate) w |= KMOD_LALT; if (f & UIKeyModifierControl) w |= KMOD_LCTRL;
  SDL_SetModState(w); SDL_SendKeyboardKeyAutoRelease(sc); SDL_SetModState(m); }
static UIKeyCommand *kcmd(NSString *in, UIKeyModifierFlags m, NSString *title, int first) { UIKeyCommand *k = [UIKeyCommand keyCommandWithInput:in modifierFlags:m action:@selector(sbKey:)];
  if (title) { NSString *t = @(T(title.UTF8String)); if (!t) t = title; if (@available(iOS 13.0, *)) k.title = t; k.discoverabilityTitle = t; } /* (in the app's language: its own dictionaries, asked each time iPadOS asks for the list) */ if (first) { if (@available(iOS 15.0, *)) k.wantsPriorityOverSystemBehavior = YES; } return k; } /* (first: before iPadOS's own use of the key, its focus moving) */
static int ios_field_up(void); /* (the system's own field typing: the keys are its) */
static NSArray *key_commands(void) { extern int player_shown(void); NSMutableArray *a = [NSMutableArray array]; int film = player_shown(), typing = ios_field_up() || SDL_IsTextInputActive();
  const UIKeyModifierFlags C = UIKeyModifierCommand, S = UIKeyModifierShift;
  if (film) { if (!typing) { [a addObject:kcmd(@" ", 0, @"Play / Pause", 1)]; }
    [a addObject:kcmd(UIKeyInputLeftArrow, 0, @"Back 10 Seconds", 1)]; [a addObject:kcmd(UIKeyInputRightArrow, 0, @"Forward 10 Seconds", 1)];
    [a addObject:kcmd(UIKeyInputLeftArrow, S, @"Back 1 Minute", 1)]; [a addObject:kcmd(UIKeyInputRightArrow, S, @"Forward 1 Minute", 1)];
    [a addObject:kcmd(UIKeyInputUpArrow, 0, @"Volume Up", 1)]; [a addObject:kcmd(UIKeyInputDownArrow, 0, @"Volume Down", 1)];
    if (!typing) { [a addObject:kcmd(@"f", 0, @"Show / Hide Controls", 0)]; [a addObject:kcmd(@"m", 0, @"Mute", 0)]; [a addObject:kcmd(@"c", 0, @"Subtitles On / Off", 0)]; }
    [a addObject:kcmd(UIKeyInputEscape, 0, @"Back", 0)]; [a addObject:kcmd(@"w", C, @"Close Player", 0)]; return a; }
  [a addObject:kcmd(@"f", C, @"Search", 0)]; [a addObject:kcmd(@"1", C, @"Home", 0)]; [a addObject:kcmd(@"2", C, @"Library", 0)]; [a addObject:kcmd(@"3", C, @"Downloads", 0)]; [a addObject:kcmd(@"4", C, @"Search", 0)];
  [a addObject:kcmd(@",", C, @"Settings", 0)]; [a addObject:kcmd(@"[", C, @"Back", 0)]; [a addObject:kcmd(@"w", C, @"Close", 0)]; [a addObject:kcmd(UIKeyInputEscape, 0, @"Back", 0)];
  [a addObject:kcmd(UIKeyInputUpArrow, 0, nil, !typing)]; [a addObject:kcmd(UIKeyInputDownArrow, 0, nil, !typing)]; [a addObject:kcmd(UIKeyInputLeftArrow, 0, nil, !typing)]; [a addObject:kcmd(UIKeyInputRightArrow, 0, nil, !typing)]; /* (as SDL's own list: the arrows always reach the app) */
  if (!typing) { [a addObject:kcmd(@"\t", 0, @"Next Item", 1)]; [a addObject:kcmd(@"\t", S, @"Previous Item", 1)]; } /* (Tab moves the app's own ring, not iPadOS's focus) */
  return a; }

int pplat_open_player(const char *url, const char *title, const char *headers, double startSec, const char *key) { (void)url; (void)title; (void)headers; (void)startSec; (void)key; return 0; } /* (the player is the app's own, on the video plane) */
int pplat_progress(char *key, int cap, double *pos, double *dur, int *state) { (void)key; (void)cap; (void)pos; (void)dur; (void)state; return 0; }
void pplat_multicast(int on) { (void)on; } /* (Android's Wi-Fi lock for broadcasts: iOS has none to take; see cast's search in ios_net.m) */

/* the screen's brightness for the player (0..1; below 0: read only). iOS has one brightness for the whole phone: the
   phone's own is remembered at the player's first change and put back when the player closes or the app leaves the front */
float pplat_brightness(float set) {
  if (set >= 0) { if (sysBright < 0) sysBright = (float)UIScreen.mainScreen.brightness; playerBright = set < 0.01f ? 0.01f : set > 1 ? 1 : set; UIScreen.mainScreen.brightness = playerBright; return set; }
  return playerBright >= 0 ? playerBright : (float)UIScreen.mainScreen.brightness;
}
/* TEMPORARY [bright]: the screen's brightness and iOS's HDR boost, each time either changes (the user: brighter at every
   loader after an HDR film) */
static void bright_log(const char *why) { float b = (float)UIScreen.mainScreen.brightness; float e = 1, pe = 1; if (@available(iOS 16.0, *)) { e = (float)UIScreen.mainScreen.currentEDRHeadroom; pe = (float)UIScreen.mainScreen.potentialEDRHeadroom; }
  fprintf(stderr, "[bright] %s: screen %.3f, HDR boost %.2f (of %.2f), player's own %.3f, phone's kept %.3f, player %s\n", why, b, e, pe, playerBright, sysBright, fullOn ? "open" : "shut"); }
static void bright_watch(void) { static NSTimer *t; if (t) return; __block float lb = -1, le = -1;
  t = [NSTimer scheduledTimerWithTimeInterval:0.25 repeats:YES block:^(NSTimer *tm) { (void)tm; float b = (float)UIScreen.mainScreen.brightness, e = 1; if (@available(iOS 16.0, *)) e = (float)UIScreen.mainScreen.currentEDRHeadroom;
    if (fabsf(b - lb) > 0.004f || fabsf(e - le) > 0.02f) { lb = b; le = e; bright_log("changed"); } }]; }
static void brightness_player(int on) { if (getenv("SB_DEVLOG")) { bright_watch(); bright_log(on ? "player opening" : "player closing"); }
  if (on) { if (playerBright >= 0) { if (sysBright < 0) sysBright = (float)UIScreen.mainScreen.brightness; UIScreen.mainScreen.brightness = playerBright; } }
  else if (sysBright >= 0) { UIScreen.mainScreen.brightness = sysBright; sysBright = -1; }
}
/* the media volume (0..1; below 0: read only): iOS lets an app move it only through its own volume control, kept in
   the window out of sight (which also keeps the system's volume card away while the player shows its own) */
static UISlider *volSlider; static UIView *volView;
static void vol_ensure(void) {
  if (volView || !gWin) return; Class mv = NSClassFromString(@"MPVolumeView"); if (!mv) return;
  volView = [[mv alloc] initWithFrame:CGRectMake(-2000, -2000, 200, 40)]; volView.alpha = 0.02; volView.userInteractionEnabled = NO; [gWin insertSubview:volView atIndex:0];
  for (UIView *s in volView.subviews) if ([s isKindOfClass:UISlider.class]) { volSlider = (UISlider *)s; break; }
}
/* the volume buttons while the player shows: the level they set, for the player's meter (-1: none since) */
static volatile float volKey = -1; static volatile double volSetAt; static id volObs;
@interface SBVolObs : NSObject @end
@implementation SBVolObs
- (void)observeValueForKeyPath:(NSString *)k ofObject:(id)o change:(NSDictionary *)c context:(void *)x { (void)k; (void)o; (void)x;
  if (CACurrentMediaTime() - volSetAt < 0.3) return; /* (the player's own swipe moved it) */
  NSNumber *n = c[NSKeyValueChangeNewKey]; if (n) volKey = n.floatValue; }
@end
float pplat_volume_key(void) { float v = volKey; volKey = -1; return v; }
/* the hidden volume control only while the player shows: on the pages iOS's own volume card shows for the buttons */
static void vol_player(int on) {
  if (on) { vol_ensure(); if (!volObs) { volObs = [SBVolObs new]; [AVAudioSession.sharedInstance addObserver:volObs forKeyPath:@"outputVolume" options:NSKeyValueObservingOptionNew context:NULL]; } }
  else { if (volObs) { @try { [AVAudioSession.sharedInstance removeObserver:volObs forKeyPath:@"outputVolume"]; } @catch (id e) { (void)e; } volObs = nil; } volKey = -1;
    if (volView) { [volView removeFromSuperview]; volView = nil; volSlider = nil; } }
}
float pplat_volume(float set) {
  vol_ensure(); if (set >= 0) volSetAt = CACurrentMediaTime();
  if (!volSlider) for (UIView *s in volView.subviews) if ([s isKindOfClass:UISlider.class]) { volSlider = (UISlider *)s; break; }
  if (set >= 0 && volSlider) { float v = set > 1 ? 1 : set; [volSlider setValue:v animated:NO]; [volSlider sendActionsForControlEvents:UIControlEventValueChanged]; return v; }
  float v = AVAudioSession.sharedInstance.outputVolume; if (volSlider && volSlider.value > 0 && fabsf(volSlider.value - v) > 0.2f && v == 0) v = volSlider.value; return v;
}

/* haptics shaped to what moves (phone.h): 1 a soft tick (scale = how strong, a hold's ticks rising as it fills), 2 the
   pop of a hold that fires, 3 a click (a line crossed), 4 a soft thud (something gone), 5 a light tick (a pick) */
static UIImpactFeedbackGenerator *imp(int style) { static UIImpactFeedbackGenerator *g[5]; if (style < 0 || style > 4) style = 0;
  if (!g[style]) { UIImpactFeedbackStyle st = UIImpactFeedbackStyleLight; if (style == 1) st = UIImpactFeedbackStyleMedium; else if (style == 2) st = UIImpactFeedbackStyleHeavy;
    if (@available(iOS 13.0, *)) { if (style == 3) st = UIImpactFeedbackStyleSoft; else if (style == 4) st = UIImpactFeedbackStyleRigid; }
    g[style] = [[UIImpactFeedbackGenerator alloc] initWithStyle:st]; }
  return g[style]; }
static void hit(int style, float s) { UIImpactFeedbackGenerator *g = imp(style); if (@available(iOS 13.0, *)) [g impactOccurredWithIntensity:s < 0.05f ? 0.05f : s > 1 ? 1 : s]; else [g impactOccurred]; [g prepare]; }
void pplat_haptic(void) { hit(1, 1); } /* a short tick under the finger (a hold has started) */
void pplat_haptic_k(int kind, float s) {
  if (s <= 0) s = 0.5f; if (s > 1) s = 1;
  if (kind == 1) { if (@available(iOS 13.0, *)) hit(3, s); else if (s >= 0.3f) hit(0, s); }
  else if (kind == 2) { hit(3, 0.45f); dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 25 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ hit(4, 1); }); } /* a quick rise into a crisp click */
  else if (kind == 3) hit(4, 0.7f * s + 0.3f);
  else if (kind == 4) hit(2, 0.8f);
  else hit(0, s);
}
void pplat_rate(float r) { extern void ios_video_rate(float r); ios_video_rate(r); }

/* a film open: the phone sideways, the status bar and the home bar away, the screen kept on; closed: as the phone is
   held, with its bars. An iPad that shares its screen (Split View, Stage Manager) keeps its shape: iOS turns no window there */
/* sideways for the player (iOS 16 on). iOS refuses the request now and then (BSActionErrorDomain 1, seen on an iPhone
   standing upright, every view controller answering landscape): asked again a quarter second later, up to 4 times */
static UIViewController *cur_vc(void) { /* the controller iOS asks now (SDL's own can be made again: the one kept at the start then answers no one) */
  UIViewController *v = gWin.rootViewController; if (!v) v = gVC; if (v && v != gVC) { static int said; if (!said++) fprintf(stderr, "[ios] the screen's controller is a new one (%s)\n", class_getName([v class])); }
  while (v.presentedViewController && !v.presentedViewController.isBeingDismissed) v = v.presentedViewController; return v; }
static void ios_turn_landscape(int tries) API_AVAILABLE(ios(16.0)) {
  UIWindowScene *sc = gWin.windowScene; if (!sc || !fullOn || !appActive || no_turn()) return;
  if (UIInterfaceOrientationIsLandscape(sc.interfaceOrientation)) return;
  { UIViewController *v = cur_vc(); Class c = [v class]; if (c != [gVC class]) { /* (a controller of another class: answered the same way) */
      class_replaceMethod(c, @selector(supportedInterfaceOrientations), imp_implementationWithBlock(^NSUInteger(id s) { (void)s; if (fullOn && !no_turn()) return UIInterfaceOrientationMaskLandscape; return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? UIInterfaceOrientationMaskAll : UIInterfaceOrientationMaskAllButUpsideDown; }), "Q@:"); }
    [v setNeedsUpdateOfSupportedInterfaceOrientations]; if (v != gWin.rootViewController) [gWin.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
    if (tries == 0) fprintf(stderr, "[rot] asking sideways: controller %s (%s), it answers %lu\n", class_getName(c), v == gVC ? "the first" : "another", (unsigned long)[v supportedInterfaceOrientations]); }
  /* the request on the next turn of the run loop, after the new mask is taken (asked together, iOS refused: BSActionErrorDomain 1), and asked again every 0.3 s until it has turned */
  dispatch_async(dispatch_get_main_queue(), ^{ if (!fullOn) return;
    [sc requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscape] errorHandler:^(NSError *e) { if (tries < 8 || tries % 10 == 0) fprintf(stderr, "[ios] the screen did not turn (try %d): %s\n", tries + 1, e.localizedDescription.UTF8String); }];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (tries < 6 ? 300 : 1000) * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ ios_turn_landscape(tries + 1); }); }); /* (until it has turned, as long as a film is open: refused 7 times in a row at times, it then stayed upright) */
}
int pplat_fullscreen_on(void) { return fullOn; }
void pplat_fullscreen(int on) {
  on = on != 0; if (on == fullOn && gVC) { brightness_player(on); return; } fullOn = on; if (!gVC) return;
  @autoreleasepool {
    brightness_player(on); vol_player(on);
    { extern void ios_air_player(int on); ios_air_player(on); } /* (AirPlay devices looked for while a film is open: air_ios.m) */
    if (no_turn()) { [gVC setNeedsStatusBarAppearanceUpdate]; if (@available(iOS 11.0, *)) { [gVC setNeedsUpdateOfHomeIndicatorAutoHidden]; [gVC setNeedsUpdateOfScreenEdgesDeferringSystemGestures]; } if (on) SDL_DisableScreenSaver(); else SDL_EnableScreenSaver(); return; } /* an iPad: no turn asked either way (it plays as it is held, in whatever window); the bars away and the screen kept on as on a phone */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, on ? "LandscapeLeft LandscapeRight" : "LandscapeLeft LandscapeRight Portrait PortraitUpsideDown");
    if (@available(iOS 16.0, *)) {
      UIWindowScene *sc = gWin.windowScene;
      if (!on) [cur_vc() setNeedsUpdateOfSupportedInterfaceOrientations];
      if (sc && on) ios_turn_landscape(0);
      else if (sc) { UIDeviceOrientation d = UIDevice.currentDevice.orientation; int held = d == UIDeviceOrientationLandscapeLeft || d == UIDeviceOrientationLandscapeRight; /* (the film gone: upright again, as Android, unless the phone is held sideways; lying flat iOS kept the film's way) */
        UIWindowSceneGeometryPreferencesIOS *p = [[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:held || UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? UIInterfaceOrientationMaskAll : UIInterfaceOrientationMaskPortrait];
        [sc requestGeometryUpdateWithPreferences:p errorHandler:^(NSError *e) { (void)e; }]; }
    } else {
      if (on) { UIInterfaceOrientation cur = UIApplication.sharedApplication.statusBarOrientation;
        if (!UIInterfaceOrientationIsLandscape(cur)) { UIDeviceOrientation d = UIDevice.currentDevice.orientation; /* the way it is nearest to; the side button down when it is upright */
          [UIDevice.currentDevice setValue:@(d == UIDeviceOrientationLandscapeRight ? UIInterfaceOrientationLandscapeLeft : UIInterfaceOrientationLandscapeRight) forKey:@"orientation"]; } }
      else { UIDeviceOrientation d = UIDevice.currentDevice.orientation; if (d == UIDeviceOrientationPortrait || d == UIDeviceOrientationUnknown || d == UIDeviceOrientationFaceUp || d == UIDeviceOrientationFaceDown) [UIDevice.currentDevice setValue:@(UIInterfaceOrientationPortrait) forKey:@"orientation"]; }
      [UIViewController attemptRotationToDeviceOrientation];
    }
    [gVC setNeedsStatusBarAppearanceUpdate]; if (@available(iOS 11.0, *)) { [gVC setNeedsUpdateOfHomeIndicatorAutoHidden]; [gVC setNeedsUpdateOfScreenEdgesDeferringSystemGestures]; }
    if (on) SDL_DisableScreenSaver(); else SDL_EnableScreenSaver(); /* (the screen kept on while a film is open) */
  }
}
int pplat_held(void) { return heldNow; } /* 1 upright, 0 sideways, -1 flat or not known */
void pplat_tilt(float *x, float *y) { *x = tiltX; *y = tiltY; }

/* ---- the frames kept to the screen's refresh. Showing a frame on iOS does not wait for the screen (as it does on
   Android): the loop would draw 250 frames a second and burn the battery. A display link on a thread of its own counts
   the screen's refreshes (at its fastest: 120 Hz on a ProMotion screen); once a frame (ios_frame_pace, from the app's
   tick) the loop waits for the next one. ---- */
static pthread_mutex_t vsMu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t vsCv = PTHREAD_COND_INITIALIZER; static unsigned long vsCount; static int vsOn;
@interface SBVsync : NSObject
@end
@implementation SBVsync
- (void)tick:(CADisplayLink *)l { (void)l; pthread_mutex_lock(&vsMu); vsCount++; pthread_cond_broadcast(&vsCv); pthread_mutex_unlock(&vsMu); }
- (void)run { @autoreleasepool { CADisplayLink *l = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
    if (@available(iOS 15.0, *)) { NSInteger hz = UIScreen.mainScreen.maximumFramesPerSecond; if (hz > 60) l.preferredFrameRateRange = CAFrameRateRangeMake(80, (float)hz, (float)hz); }
    else if (@available(iOS 10.0, *)) l.preferredFramesPerSecond = 0; /* (the screen's own) */
    [l addToRunLoop:NSRunLoop.currentRunLoop forMode:NSRunLoopCommonModes]; vsOn = 1;
    for (;;) @autoreleasepool { [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:NSDate.distantFuture]; } } }
@end
static SBVsync *vsync;
void ios_vsync_start(void) { if (vsync) return; vsync = [SBVsync new]; NSThread *t = [[NSThread alloc] initWithTarget:vsync selector:@selector(run) object:nil]; t.qualityOfService = NSQualityOfServiceUserInteractive; t.name = @"sb.vsync"; [t start]; }
/* the app's own OpenGL context, current on the drawing thread whatever else ran there: libVLC's video view makes its
   own context current when it lays itself out on the main thread, and the app's next frame went into that one (its
   framebuffer numbers mean other things there: the subtitles, drawn into nothing, vanished) */
static int glSwaps;
void ios_gl_guard(void) {
  if (!myGL) { myGL = [EAGLContext currentContext]; return; }
  if ([EAGLContext currentContext] != myGL) { [EAGLContext setCurrentContext:myGL]; if (glSwaps++ < 20) fprintf(stderr, "[ios] another OpenGL context was current on the drawing thread (%d): the app's own put back\n", glSwaps); }
}
void ios_frame_pace(void) {
  ios_beat++; /* (the freeze watch's sign that frames are drawn) */
  ios_gl_guard(); ios_film_tick(); /* (an iPad's film window: what it asked of the app, between two frames) */
  static double last, period; double now = CACurrentMediaTime(); if (now - last < 0.002) return; /* (asked twice in one frame: once) */
  if (period <= 0) { NSInteger hz = UIScreen.mainScreen.maximumFramesPerSecond; period = 1.0 / (hz > 0 ? hz : 60); }
  if (last > 0 && getenv("SB_DYNRES")) draw_scale_watch(now - last, period); /* (off: on a phone tried it bought no speed and each step re-laid the page out mid-use; SB_DYNRES=1 brings it back) */
  if (vsOn) { pthread_mutex_lock(&vsMu); unsigned long c = vsCount; struct timespec ts; struct timeval tv; gettimeofday(&tv, NULL); long ns = tv.tv_usec * 1000L + 40000000L; /* (40 ms at most: a screen that stopped counting never holds the app) */
    ts.tv_sec = tv.tv_sec + ns / 1000000000L; ts.tv_nsec = ns % 1000000000L; while (vsCount == c) if (pthread_cond_timedwait(&vsCv, &vsMu, &ts)) break; pthread_mutex_unlock(&vsMu); }
  last = CACurrentMediaTime(); }

/* the app's own first frames are up: the start cover goes (the page's colour and the mark, so no black shows between
   the launch screen and the app's start screen); gone after 5 s whatever happens */
static UIView *cover; void pplat_first_frame(void);
void ios_cover_show(void) {
  if (cover || !gWin) return; cover = [[UIView alloc] initWithFrame:gWin.bounds]; cover.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  cover.backgroundColor = UIColor.blackColor; cover.userInteractionEnabled = NO; /* OUSWISFLIX: black, as the system's launch screen: the start picture fades in from it */
  UIImage *mark = [UIImage imageWithContentsOfFile:[NSBundle.mainBundle pathForResource:@"splash_mark" ofType:@"png"]];
  mark = nil; /* (OUSWISFLIX: no mark here) */
  { UIImage *sp = [UIImage imageWithContentsOfFile:[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"assets/ox_splash.jpg"]]; /* OUSWISFLIX: the start picture from the first moment, until the app draws the same */
    if (sp) { UIImageView *iv = [[UIImageView alloc] initWithImage:sp]; iv.frame = cover.bounds; iv.contentMode = UIViewContentModeScaleAspectFill; iv.clipsToBounds = YES; iv.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight; [cover addSubview:iv]; } }
  if (mark) { UIImageView *iv = [[UIImageView alloc] initWithImage:mark]; iv.frame = CGRectMake(0, 0, 287, 287); iv.center = CGPointMake(CGRectGetMidX(cover.bounds), CGRectGetMidY(cover.bounds)); /* (the drawn circle: 236 layout units wide, 1.75 of them a point; the picture's disc is 47 % of it) */
    iv.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin | UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin; [cover addSubview:iv]; }
  [gWin addSubview:cover];
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 15 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ pplat_first_frame(); });
}
void pplat_first_frame(void) { { static int aw; if (!aw) { aw = 1; extern void ios_audio_watch(void); ios_audio_watch(); } } if (!cover) return; UIView *c = cover; cover = nil; [c removeFromSuperview]; }

/* ---- downloads: the network now, where files can go ("kind\tpath\tfree bytes" lines), a folder the user picks ---- */
static volatile int wifiNow = 1;
int pplat_on_wifi(void) { static nw_path_monitor_t mon; if (!mon) { mon = nw_path_monitor_create();
    nw_path_monitor_set_queue(mon, dispatch_queue_create("sb.net.path", DISPATCH_QUEUE_SERIAL));
    nw_path_monitor_set_update_handler(mon, ^(nw_path_t p) { wifiNow = nw_path_get_status(p) != nw_path_status_satisfied ? 1 : (nw_path_uses_interface_type(p, nw_interface_type_wifi) || nw_path_uses_interface_type(p, nw_interface_type_wired)); });
    nw_path_monitor_start(mon); }
  return wifiNow; }
static long long free_bytes(const char *path) { @autoreleasepool { NSURL *u = [NSURL fileURLWithPath:@(path)]; NSNumber *n = nil;
    if ([u getResourceValue:&n forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil] && n.longLongValue > 0) return n.longLongValue;
    NSDictionary *a = [NSFileManager.defaultManager attributesOfFileSystemForPath:@(path) error:nil]; return [a[NSFileSystemFreeSize] longLongValue]; } }
void pplat_dl_dirs(char *out, size_t cap) { snprintf(out, cap, "phone\t%s\t%lld\n", docsDir, free_bytes(docsDir)); } /* the app's own folder, the one the Files app shows under "On My iPhone" */

@interface SBPick : NSObject <UIDocumentPickerDelegate>
@end
static volatile int pickState; /* 0 nothing, 1 picking, 2 done (pickedDir), 3 refused */
static char pickedDir[1024]; static NSURL *scopedURL;
static int dir_writable(const char *dir) { char p[1200]; snprintf(p, sizeof p, "%s/.sbtest", dir); FILE *f = fopen(p, "wb"); if (!f) return 0; fputc(1, f); fclose(f); unlink(p); return 1; }
/* a folder outside the app's own is reached only while iOS says so: the grant is kept (a bookmark) and taken again at each start */
static void scope_take(NSURL *u, int save) {
  if (scopedURL) [scopedURL stopAccessingSecurityScopedResource]; scopedURL = u; [u startAccessingSecurityScopedResource];
  if (save) { NSData *b = [u bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil]; if (b) [NSUserDefaults.standardUserDefaults setObject:b forKey:@"dlFolder"]; }
}
void ios_scope_restore(void) { @autoreleasepool { NSData *b = [NSUserDefaults.standardUserDefaults dataForKey:@"dlFolder"]; if (!b) return; BOOL stale = NO;
    NSURL *u = [NSURL URLByResolvingBookmarkData:b options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:nil]; if (u) { scope_take(u, stale); fprintf(stderr, "[dl] the picked folder is reachable again\n"); } } }
@implementation SBPick
- (void)documentPicker:(UIDocumentPickerViewController *)c didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
  NSURL *u = urls.firstObject; if (!u) { pickState = 0; return; } scope_take(u, 1);
  if (dir_writable(u.fileSystemRepresentation)) { snprintf(pickedDir, sizeof pickedDir, "%s", u.fileSystemRepresentation); pickState = 2; } else pickState = 3;
}
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)c { pickState = 0; }
@end
/* OUSWISFLIX: a text into a file in the app's own temporary folder, then the phone's share sheet over it: the owner saves
   it in Files or sends it where he likes. Nothing leaves the phone unless he picks where. */
int pplat_share_text(const char *fileName, const char *text) { @autoreleasepool {
  if (!gVC || !fileName || !text) return 0;
  NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:@(fileName)];
  NSData *d = [NSData dataWithBytes:text length:strlen(text)]; if (![d writeToFile:path atomically:YES]) return 0;
  UIActivityViewController *a = [[UIActivityViewController alloc] initWithActivityItems:@[ [NSURL fileURLWithPath:path] ] applicationActivities:nil];
  UIViewController *v = gWin.rootViewController ? gWin.rootViewController : gVC; while (v.presentedViewController) v = v.presentedViewController;
  if (a.popoverPresentationController) { a.popoverPresentationController.sourceView = v.view; a.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(v.view.bounds), CGRectGetMidY(v.view.bounds), 1, 1); a.popoverPresentationController.permittedArrowDirections = 0; } /* (an iPad: from the middle) */
  [v presentViewController:a animated:YES completion:nil]; return 1; } }
static SBPick *picker;
void pplat_pick_folder(void) {
  if (!gVC) return; if (!picker) picker = [SBPick new];
  if (@available(iOS 13.0, *)) { pickState = 1;
    UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initWithDocumentTypes:@[ @"public.folder" ] inMode:UIDocumentPickerModeOpen];
    p.delegate = picker; p.allowsMultipleSelection = NO; [gVC presentViewController:p animated:YES completion:nil]; }
  else pickState = 3; /* (iOS 12 has no folder picker: the app's own folder) */
}
double app_now(void);
int pplat_folder_take(char *out, size_t cap) { static double at; if (app_now() - at < 0.25) return 0; at = app_now();
  int st = pickState; if (st == 2) { pickState = 0; snprintf(out, cap, "%s", pickedDir); return 1; } if (st == 3) { pickState = 0; return -1; } return 0; }

/* what this device can show and decode, as bits (best.c): 1 HDR10 screen, 2 HLG, 4 HDR10+, 8 Dolby Vision screen, 16 a
   Dolby Vision decoder, 32 10-bit HEVC decoder, 64 AV1 decoder, 128 any HEVC decoder. The film is drawn by libVLC,
   which shows HDR toned down to the standard range here: no HDR screen is claimed, so the plain version of a film is
   preferred over one that would come out dull */
int pplat_media_caps(void) { static int c = -1; if (c < 0) { c = 128;
    if (VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC)) c |= 32;
    int cores = (int)NSProcessInfo.processInfo.activeProcessorCount;
    if (VTIsHardwareDecodeSupported('av01') || cores >= 6) c |= 64; /* (in hardware, or by libVLC's own decoder on a processor that keeps up) */
    fprintf(stderr, "[ios] decoders: HEVC%s, AV1 %s (%d cores)\n", (c & 32) ? " 10-bit in hardware" : " in software", (c & 64) ? "yes" : "no", cores); } return c; }

/* ---- notifications: asked for once; tapped, the downloads page opens.
   While something downloads: one notification kept up to date (what, how far as a bar and a figure, how fast, how long
   left, each download on its own line), as Android's; iOS has no bar of its own in a notification, so the bar is drawn
   in its text. It is quiet (no sound, no banner: it sits in the list and on the lock screen) and changes in place.
   A finished or failed download says so in a notification of its own. ---- */
void pplat_ask_notifications(void) { static int asked; if (asked) return; asked = 1;
  [UNUserNotificationCenter.currentNotificationCenter requestAuthorizationWithOptions:(UNAuthorizationOptionAlert | UNAuthorizationOptionSound) completionHandler:^(BOOL ok, NSError *e) { (void)e; fprintf(stderr, "[ios] notifications %s\n", ok ? "allowed" : "not allowed"); }]; }
int pplat_take_open_downloads(void) { int o = openDl; openDl = 0; return o; }
extern void ios_keepalive(int why, int on);
#define DL_NOTE @"dl-progress"
void pplat_dl_notify2(const char *title, const char *text, int pct, const char *sub, const char *lines, const char *art) { (void)art;
  ios_keepalive(1, title != NULL); /* (downloads running: the app is kept going when it leaves the screen; none: let go) */
  static char last[700]; static double lastAt; static int shown;
  @autoreleasepool { UNUserNotificationCenter *nc = UNUserNotificationCenter.currentNotificationCenter;
    if (!title) { if (shown) { shown = 0; last[0] = 0; [nc removeDeliveredNotificationsWithIdentifiers:@[ DL_NOTE ]]; [nc removePendingNotificationRequestsWithIdentifiers:@[ DL_NOTE ]]; } return; }
    char bar[80] = ""; if (pct >= 0) { int on = (pct * 12 + 50) / 100; if (on > 12) on = 12; size_t k = 0; for (int i = 0; i < 12; i++) k += (size_t)snprintf(bar + k, sizeof bar - k, "%s", i < on ? "\xe2\x96\xb0" : "\xe2\x96\xb1"); snprintf(bar + k, sizeof bar - k, "  %d %%", pct); }
    char body[640]; snprintf(body, sizeof body, "%s%s%s%s%s", bar, bar[0] && text && *text ? "\n" : "", text ? text : "", lines && *lines ? "\n" : "", lines ? lines : "");
    char key[700]; snprintf(key, sizeof key, "%s|%s|%s", title, sub ? sub : "", body);
    double now = app_now(); int every = 2; if (@available(iOS 15.0, *)) every = 2; else every = 20; /* (before iOS 15 a changed notification shows its banner again: seldom there) */
    if (!strcmp(key, last) || (shown && now - lastAt < every)) return; snprintf(last, sizeof last, "%s", key); lastAt = now; shown = 1;
    UNMutableNotificationContent *c = [UNMutableNotificationContent new]; c.title = @(title); if (sub && *sub) c.subtitle = @(sub); c.body = @(body); c.userInfo = @{ @"openDownloads": @YES, @"progress": @YES }; c.threadIdentifier = @"downloads"; c.sound = nil;
    if (@available(iOS 15.0, *)) c.interruptionLevel = UNNotificationInterruptionLevelPassive;
    [nc addNotificationRequest:[UNNotificationRequest requestWithIdentifier:DL_NOTE content:c trigger:nil] withCompletionHandler:nil]; } }
void pplat_dl_notify(const char *title, const char *text, int pct) { pplat_dl_notify2(title, text, pct, "", "", ""); }
void pplat_dl_finished2(const char *title, const char *text, const char *art) { @autoreleasepool {
    UNMutableNotificationContent *c = [UNMutableNotificationContent new]; c.title = title ? @(title) : @""; c.body = text ? @(text) : @""; c.userInfo = @{ @"openDownloads": @YES }; c.threadIdentifier = @"downloads";
    if (art && art[0] == '/' && !access(art, R_OK)) { NSString *tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"n%u.jpg", arc4random()]];
      if ([NSFileManager.defaultManager copyItemAtPath:@(art) toPath:tmp error:nil]) { UNNotificationAttachment *a = [UNNotificationAttachment attachmentWithIdentifier:@"art" URL:[NSURL fileURLWithPath:tmp] options:nil error:nil]; if (a) c.attachments = @[ a ]; } }
    UNNotificationRequest *r = [UNNotificationRequest requestWithIdentifier:[NSString stringWithFormat:@"dl-%u", arc4random()] content:c trigger:nil];
    [UNUserNotificationCenter.currentNotificationCenter addNotificationRequest:r withCompletionHandler:nil]; } }
void pplat_dl_finished(const char *title, const char *text) { pplat_dl_finished2(title, text, ""); }

/* picture in picture: the small window is iOS's own player's (video_ios.m): a film it plays goes on there when the user
   leaves the app; one libVLC plays is paused instead (its picture cannot leave the app). iOS draws nothing of the
   app's over that window, so the app's own subtitles are not on it */
extern int ios_video_pip(void);
int pplat_pip(void) { return ios_video_pip(); }
void pplat_pip_sub(const char *t) { (void)t; }

/* a Dynamic Island, not a notch: from the screen's size in points (the island models: 852, 874, 912, 932, 956 tall; the
   notched ones 812, 844, 896, 926; an SE 667, an iPad larger and squarer). A future size: the island, unless a notch's */
/* the Dynamic Island as each model has it, in the screen's own points (Apple publishes no table: 126 x 37.33 points
   11.33 from the top on every island model up to the 16; the 16 Pro / Pro Max and the 17 family a point narrower and
   lower, their frame thinner); turned into the app's points through the screen's pixels, so Display Zoom and an app
   drawn for another size (an older SDK on a newer phone: scaled) still land on it */
static int island_model(float *top, float *w, float *h) { char m[64]; machine(m, sizeof m); *w = 126; *h = 37.33f; *top = 11.33f;
  static const char *A[] = { "iPhone15,2", "iPhone15,3", "iPhone15,4", "iPhone15,5", "iPhone16,1", "iPhone16,2", "iPhone17,3", "iPhone17,4" }, *B[] = { "iPhone17,1", "iPhone17,2", "iPhone18,1", "iPhone18,2", "iPhone18,3", "iPhone18,4" }; /* (B: the 16 Pro / Pro Max, then the 17 Pro, 17 Pro Max, 17 and Air) */
  for (unsigned i = 0; i < sizeof A / sizeof *A; i++) if (!strcmp(m, A[i])) return 1;
  for (unsigned i = 0; i < sizeof B / sizeof *B; i++) if (!strcmp(m, B[i])) { *w = 125; *top = 14; return 1; }
  return 0; } /* (a model not listed, a newer one or a notched one (the 16e, iPhone17,5): never taken for an island here; iOS's own answer or the screen's shape decides, pplat_top_island) */
/* iOS's own answer first: the screen knows its sensor housing's rectangle (a private property, read only, in the app's
   own points); the model table above only when it gives none */
int pplat_top_island(void);
static int islAsked = -2; /* iOS's answer: -1 it gives none (no such property), 0 a notch or nothing, 1 an island */
static int island_ios(float *top, float *w, float *h) { islAsked = -1; @try { UIScreen *sc = UIScreen.mainScreen; if (![sc respondsToSelector:NSSelectorFromString(@"_exclusionArea")]) return 0;
    id v = [sc valueForKey:@"_exclusionArea"]; if (![v isKindOfClass:NSValue.class]) return 0; CGRect r = [(NSValue *)v CGRectValue]; islAsked = 0;
    if (r.size.width < 60 || r.size.width > 200 || r.size.height < 20 || r.size.height > 60 || r.origin.y < 2 || r.origin.y > 30) return 0; /* (a notch's (wider, at the very top) or nothing: not an island) */
    islAsked = 1;
    *top = (float)r.origin.y; *w = (float)r.size.width; *h = (float)r.size.height; return 1; } @catch (NSException *e) { (void)e; return 0; } }
int pplat_island_pt(float *top, float *w, float *h) { static int ok = -1; static float t, iw, ih; if (ok < 0) { float nt, nw, nh; { float it2, iw2, ih2; if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone && island_ios(&it2, &iw2, &ih2) && pplat_top_island()) { t = it2; iw = iw2; ih = ih2; ok = 1; fprintf(stderr, "[ui] the Dynamic Island from iOS itself: %.2f, %.2f x %.2f points\n", t, iw, ih); } } if (ok == 1) { *top = t; *w = iw; *h = ih; return 1; } ok = island_model(&nt, &nw, &nh); if (!ok && pplat_top_island()) { nt = 14; nw = 125; nh = 37.33f; ok = 1; } /* (an island model not listed, iOS giving no rectangle: as the newest known) */
    CGSize nb = UIScreen.mainScreen.nativeBounds.size, b = UIScreen.mainScreen.bounds.size; double f = 3.0 * fmin(b.width, b.height) / fmin(nb.width, nb.height); /* (the island's points in pixels (every island phone is @3x), then in the app's points) */
    t = (float)(nt * f); iw = (float)(nw * f); ih = (float)(nh * f); if (ok) fprintf(stderr, "[ui] the Dynamic Island at %.1f, %.1f x %.1f points (screen %.0f pt over %.0f px)\n", t, iw, ih, fmin(b.width, b.height), fmin(nb.width, nb.height)); }
  if (!ok) return 0; *top = t; *w = iw; *h = ih; return 1; }
int pplat_top_island(void) { static int v = -1; if (v < 0) { float a, b2, c; int phone = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone;
    if (phone && island_model(&a, &b2, &c)) v = 1; /* (a model known to have one) */
    else if (!phone) v = 0;
    else { float t2, w2, h2; int ios = island_ios(&t2, &w2, &h2); if (islAsked >= 0) v = ios; /* (iOS says: an island, or a notch / nothing: never an island pill on a notched phone) */
      else { CGSize z = UIScreen.mainScreen.bounds.size; int h = (int)fmax(z.width, z.height), w = (int)fmin(z.width, z.height); v = h >= 852 && h != 896 && h != 926 && (double)h / w > 2.0; } } /* (iOS gives no answer: by the screen's shape; every notched or SE phone is shorter, or 896 / 926) */ fprintf(stderr, "[ui] screen: %s\n", v ? "Dynamic Island" : "notch or status bar"); } return v; }

void pplat_status_hidden(int on) { on = on != 0; if (on == islHide) return; islHide = on; /* the Dynamic Island holds a page's name and is wide: the clock and battery fade out, as iOS does when the island widens */
  dispatch_async(dispatch_get_main_queue(), ^{ [UIView animateWithDuration:0.25 animations:^{ [gVC setNeedsStatusBarAppearanceUpdate]; }]; }); }

const char *pplat_hello_name(void) { return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? "iPad" : "iPhone"; } /* (the kind of device: the TV says "iPhone switched to …"; never the name its owner gave it) */

/* ---- the system's own text field over the app's (phone.h pplat_field_*): its caret, magnifier, selection, copy and
   paste, corrections, the keyboard for its kind; the app draws the field's ground and its hint, this draws the words ---- */
@interface SBField : UITextField <UITextFieldDelegate> @end
static SBField *sbF; static const void *sbFOwner; static char sbFBuf[1024]; static int sbFChanged, sbFMax;
@implementation SBField
- (BOOL)textFieldShouldReturn:(UITextField *)t { (void)t; SDL_Event e; SDL_zero(e); e.type = SDL_KEYDOWN; e.key.state = SDL_PRESSED; e.key.keysym.scancode = SDL_SCANCODE_RETURN; e.key.keysym.sym = SDLK_RETURN; SDL_PushEvent(&e); e.type = SDL_KEYUP; e.key.state = SDL_RELEASED; SDL_PushEvent(&e); return NO; } /* (Return: the app's own OK, as its keys) */
- (BOOL)textField:(UITextField *)t shouldChangeCharactersInRange:(NSRange)r replacementString:(NSString *)s { NSString *n = [t.text stringByReplacingCharactersInRange:r withString:s];
  if (strlen(n.UTF8String) >= sizeof sbFBuf) return NO; if (sbFMax > 0) { __block int c = 0; [n enumerateSubstringsInRange:NSMakeRange(0, n.length) options:NSStringEnumerationByComposedCharacterSequences usingBlock:^(NSString *x, NSRange a, NSRange b, BOOL *stop) { (void)x; (void)a; (void)b; (void)stop; c++; }]; if (c > sbFMax) return NO; } return YES; }
- (void)edited { snprintf(sbFBuf, sizeof sbFBuf, "%s", self.text.UTF8String ?: ""); sbFChanged = 1; }
@end
int pplat_field_native(void) { return gVC != nil; }
void pplat_field_show(const void *owner, float x, float y, float w, float h, float fontPx, int bold, uint32_t col, const char *text, int kind, int maxCh) {
  if (!gVC) return; float s = ios_draw_scale(); if (s <= 0) s = 1;
  if (!sbF) { sbF = [[SBField alloc] initWithFrame:CGRectZero]; sbF.delegate = sbF; sbF.backgroundColor = UIColor.clearColor; sbF.borderStyle = UITextBorderStyleNone; [sbF addTarget:sbF action:@selector(edited) forControlEvents:UIControlEventEditingChanged]; }
  int fresh = owner != sbFOwner || !sbF.superview;
  if (fresh) { sbFOwner = owner; sbFMax = maxCh; sbF.text = @(text ? text : ""); sbFChanged = 0;
    sbF.secureTextEntry = kind == TED_PASS; sbF.keyboardType = kind == TED_EMAIL ? UIKeyboardTypeEmailAddress : kind == TED_SEARCH ? UIKeyboardTypeWebSearch : UIKeyboardTypeDefault;
    sbF.autocapitalizationType = kind == TED_NAME ? UITextAutocapitalizationTypeWords : kind == TED_TEXT ? UITextAutocapitalizationTypeSentences : UITextAutocapitalizationTypeNone;
    sbF.autocorrectionType = kind == TED_EMAIL || kind == TED_PASS || kind == TED_NAME ? UITextAutocorrectionTypeNo : UITextAutocorrectionTypeDefault; sbF.spellCheckingType = kind == TED_SEARCH || kind == TED_TEXT ? UITextSpellCheckingTypeDefault : UITextSpellCheckingTypeNo;
    if (@available(iOS 11.0, *)) sbF.textContentType = kind == TED_EMAIL ? UITextContentTypeUsername : kind == TED_PASS ? UITextContentTypePassword : nil; /* (the password manager's own suggestions on sign-in) */
    sbF.returnKeyType = kind == TED_SEARCH ? UIReturnKeySearch : kind == TED_EMAIL ? UIReturnKeyNext : UIReturnKeyDone;
    if (sbF.superview != gVC.view) [gVC.view addSubview:sbF]; }
  sbF.frame = CGRectMake(x / s, y / s, w / s, h / s); /* (follows the field as its page moves) */
  UIFont *f = [UIFont systemFontOfSize:fontPx / s weight:bold ? UIFontWeightBold : UIFontWeightMedium]; if (![sbF.font isEqual:f]) sbF.font = f;
  sbF.textColor = [UIColor colorWithRed:((col >> 16) & 255) / 255.0 green:((col >> 8) & 255) / 255.0 blue:(col & 255) / 255.0 alpha:1]; sbF.tintColor = [UIColor colorWithRed:0xb7 / 255.0 green:0x94 / 255.0 blue:1 alpha:1];
  if (!fresh && strcmp(sbF.text.UTF8String ?: "", text ? text : "") && !sbFChanged) sbF.text = @(text ? text : ""); /* (changed by the app: cleared, a link pasted) */
  if (!sbF.isFirstResponder) [sbF becomeFirstResponder]; }
int pplat_field_take(char *out, int cap) { if (!sbFChanged) return 0; sbFChanged = 0; snprintf(out, (size_t)cap, "%s", sbFBuf); return 1; }
static int ios_field_up(void) { return sbF && sbF.isFirstResponder; }
void pplat_field_hide(void) { if (!sbF || !sbF.superview) return; [sbF resignFirstResponder]; [sbF removeFromSuperview]; sbFOwner = NULL; sbFChanged = 0; }
