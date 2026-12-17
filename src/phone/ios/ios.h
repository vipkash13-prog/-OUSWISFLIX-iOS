/* What the iOS layer's own files share (plat_phone_ios.m, video_ios.m, ios_open.m, ios_log.m, ios_bg.m). */
#ifndef SB_IOS_H
#define SB_IOS_H
#ifdef __OBJC__
@class UIWindow, UIViewController, UIView, AVPlayer;
UIWindow *ios_window(void);
UIViewController *ios_vc(void);
void ios_film_host(UIView *h);         /* the film's view into an iPad's film window (film_ios.m), nil: back in the app's */
AVPlayer *ios_video_avplayer(void);    /* iOS's own player while it plays the film, else nil (libVLC) */
#endif
int  ios_scenes(void);                 /* the app runs scene based (an iPad, iOS 13 on: uiscene_ios.m); a phone never */
int  ios_video_pip(void);              /* the film is in the small window (picture in picture) */
void ios_video_pip_set(int on);
int  ios_ext_where(void);              /* 0 the film here, 1 in a window on another screen, 2 iOS's external playback */
void ios_film_tick(void);              /* once a frame: an iPad's film window (film_ios.m) */
const char *ios_docs_dir(void);
int  ios_active(void);                 /* the app is in front */
int  ios_interface_orientation(void);  /* 1 upright, 2 upside down, 3 sideways with the top to the left, 4 to the right */
void ios_video_active(int on);         /* the app came to the front / left it */
void ios_video_rate(float r);
int  ios_video_playing(void);          /* a film is running (sound: the app may go on when it leaves the screen) */
void ios_keepalive(int why, int on);   /* why: 1 downloads, 2 a TV being cast to; the app is kept going out of sight while any is on */
void ios_scope_restore(void);          /* the picked downloads folder reached again (at start) */
void ios_crash_start(const char *dataDir);  /* the crash record's handlers (ios_crash.m), before the log's own */
void ios_where(const char *tag, int sig, void *addr, void *uc); /* where a thread is, into the kept log (signal-safe) */
const char *ios_log_path(void);
void ios_freeze_watch_start(void);
void ios_net_watch_start(void);        /* "[ctx] net ..." on each change, and the exit line when iOS ends the app */
const char *ios_form(void);            /* "phone", or "tablet" on an iPad (the crash reports' X-SB-Form) */
/* the phone's calls that phone.h leaves to each file that uses them */
void pplat_fullscreen(int on); int pplat_fullscreen_on(void); void pplat_first_frame(void);
float ios_draw_scale(void);            /* the drawing's pixels a point now (adapts to what the phone keeps up with) */
extern volatile unsigned ios_beat;     /* counts the frames drawn */
#endif
