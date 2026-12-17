/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* video.h on iOS: the video plane under the app, played by libVLC (MobileVLCKit carries the same libVLC 3 the
   Android app uses), in a view of its own under SDL's (which is clear where the picture shows). The twin of
   VideoPlane.java: the same options, the same watches (a stream that stops, a picture that freezes, a connection
   dropped), the same sizes (fit, fill, zoom, a pinch, a box for a preview), the same clock for the player.
   libVLC decodes every format and sound (DTS and TrueHD included). The app draws its own subtitles; the file's own
   stay off until the player asks for one. Everything here runs on the main thread (SDL's loop is on it); a stream
   let go is stopped and released on a thread of its own, since a stream that stopped answering can hold libVLC's
   stop for minutes. */
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#include <vlc/vlc.h>
#include <SDL2/SDL.h>
#include <math.h>
#include <ctype.h>
#include <pthread.h>
#include "core/video.h"
#include "phone/phone.h"
#include "phone/ios/ios.h"

static libvlc_instance_t *vlc;
static libvlc_media_player_t *player;
static UIView *view;
static unsigned gen; /* the player the events belong to: one let go says nothing more */
/* 0 idle, 1 loading, 2 playing, 3 paused, 4 buffering, 5 ended, 6 error */
static long long jState, jPos, jDur, jW, jH, jLive; static float jBuffering = 100;
static double posAt; /* when jPos was read */
static char jError[96];
static int spuWanted = -2, retries, stalls, recoveries, vouts; static NSString *lastUrl;
static int userPaused, liveSrc;
static int dispN = -1, freezeFixes; static long long dispPos, clockT = -1; static double fixAt, clockAt, dispAt, trackAt;
static NSString *sizeMode = @"fit"; static float pinchK = -1, pinchFrom = 1; static int boxed;
static float curK = 1, curTx, curTy;
/* another screen (a cable, AirPlay's screen mirroring): the film's view goes into a window of its own there, the
   controls stay here (see "another screen" below) */
static int extOn; static UIWindow *extWin; static void ext_watch(void); static int avRelayed, avSeekAny;
/* an iPad's film window (film_ios.m): the film's view there, whole, while the app's window browses */
static UIView *filmHost;
/* the second player, iOS's own (see "iOS's own player" below) */
@class SBPip;
static int avHasVideo; static AVPlayer *av; static AVPlayerItem *avItem; static AVPlayerLayer *avLayer; static AVPlayerItemVideoOutput *avOut; static AVPictureInPictureController *pip; static SBPip *pipDel;
static NSString *avSkip; static int avReady, avEnded, pipOn; static long long avStart; static float avRate = 1; static double avOpenAt; static id avEndObs; static char avHdr[24];
static void av_drop(void); static int av_wanted(NSString *url); static void av_open(NSString *url, long long startMs); static void av_poll(void); static void ensure(void); static void snap_image(CGImageRef ci);
/* the player's own moments for Share logs, as the TVs and Android write them ("[video] ev"): opening, the first picture
   and how long it took, each real wait (half a second or more), an error with its code, the end (SHARE 40) */
static double evOpenAt, evWaitAt; static int evPic; static double now_s(void);
static void ev_open(const char *who) { evOpenAt = now_s(); evWaitAt = 0; evPic = 0; fprintf(stderr, "[video] ev opening (%s)\n", who); }
static void ev_pic(void) { if (evPic) return; evPic = 1; fprintf(stderr, "[video] ev first picture after %d ms\n", (int)((now_s() - evOpenAt) * 1000)); }
static void ev_wait(int waiting, double posS) { if (!evPic) return; if (waiting) { if (!evWaitAt) evWaitAt = now_s(); return; } if (evWaitAt) { int w = (int)((now_s() - evWaitAt) * 1000); evWaitAt = 0; if (w >= 500) fprintf(stderr, "[video] ev waited %d ms at %.0f s\n", w, posS); } }

static double now_s(void) { return CACurrentMediaTime(); }
static void applySize(void); static void reopen(long long atMs); static void recover(const char *why); static void on_event(const libvlc_event_t *ev, void *ud);

/* ---- the view: the whole window, under the app's drawing; moved and scaled as one (a GPU transform) ---- */
static CGSize win_size(void) { UIWindow *w = ios_window(); return w ? w.bounds.size : CGSizeMake(1, 1); }
static UIView *host(void) { return filmHost ? filmHost : extOn && extWin ? extWin.rootViewController.view : (UIView *)ios_window(); } /* where the film's view is: this screen's window, the film's own window, or the other screen's */
static int away(void) { return filmHost || (extOn && extWin); } /* (in a window of its own: whole there, no moves or sizes of the player's) */
static void place(void) { if (!view) return; CGSize s = away() ? host().bounds.size : win_size(); CGRect b = CGRectMake(0, 0, s.width, s.height);
  if (filmHost) { BOOL h = av != nil; if (view.hidden != h) view.hidden = h; } /* (iOS's own player shows it there itself) */
  if (!CGRectEqualToRect(view.bounds, b)) view.bounds = b; CGPoint c = CGPointMake(s.width / 2, s.height / 2); if (!CGPointEqualToPoint(view.center, c)) view.center = c;
  if (avLayer && !CGRectEqualToRect(avLayer.frame, b)) { [CATransaction begin]; [CATransaction setDisableActions:YES]; avLayer.frame = b; [CATransaction commit]; } }
static void xf(float k, float tx, float ty) { curK = k; curTx = tx; curTy = ty; if (view) view.transform = away() ? CGAffineTransformIdentity : CGAffineTransformMake(k, 0, 0, k, tx, ty); } /* (on the other screen: kept for the way back, the film whole there) */
static void xf_stop(void) { if (!view) return; CALayer *p = view.layer.presentationLayer; if (view.layer.animationKeys.count && p) { CGAffineTransform t = p.affineTransform; [view.layer removeAllAnimations]; view.transform = t; curK = (float)t.a; curTx = (float)t.tx; curTy = (float)t.ty; } }
/* each stream in a view of its own: one let go keeps its own (taken off the screen at once) while it ends, so it
   never draws over the next */
static void new_view(void) {
  UIView *w = host(); if (!w) return; UIView *old = view; UIView *v = [[UIView alloc] initWithFrame:w.bounds];
  v.backgroundColor = UIColor.blackColor; v.userInteractionEnabled = NO; v.clipsToBounds = YES;
  [w insertSubview:v atIndex:0]; view = v; place(); view.transform = away() ? CGAffineTransformIdentity : CGAffineTransformMake(curK, 0, 0, curK, curTx, curTy);
  if (old) [old removeFromSuperview]; /* (its last picture gone with it: black under the page until the next one's first) */
}

/* ---- the players ---- */
static const libvlc_event_type_t EVS[] = { libvlc_MediaPlayerOpening, libvlc_MediaPlayerPlaying, libvlc_MediaPlayerPaused, libvlc_MediaPlayerBuffering, libvlc_MediaPlayerEndReached, libvlc_MediaPlayerEncounteredError,
  libvlc_MediaPlayerTimeChanged, libvlc_MediaPlayerLengthChanged, libvlc_MediaPlayerVout, libvlc_MediaPlayerESAdded, libvlc_MediaPlayerESSelected, libvlc_MediaPlayerSnapshotTaken };
#define NEV (sizeof EVS / sizeof EVS[0])
static void retire(void) {
  av_drop(); libvlc_media_player_t *old = player; if (!old) return; player = NULL; unsigned g = gen++;
  libvlc_event_manager_t *em = libvlc_media_player_event_manager(old); for (unsigned i = 0; i < NEV; i++) libvlc_event_detach(em, EVS[i], on_event, (void *)(uintptr_t)g);
  libvlc_audio_set_volume(old, 0); /* (silent at once: its sound never heard over the next one) */
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ double t0 = now_s(); libvlc_media_player_stop(old); libvlc_media_player_release(old);
    double ms = (now_s() - t0) * 1000; if (ms > 1500) { fprintf(stderr, "[video] a stream let go after %.0f ms (off the main thread)\n", ms);
      /* it may have held the decoder all that time: the stream playing now, its picture still or never there, is opened again at once */
      dispatch_async(dispatch_get_main_queue(), ^{ if (player && lastUrl && !userPaused && jState != 3 && jState != 5 && jState != 6 && (vouts == 0 || now_s() - dispAt > 1.2)) recover("the video decoder free again"); }); } });
}
static void fresh(void) { /* a new player on the same screen, the events and the output as the first one */
  if (!vlc) return; retire(); new_view(); player = libvlc_media_player_new(vlc); if (!player) return;
  libvlc_event_manager_t *em = libvlc_media_player_event_manager(player); for (unsigned i = 0; i < NEV; i++) libvlc_event_attach(em, EVS[i], on_event, (void *)(uintptr_t)gen);
  libvlc_media_player_set_nsobject(player, (__bridge void *)view); dispN = -1; dispAt = 0; vouts = 0;
}
/* the pictures shown so far (libVLC's own count), -1 unknown */
static int shown(void) { if (!player) return -1; libvlc_media_t *m = libvlc_media_player_get_media(player); if (!m) return -1; libvlc_media_stats_t st; int ok = libvlc_media_get_stats(m, &st); libvlc_media_release(m); return ok ? st.i_displayed_pictures : -1; }
/* the picture's size from its track (the width as shown: a stretched pixel counted); 1 when the film has a picture at all */
static double jFps;
static int track_size(long long *w, long long *h) {
  if (!player) return 0; libvlc_media_t *m = libvlc_media_player_get_media(player); if (!m) return 0; libvlc_media_track_t **tr = NULL; unsigned n = libvlc_media_tracks_get(m, &tr); int has = 0;
  for (unsigned i = 0; i < n; i++) if (tr[i]->i_type == libvlc_track_video && tr[i]->video) { has = 1; libvlc_video_track_t *v = tr[i]->video;
      if (v->i_frame_rate_num > 0 && v->i_frame_rate_den > 0) jFps = (double)v->i_frame_rate_num / v->i_frame_rate_den; /* (the film's rate: stats, libass's animation steps, the glass copies' size) */
      if (w && h && v->i_width > 0 && v->i_height > 0) { *w = v->i_width; *h = v->i_height; if (v->i_sar_num > 0 && v->i_sar_den > 0 && v->i_sar_num != v->i_sar_den) *w = *w * v->i_sar_num / v->i_sar_den; } break; }
  if (tr) libvlc_media_tracks_release(tr, n); libvlc_media_release(m); return has;
}
static int hasVideo(void) { return vouts > 0 || track_size(NULL, NULL); }
static void read_size(void) { if (av) { CGSize ps = avItem.presentationSize; if (ps.width > 0 && ps.height > 0) { jW = (long long)ps.width; jH = (long long)ps.height; } return; }
  long long w = 0, h = 0; track_size(&w, &h);
  if (w <= 0 || h <= 0) { unsigned pw = 0, ph = 0; if (player && libvlc_video_get_size(player, 0, &pw, &ph) == 0) { w = pw; h = ph; } }
  if (w > 0 && h > 0) { jW = w; jH = h; } }

