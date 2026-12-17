/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* Out of sight on iOS: what Android does with two services.
   - Downloads running, a TV being cast to, or a stream handed to another player (this app serves it): iOS stops an
     app a few seconds after it leaves the screen, unless it plays sound. While any of those is on, a silent sound
     plays, so the downloads, the link to the TV and the local server go on. Nothing is heard and other apps' sound
     is left alone (while casting, the sound session is the app's own, which is what puts its controls on the lock
     screen).
   - Playing on a TV: its name, poster, place and length on the lock screen and in Control Centre, with play, pause,
     10 s back and on, and the slide to a place; headset and Bluetooth buttons too. What is pressed goes to the app
     (pplat_cast_take), as the Android notification's buttons do. */
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <AVFoundation/AVFoundation.h>
#import <MediaPlayer/MediaPlayer.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "phone/phone.h"
#include "phone/ios/ios.h"

enum { A_TOGGLE = 1, A_BACK = 2, A_FWD = 3, A_STOP = 4, A_PLAY = 5, A_PAUSE = 6, A_SEEK = 7 };
static int reasons; static AVAudioPlayer *silent; static UIBackgroundTaskIdentifier bgTask;
static NSData *silence_wav(void) { /* one second of nothing, 8 kHz, one channel, 16 bits */
  int n = 8000 * 2; unsigned char h[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 1,0, 0x40,0x1f,0,0, 0x80,0x3e,0,0, 2,0, 16,0, 'd','a','t','a', 0,0,0,0 };
  unsigned riff = 36 + (unsigned)n; h[4] = riff & 255; h[5] = (riff >> 8) & 255; h[6] = (riff >> 16) & 255; h[7] = riff >> 24; h[40] = n & 255; h[41] = (n >> 8) & 255; h[42] = (n >> 16) & 255; h[43] = (unsigned char)(n >> 24);
  NSMutableData *d = [NSMutableData dataWithBytes:h length:44]; [d increaseLengthBy:(NSUInteger)n]; return d; }
static void session_set(void) { AVAudioSession *s = AVAudioSession.sharedInstance; NSError *e = nil;
  if (ios_video_playing()) return; /* (a film playing here: the sound session is the film's) */
  [s setCategory:AVAudioSessionCategoryPlayback withOptions:(reasons & 2) ? 0 : AVAudioSessionCategoryOptionMixWithOthers error:&e]; [s setActive:YES error:&e]; }
static void apply(void) {
  if (reasons) { if (!silent) { silent = [[AVAudioPlayer alloc] initWithData:silence_wav() error:nil]; silent.numberOfLoops = -1; silent.volume = 0; }
    session_set(); if (!silent.playing) { [silent prepareToPlay]; if (![silent play]) fprintf(stderr, "[ios] the app could not be kept going out of sight\n"); } }
  else if (silent.playing) { [silent stop]; if (!ios_video_playing()) [AVAudioSession.sharedInstance setActive:NO withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation error:nil]; }
}
@interface SBBg : NSObject
@end
@implementation SBBg
- (void)interrupted:(NSNotification *)n { /* a call, another app's sound: on again once it is over */
  if ([n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] == AVAudioSessionInterruptionTypeEnded && reasons) apply(); }
- (void)front:(NSNotification *)n { (void)n; if (reasons & 4) { reasons &= ~4; apply(); } } /* (back from the other player: nothing more to serve it) */
- (void)back:(NSNotification *)n { (void)n; if (!reasons) return; apply(); /* (and a moment's grace from iOS while the sound takes hold) */
  UIApplication *a = UIApplication.sharedApplication; if (bgTask != UIBackgroundTaskInvalid) return;
  bgTask = [a beginBackgroundTaskWithExpirationHandler:^{ [a endBackgroundTask:bgTask]; bgTask = UIBackgroundTaskInvalid; }];
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ if (bgTask != UIBackgroundTaskInvalid) { [a endBackgroundTask:bgTask]; bgTask = UIBackgroundTaskInvalid; } }); }
@end
static SBBg *obs;
void ios_keepalive(int why, int on) {
  int was = reasons; if (on) reasons |= why; else reasons &= ~why; if (was == reasons) return;
  dispatch_block_t go = ^{ if (!obs) { obs = [SBBg new]; bgTask = UIBackgroundTaskInvalid; NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
      [nc addObserver:obs selector:@selector(interrupted:) name:AVAudioSessionInterruptionNotification object:nil];
      [nc addObserver:obs selector:@selector(front:) name:UIApplicationDidBecomeActiveNotification object:nil];
      [nc addObserver:obs selector:@selector(back:) name:UIApplicationDidEnterBackgroundNotification object:nil]; }
    fprintf(stderr, "[ios] kept going out of sight: %s%s%s%s%s\n", reasons & 1 ? "downloads " : "", reasons & 2 ? "a TV " : "", reasons & 4 ? "another player " : "", reasons & 8 ? "a TV's link " : "", reasons ? "" : "no more"); apply(); };
  if (NSThread.isMainThread) go(); else dispatch_async(dispatch_get_main_queue(), go);
}

