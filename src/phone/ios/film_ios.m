/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* An iPad: the film in a window of its own (a second scene of the app, uiscene_ios.m), the app's window back to
   browsing. The app stays one instance with one player: the player stays open in the app's core (its stream, its
   converter or torrent, its subtitles, its place kept every 10 s and on closing, the next episode), only its screen
   is away (player_film_away). The film's view moves into this window as it moves to a TV's (video_ios.m): iOS's own
   player shows there with iOS's own controls (AVPlayerViewController on the same AVPlayer: picture in picture,
   AirPlay, its keys); a film libVLC plays gets a small bar of its own (play and pause, the time, a slider to seek,
   close). The app's subtitles are shown over it as plain lines (the player's own text, player_sub_text).
   Closing this window stops the film, its place kept (as closing the player does); a failure, or another film
   started from the app's window, brings it back or replaces it there. Phones never have it (pplat_film_window_can). */
#import <UIKit/UIKit.h>
#import <AVKit/AVKit.h>
#import <AVFoundation/AVFoundation.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "core/video.h"
#include "phone/ios/ios.h"

#define FILM_ACTIVITY @"io.ouswis.flix.ios.film"
extern int player_open(void), player_shown(void), player_film_is_away(void); extern void player_film_away(int on), player_close_away(void), player_toggle_play(void), player_seek_to(double t), player_reapply_window(void), player_sub_text(char *o, size_t cap);
/* what this window asks of the app, done between two of its frames (ios_film_tick), never inside UIKit's callbacks */
enum { FC_AWAY = 1, FC_CLOSE = 2, FC_TOGGLE = 4, FC_SEEK = 8, FC_PAUSE = 16 };
static int fCmd; static double fSeekTo;
static int fState; /* 0 none, 1 asked of iPadOS, 2 its window up (the player goes away next), 3 the film there */
static double fAskedAt; static NSString *fTitle; static int fBg, fIdle;
static UIWindowScene *fScene API_AVAILABLE(ios(13.0)); static UIWindow *fWin;
@class SBFilmVC; static SBFilmVC *fVC;

static NSString *hms(double s) { if (!(s > 0)) s = 0; long t = (long)(s + 0.5); return t >= 3600 ? [NSString stringWithFormat:@"%ld:%02ld:%02ld", t / 3600, t / 60 % 60, t % 60] : [NSString stringWithFormat:@"%ld:%02ld", t / 60, t % 60]; }
static UILabel *sub_label(void) { UILabel *l = [UILabel new]; l.numberOfLines = 0; l.textAlignment = NSTextAlignmentCenter; l.textColor = UIColor.whiteColor; l.userInteractionEnabled = NO;
  l.layer.shadowColor = UIColor.blackColor.CGColor; l.layer.shadowOpacity = 0.9; l.layer.shadowRadius = 3; l.layer.shadowOffset = CGSizeMake(0, 1); return l; }

