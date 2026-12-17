/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* iPadOS's windows (UIScene). On an iPad the app is scene based (ios/Info.plist's UIApplicationSceneManifest~ipad:
   the key is the iPad's alone, so a phone keeps the app's one window exactly as before; iOS 12 has no scenes and
   ignores it). The app is one instance (one set of screens, one player): its window, SDL's, lives in one main scene
   (tools/ios/sdl-scenes.patch puts it in the first); a second main window asked of iPadOS ("New Window") brings the
   app's own to the front instead; the film may have a window of its own (film_ios.m); a cable or mirroring's screen
   is a scene of its own role, where the film's view goes as before (video_ios.m, "another screen").
   The app's life as SDL tells it is unchanged: with scenes UIKit still posts UIApplication's notifications (active,
   background, foreground: the whole app's), which are what SDL and the iOS layer listen to; only the app delegate's
   own calls stop, and SDL's delegate has none the app uses. A link opened into the app reaches SDL's delegate as
   before (scene:openURLContexts: hands it on). */
#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#include <stdio.h>
#include "phone/ios/ios.h"

#define FILM_ACTIVITY @"io.ouswis.flix.ios.film"
int ios_scenes(void) { static int on = -1; if (on < 0) { on = 0; if (@available(iOS 13.0, *)) on = [NSBundle.mainBundle objectForInfoDictionaryKey:@"UIApplicationSceneManifest"] != nil; } return on; }
static UIWindow *sdl_window(void) { id d = UIApplication.sharedApplication.delegate; return [d respondsToSelector:@selector(window)] ? [d window] : nil; } /* (SDL's delegate answers with its window from the start, before plat_post_window) */
static int is_film(UISceneSession *s, UISceneConnectionOptions *o) API_AVAILABLE(ios(13.0)) {
  if ([s.userInfo[@"sbFilm"] boolValue]) return 1; for (NSUserActivity *a in o.userActivities) if ([a.activityType isEqualToString:FILM_ACTIVITY]) return 1; return 0; }

API_AVAILABLE(ios(13.0)) @interface SBSceneDelegate : UIResponder <UIWindowSceneDelegate>
@end
@implementation SBSceneDelegate
/* the app delegate's say on each new scene's configuration (the main window, the film's, another screen): added to
   SDL's delegate before UIKit reads what its delegate answers (at +load, before main). Without scenes (a phone, iOS 12)
   nothing is added */
+ (void)load { if (!ios_scenes()) return; if (@available(iOS 13.0, *)) { Class d = NSClassFromString(@"SDLUIKitDelegate"); if (!d) { fprintf(stderr, "[scene] no SDL delegate to answer for scenes\n"); return; }
    class_addMethod(d, @selector(application:configurationForConnectingSceneSession:options:), imp_implementationWithBlock(^UISceneConfiguration *(id s, UIApplication *a, UISceneSession *ss, UISceneConnectionOptions *o) { (void)s; (void)a;
        NSString *name = ![ss.role isEqualToString:UIWindowSceneSessionRoleApplication] ? @"External" : is_film(ss, o) ? @"Film" : @"Main";
        UISceneConfiguration *c = [UISceneConfiguration configurationWithName:name sessionRole:ss.role]; c.delegateClass = SBSceneDelegate.class; return c; }), "@@:@@@");
    class_addMethod(d, @selector(application:didDiscardSceneSessions:), imp_implementationWithBlock(^(id s, UIApplication *a, NSSet *ss) { (void)s; (void)a; fprintf(stderr, "[scene] %d window(s) closed for good\n", (int)ss.count); }), "v@:@@"); } }
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)o {
  if (![scene isKindOfClass:UIWindowScene.class]) return; UIWindowScene *ws = (UIWindowScene *)scene;
  if (![session.role isEqualToString:UIWindowSceneSessionRoleApplication]) { fprintf(stderr, "[scene] another screen's scene (%.0fx%.0f): the film's view goes there while a film plays\n", ws.screen.bounds.size.width, ws.screen.bounds.size.height); return; }
  if (is_film(session, o)) { session.userInfo = @{ @"sbFilm": @YES, @"SDL_NoWindow": @YES }; /* (kept with the session: SDL never takes it, a restored one is known again) */
    extern int ios_film_connect(UIWindowScene *sc); if (!ios_film_connect(ws)) { fprintf(stderr, "[scene] a film window with no film (restored after a restart): closed\n"); [UIApplication.sharedApplication requestSceneSessionDestruction:session options:nil errorHandler:nil]; }
    return; }
  UIWindow *w = sdl_window();
  if (w && w.windowScene && w.windowScene != ws && w.windowScene.activationState != UISceneActivationStateUnattached) { /* a second main window ("New Window"): the app has one; that one to the front, this one closed */
    UISceneSession *keep = w.windowScene.session; fprintf(stderr, "[scene] a second main window asked for: the app's own instead\n");
    [UIApplication.sharedApplication requestSceneSessionDestruction:session options:nil errorHandler:nil];
    [UIApplication.sharedApplication requestSceneSessionActivation:keep userActivity:nil options:nil errorHandler:nil]; return; }
  if (w && w.windowScene != ws) { w.windowScene = ws; [w makeKeyAndVisible]; fprintf(stderr, "[scene] the app's window in its scene (%.0fx%.0f)\n", w.bounds.size.width, w.bounds.size.height); } /* (made before any scene was there, or its scene closed while the film's window stayed: in this one now) */
  else fprintf(stderr, "[scene] the main window's scene connected%s\n", w ? "" : " (SDL's window comes into it)");
  if (o.URLContexts.count) [self scene:scene openURLContexts:o.URLContexts];
}
- (void)sceneDidDisconnect:(UIScene *)scene { if ([scene.session.userInfo[@"sbFilm"] boolValue]) { extern void ios_film_disconnect(UIScene *sc); ios_film_disconnect(scene); return; }
  fprintf(stderr, "[scene] %s scene let go\n", [scene.session.role isEqualToString:UIWindowSceneSessionRoleApplication] ? "the main window's" : "another screen's"); } /* (the app's window stays made, out of any scene, until one comes back) */
- (void)sceneDidEnterBackground:(UIScene *)scene { if ([scene.session.userInfo[@"sbFilm"] boolValue]) { extern void ios_film_background(UIScene *sc, int on); ios_film_background(scene, 1); } }
- (void)sceneWillEnterForeground:(UIScene *)scene { if ([scene.session.userInfo[@"sbFilm"] boolValue]) { extern void ios_film_background(UIScene *sc, int on); ios_film_background(scene, 0); } }
/* a link or a file opened into the app: to SDL's delegate, as without scenes */
- (void)scene:(UIScene *)scene openURLContexts:(NSSet<UIOpenURLContext *> *)ctx { id d = UIApplication.sharedApplication.delegate;
  for (UIOpenURLContext *c in ctx) if ([d respondsToSelector:@selector(application:openURL:options:)]) [d application:UIApplication.sharedApplication openURL:c.URL options:@{}]; }
@end