/* the output attached afresh and the film opened again where it is (at most 4 times a film) */
static void recover(const char *why) { if (!player || !lastUrl || recoveries >= 4) return; recoveries++; long long at = libvlc_media_player_get_time(player); if (at < 0) at = 0;
  fprintf(stderr, "[video] no picture (%s): opened again at %lld ms (%d)\n", why, at, recoveries); reopen(at); }

static void open_url(NSString *url, long long startMs) {
  if (av_wanted(url)) { av_open(url, startMs); return; }
  if (!vlc) ensure(); if (!vlc) { jState = 6; snprintf(jError, sizeof jError, "VLC_ERROR"); return; }
  libvlc_media_t *m = libvlc_media_new_location(vlc, url.UTF8String); if (!m) return;
  if ([url hasPrefix:@"file:"]) libvlc_media_add_option(m, ":file-caching=150");
  libvlc_media_add_option(m, ":http-user-agent=StremioOrigin/0.1 (iOS; phone)"); libvlc_media_add_option(m, ":sub-language=none"); libvlc_media_add_option(m, ":sub-track=-1");
  libvlc_media_add_option(m, ":http-reconnect"); if (startMs > 0) libvlc_media_add_option(m, [NSString stringWithFormat:@":start-time=%.3f", startMs / 1000.0].UTF8String);
  fresh(); if (!player) { libvlc_media_release(m); return; } libvlc_media_player_set_media(player, m); libvlc_media_release(m); ev_open("libVLC"); libvlc_media_player_play(player);
}
static void reopen(long long atMs) { if ((!player && !av) || !lastUrl) return; int spu = spuWanted; open_url(lastUrl, liveSrc ? 0 : atMs); if (spu != -2) spuWanted = spu; }

/* ---- what libVLC tells (its own threads): taken on the main thread, from the player that is the current one ---- */
static int snapFails, snapOff; /* copies libVLC couldn't make in a row (a 4K 10-bit frame it can't convert); 5: none asked again for this film */
static double snapK = 1; static unsigned char *snapOut; static int snapW, snapH, snapBusy, snapAskW, snapAskH; static double snapAt; static void snap_ready(NSString *file);
static void spu_off(void) { if (spuWanted == -2 && player && libvlc_video_get_spu(player) != -1) libvlc_video_set_spu(player, -1); } /* the file's subtitles stay off until the player asks (it shows its own) */
static void on_event(const libvlc_event_t *ev, void *ud) {
  unsigned g = (unsigned)(uintptr_t)ud; int type = ev->type; long long a = 0; float f = 0; NSString *file = nil;
  if (type == libvlc_MediaPlayerTimeChanged) a = ev->u.media_player_time_changed.new_time; else if (type == libvlc_MediaPlayerLengthChanged) a = ev->u.media_player_length_changed.new_length;
  else if (type == libvlc_MediaPlayerVout) a = ev->u.media_player_vout.new_count; else if (type == libvlc_MediaPlayerBuffering) f = ev->u.media_player_buffering.new_cache;
  else if (type == libvlc_MediaPlayerSnapshotTaken && ev->u.media_player_snapshot_taken.psz_filename) file = @(ev->u.media_player_snapshot_taken.psz_filename);
  dispatch_async(dispatch_get_main_queue(), ^{ if (g != gen || !player) return;
    switch (type) {
      case libvlc_MediaPlayerOpening: jState = 1; break;
      case libvlc_MediaPlayerPlaying: jState = 2; spu_off(); break;
      case libvlc_MediaPlayerPaused: jState = 3; break;
      case libvlc_MediaPlayerBuffering: jBuffering = f; if (!userPaused) ev_wait(f < 100.0f, jPos / 1000.0); break; /* it says this all the time while playing: a real wait is the time not moving (video_pump sees it) */
      case libvlc_MediaPlayerEndReached: fprintf(stderr, "[video] end reached at %lld of %lld\n", jPos, jDur); fprintf(stderr, "[video] ev end at %.0f s of %.0f s\n", jPos / 1000.0, jDur / 1000.0); jState = 5; break;
      case libvlc_MediaPlayerEncounteredError: /* a connection dropped mid-film: twice again from where it was, then the player hears it */
        if (jLive == 1 && jPos > 0 && retries < 2 && lastUrl) { retries++; long long at = jPos; unsigned g2 = gen; fprintf(stderr, "[video] dropped at %lld ms: again (%d)\n", at, retries);
          dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 600 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (g2 == gen) reopen(at); }); }
        else { jState = 6; snprintf(jError, sizeof jError, "VLC_ERROR"); fprintf(stderr, "[video] error at %lld\n", jPos); fprintf(stderr, "[video] ev error at %.0f s (libVLC gives no code)\n", jPos / 1000.0); } break;
      case libvlc_MediaPlayerTimeChanged: jPos = a; posAt = now_s(); if (jLive == 0 && jPos > 0) jLive = 1; if (jW <= 0 && ![sizeMode isEqualToString:@"fit"]) applySize(); break;
      case libvlc_MediaPlayerLengthChanged: jDur = a; break;
      case libvlc_MediaPlayerVout: vouts = (int)a; if (vouts > 0) { ev_pic(); jLive = 1; jW = jH = 0; read_size(); applySize(); } break;
      case libvlc_MediaPlayerESAdded: case libvlc_MediaPlayerESSelected: spu_off(); break;
      case libvlc_MediaPlayerSnapshotTaken: snap_ready(file); break;
      default: break;
    } });
}

/* ---- iOS's own player (AVPlayer), for the streams iOS opens itself: MP4, MOV and HLS. libVLC draws through OpenGL,
   which iOS shows in the standard range only and keeps inside the app; its own player shows HDR10, HLG and Dolby
   Vision as they are, and its picture can leave the app as the small window (picture in picture) when the user goes
   home while a film plays, as on Android. It feeds the same state the player reads (video_pump) and sits in the same
   view (fit, fill, zoom, a pinch, a box). Whatever it cannot open or play (a codec, a sound track it has no decoder
   for) goes to libVLC at the same place, so nothing plays worse than before. SB_NOAV=1 keeps everything on libVLC. ---- */