/* ---- playing on a TV: the lock screen's card and its buttons ---- */
#define NQ 16
static struct { int kind; double val; } Q[NQ]; static int qh, qt; static pthread_mutex_t qmu = PTHREAD_MUTEX_INITIALIZER;
static void press(int kind, double val) { pthread_mutex_lock(&qmu); int n = (qt + 1) % NQ; if (n != qh) { Q[qt].kind = kind; Q[qt].val = val; qt = n; } pthread_mutex_unlock(&qmu); }
int pplat_cast_take(int *kind, double *val) { pthread_mutex_lock(&qmu); int got = qh != qt; if (got) { *kind = Q[qh].kind; *val = Q[qh].val; qh = (qh + 1) % NQ; } pthread_mutex_unlock(&qmu); return got; }
static int cmdOn; static NSString *artUrl; static MPMediaItemArtwork *artPic; static NSMutableSet *artAsked;
static void commands(int on) {
  if (on == cmdOn) return; cmdOn = on; MPRemoteCommandCenter *c = MPRemoteCommandCenter.sharedCommandCenter;
  if (!on) { for (MPRemoteCommand *m in @[ c.playCommand, c.pauseCommand, c.togglePlayPauseCommand, c.stopCommand, c.skipForwardCommand, c.skipBackwardCommand, c.nextTrackCommand, c.previousTrackCommand, c.changePlaybackPositionCommand ]) { [m removeTarget:nil]; m.enabled = NO; } return; }
  MPRemoteCommandHandlerStatus (^h)(int) = ^MPRemoteCommandHandlerStatus(int k) { press(k, 0); return MPRemoteCommandHandlerStatusSuccess; };
  [c.playCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_PLAY); }]; [c.pauseCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_PAUSE); }];
  [c.togglePlayPauseCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_TOGGLE); }]; [c.stopCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_STOP); }];
  c.skipForwardCommand.preferredIntervals = @[ @10 ]; c.skipBackwardCommand.preferredIntervals = @[ @10 ];
  [c.skipForwardCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_FWD); }]; [c.skipBackwardCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_BACK); }];
  [c.nextTrackCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_FWD); }]; [c.previousTrackCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { (void)e; return h(A_BACK); }];
  [c.changePlaybackPositionCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { press(A_SEEK, ((MPChangePlaybackPositionCommandEvent *)e).positionTime); return MPRemoteCommandHandlerStatusSuccess; }];
  for (MPRemoteCommand *m in @[ c.playCommand, c.pauseCommand, c.togglePlayPauseCommand, c.stopCommand, c.skipForwardCommand, c.skipBackwardCommand, c.changePlaybackPositionCommand ]) m.enabled = YES;
}
static void art_fetch(NSString *url) { /* the poster, once, 720 points wide at most */
  if (!artAsked) artAsked = [NSMutableSet set]; if (!url.length || [artAsked containsObject:url]) return; [artAsked addObject:url]; NSURL *u = [NSURL URLWithString:url]; if (!u) return;
  NSMutableURLRequest *rq = [NSMutableURLRequest requestWithURL:u cachePolicy:NSURLRequestUseProtocolCachePolicy timeoutInterval:8]; [rq setValue:@"Mozilla/5.0" forHTTPHeaderField:@"User-Agent"];
  [[NSURLSession.sharedSession dataTaskWithRequest:rq completionHandler:^(NSData *d, NSURLResponse *r, NSError *e) { (void)r; (void)e; UIImage *img = d ? [UIImage imageWithData:d] : nil; if (!img) return;
    dispatch_async(dispatch_get_main_queue(), ^{ if (![artUrl isEqualToString:url]) return; artPic = [[MPMediaItemArtwork alloc] initWithBoundsSize:img.size requestHandler:^UIImage *(CGSize s) { (void)s; return img; }];
      NSMutableDictionary *i = [MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo mutableCopy]; if (i) { i[MPMediaItemPropertyArtwork] = artPic; MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = i; } }); }] resume];
}
/* connected to a TV, a film playing or not: the app kept going out of sight so the link stays (cast.c) */
void pplat_cast_link(int on) { dispatch_async(dispatch_get_main_queue(), ^{ ios_keepalive(8, on); }); }
/* title NULL: nothing plays on the TV any more */
void pplat_cast_notify(const char *title, const char *sub, const char *art, int playing, double pos, double dur) {
  NSString *t = title ? @(title) : nil, *s = sub ? @(sub) : @"", *a = art ? @(art) : @"";
  dispatch_block_t go = ^{
    if (!t) { commands(0); MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = nil; artUrl = nil; artPic = nil; ios_keepalive(2, 0); return; }
    ios_keepalive(2, 1); commands(1);
    if (![a isEqualToString:artUrl ? artUrl : @""]) { artUrl = a; artPic = nil; [artAsked removeObject:a]; art_fetch(a); }
    NSMutableDictionary *i = [NSMutableDictionary dictionary]; i[MPMediaItemPropertyTitle] = t; i[MPMediaItemPropertyArtist] = s;
    if (dur > 0) i[MPMediaItemPropertyPlaybackDuration] = @(dur); i[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(pos); i[MPNowPlayingInfoPropertyPlaybackRate] = @(playing ? 1.0 : 0.0);
    if (artPic) i[MPMediaItemPropertyArtwork] = artPic;
    MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = i;
    if (@available(iOS 13.0, *)) MPNowPlayingInfoCenter.defaultCenter.playbackState = playing ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStatePaused;
  };
  if (NSThread.isMainThread) go(); else dispatch_async(dispatch_get_main_queue(), go);
}

/* the app closed for good (swiped away, or iOS ending it): what kept it going out of sight ends with it, and so do the
   things it left on the lock screen and in the notifications (the downloads' running note, the TV's card), as
   Android ends its services and their notifications (iOS then ends the process itself) */
#import <UserNotifications/UserNotifications.h>
void pplat_app_ended(void) {
  dispatch_block_t go = ^{ reasons = 0; if (silent.playing) [silent stop];
    commands(0); MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = nil;
    UNUserNotificationCenter *nc = UNUserNotificationCenter.currentNotificationCenter; [nc removeDeliveredNotificationsWithIdentifiers:@[ @"dl-progress" ]]; [nc removePendingNotificationRequestsWithIdentifiers:@[ @"dl-progress" ]];
    if (bgTask != UIBackgroundTaskInvalid) { [UIApplication.sharedApplication endBackgroundTask:bgTask]; bgTask = UIBackgroundTaskInvalid; }
    fprintf(stderr, "[ios] the app ended: nothing kept going out of sight\n"); };
  if (NSThread.isMainThread) go(); else dispatch_sync(dispatch_get_main_queue(), go);
}

/* development installs: a new build is put on the phone over the cable, and iOS will not finish updating an app that
   is still running (this one keeps itself running while it downloads or casts), so an install waited minutes. The Mac
   drops Library/Caches/sb_quit (only the developer's tools can reach the app's folder) and the app ends itself within
   a second, cleanly, so the install goes straight on */
/* development tests of the crash reports on a real phone, from the Mac (the same folder only its tools can reach):
   sb_test_crash a crash, sb_test_objc an Objective-C exception nobody catches, sb_test_hang the main thread stuck
   20 s; each in a function of its own, on the main thread, so the report names this very line */
__attribute__((noinline)) static void sb_test_crash_here(void) { volatile int *p = (volatile int *)8; *p = 1; }
__attribute__((noinline)) static void sb_test_objc_here(void) { [NSException raise:@"SBTestException" format:@"a test from the Mac"]; __asm__ volatile(""); } /* (the empty asm: no tail call, so this frame stays on the stack and names the report) */
__attribute__((noinline)) static void sb_test_hang_here(void) { double t0 = CACurrentMediaTime(); volatile unsigned long n = 0; while (CACurrentMediaTime() - t0 < 20) n++; __asm__ volatile(""); } /* (busy, as a real freeze is: a sleep is cut short by the watchdog's signal) */
static void test_trigger(NSString *name, int what) { NSString *f = [NSHomeDirectory() stringByAppendingPathComponent:[@"Library/Caches/" stringByAppendingString:name]];
  if (![NSFileManager.defaultManager fileExistsAtPath:f]) return; [NSFileManager.defaultManager removeItemAtPath:f error:nil]; fprintf(stderr, "[ios] test from the Mac: %s\n", name.UTF8String);
  dispatch_async(dispatch_get_main_queue(), ^{ if (what == 1) sb_test_crash_here(); else if (what == 2) sb_test_objc_here(); else sb_test_hang_here(); }); }
static NSDate *startedAt;
__attribute__((constructor)) static void quit_watch(void) { startedAt = [NSDate date];
  static dispatch_source_t t; t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
  dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), NSEC_PER_SEC, NSEC_PER_SEC / 4);
  dispatch_source_set_event_handler(t, ^{ @autoreleasepool { NSString *f = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Caches/sb_quit"];
    if ([NSFileManager.defaultManager fileExistsAtPath:f]) { NSDate *m = [NSFileManager.defaultManager attributesOfItemAtPath:f error:nil].fileModificationDate; [NSFileManager.defaultManager removeItemAtPath:f error:nil];
      if (m && [m timeIntervalSinceDate:startedAt] < 0) fprintf(stderr, "[ios] an old request to end (left from before this start): ignored\n"); /* (the app was not running when the Mac asked: the request is not for this run; it ended the app 2 s after a start, the user saw a crash) */
      else { fprintf(stderr, "[exit] ending for an update from the Mac\n"); fflush(stderr); exit(0); } }
    test_trigger(@"sb_test_crash", 1); test_trigger(@"sb_test_objc", 2); test_trigger(@"sb_test_hang", 3); } });
  dispatch_resume(t); }
