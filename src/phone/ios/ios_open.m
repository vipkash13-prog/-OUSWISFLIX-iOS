/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* Opening things outside the app: a web address, and a stream in another video player. iOS has no "open with" list
   for a video's address: the players installed are found by their own link schemes (each named in Info.plist), and
   the choice among them is a sheet of the system's own. */
#import <UIKit/UIKit.h>
#include <stdio.h>
#include <string.h>
#include "phone/phone.h"
#include "phone/ios/ios.h"

typedef struct { const char *label, *key, *probe, *fmt; int enc; } Player; /* enc: the stream's address goes in as a query value */
static const Player PLAYERS[] = {
  { "VLC", "vlc", "vlc-x-callback://", "vlc-x-callback://x-callback-url/stream?url=%@", 1 },
  { "Infuse", "infuse", "infuse://", "infuse://x-callback-url/play?url=%@", 1 },
  { "Outplayer", "outplayer", "outplayer://", "outplayer://%@", 0 },
  { "nPlayer", "nplayer", "nplayer-http://", "nplayer-%@", 0 },
  { "VidHub", "vidhub", "open-vidhub://", "open-vidhub://x-callback-url/open?url=%@", 1 },
  { "SenPlayer", "senplayer", "senplayer://", "senplayer://x-callback-url/play?url=%@", 1 },
};
#define NPL ((int)(sizeof PLAYERS / sizeof PLAYERS[0]))
static int installed(int i) { return [UIApplication.sharedApplication canOpenURL:[NSURL URLWithString:@(PLAYERS[i].probe)]]; }
static void open_any(NSURL *u) { [UIApplication.sharedApplication openURL:u options:@{} completionHandler:^(BOOL ok) { if (!ok) fprintf(stderr, "[open] not opened: %s\n", u.scheme.UTF8String); }]; }
int pplat_open_url(const char *url) { @autoreleasepool { if (!url || !*url) return 0; NSURL *u = [NSURL URLWithString:@(url)]; if (!u) return 0;
    if (![UIApplication.sharedApplication canOpenURL:u]) return 0; open_any(u); return 1; } }
/* the video players on this phone: "label\tkey" lines */
int pplat_video_players(char *out, int cap) { @autoreleasepool { out[0] = 0; int n = 0;
    for (int i = 0; i < NPL; i++) if (installed(i)) n += snprintf(out + n, n < cap ? (size_t)(cap - n) : 0, "%s\t%s\n", PLAYERS[i].label, PLAYERS[i].key);
    return out[0] != 0; } }
static void play_in(int i, NSString *url) {
  NSString *arg = url; if (PLAYERS[i].enc) { NSMutableCharacterSet *ok = [NSCharacterSet.alphanumericCharacterSet mutableCopy]; [ok addCharactersInString:@"-._~"]; arg = [url stringByAddingPercentEncodingWithAllowedCharacters:ok]; }
  NSURL *u = [NSURL URLWithString:[NSString stringWithFormat:@(PLAYERS[i].fmt), arg]]; if (!u) return;
  ios_keepalive(4, 1); /* (a torrent or a stream with headers is served by this app: it goes on serving while the other player is in front) */
  open_any(u);
}
/* a stream in another app: that one (key), or a choice among those installed ("" or when it is gone) */
int pplat_open_external_with(const char *url, const char *title, const char *pkg) { @autoreleasepool { (void)title; if (!url || !*url) return 0; NSString *u = @(url);
    if (pkg && *pkg) for (int i = 0; i < NPL; i++) if (!strcmp(PLAYERS[i].key, pkg) && installed(i)) { play_in(i, u); return 1; }
    int n = 0, only = -1; for (int i = 0; i < NPL; i++) if (installed(i)) { n++; only = i; }
    if (!n) return 0; if (n == 1) { play_in(only, u); return 1; }
    UIViewController *vc = ios_vc(); if (!vc) return 0;
    UIAlertController *a = [UIAlertController alertControllerWithTitle:nil message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    for (int i = 0; i < NPL; i++) if (installed(i)) { int k = i; [a addAction:[UIAlertAction actionWithTitle:@(PLAYERS[i].label) style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) { (void)x; play_in(k, u); }]]; }
    [a addAction:[UIAlertAction actionWithTitle:[NSBundle.mainBundle localizedStringForKey:@"Cancel" value:@"Cancel" table:nil] style:UIAlertActionStyleCancel handler:nil]];
    a.popoverPresentationController.sourceView = vc.view; a.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(vc.view.bounds), CGRectGetMidY(vc.view.bounds), 1, 1); a.popoverPresentationController.permittedArrowDirections = 0;
    [vc presentViewController:a animated:YES completion:nil]; return 1; } }
int pplat_open_external(const char *url, const char *title) { return pplat_open_external_with(url, title, ""); }