@interface SBPip : NSObject <AVPictureInPictureControllerDelegate>
@end
@implementation SBPip
- (void)pictureInPictureControllerWillStartPictureInPicture:(AVPictureInPictureController *)c { (void)c; pipOn = 1; fprintf(stderr, "[pip] in\n"); }
- (void)pictureInPictureController:(AVPictureInPictureController *)c failedToStartPictureInPictureWithError:(NSError *)e { (void)c; pipOn = 0; fprintf(stderr, "[pip] did not start: %s\n", e.localizedDescription.UTF8String); }
- (void)pictureInPictureControllerDidStopPictureInPicture:(AVPictureInPictureController *)c { (void)c; pipOn = 0; fprintf(stderr, "[pip] out\n"); unsigned g = gen;
  /* brought back (the app comes up), or the small window closed (it does not): then the film stops */
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (g == gen && av && !pipOn && !ios_active()) { video_pause(); fprintf(stderr, "[pip] closed: the film stopped\n"); } }); }
- (void)pictureInPictureController:(AVPictureInPictureController *)c restoreUserInterfaceForPictureInPictureStopWithCompletionHandler:(void (^)(BOOL))done { (void)c; done(YES); }
@end
static int av_wanted(NSString *url) {
  if (!url || getenv("SB_NOAV") || (avSkip && [avSkip isEqualToString:url])) return 0;
  NSString *ext = [NSURLComponents componentsWithString:url].path.pathExtension.lowercaseString;
  return [ext isEqualToString:@"mp4"] || [ext isEqualToString:@"m4v"] || [ext isEqualToString:@"mov"] || [ext isEqualToString:@"m3u8"];
}
static void av_drop(void) {
  if (!av) return; gen++; [av pause]; if (avEndObs) { [NSNotificationCenter.defaultCenter removeObserver:avEndObs]; avEndObs = nil; }
  /* let go of everything at once: an HDR film's player kept alive (the small window's controller holding its layer, its
     loading still going) held iOS's HDR brightness up for ~15 s after the player closed: every loader opened then was
     brighter. Hidden first, the small window's automatic start off, its loading cancelled */
  avLayer.hidden = YES; if (@available(iOS 14.2, *)) { if (pip) pip.canStartPictureInPictureAutomaticallyFromInline = NO; }
  [avItem cancelPendingSeeks]; [avItem.asset cancelLoading]; if (avOut) { [avItem removeOutput:avOut]; }
  if (pip) { if (pip.isPictureInPictureActive) [pip stopPictureInPicture]; pip.delegate = nil; pip = nil; } pipOn = 0;
  [avLayer removeFromSuperlayer]; avLayer.player = nil; avLayer = nil; [av replaceCurrentItemWithPlayerItem:nil]; av = nil; avItem = nil; avOut = nil; avReady = 0; avEnded = 0; avHdr[0] = 0; avHasVideo = 0; avRelayed = 0; avSeekAny = 0;
}
static void av_fail(const char *why) { /* handed to libVLC, where it was */
  if (!av || !lastUrl) return; long long at = jPos > 0 ? jPos : avStart;
  if ([lastUrl hasPrefix:@"http://127.0.0.1:"] && [lastUrl containsString:@"/h/"]) { /* the app's own converted stream (src/core/hproxy.c): its master playlist refused, the segments' playlist straight; else the player goes back to the file itself in libVLC (player.c) */
    NSRange mr = [lastUrl rangeOfString:@"/master.m3u8"]; if (mr.location != NSNotFound) { NSString *u = [[lastUrl substringToIndex:mr.location + 1] stringByAppendingFormat:@"index.m3u8%@", [lastUrl substringFromIndex:mr.location + 12]]; /* (its start moment kept) */ fprintf(stderr, "[video] iOS's own player refused the master playlist (%s): the segments' playlist\n", why ? why : "?");
      lastUrl = u; av_drop(); av_open(u, at); return; }
    fprintf(stderr, "[video] iOS's own player can't play the converted stream (%s)\n", why ? why : "?"); av_drop(); jState = 6; snprintf(jError, sizeof jError, "AV_ERROR: %s", why ? why : "?"); return; } fprintf(stderr, "[video] iOS's own player leaves it (%s): libVLC takes it at %lld ms\n", why ? why : "?", at);
  avSkip = lastUrl; av_drop(); vouts = 0; jW = jH = 0; open_url(lastUrl, liveSrc ? 0 : at);
}
static void av_open(NSString *url, long long startMs) {
  retire(); new_view(); if (!view) return;
  /* AirPlay: the TV fetches the film itself, so the app's own local addresses (127.0.0.1: a torrent, a converted
     stream, a stream with its own headers) are handed to it through the relay on the Wi-Fi (air_ios.m); one it can't
     reach plays here, and only its sound goes there */
  NSString *use = url; int relayed = 0; extern int ios_air_route(char *name, int cap); extern int ios_air_relay(const char *url, char *out, size_t cap);
  if ([url hasPrefix:@"http://127.0.0.1:"] && ios_air_route(NULL, 0) == 1) { char rb[2048]; if (ios_air_relay(url.UTF8String, rb, sizeof rb)) { use = @(rb); relayed = 1; } }
  NSURL *u = [NSURL URLWithString:use]; if (!u) { avSkip = url; open_url(url, startMs); return; }
  [AVAudioSession.sharedInstance setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeMoviePlayback options:0 error:nil]; [AVAudioSession.sharedInstance setActive:YES error:nil];
  avItem = [AVPlayerItem playerItemWithURL:u]; avItem.audioTimePitchAlgorithm = AVAudioTimePitchAlgorithmTimeDomain;
  av = [AVPlayer playerWithPlayerItem:avItem]; av.allowsExternalPlayback = ![use hasPrefix:@"http://127."] && ![use hasPrefix:@"http://localhost"]; av.usesExternalPlaybackWhileExternalScreenIsActive = YES; avRelayed = relayed; /* the film itself on an Apple TV or an AirPlay TV, and on a cable's screen (iOS's own external playback), wherever the TV can reach it */
  if ([url hasPrefix:@"http://127.0.0.1:"] && [url containsString:@"/h/"]) { av.automaticallyWaitsToMinimizeStalling = NO; } /* (the app's converted stream: shown as soon as it can, as libVLC did; a stall waits there) */
  avLayer = [AVPlayerLayer playerLayerWithPlayer:av]; avLayer.videoGravity = AVLayerVideoGravityResizeAspect; avLayer.frame = view.bounds; avLayer.hidden = YES; [view.layer addSublayer:avLayer]; /* (hidden until its first picture: an HDR picture attached under the loader turned iOS's HDR brightness up at once, the whole loader brighter) */
  avReady = 0; avEnded = 0; avStart = startMs; avOpenAt = now_s(); ev_open("iOS's own player"); vouts = 0; dispN = -1; avHdr[0] = 0; unsigned g = gen;
  avEndObs = [NSNotificationCenter.defaultCenter addObserverForName:AVPlayerItemDidPlayToEndTimeNotification object:avItem queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { (void)n; if (g == gen && av) { avEnded = 1; fprintf(stderr, "[video] ev end at %.0f s of %.0f s\n", jPos / 1000.0, jDur / 1000.0); fprintf(stderr, "[video] end reached at %lld of %lld\n", jPos, jDur); } }];
  if ([AVPictureInPictureController isPictureInPictureSupported]) { if (!pipDel) pipDel = [SBPip new]; pip = [[AVPictureInPictureController alloc] initWithPlayerLayer:avLayer]; pip.delegate = pipDel;
    if (@available(iOS 14.2, *)) pip.canStartPictureInPictureAutomaticallyFromInline = filmHost == nil; } /* (in the film's window iOS's own controller has the small window) */
  fprintf(stderr, "[video] iOS's own player%s%s\n", pip ? " (the small window ready)" : "", relayed ? " (AirPlay: through the relay)" : av.allowsExternalPlayback ? "" : " (a local address: AirPlay can't reach it)"); [av play]; if (avRate != 1) av.rate = avRate;
}
/* its state, read 25 times a second (the same timer as libVLC's clock) */
static void av_poll(void) {
  if (!av || !avItem) return;
  if (avItem.status == AVPlayerItemStatusFailed || av.status == AVPlayerStatusFailed) { NSError *e = avItem.error ? avItem.error : av.error; fprintf(stderr, "[video] ev error at %.0f s (%s %ld)\n", jPos / 1000.0, e ? e.domain.UTF8String : "?", e ? (long)e.code : 0L); av_fail(e.localizedDescription.UTF8String); return; }
  if (avItem.status != AVPlayerItemStatusReadyToPlay) { jState = 1; int conv = [lastUrl containsString:@"/h/"] && [lastUrl hasPrefix:@"http://127.0.0.1:"]; if (now_s() - avOpenAt > (conv ? (getenv("SB_AVWAIT") ? atoi(getenv("SB_AVWAIT")) : 60) : 20)) av_fail(conv ? "no answer in 60 s" : "no answer in 20 s"); return; } /* (TEMPORARY SB_AVWAIT: a longer wait, for a film far heavier than the link) */ /* (the app's converted stream: made as it is read, a slow source takes longer) */
  if (!avReady) { avReady = 1; int vAny = 0, vOK = 0, aAny = 0, aOK = 0;
    for (AVPlayerItemTrack *t in avItem.tracks) { AVAssetTrack *a = t.assetTrack; if (!a) continue; int ok = a.playable && a.decodable;
      if ([a.mediaType isEqualToString:AVMediaTypeVideo]) { vAny = 1; vOK |= ok; avHasVideo = 1;
        CMFormatDescriptionRef fd = (__bridge CMFormatDescriptionRef)a.formatDescriptions.firstObject; if (fd && !avHdr[0]) { FourCharCode cc = CMFormatDescriptionGetMediaSubType(fd); CFTypeRef tf = CMFormatDescriptionGetExtension(fd, kCMFormatDescriptionExtension_TransferFunction);
          int dvBox = 0; { CFDictionaryRef at = CMFormatDescriptionGetExtension(fd, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms); if (at && CFGetTypeID(at) == CFDictionaryGetTypeID()) dvBox = CFDictionaryContainsKey(at, CFSTR("dvcC")) || CFDictionaryContainsKey(at, CFSTR("dvvC")) || CFDictionaryContainsKey(at, CFSTR("dvwC")); } /* (Dolby Vision 8.x: an hvc1 picture with its record) */
          snprintf(avHdr, sizeof avHdr, "%s", cc == 'dvh1' || cc == 'dvhe' || cc == 'dva1' || cc == 'dvav' ? "DolbyVision" : dvBox ? "DolbyVision (HDR10 base)" : tf && CFEqual(tf, kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ) ? "HDR10" : tf && CFEqual(tf, kCMFormatDescriptionTransferFunction_ITU_R_2100_HLG) ? "HLG" : "none"); } }
      else if ([a.mediaType isEqualToString:AVMediaTypeAudio]) { aAny = 1; aOK |= ok; } }
    if ((vAny && !vOK) || (aAny && !aOK)) { av_fail(vAny && !vOK ? "a picture it has no decoder for" : "a sound track it has no decoder for"); return; }
    AVMediaSelectionGroup *lg = [avItem.asset mediaSelectionGroupForMediaCharacteristic:AVMediaCharacteristicLegible]; if (lg && spuWanted == -2) [avItem selectMediaOption:nil inMediaSelectionGroup:lg]; /* the file's subtitles stay off until the player asks (it shows its own) */
    if (avStart > 0 && (avSeekAny || !([lastUrl hasPrefix:@"http://127.0.0.1:"] && [lastUrl containsString:@"/h/"] && [lastUrl containsString:@"?t="]))) [av seekToTime:CMTimeMake(avStart, 1000) toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero]; /* (the app's converted stream starts where its playlist says: the keyframe at or before the resume point; a seek to the exact second made it load 10 s more first) */
    if (getenv("SB_AVSOLO")) { for (UIView *o in view.superview.subviews) if (o != view) o.hidden = YES; fprintf(stderr, "[video] TEMPORARY SB_AVSOLO: everything the app draws is hidden, iOS's picture alone\n"); }
    fprintf(stderr, "[video] iOS's own player ready: picture %s\n", avHdr[0] ? avHdr : "(a stream in parts: said as it plays)"); }
  CMTime d = avItem.duration; jDur = CMTIME_IS_NUMERIC(d) && CMTimeGetSeconds(d) > 0 ? (long long)(CMTimeGetSeconds(d) * 1000) : 0;
  read_size(); double cur = CMTimeGetSeconds(av.currentTime); long long t = cur > 0 ? (long long)(cur * 1000) : 0; if (t != jPos) { jPos = t; posAt = now_s(); }
  if (!vouts && av.externalPlaybackActive && avReady && cur > 0) { vouts = 1; jLive = 1; avLayer.hidden = NO; fprintf(stderr, "[video] playing on the other screen (iOS's external playback)\n"); } /* (AirPlay: the picture is the TV's, never shown here) */
  if (!vouts && filmHost && avReady && cur > 0) { vouts = 1; jLive = 1; avLayer.hidden = NO; fprintf(stderr, "[video] playing in the film's own window\n"); } /* (its picture shown by iOS's own controller there: this layer, out of sight, may never say ready) */
  if (avLayer.readyForDisplay && !vouts) { vouts = 1; jLive = 1; applySize(); avLayer.hidden = NO; fprintf(stderr, "[video] first picture: shown\n"); ev_pic(); } if (!jLive && jPos > 0 && !avHasVideo) jLive = 1; /* (sound alone: there once its time moves; a film only once its first picture is ready, never its subtitles over black) */
  if (!userPaused && !avEnded) ev_wait(av.timeControlStatus == AVPlayerTimeControlStatusWaitingToPlayAtSpecifiedRate, jPos / 1000.0); /* (a real wait: iOS holding the film for more of it) */
  double ahead = 0; for (NSValue *v in avItem.loadedTimeRanges) { CMTimeRange r = v.CMTimeRangeValue; double a = CMTimeGetSeconds(r.start), b = a + CMTimeGetSeconds(r.duration); if (cur >= a - 0.5 && cur <= b) ahead = b - cur; }
  jBuffering = avItem.playbackLikelyToKeepUp || avItem.playbackBufferFull ? 100 : (float)fmin(99, ahead * 1000 / 300);
  jState = avEnded ? 5 : av.timeControlStatus == AVPlayerTimeControlStatusPaused ? (userPaused || jLive ? 3 : 1) : jLive ? 2 : 1; /* (waiting for more: playing with its time still, which video_pump shows as a wait) */
  { static double lastKick; /* the app's converted stream plays without iOS's own waiting (it starts sooner): a stall there sets the
       speed to 0 and iOS never starts again by itself (seen: "playing", speed 0, its time still, 50 s loaded). Started again once there is enough */
    if (!av.automaticallyWaitsToMinimizeStalling && avReady && !userPaused && !avEnded && av.rate == 0 && (avItem.playbackLikelyToKeepUp || avItem.playbackBufferFull || ahead > 3) && now_s() - lastKick > 1) {
      lastKick = now_s(); [av playImmediatelyAtRate:avRate]; fprintf(stderr, "[video] iOS's player had stopped at %.1f s with %.0f s loaded: started again\n", cur, ahead); }
    /* once its time moves, stalls are iOS's own again: it waits until it can keep going and the player shows that as a
       wait (restarted at 3 s loaded on a link slower than the film, it played and stopped every few seconds, the pause
       button up: "pauses and plays by itself") */
    if (!av.automaticallyWaitsToMinimizeStalling && avReady && cur > 0.5 && av.rate > 0 && jLive) { av.automaticallyWaitsToMinimizeStalling = YES; fprintf(stderr, "[video] playing: stalls left to iOS's own waiting from %.1f s\n", cur); } }
  { static double lastDiag; static long errSeen; if (getenv("SB_AVDIAG") && now_s() - lastDiag >= 1) { lastDiag = now_s(); /* TEMPORARY: why iOS's player waits */
      char rg[200] = ""; int o = 0; for (NSValue *v in avItem.loadedTimeRanges) { CMTimeRange r = v.CMTimeRangeValue; double a = CMTimeGetSeconds(r.start); if (o < 180) o += snprintf(rg + o, sizeof rg - o, " %.1f-%.1f", a, a + CMTimeGetSeconds(r.duration)); }
      NSString *why = av.reasonForWaitingToPlay; AVPlayerItemAccessLogEvent *ae = avItem.accessLog.events.lastObject;
      fprintf(stderr, "[avdiag] t %.2f rate %.2f status %d wait %s | loaded%s | keepUp %d full %d empty %d | display %d | stalls %ld, dropped %ld, indicated %.0f obs %.0f\n", cur, av.rate, (int)av.timeControlStatus, why ? why.UTF8String : "-", rg,
        avItem.playbackLikelyToKeepUp, avItem.playbackBufferFull, avItem.playbackBufferEmpty, avLayer.readyForDisplay, ae ? (long)ae.numberOfStalls : -1L, ae ? (long)ae.numberOfDroppedVideoFrames : -1L, ae ? ae.indicatedBitrate : 0, ae ? ae.observedBitrate : 0);
      NSArray *ev = avItem.errorLog.events; for (long k = errSeen; k < (long)ev.count; k++) { AVPlayerItemErrorLogEvent *e = ev[k]; fprintf(stderr, "[avdiag] error %ld %s: %s (%s)\n", (long)e.errorStatusCode, e.errorDomain.UTF8String, e.errorComment.UTF8String ? e.errorComment.UTF8String : "", e.URI.lastPathComponent.UTF8String ? e.URI.lastPathComponent.UTF8String : ""); } errSeen = (long)ev.count; } }
}
static AVMediaSelectionGroup *av_group(int type) { return avReady ? [avItem.asset mediaSelectionGroupForMediaCharacteristic:type == 1 ? AVMediaCharacteristicAudible : AVMediaCharacteristicLegible] : nil; }
static int av_tracks(int type, VidTrack *out, int max, int *cur) {
  AVMediaSelectionGroup *g = av_group(type); if (!g) return 0; AVMediaSelectionOption *sel = [avItem.currentMediaSelection selectedMediaOptionInMediaSelectionGroup:g]; int k = 0, i = 0;
  for (AVMediaSelectionOption *o in g.options) { if (k < max) { VidTrack *t = &out[k++]; memset(t, 0, sizeof *t); t->idx = i; snprintf(t->name, sizeof t->name, "%s", o.displayName.UTF8String ? o.displayName.UTF8String : "");
      NSString *l = o.extendedLanguageTag ? o.extendedLanguageTag : o.locale.languageCode; if (l) snprintf(t->lang, sizeof t->lang, "%s", l.UTF8String);
      t->forced = [o hasMediaCharacteristic:AVMediaCharacteristicContainsOnlyForcedSubtitles]; if (sel && [o isEqual:sel] && cur) *cur = i; } i++; }
  return k;
}
static void av_select(int type, int idx) { AVMediaSelectionGroup *g = av_group(type); if (!g) return; AVMediaSelectionOption *o = idx >= 0 && idx < (int)g.options.count ? g.options[(NSUInteger)idx] : nil;
  if (type == 1 && !o) return; [avItem selectMediaOption:o inMediaSelectionGroup:g]; }