API_AVAILABLE(ios(13.0)) @interface SBFilmVC : UIViewController <AVPlayerViewControllerDelegate, UIGestureRecognizerDelegate>
@property (nonatomic, strong) UIView *host; /* the film's own view goes in here (video_ios.m) */
- (void)tick; - (void)letGo;
@end
@implementation SBFilmVC {
  AVPlayerViewController *pvc; UILabel *sub, *pvcSub; UIVisualEffectView *bar, *xBg; UIButton *playB, *closeB; UISlider *slider; UILabel *tNow, *tEnd;
  double hideAt, uiAt; int dragging, mode, barOn, playWas; char lastSub[800];
}
- (void)loadView { UIView *v = [[UIView alloc] initWithFrame:UIScreen.mainScreen.bounds]; v.backgroundColor = UIColor.blackColor; self.view = v;
  _host = [[UIView alloc] initWithFrame:v.bounds]; _host.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight; _host.backgroundColor = UIColor.blackColor; _host.clipsToBounds = YES; [v addSubview:_host];
  sub = sub_label(); [v addSubview:sub];
  /* libVLC's bar: a glass capsule at the foot (play, the time, the slider, the length), the close button at the top left */
  UIBlurEffect *be = [UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemUltraThinMaterialDark];
  bar = [[UIVisualEffectView alloc] initWithEffect:be]; bar.layer.cornerRadius = 28; bar.clipsToBounds = YES; [v addSubview:bar];
  UIImageSymbolConfiguration *sc = [UIImageSymbolConfiguration configurationWithPointSize:20 weight:UIImageSymbolWeightSemibold];
  playB = [UIButton buttonWithType:UIButtonTypeSystem]; playB.tintColor = UIColor.whiteColor; [playB setImage:[UIImage systemImageNamed:@"pause.fill" withConfiguration:sc] forState:UIControlStateNormal]; [playB addTarget:self action:@selector(play:) forControlEvents:UIControlEventTouchUpInside]; [bar.contentView addSubview:playB];
  tNow = [UILabel new]; tEnd = [UILabel new]; for (UILabel *l in @[ tNow, tEnd ]) { l.textColor = UIColor.whiteColor; l.font = [UIFont monospacedDigitSystemFontOfSize:15 weight:UIFontWeightSemibold]; [bar.contentView addSubview:l]; } tEnd.textAlignment = NSTextAlignmentRight;
  slider = [UISlider new]; slider.minimumTrackTintColor = UIColor.whiteColor; slider.maximumTrackTintColor = [UIColor colorWithWhite:1 alpha:0.3];
  [slider setThumbImage:[UIImage systemImageNamed:@"circle.fill" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:14]] forState:UIControlStateNormal]; slider.tintColor = UIColor.whiteColor;
  [slider addTarget:self action:@selector(sliding:) forControlEvents:UIControlEventValueChanged]; [slider addTarget:self action:@selector(slid:) forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel]; [bar.contentView addSubview:slider];
  xBg = [[UIVisualEffectView alloc] initWithEffect:be]; xBg.layer.cornerRadius = 22; xBg.clipsToBounds = YES; [v addSubview:xBg];
  closeB = [UIButton buttonWithType:UIButtonTypeSystem]; closeB.tintColor = UIColor.whiteColor; [closeB setImage:[UIImage systemImageNamed:@"xmark" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:17 weight:UIImageSymbolWeightBold]] forState:UIControlStateNormal];
  [closeB addTarget:self action:@selector(close:) forControlEvents:UIControlEventTouchUpInside]; [xBg.contentView addSubview:closeB];
  UITapGestureRecognizer *tg = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(tapped:)]; tg.delegate = self; tg.cancelsTouchesInView = NO; [v addGestureRecognizer:tg];
  bar.alpha = xBg.alpha = 0; bar.hidden = xBg.hidden = YES; }
- (void)viewDidLayoutSubviews { [super viewDidLayoutSubviews]; CGRect b = self.view.bounds; UIEdgeInsets s = self.view.safeAreaInsets; CGFloat W = b.size.width, H = b.size.height;
  CGFloat bw = fmin(W - 32, 720), bh = 56, by = H - s.bottom - 16 - bh; bar.frame = CGRectMake((W - bw) / 2, by, bw, bh);
  playB.frame = CGRectMake(6, 6, 44, 44); tNow.frame = CGRectMake(56, 0, 76, bh); tEnd.frame = CGRectMake(bw - 16 - 76, 0, 76, bh); slider.frame = CGRectMake(56 + 76 + 6, 0, bw - (56 + 76 + 6) - (16 + 76 + 10), bh);
  xBg.frame = CGRectMake(s.left + 16, s.top + 16, 44, 44); closeB.frame = xBg.bounds;
  [self place_sub:sub in:b above:(mode == 2 && barOn ? by - 8 : H - s.bottom - 24)]; if (pvcSub) [self place_sub:pvcSub in:pvcSub.superview.bounds above:pvcSub.superview.bounds.size.height - 64]; }
- (void)place_sub:(UILabel *)l in:(CGRect)b above:(CGFloat)foot { CGFloat fs = fmax(17, fmin(40, b.size.height * 0.045)); if (fabs(l.font.pointSize - fs) > 0.5) l.font = [UIFont systemFontOfSize:fs weight:UIFontWeightSemibold];
  CGFloat w = b.size.width * 0.86; CGSize z = [l sizeThatFits:CGSizeMake(w, b.size.height)]; l.frame = CGRectMake((b.size.width - w) / 2, foot - z.height, w, z.height); }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return !barOn; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskAll; }
/* libVLC's bar: shown by a tap, away by another or 4 s after while the film plays */
- (void)show_bar:(int)on { barOn = on && mode == 2; hideAt = CACurrentMediaTime() + 4; if (barOn) { bar.hidden = xBg.hidden = NO; }
  [UIView animateWithDuration:0.22 animations:^{ self->bar.alpha = self->xBg.alpha = self->barOn ? 1 : 0; } completion:^(BOOL f) { (void)f; if (!self->barOn) self->bar.hidden = self->xBg.hidden = YES; }];
  [self setNeedsUpdateOfHomeIndicatorAutoHidden]; [self.view setNeedsLayout]; }
- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldReceiveTouch:(UITouch *)t { (void)g; return mode == 2 && ![t.view isDescendantOfView:bar] && ![t.view isDescendantOfView:xBg]; } /* (libVLC's film alone: iOS's own player and the bar's controls keep their touches) */
- (void)tapped:(UITapGestureRecognizer *)g { (void)g; if (mode == 2) [self show_bar:!barOn]; }
- (void)play:(id)b { (void)b; fCmd |= FC_TOGGLE; hideAt = CACurrentMediaTime() + 4; }
- (void)close:(id)b { (void)b; if (@available(iOS 13.0, *)) { if (fScene) [UIApplication.sharedApplication requestSceneSessionDestruction:fScene.session options:nil errorHandler:nil]; } } /* (its scene let go: ios_film_disconnect stops the film) */
- (void)sliding:(UISlider *)s { dragging = 1; tNow.text = hms(s.value); hideAt = CACurrentMediaTime() + 4; }
- (void)slid:(UISlider *)s { if (!dragging) return; dragging = 0; fSeekTo = s.value; fCmd |= FC_SEEK; hideAt = CACurrentMediaTime() + 4; }
/* a keyboard on libVLC's film: Space plays and pauses, the arrows 10 s (iOS's own player has its own keys) */
- (NSArray *)keyCommands { if (mode != 2) return @[]; NSMutableArray *a = [NSMutableArray array];
  for (NSString *in in @[ @" ", UIKeyInputLeftArrow, UIKeyInputRightArrow ]) { UIKeyCommand *k = [UIKeyCommand keyCommandWithInput:in modifierFlags:0 action:@selector(key:)]; if (@available(iOS 15.0, *)) k.wantsPriorityOverSystemBehavior = YES; [a addObject:k]; } return a; }
- (void)key:(UIKeyCommand *)k { if ([k.input isEqualToString:@" "]) fCmd |= FC_TOGGLE; else { double d = video_duration(), t = video_time() + ([k.input isEqualToString:UIKeyInputLeftArrow] ? -10 : 10); fSeekTo = t < 0 ? 0 : d > 0 && t > d - 1 ? d - 1 : t; fCmd |= FC_SEEK; } }
- (BOOL)canBecomeFirstResponder { return YES; }
/* iOS's own player on the same AVPlayer, its controls and its small window; the app's subtitles over its picture */
- (void)make_pvc { pvc = [AVPlayerViewController new]; pvc.showsPlaybackControls = YES; pvc.allowsPictureInPicturePlayback = YES; pvc.delegate = self; pvc.videoGravity = AVLayerVideoGravityResizeAspect;
  if (@available(iOS 14.2, *)) pvc.canStartPictureInPictureAutomaticallyFromInline = YES;
  [self addChildViewController:pvc]; pvc.view.frame = self.view.bounds; pvc.view.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight; [self.view insertSubview:pvc.view aboveSubview:_host]; [pvc didMoveToParentViewController:self];
  pvcSub = sub_label(); pvcSub.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleTopMargin; [pvc.contentOverlayView addSubview:pvcSub]; }