/* the picture, small, for the panels' glass: iOS hands a copy of what is showing */
int ios_no_frame_copies; /* the film is HDR or Dolby Vision: never a frame-copy output on iOS's player, from its first frame */
static void av_snap(int w, int h) {
  /* never for a Dolby Vision or HDR picture: a frame-copy output on the item makes iOS drop its Dolby Vision processing
     (the picture went green and purple, and stayed so) and show HDR in standard range; the controls' glass is then the
     plain one, not made from the film. An output already there is taken off */
  extern int ios_no_frame_copies; /* (set by the player before loading: the file itself says HDR or Dolby Vision) */
  if (getenv("SB_NOAVSNAP") || ios_no_frame_copies || (avHdr[0] && strcmp(avHdr, "none")) || av.externalPlaybackActive) { /* (on the TV: nothing of it decoded here to copy, and nothing added to the item while AirPlay has it) */ if (avOut) { [avItem removeOutput:avOut]; avOut = nil; fprintf(stderr, "[video] the glass's copies stopped: the picture is %s\n", avHdr); } return; }
  if (!avReady || !avItem) return;
  if (!avOut) { int ph = jW > 0 && jH > 0 ? (int)(320.0 * jH / jW + 0.5) & ~1 : 180; if (ph < 16) ph = 180;
    avOut = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:@{ (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA), (id)kCVPixelBufferWidthKey: @320, (id)kCVPixelBufferHeightKey: @(ph) }]; [avItem addOutput:avOut]; return; }
  CMTime t = [avOut itemTimeForHostTime:CACurrentMediaTime()]; if (![avOut hasNewPixelBufferForItemTime:t]) return; CVPixelBufferRef pb = [avOut copyPixelBufferForItemTime:t itemTimeForDisplay:NULL]; if (!pb) return;
  CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly); CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef c = CGBitmapContextCreate(CVPixelBufferGetBaseAddress(pb), CVPixelBufferGetWidth(pb), CVPixelBufferGetHeight(pb), 8, CVPixelBufferGetBytesPerRow(pb), cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
  CGImageRef img = c ? CGBitmapContextCreateImage(c) : NULL; if (img) { snapAskW = w; snapAskH = h; snap_image(img); CGImageRelease(img); }
  if (c) CGContextRelease(c); CGColorSpaceRelease(cs); CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly); CVPixelBufferRelease(pb);
}

/* ---- the watches (VideoPlane.java's three, on one timer): the clock read often; a picture that stops while the clock
   goes on; a stream that stops sending without an error ---- */
static void clock_watch(void) {
  if (av) { av_poll(); return; }
  if (player && (jState == 2 || jState == 3)) { long long t = libvlc_media_player_get_time(player); if (t > 0 && t != jPos) { jPos = t; posAt = now_s(); } }
  if (player && jW <= 0 && jState == 2 && jLive == 1 && now_s() - trackAt > 0.5) { trackAt = now_s(); read_size(); }
}
static void picture_watch(void) {
  if (!player) return;
  if (jState == 2 && jLive == 1 && (jW > 0 || hasVideo())) { /* (playing only: paused, its time stands still on purpose) */
    libvlc_media_t *m = libvlc_media_player_get_media(player); if (!m) return; libvlc_media_stats_t st; int ok = libvlc_media_get_stats(m, &st); libvlc_media_release(m); if (!ok) return;
    long long t = libvlc_media_player_get_time(player); int local = lastUrl && [lastUrl hasPrefix:@"file:"]; double n = now_s();
    if (t != clockT) { clockT = t; clockAt = n; } else if (local && n - clockAt > 2.5 && n - fixAt > 3) { fixAt = n; clockAt = n; fprintf(stderr, "[video] stuck at %lld ms (a file on the phone): opened again there\n", t); reopen(t); return; } /* the clock itself stuck */
    if (st.i_displayed_pictures != dispN) { dispN = st.i_displayed_pictures; dispPos = t; dispAt = n; if (n - fixAt > 8) freezeFixes = 0; }
    else if (t - dispPos > 1500) { dispPos = t;
      if (vouts == 0) { freezeFixes = 0; fixAt = n; recover("no video output"); } /* (nothing to show it on: a nudge would not help) */
      else if (freezeFixes == 0) { freezeFixes = 1; fixAt = n; fprintf(stderr, "[video] picture frozen at %lld ms, the clock going on: set going again\n", t); libvlc_media_player_set_time(player, t); }
      else { freezeFixes = 0; fixAt = n; recover("picture still frozen"); } } }
  else dispN = -1;
}
static void stall_watch(void) {
  if (!player) return; double since = posAt == 0 ? 0 : now_s() - posAt;
  if (jState == 2 && jLive == 1 && since > 10 && stalls < 3 && lastUrl && !userPaused && libvlc_media_player_is_playing(player)) { /* (paused by hand: never "stuck") */
    stalls++; posAt = now_s(); fprintf(stderr, "[video] stuck at %lld ms: again (%d)\n", jPos, stalls); reopen(jPos); }
}
@interface SBVideoTick : NSObject
@end
@implementation SBVideoTick
- (void)tick:(NSTimer *)t { static int n; n++; clock_watch(); if (n % 12 == 0) picture_watch(); if (n % 50 == 0) stall_watch(); ext_watch(); place();
  if (snapBusy && now_s() - snapAt > 1.5) snapBusy = 0; }
- (void)background:(NSNotification *)n { /* the app left the screen: the film goes on in the small window where iOS's own player has one; else it stops */
  if (!(player || av) || jLive != 1 || !(jState == 2 || jState == 4)) return;
  if (av && av.externalPlaybackActive) { fprintf(stderr, "[video] the app left the screen: the film goes on on the other screen\n"); return; } /* (AirPlay: the TV plays it, the phone may lock) */
  if (av && pip) { unsigned g = gen; dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 800 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (g == gen && av && !pipOn && !ios_active() && (jState == 2 || jState == 4)) { fprintf(stderr, "[video] pause: the app left the screen, no small window\n"); video_pause(); } }); return; }
  fprintf(stderr, "[video] pause: the app left the screen\n"); video_pause(); }
@end
static SBVideoTick *ticker;
static void vlc_log(void *d, int level, const libvlc_log_t *ctx, const char *fmt, va_list ap) { (void)d; (void)ctx; if (level < LIBVLC_ERROR) return; static int n; if (n > 400) return; n++; /* libVLC's errors only, and not without end */
  char b[400]; vsnprintf(b, sizeof b, fmt, ap); fprintf(stderr, "[vlc] %s\n", b); }
static void ticker_start(void) { if (ticker) return;
  ticker = [SBVideoTick new]; NSTimer *t = [NSTimer timerWithTimeInterval:0.04 target:ticker selector:@selector(tick:) userInfo:nil repeats:YES]; [NSRunLoop.mainRunLoop addTimer:t forMode:NSRunLoopCommonModes];
  [NSNotificationCenter.defaultCenter addObserver:ticker selector:@selector(background:) name:UIApplicationDidEnterBackgroundNotification object:nil]; }
static void ensure(void) {
  if (vlc) { if (!player) fresh(); return; } /* (made once; after a stream was let go, only a new player) */
  static const char *o[] = { "--audio-time-stretch", "--avcodec-skiploopfilter=0", "--avcodec-skip-frame=0", "--avcodec-skip-idct=0", "--no-avcodec-corrupted", /* (the edges of the blocks smoothed; a picture missing what it is built on is dropped, never shown as coloured blocks: a start, a seek, a torrent catching up) */
    "--network-caching=1500", "--deinterlace=0", "--no-sub-autodetect-file", "--freetype-rel-fontsize=16", "--freetype-color=16777215", "--freetype-background-opacity=0", "--no-video-title-show", "--no-osd", "--no-snapshot-preview", "--stats" }; /* (nothing of libVLC's own drawn over the film: no title, no snapshot card; its statistics on: the frozen-picture watch reads the pictures shown) */
  int n = (int)(sizeof o / sizeof o[0]); vlc = libvlc_new(n, o);
  if (!vlc) { static const char *o2[] = { "--audio-time-stretch", "--network-caching=1500", "--no-sub-autodetect-file" }; fprintf(stderr, "[video] libVLC refused the full options: the plain ones\n"); vlc = libvlc_new(3, o2); }
  if (!vlc) { fprintf(stderr, "[video] libVLC did not start: %s\n", libvlc_errmsg() ? libvlc_errmsg() : "?"); return; }
  libvlc_log_set(vlc, vlc_log, NULL); fprintf(stderr, "[video] libVLC %s\n", libvlc_get_version());
  ticker_start();
  fresh();
}
/* back in front: pictures must flow again within a moment, else the film is opened again where it is */
void ios_video_active(int on) { if (!on || !player || !lastUrl || jLive != 1 || jState != 2) return; int d0 = shown(); unsigned g = gen;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1200 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (g == gen && player && lastUrl && jLive == 1 && jState == 2 && !userPaused && hasVideo() && (vouts == 0 || shown() == d0)) recover("back in front"); }); }
int ios_video_playing(void) { return (player || av) && jLive == 1 && (jState == 2 || jState == 4); }
void ios_video_rate(float r) { avRate = r > 0 ? r : 1; if (av && av.timeControlStatus != AVPlayerTimeControlStatusPaused) av.rate = avRate; if (player) libvlc_media_player_set_rate(player, r); }
int ios_video_pip(void) { return pipOn; }
void ios_video_pip_set(int on) { pipOn = on != 0; } /* (the film's window: iOS's own controller's small window) */
AVPlayer *ios_video_avplayer(void) { return av; }

/* ---- the picture's size: libVLC always fits the whole picture in the screen; "fill" and "zoom" grow the view itself
   (so a pinch follows the fingers and a change glides): fill covers the screen, its edges cut, zoom a step further ---- */
static float fillK(void) { CGSize s = win_size(); if (jW <= 0 || jH <= 0) read_size(); if (jW <= 0 || jH <= 0 || s.width <= 0 || s.height <= 0) return 1;
  double va = (double)jW / jH, sa = s.width / s.height; return (float)fmax(va / sa, sa / va); }
static float modeK(NSString *m) { float f = fillK(); return [m isEqualToString:@"zoom"] ? f * 1.25f : [m isEqualToString:@"fill"] ? f : 1; }
static void applySize(void) {
  if ((!player && !av) || !view) return; if (player) { libvlc_video_set_aspect_ratio(player, NULL); libvlc_video_set_scale(player, 0); }
  if (pinchK > 0 || boxed) return; /* the fingers have it; or it is in a box */
  float k = modeK(sizeMode); xf_stop(); if (away()) { curK = k; return; } /* (on the other screen: whole there, kept for the way back) */ if (fabsf(curK - k) < 0.002f) return;
  curK = k; [UIView animateWithDuration:0.26 delay:0 options:UIViewAnimationOptionCurveEaseOut | UIViewAnimationOptionBeginFromCurrentState animations:^{ view.transform = CGAffineTransformMake(k, 0, 0, k, curTx, curTy); } completion:nil];
}

/* ---- video.h ---- */
static struct { long long st, pos, dur, buf, w, h, live; int stuck; } V; static char vErr[96]; static int surfW = 1, surfH = 1, vHasMedia; static double seekTo = -1; static Uint32 seekAt; static int vPic;
void video_set_rate(float rate) { ios_video_rate(rate > 0 ? rate : 1); } /* (the shared player's speed: kept over loads, as Android) */
int video_rate_refused(void) { return 0; } /* (AVPlayer and libVLC take every speed from 0.5 to 2) */
void video_ss_tick(void) {} /* (the TV's screen saver: the phone keeps its screen on itself while a film plays) */
int video_init(const char *appId) { (void)appId; return 1; }
void video_load(const char *url) { @autoreleasepool { snapFails = 0; snapOff = 0;
  fprintf(stderr, "[video] load %.160s\n", url); /* a stream's own headers go through the app's local proxy (core/hproxy.c), as on the TV */
  userPaused = 0; lastUrl = @(url); retries = 0; stalls = 0; avSkip = nil;
  jError[0] = 0; jLive = 0; jW = jH = 0; jFps = 0; pinchK = -1; jPos = 0; jDur = 0; posAt = 0; jBuffering = 0; jState = 1; spuWanted = -2; recoveries = 0; vouts = 0;
  memset(&V, 0, sizeof V); V.st = 1; vErr[0] = 0; vHasMedia = 1; seekTo = -1;
  if (pplat_fullscreen_on()) pplat_fullscreen(1); /* (only the player turns the phone: a preview in its box plays as the phone is held) */
  ticker_start();
  if (av_wanted(lastUrl)) { av_open(lastUrl, 0); return; } /* a stream iOS opens itself: its own player (HDR as it is, the small window) */
  ensure(); if (!vlc) { V.st = 6; snprintf(vErr, sizeof vErr, "VLC_ERROR"); return; } fresh(); if (!player) return; /* (the stream before let go off the main thread) */
  libvlc_media_t *m = libvlc_media_new_location(vlc, url);
  if (m) { libvlc_media_add_option(m, ":http-user-agent=StremioOrigin/0.1 (iOS; phone)");
    libvlc_media_add_option(m, ":sub-language=none"); libvlc_media_add_option(m, ":sub-track=-1"); /* no subtitles of its own choosing: the player shows the ones you picked */
    if (!strncmp(url, "file:", 5)) libvlc_media_add_option(m, ":file-caching=150"); /* a file on the phone: a small read-ahead, seeks resolve at once */
    libvlc_media_player_set_media(player, m); libvlc_media_release(m); libvlc_media_player_play(player); } } }