- (void)letGo { if (pvc) { pvc.player = nil; pvc.delegate = nil; [pvc willMoveToParentViewController:nil]; [pvc.view removeFromSuperview]; [pvc removeFromParentViewController]; pvc = nil; pvcSub = nil; } }
- (void)playerViewControllerWillStartPictureInPicture:(AVPlayerViewController *)c { (void)c; extern void ios_video_pip_set(int on); ios_video_pip_set(1); fprintf(stderr, "[pip] in (the film's window)\n"); }
- (void)playerViewController:(AVPlayerViewController *)c failedToStartPictureInPictureWithError:(NSError *)e { (void)c; extern void ios_video_pip_set(int on); ios_video_pip_set(0); fprintf(stderr, "[pip] did not start: %s\n", e.localizedDescription.UTF8String); }
- (void)playerViewControllerDidStopPictureInPicture:(AVPlayerViewController *)c { (void)c; extern void ios_video_pip_set(int on); ios_video_pip_set(0); fprintf(stderr, "[pip] out (the film's window)\n");
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (fState == 3 && (fBg || !ios_active())) { fCmd |= FC_PAUSE; fprintf(stderr, "[pip] closed: the film paused\n"); } }); } /* (brought back: its window is in front again; closed: paused) */
- (void)playerViewController:(AVPlayerViewController *)c restoreUserInterfaceForPictureInPictureStopWithCompletionHandler:(void (^)(BOOL))done { (void)c; done(YES); }
- (BOOL)playerViewControllerShouldAutomaticallyDismissAtPictureInPictureStart:(AVPlayerViewController *)c { (void)c; return NO; }
- (void)tick {
  extern AVPlayer *ios_video_avplayer(void); AVPlayer *a = ios_video_avplayer(); int m = a ? 1 : 2;
  if (m == 1) { if (!pvc) [self make_pvc]; if (pvc.player != a) { pvc.player = a; if (!a.automaticallyWaitsToMinimizeStalling) a.automaticallyWaitsToMinimizeStalling = YES; } pvc.view.hidden = NO; } /* (stalls left to iOS here: its own controls pause and play it) */
  else if (pvc && !pvc.view.hidden) { pvc.player = nil; pvc.view.hidden = YES; }
  if (m != mode) { mode = m; sub.hidden = m != 2; [self show_bar:m == 2]; if (m == 2) [self becomeFirstResponder]; else [self resignFirstResponder]; fprintf(stderr, "[film] its window shows %s\n", m == 1 ? "iOS's own player" : "libVLC's film with its bar"); }
  double now = CACurrentMediaTime(); if (now - uiAt < 0.1) return; uiAt = now;
  char t[800]; player_sub_text(t, sizeof t); if (strcmp(t, lastSub)) { snprintf(lastSub, sizeof lastSub, "%s", t); NSString *s = @(t); if (!s) s = @""; sub.text = s; pvcSub.text = s; [self.view setNeedsLayout]; }
  VidState vs = video_state(); int playing = vs == VID_PLAYING || vs == VID_BUFFERING;
  if (mode == 2) { double d = video_duration(), p = video_time(); if (d > 0 && fabs(slider.maximumValue - d) > 0.5) slider.maximumValue = (float)d; slider.enabled = d > 0;
    if (!dragging) { slider.value = (float)p; tNow.text = hms(p); } tEnd.text = d > 0 ? hms(d) : @"";
    if (playing + 1 != playWas) { int was = playWas; playWas = playing + 1; [playB setImage:[UIImage systemImageNamed:playing ? @"pause.fill" : @"play.fill" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:20 weight:UIImageSymbolWeightSemibold]] forState:UIControlStateNormal];
      if (was == 2 && vs == VID_PAUSED && !barOn) [self show_bar:1]; } /* (paused: the bar comes up) */
    if (barOn && playing && !dragging && now > hideAt) [self show_bar:0]; }
  /* the screen kept on while libVLC's film plays here (iOS's own player keeps it on itself) */
  int idle = mode == 2 && playing; if (idle != fIdle) { fIdle = idle; UIApplication.sharedApplication.idleTimerDisabled = idle || pplat_fullscreen_on() ? YES : NO; }
}
@end

/* ---- the app's side ---- */
int pplat_film_window_can(void) {
  if (UIDevice.currentDevice.userInterfaceIdiom != UIUserInterfaceIdiomPad || !ios_scenes() || fState) return 0;
  if (@available(iOS 13.0, *)) { if (!UIApplication.sharedApplication.supportsMultipleScenes) return 0; } else return 0;
  extern int ios_ext_where(void); extern int ios_air_route(char *name, int cap); return ios_ext_where() == 0 && ios_air_route(NULL, 0) != 1; } /* (not while the film is on a TV) */
void pplat_film_window_open(const char *title) { if (!pplat_film_window_can()) return;
  if (@available(iOS 13.0, *)) { @autoreleasepool {
    fTitle = title && *title ? @(title) : nil; fState = 1; fAskedAt = CACurrentMediaTime();
    NSUserActivity *ua = [[NSUserActivity alloc] initWithActivityType:FILM_ACTIVITY]; if (fTitle) ua.title = fTitle;
    UISceneActivationRequestOptions *op = [UISceneActivationRequestOptions new]; op.requestingScene = ios_window().windowScene;
    fprintf(stderr, "[film] its own window asked of iPadOS\n");
    [UIApplication.sharedApplication requestSceneSessionActivation:nil userActivity:ua options:op errorHandler:^(NSError *e) { NSString *why = e.localizedDescription; dispatch_async(dispatch_get_main_queue(), ^{ fprintf(stderr, "[film] no window: %s\n", why.UTF8String); if (fState == 1) fState = 0; }); }]; } } }