void video_load_timed(const char *base, double durSec) { video_load(base); (void)durSec; }
void video_set_live(int on) { liveSrc = on != 0; } /* a live broadcast: a stall reopens it at the live edge */
void video_live_rejoin(void) { if ((player || av) && lastUrl) { userPaused = 0; open_url(lastUrl, 0); } } /* a live broadcast after a pause: where it is now */
void video_unload(void) { @autoreleasepool {
  lastUrl = nil; /* (let go: nothing may open it again, not a recovery, a retry or the app coming back) */ retire(); if (vlc) fresh(); /* (stopped off the main thread; a fresh one waiting) */
  if (view) { [view.layer removeAllAnimations]; xf(1, 0, 0); } boxed = 0; jState = 0; jLive = 0; jError[0] = 0;
  memset(&V, 0, sizeof V); vHasMedia = 0; } }
void video_play(void) { userPaused = 0; posAt = now_s(); if (av) { [av play]; if (avRate != 1) av.rate = avRate; } if (player) libvlc_media_player_play(player); }
void video_pause(void) { userPaused = 1; if (av) [av pause]; if (player) libvlc_media_player_set_pause(player, 1); }
double (*ios_seek_snap)(double to, double from); /* (the player's: a converted stream's seek moved onto a keyframe; its segments inside a long group don't start on one) */
void video_seek(double sec) { if (ios_seek_snap && av && [lastUrl hasPrefix:@"http://127.0.0.1:"] && [lastUrl containsString:@"/h/"]) sec = ios_seek_snap(sec, jPos / 1000.0); long long ms = (long long)(sec * 1000);
  if (av) { jPos = ms; posAt = now_s(); avEnded = 0; [av seekToTime:CMTimeMake(ms, 1000) toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero]; }
  if (player) { jPos = ms; posAt = now_s(); dispN = -1; libvlc_media_player_set_time(player, ms); }
  seekTo = sec; seekAt = SDL_GetTicks(); V.pos = ms; }
double video_time(void) { return V.pos / 1000.0; }
double video_duration(void) { return V.dur / 1000.0; }
double video_buffered_end(void) { return V.buf / 1000.0; }
VidState video_state(void) { switch (V.st) { case 1: return VID_LOADING; case 2: return V.stuck ? VID_BUFFERING : VID_PLAYING; case 3: return VID_PAUSED; case 4: return VID_BUFFERING; case 5: return VID_ENDED; case 6: return VID_ERROR; default: return VID_IDLE; } }
const char *video_error(void) { return vErr; }
int video_live(void) { return V.live != 0; }
int video_settling(void) { return seekTo >= 0; }
int video_has_media(void) { return vHasMedia; }
void video_set_volume(int pct, int easeMs) { (void)easeMs; if (av) av.volume = pct >= 100 ? 1 : pct / 100.0f; if (player) libvlc_audio_set_volume(player, pct); }
int video_width(void) { return (int)V.w; }
int video_height(void) { return (int)V.h; }
double video_fps(void) { if (av && avItem) { for (AVPlayerItemTrack *t in avItem.tracks) if ([t.assetTrack.mediaType isEqualToString:AVMediaTypeVideo] && t.assetTrack.nominalFrameRate > 0) return t.assetTrack.nominalFrameRate; return 0; } return jFps; }
/* the shared core's questions to the video layer: libVLC lets go of a dropped load at once, and its plane is moved
   with the frame (a preview grows by the phone's own move, the player takes it as it is) */
double video_decoder_busy_left(void) { return 0; }
int video_load_completed(void) { return V.st >= 2 || V.live != 0; }
VidPlaneCaps video_plane_caps(void) { VidPlaneCaps c = { 1, 0, 0, 0 }; return c; }
/* libVLC's tracks: its names read like "Track 2 - [English]" or "English - DTS - [eng]" */
static int av_tracks(int type, VidTrack *out, int max, int *cur); static void av_select(int type, int idx);
static int tracks(int type, VidTrack *out, int max, int *cur) {
  if (cur) *cur = -1; if (av) return av_tracks(type, out, max, cur); if (!player) return 0; libvlc_track_description_t *l = type == 1 ? libvlc_audio_get_track_description(player) : libvlc_video_get_spu_description(player);
  int now = type == 1 ? libvlc_audio_get_track(player) : libvlc_video_get_spu(player), k = 0;
  for (libvlc_track_description_t *d = l; d && k < max; d = d->p_next) { if (d->i_id < 0) continue; const char *nm = d->psz_name ? d->psz_name : "";
    VidTrack *t = &out[k]; memset(t, 0, sizeof *t); t->idx = d->i_id; snprintf(t->name, sizeof t->name, "%s", nm);
    const char *lb = strrchr(nm, '['), *rb = lb ? strchr(lb, ']') : NULL; if (lb && rb && rb - lb - 1 < (int)sizeof t->lang) snprintf(t->lang, sizeof t->lang, "%.*s", (int)(rb - lb - 1), lb + 1);
    char low[96]; snprintf(low, sizeof low, "%s", nm); for (char *c = low; *c; c++) *c = (char)tolower((unsigned char)*c);
    snprintf(t->codec, sizeof t->codec, "%s", strstr(low, "truehd") ? "truehd" : strstr(low, "dts") ? "dts" : strstr(low, "e-ac3") || strstr(low, "eac3") ? "eac3" : strstr(low, "ac3") || strstr(low, "a52") ? "ac3" : strstr(low, "aac") ? "aac" : "");
    t->channels = strstr(low, "7.1") ? 8 : strstr(low, "5.1") ? 6 : strstr(low, "stereo") ? 2 : 0;
    if (d->i_id == now && cur) *cur = t->idx; k++; }
  if (l) libvlc_track_description_list_release(l); return k; }
static int audioCur;
int video_audio_tracks(VidTrack *out, int max) { int c; int n = tracks(1, out, max, &c); if (c >= 0) audioCur = c; return n; }
int video_audio_current(void) { return audioCur; }
void video_select_audio(int idx) { if (av) av_select(1, idx); if (player) libvlc_audio_set_track(player, idx); audioCur = idx; }
int video_text_tracks(VidTrack *out, int max) { return tracks(2, out, max, NULL); }
void video_select_text(int idx) { spuWanted = idx; if (av) av_select(2, idx); if (player) libvlc_video_set_spu(player, idx); }
void video_set_surface(int w, int h) { surfW = w > 0 ? w : 1; surfH = h > 0 ? h : 1; place(); if ((player || av) && !boxed && pinchK < 0) applySize(); }
float ph_vid_rect[4]; /* where the film's view is (layout units): the player's glass places its copies there */
/* where the picture goes: libVLC fits it in the whole screen itself (the view covers it); a box (a channel's preview,
   or one growing into the player) moves and scales that view as one, so the picture fills the box */
void video_set_window(float x, float y, float w, float h) { ph_vid_rect[0] = x; ph_vid_rect[1] = y; ph_vid_rect[2] = w; ph_vid_rect[3] = h;
  extern float sb_layout_w, sb_layout_h; CGSize s = win_size(); float dw = (float)s.width, dh = (float)s.height, kx = dw / sb_layout_w, ky = dh / sb_layout_h;
  { static char last[96]; char t[96]; snprintf(t, sizeof t, "%.0f,%.0f %.0fx%.0f of %.0fx%.0f, window %.0fx%.0f", x, y, w, h, sb_layout_w, sb_layout_h, dw, dh); if (strcmp(t, last)) { snprintf(last, sizeof last, "%s", t); fprintf(stderr, "[video] window %s\n", t); } }
  if (!view || (!player && !av) || dw <= 0 || filmHost) return; place(); /* (in the film's own window: whole there) */
  float X = x * kx, Y = y * ky, W = w * kx, H = h * ky; /* in the window's own points */
  int full = W <= 0 || H <= 0 || ((fabsf(W - dw) <= 2 || fabsf(H - dh) <= 2) && fabsf(X + W / 2 - dw / 2) <= 2 && fabsf(Y + H / 2 - dh / 2) <= 2); /* the whole screen, or the picture fitted in it (the player's own rectangle): its own size */
  if (full == boxed) fprintf(stderr, "[video] view %s %.0f,%.0f %.0fx%.0f of %.0fx%.0f\n", full ? "full" : "box", X, Y, W, H, dw, dh);
  if (full) { if (boxed) { boxed = 0; xf_stop(); xf(pinchK > 0 ? pinchK : modeK(sizeMode), 0, 0); } return; }
  fillK(); double va = jW > 0 && jH > 0 ? (double)jW / jH : 16.0 / 9, sa = (double)dw / dh, pw = va > sa ? dw : dh * va, ph = va > sa ? dw / va : dh;
  float k = (float)fmin(W / pw, H / ph); /* (fitted in the box as on the whole screen: a box growing to the screen ends exactly at the picture's own size, no snap) */
  boxed = 1; [view.layer removeAllAnimations]; xf(k, X + W / 2 - dw / 2, Y + H / 2 - dh / 2);
}
int video_set_crop(int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh) { (void)sx; (void)sy; (void)sw; (void)sh; (void)dx; (void)dy; (void)dw; (void)dh; return 1; } /* (the size is the view's: see video_size_mode) */
void video_size_mode(const char *mode) { @autoreleasepool { sizeMode = mode && *mode ? @(mode) : @"fit"; applySize(); } }
/* a swipe down from the middle: the picture follows the finger (moved by a fraction of the screen, made k as big) */
void video_drag(float tx, float ty, float k) { if (!view || filmHost) return; [view.layer removeAllAnimations]; float m = modeK(sizeMode); CGSize s = win_size(); xf(m * k, tx * (float)s.width, ty * (float)s.height); }
/* a pinch: k is the fingers' spread since it began (1 = as it was); live, then the nearest size on release */
void video_pinch(float k) { if (!view || filmHost) return; if (pinchK < 0) { xf_stop(); pinchFrom = curK; }
  float z = modeK(@"zoom"), v = pinchFrom * k; if (v < 1) v = 1 - (1 - v) * 0.3f; if (v > z) v = z + (v - z) * 0.3f; /* past the ends: it gives a little */
  pinchK = v; xf(v, curTx, curTy); }
void video_pinch_end(float k, char *out, size_t cap) { @autoreleasepool { NSString *best = sizeMode; if (view) { float v = pinchFrom * k; double bd = 1e9; best = @"fit";
      for (NSString *m in @[ @"fit", @"fill", @"zoom" ]) { double d = fabs(log(v / modeK(m))); if (d < bd) { bd = d; best = m; } } pinchK = -1; }
    snprintf(out, cap, "%s", best.UTF8String); } }
int video_audio_unsupported(void) { return 0; }
int video_has_picture(void) { return vPic; } /* (a video output exists, or its size is known: a stream with sound alone has none) */
int video_partial_plane(void) { return 1; }
int video_edge_colors(uint32_t *out4) { (void)out4; return 0; } /* (the picture is in its own view under the app: the channel's colours light its box) */
int video_hdr(char *out, int cap) { if (cap > 0) out[0] = 0; if (av && avHdr[0] && cap > 0) { snprintf(out, (size_t)cap, "%s", avHdr); return 1; } return 0; } /* (iOS's own player shows HDR as it is and says which; libVLC tones it down) */

/* a small copy of the picture as the screen shows it (the panels' glass): asked for, then read when ready into rgba.
   libVLC hands the film's own picture; it is drawn where the view has it (fitted, grown, moved), over black */
static void av_snap(int w, int h);
/* a small copy of the picture as the screen shows it (the panels' glass): asked for, then read when ready into rgba.
   libVLC's copy is written to a file and waits for the decoder: it is made, read back and placed on a thread of its
   own (on the drawing thread it held each frame 30 ms while the player's panels showed); iOS's
   own player hands its picture at once (av_snap). Placed where the view has it (fitted, grown, moved), over black. */
typedef struct { int W, H; double sw, sh, k, tx, ty; } SnapGeo;
static pthread_mutex_t snapMu = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *snap_place(CGImageRef ci, SnapGeo g) {
  unsigned char *px = calloc((size_t)g.W * g.H, 4); if (!px) return NULL;
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB(); CGContextRef c = CGBitmapContextCreate(px, g.W, g.H, 8, g.W * 4, cs, kCGImageAlphaNoneSkipLast | kCGBitmapByteOrder32Big); CGColorSpaceRelease(cs);
  if (!c) { free(px); return NULL; }
  double iw = CGImageGetWidth(ci), ih = CGImageGetHeight(ci), va = ih > 0 ? iw / ih : 16.0 / 9, sa = g.sw / g.sh;
  double pw = (va > sa ? g.sw : g.sh * va) * g.k, ph = (va > sa ? g.sw / va : g.sh) * g.k, cx = g.sw / 2 + g.tx, cy = g.sh / 2 + g.ty; /* the picture on the screen, in points */
  double kx = g.W / g.sw, ky = g.H / g.sh; CGRect r = CGRectMake((cx - pw / 2) * kx, g.H - (cy + ph / 2) * ky, pw * kx, ph * ky); /* (the bitmap's rows run upward) */
  CGContextSetInterpolationQuality(c, kCGInterpolationLow); CGContextDrawImage(c, r, ci); CGContextRelease(c); return px;
}
static void snap_publish(unsigned char *px, int W, int H) { pthread_mutex_lock(&snapMu); free(snapOut); snapOut = px; snapW = W; snapH = H; pthread_mutex_unlock(&snapMu); }
static SnapGeo snap_geo(int w, int h) { CGSize s = win_size(); SnapGeo g = { w, h, s.width, s.height, curK, curTx, curTy }; return g; }
static void snap_image(CGImageRef ci) { SnapGeo g = snap_geo(snapAskW, snapAskH); unsigned char *px = snap_place(ci, g); if (px) snap_publish(px, g.W, g.H); }
static void snap_ready(NSString *file) { (void)file; } /* (libVLC's event: the copy is read where it was asked for, below) */
static void av_snap(int w, int h);
void video_snap_ask(int w, int h) { if (av) { if (view && jLive && w >= 4 && h >= 4) av_snap(w, h); return; }
  if (!view || !player || snapBusy || snapOff || jLive == 0 || w < 4 || h < 4) return;
  if (jW * jH > 1920 * 1088 && now_s() - snapAt < 0.25) return; /* (a film above 1080p: libVLC converts the whole frame for each copy, ~70 ms of a 4K one; at 12 a second that took the decoder's time and the film stalled: 4 a second) */ /* (a new copy as soon as the last came back, as Android's: at 10 a second the blur behind the panels moved in steps) */
  /* the copies' size: as asked (half the film's view) while they come for every frame of the film; smaller, down to
     half that, while they don't (an older iPhone, a 60 fps film): the glass a step behind looked worse than a softer one */
  w = (int)(w * snapK); h = (int)(h * snapK); if (w < 4 || h < 4) return;
  SnapGeo g = snap_geo(w, h); double va = jW > 0 && jH > 0 ? (double)jW / jH : 16.0 / 9, sa = g.sw / g.sh, frac = va > sa ? 1 : va / sa; int pw = (int)(w * frac * fmin(curK, 2) + 0.5); if (pw < 16) pw = 16; /* (as wide as it will be drawn) */
  libvlc_media_player_t *p = player; libvlc_media_player_retain(p); snapBusy = 1; snapAt = now_s();
  static dispatch_queue_t q; if (!q) q = dispatch_queue_create("sb.video.snap", DISPATCH_QUEUE_SERIAL);
  dispatch_async(q, ^{ @autoreleasepool {
    NSString *f = [NSTemporaryDirectory() stringByAppendingPathComponent:@"sbsnap.png"];
    int got = 0; [[NSFileManager defaultManager] removeItemAtPath:f error:nil]; /* (an old copy never taken for a new one) */
    if (libvlc_video_take_snapshot(p, 0, f.fileSystemRepresentation, (unsigned)pw, 0) == 0) { UIImage *img = [UIImage imageWithContentsOfFile:f]; if (img.CGImage) { unsigned char *px = snap_place(img.CGImage, g); if (px) { snap_publish(px, g.W, g.H); got = 1; } } }
    dispatch_async(dispatch_get_main_queue(), ^{ if (got) snapFails = 0; else if (++snapFails >= 5 && !snapOff) { snapOff = 1; fprintf(stderr, "[video] the glass's copies: libVLC can't copy this film's frames (5 failed in a row): none asked for it again\n"); } });
    { static int n; static double from, sum; double ms = (now_s() - snapAt) * 1000; if (!from) from = now_s(); n++; sum += ms;
      if (now_s() - from > 2) { double rate = n / (now_s() - from), fps = jFps > 1 ? jFps : 24, k = snapK; /* every 2 s: the size kept, made smaller or larger */
        if (rate < fps * 0.92) k = fmax(0.5, k * 0.85); else if (sum / n < 700.0 / fps) k = fmin(1, k * 1.1);
        if (k != snapK) fprintf(stderr, "[video] the glass's copies: %.0f a second for a %.0f fps film, %.0f ms each: now %.0f %% of half size\n", rate, fps, sum / n, k * 100);
        dispatch_async(dispatch_get_main_queue(), ^{ snapK = k; }); n = 0; sum = 0; from = now_s(); } }
    libvlc_media_player_release(p); dispatch_async(dispatch_get_main_queue(), ^{ snapBusy = 0; }); } });
}
int video_snap_take(unsigned char *rgba, int cap, int *w, int *h) { pthread_mutex_lock(&snapMu); if (!snapOut) { pthread_mutex_unlock(&snapMu); return 0; } int ok = 0;
  if (snapW * snapH * 4 <= cap) { size_t row = (size_t)snapW * 4; for (int y = 0; y < snapH; y++) memcpy(rgba + (size_t)y * row, snapOut + (size_t)y * row, row); for (int i = 0; i < snapW * snapH; i++) rgba[i * 4 + 3] = 255; *w = snapW; *h = snapH; ok = 1; }
  free(snapOut); snapOut = NULL; pthread_mutex_unlock(&snapMu); return ok; }

/* the state, once a frame. The clock: libVLC tells the time a few times a second, a little unevenly; the player sees a
   smooth clock that follows it and never steps back while playing (a seek sets it). A real wait: libVLC's own time not
   moving for 0.9 s. */