/* its scene connected (uiscene_ios.m): the window made, the film's view moved in; 0: none was asked for (a window
   restored after a restart), the caller closes it */
int ios_film_connect(UIWindowScene *sc) API_AVAILABLE(ios(13.0)) {
  if (fState != 1 || !player_open()) return 0;
  fScene = sc; fWin = [[UIWindow alloc] initWithWindowScene:sc]; fWin.backgroundColor = UIColor.blackColor; fVC = [SBFilmVC new]; fWin.rootViewController = fVC; [fWin makeKeyAndVisible]; if (fTitle) sc.title = fTitle;
  extern void ios_film_host(UIView *h); ios_film_host(fVC.host); fState = 2; fBg = 0; fCmd |= FC_AWAY; [fVC tick];
  fprintf(stderr, "[film] its own window up (%.0fx%.0f)\n", fWin.bounds.size.width, fWin.bounds.size.height); return 1; }
/* the film's view back into the app's window and this one gone. user: closed by the user (its scene let go): the
   film stops, its place kept; else the app shut it (the player closed, or came back) */
static void film_end(int user) { if (!fState) return; int was = fState; fState = 0; fCmd &= ~(FC_AWAY | FC_TOGGLE | FC_SEEK | FC_PAUSE);
  extern void ios_film_host(UIView *h); ios_film_host(nil); [fVC letGo];
  if (fIdle) { fIdle = 0; UIApplication.sharedApplication.idleTimerDisabled = pplat_fullscreen_on() ? YES : NO; }
  id ss = nil; if (@available(iOS 13.0, *)) { ss = fScene.session; fScene = nil; } fWin.hidden = YES; fWin.rootViewController = nil; fWin = nil; fVC = nil;
  if (!user && ss) { if (@available(iOS 13.0, *)) [UIApplication.sharedApplication requestSceneSessionDestruction:ss options:nil errorHandler:nil]; }
  if (user && was == 3) fCmd |= FC_CLOSE; /* (still on its way there: the player simply stays in the app's window) */
  fprintf(stderr, "[film] its own window %s\n", user ? (was == 3 ? "closed: the film stops, its place kept" : "closed before the film went there") : "gone, the film back in the app"); }
void ios_film_disconnect(UIScene *sc) API_AVAILABLE(ios(13.0)) { if (sc == fScene) film_end(1); }
/* its window out of sight (minimised, another space) while the app's own is not: libVLC's film pauses; iOS's own goes
   on in the small window if it starts, else pauses */
void ios_film_background(UIScene *sc, int on) API_AVAILABLE(ios(13.0)) { if (sc != fScene || fState != 3) return; fBg = on; if (!on) return;
  extern AVPlayer *ios_video_avplayer(void); if (!ios_video_avplayer()) { fCmd |= FC_PAUSE; return; }
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 800 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (fState == 3 && fBg && !ios_video_pip()) fCmd |= FC_PAUSE; }); }
/* once a frame (ios_frame_pace), between two of the app's frames */
void ios_film_tick(void) {
  if (!fState && !fCmd) return; int c = fCmd; fCmd = 0;
  if ((c & FC_CLOSE) && player_film_is_away()) player_close_away();
  if (fState == 1 && (!player_open() || CACurrentMediaTime() - fAskedAt > 15)) { fState = 0; fprintf(stderr, "[film] its window never came\n"); } /* (one coming later finds nothing asked: closed) */
  if (fState == 2) { if (!player_open()) film_end(0); else if (c & FC_AWAY) { player_film_away(1); if (player_film_is_away()) fState = 3; else film_end(0); } }
  if (fState == 3 && !player_film_is_away()) { film_end(0); if (player_shown()) player_reapply_window(); return; } /* closed (ended, another film) or back (a failure) */
  if (fState == 3) { VidState vs = video_state();
    if (c & FC_TOGGLE) player_toggle_play(); if (c & FC_SEEK) player_seek_to(fSeekTo); if ((c & FC_PAUSE) && (vs == VID_PLAYING || vs == VID_BUFFERING)) player_toggle_play(); }
  if (fState >= 2) [fVC tick]; }