void video_pump(void) {
  if (!vHasMedia) return;
  long long v[9] = { jState, jPos, jDur, (long long)jBuffering, jW, jH, jLive, 0, vouts > 0 || jW > 0 ? 1 : 0 };
  V.st = v[0]; V.dur = v[2]; V.w = v[4]; V.h = v[5]; V.live = v[6]; vPic = (int)v[8];
  static long long raw = -1; static Uint32 rawAt, lastTick; static double clk; Uint32 nowT = SDL_GetTicks(); double fdt = lastTick ? (nowT - lastTick) / 1000.0 : 0; lastTick = nowT;
  if (v[1] != raw) { raw = v[1]; rawAt = nowT; }
  int full = v[3] >= 100; /* libVLC's cache full: whatever its clock says, nothing waits (some files' clocks move in jumps of seconds) */
  int stuck = V.st == 2 && V.live && nowT - rawAt > 900 && !full; V.stuck = stuck;
  if (seekTo >= 0) { clk = seekTo; if (llabs(raw - (long long)(seekTo * 1000)) < 1500 && nowT - seekAt > 150) seekTo = -1; else if (nowT - seekAt > 4000) { seekTo = -1; clk = raw / 1000.0; } }
  else if (V.st == 2 && !stuck) { Uint32 cap = full ? 8000 : 1000; double target = (raw + (long long)(nowT - rawAt < cap ? nowT - rawAt : cap)) / 1000.0, err = target - clk; /* (on, smoothly, through a jumpy clock) */
    if (fabs(err) > 0.8) clk = target; else { double n = clk + fdt + err * 0.08; if (n > clk) clk = n; } }
  else clk = raw / 1000.0;
  V.pos = (long long)(clk * 1000);
  V.buf = V.pos + (v[3] >= 100 ? 30000 : (long long)v[3] * 300);
  if (V.st == 6 && !vErr[0]) snprintf(vErr, sizeof vErr, "%s", jError[0] ? jError : "VLC_ERROR");
}

/* ---- AirPlay chosen while iOS's own player plays one of the app's local addresses: the same film through the relay
   on the Wi-Fi, in the same player at the same place (a new item, the player, its layer and the small window kept),
   so iOS can hand it to the TV. Called on the main thread when the sound's route changes (air_ios.m) ---- */
static void av_swap(NSString *use, long long at) {
  NSURL *u = [NSURL URLWithString:use]; if (!av || !u) return;
  if (avEndObs) { [NSNotificationCenter.defaultCenter removeObserver:avEndObs]; avEndObs = nil; } if (avOut) { [avItem removeOutput:avOut]; avOut = nil; }
  [avItem cancelPendingSeeks]; [avItem.asset cancelLoading];
  avItem = [AVPlayerItem playerItemWithURL:u]; avItem.audioTimePitchAlgorithm = AVAudioTimePitchAlgorithmTimeDomain; av.allowsExternalPlayback = YES; [av replaceCurrentItemWithPlayerItem:avItem];
  avReady = 0; avEnded = 0; avStart = at; avSeekAny = 1; avOpenAt = now_s(); avHdr[0] = 0; unsigned g = gen; /* (the seek at ready goes where it was, whatever its playlist says) */
  avEndObs = [NSNotificationCenter.defaultCenter addObserverForName:AVPlayerItemDidPlayToEndTimeNotification object:avItem queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { (void)n; if (g == gen && av) { avEnded = 1; fprintf(stderr, "[video] end reached at %lld of %lld\n", jPos, jDur); } }];
  seekTo = at / 1000.0; seekAt = SDL_GetTicks(); /* (the clock held there until the new item is) */
  if (!userPaused) { [av play]; if (avRate != 1) av.rate = avRate; } }
void ios_video_route(void) {
  extern int ios_air_route(char *name, int cap); extern int ios_air_relay(const char *url, char *out, size_t cap);
  if (!av || avRelayed || !lastUrl || ![lastUrl hasPrefix:@"http://127.0.0.1:"] || ios_air_route(NULL, 0) != 1) return; /* (an address the TV reaches: iOS hands it over itself) */
  char rb[2048]; if (!ios_air_relay(lastUrl.UTF8String, rb, sizeof rb)) { fprintf(stderr, "[air] AirPlay chosen: this stream can't be handed to the TV (a playlist with its own headers, or no Wi-Fi): it plays here, its sound there\n"); return; }
  long long at = jPos > 0 ? jPos : avStart; avRelayed = 1; fprintf(stderr, "[air] AirPlay chosen: the film through the relay, at %lld ms\n", at); av_swap(@(rb), at); }

/* ---- another screen: a cable (HDMI) or AirPlay's screen mirroring. While a film is open there, its view goes into a
   window of its own on that screen (black, the whole screen, the film whole in it), which ends iOS's mirroring of the
   app there; the controls stay here over the film's art (player_phone.c). Let go (the cable out, the mirroring off,
   the player closed), the same view comes back here as it is: the film never stops. iOS's own player, playing on
   that screen itself (external playback: AirPlay video, or a cable with an address it plays there), needs none ---- */
int ios_ext_where(void) { return av && av.externalPlaybackActive ? 2 : extOn ? 1 : 0; } /* 0 here, 1 in the window on the other screen, 2 iOS's external playback */
static UIScreen *extScr; static double extSince, avxAt; static CGFloat extScale;
static void ext_attach(UIScreen *s) {
  if (!view) return;
  s.overscanCompensation = UIScreenOverscanCompensationNone; if (s.preferredMode && s.currentMode != s.preferredMode) s.currentMode = s.preferredMode; /* (the screen's own resolution, pixel for pixel: a TV that overscans cuts the edges as it does for any player) */
  UIWindow *w = nil;
  if (@available(iOS 13.0, *)) { for (UIScene *sc in UIApplication.sharedApplication.connectedScenes) if ([sc isKindOfClass:UIWindowScene.class] && ((UIWindowScene *)sc).screen == s && (!ios_scenes() || ![sc.session.role isEqualToString:UIWindowSceneSessionRoleApplication])) { w = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)sc]; break; } }
  if (!w && ios_scenes()) return; /* (an iPad with scenes: a window shows only in that screen's own scene; none (yet, or Stage Manager's own screen): the film stays here, asked again) */
  if (!w) { w = [[UIWindow alloc] initWithFrame:s.bounds]; w.screen = s; } /* (the app has no scenes: the screen's own window) */
  w.frame = s.bounds; w.backgroundColor = UIColor.blackColor; UIViewController *vc = [UIViewController new]; vc.view.backgroundColor = UIColor.blackColor; vc.view.frame = w.bounds; w.rootViewController = vc; w.hidden = NO;
  extWin = w; extOn = 1; [view.layer removeAllAnimations]; [vc.view addSubview:view]; view.transform = CGAffineTransformIdentity; place();
  for (UIView *sv in view.subviews) { if (!extScale) extScale = sv.contentScaleFactor; sv.contentScaleFactor = s.scale; [sv setNeedsLayout]; } /* (libVLC's picture drawn at that screen's pixels, not this one's three a point; its own kept for the way back) */
  fprintf(stderr, "[ext] the film on the other screen (%.0fx%.0f, %s)\n", s.bounds.size.width * s.scale, s.bounds.size.height * s.scale, av ? "iOS's player" : "libVLC"); }
static void ext_detach(void) {
  extOn = 0; UIView *mw = host(); /* (this window, or the film's own) */
  if (view && mw) { [view.layer removeAllAnimations]; [mw insertSubview:view atIndex:0]; place(); view.transform = away() ? CGAffineTransformIdentity : CGAffineTransformMake(curK, 0, 0, curK, curTx, curTy); applySize();
    for (UIView *sv in view.subviews) { sv.contentScaleFactor = extScale > 0 ? extScale : UIScreen.mainScreen.scale; [sv setNeedsLayout]; } } extScale = 0;
  extWin.hidden = YES; extWin = nil; fprintf(stderr, "[ext] the film back on this screen\n"); }
static void ext_watch(void) {
  UIScreen *ext = nil; for (UIScreen *s in UIScreen.screens) if (s != UIScreen.mainScreen) { ext = s; break; }
  double n = now_s(); if (ext != extScr) { extScr = ext; extSince = n; if (ext) fprintf(stderr, "[ext] another screen: %.0fx%.0f%s\n", ext.bounds.size.width * ext.scale, ext.bounds.size.height * ext.scale, ext.mirroredScreen ? " (mirroring)" : ""); else fprintf(stderr, "[ext] the other screen let go\n"); }
  int avx = av && av.externalPlaybackActive; static int avxWas; if (avx != avxWas) { avxWas = avx; avxAt = n; fprintf(stderr, "[ext] iOS's external playback %s\n", avx ? "on (the TV plays the film)" : "off"); }
  int film = view && (player || av) && vHasMedia && pplat_fullscreen_on() && !filmHost; /* (the player's: a channel's preview in its box stays here; one in its own window too) */
  /* iOS's own player takes a screen itself where it can (a moment for it first); and once it has, a moment after it lets go */
  int want = ext && film && !avx && n - avxAt > 1.5 && n - extSince > (av && av.allowsExternalPlayback ? 1.5 : 0.3);
  if (extOn && (!want || extWin.screen != ext)) ext_detach(); else if (want && !extOn) ext_attach(ext); }

/* ---- an iPad's film window (film_ios.m): the film's view moves there whole (as to another screen) and back; its
   picture and its sound go on, nothing is opened again ---- */
void ios_film_host(UIView *h) { if (h == filmHost) return; filmHost = h; if (extOn) ext_detach(); /* (from another screen: into the film's window) */
  if (pip) { if (@available(iOS 14.2, *)) pip.canStartPictureInPictureAutomaticallyFromInline = h == nil; }
  if (!view) return; [view.layer removeAllAnimations]; [host() insertSubview:view atIndex:0];
  if (h) view.transform = CGAffineTransformIdentity; else { view.hidden = NO; boxed = 0; view.transform = CGAffineTransformMake(curK, 0, 0, curK, curTx, curTy); applySize(); }
  place(); fprintf(stderr, "[video] the film's view %s (%s)\n", h ? "in its own window" : "back in the app's window", av ? "iOS's player" : "libVLC"); }
