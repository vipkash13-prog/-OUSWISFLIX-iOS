/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* AirPlay and the other screen on iOS (iPhone and iPad), for the player (player_phone.c):
   - where the sound goes now (AVAudioSession's route): an AirPlay device or a cable's TV, and its name;
   - iOS's own AirPlay list (AVRoutePickerView), opened from the player's own AirPlay button in its top row: the real
     picker sits out of sight where that button is drawn (an iPad's list points at it) and is pressed for it;
   - the relay: an AirPlay TV fetches the film itself, and the app's own local addresses (127.0.0.1: the torrent
     engine's, a converted stream's, a stream with its own headers) mean nothing to it. While AirPlay is chosen such
     an address is handed to it as the same one on this device's Wi-Fi address, behind a long random part no one else
     knows; each request goes to 127.0.0.1 as it came (one a connection) and its answer back. A playlist with its own
     headers (its lines name 127.0.0.1 themselves) can't go: it plays here, its sound there;
   - what the player shows while the film is on the other screen: "Playing on <TV>" over the film's art, the controls
     as a remote; the screen kept on while they show (AirPlay plays on with the phone locked; a film drawn here for
     a cable or for mirroring needs the app in front, so the screen stays on). Cast (cast.c, the app's own TV apps)
     is another thing and is left alone. */
#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#include <SDL2/SDL.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "phone/phone.h"
#include "phone/ios/ios.h"

extern int ios_ext_where(void); /* video_ios.m: 0 here, 1 in a window on the other screen, 2 iOS's external playback */
extern void ios_video_route(void);

/* ---- the sound's route: 1 AirPlay, 2 a cable's screen (HDMI), 0 this device or anything else; read again at most
   every half second and at once when iOS says it changed ---- */
static char routeName[96]; static int routeKind; static double routeAt = -1;
static void route_read(void) { routeKind = 0; routeName[0] = 0;
  for (AVAudioSessionPortDescription *o in AVAudioSession.sharedInstance.currentRoute.outputs) {
    int k = [o.portType isEqualToString:AVAudioSessionPortAirPlay] ? 1 : [o.portType isEqualToString:AVAudioSessionPortHDMI] ? 2 : 0;
    if (k && (!routeKind || k == 1)) { routeKind = k; snprintf(routeName, sizeof routeName, "%s", o.portName.UTF8String ? o.portName.UTF8String : ""); } }
  routeAt = CACurrentMediaTime(); }
/* the route for the reports' map ("[ctx] audio", LG's shape): speaker, wired, Bluetooth, AirPlay, a cable's screen, a car;
   iOS sends the sound out as PCM (AirPlay and HDMI included, multichannel at most), never a bitstream: passthrough no */
static void audio_ctx(void) { extern void crashrep_ctx(const char *topic, const char *fmt, ...);
  AVAudioSessionPortDescription *o = AVAudioSession.sharedInstance.currentRoute.outputs.firstObject; NSString *t = o.portType ?: @"none";
  const char *nm = [t isEqualToString:AVAudioSessionPortBuiltInSpeaker] ? "speaker" : [t isEqualToString:AVAudioSessionPortBuiltInReceiver] ? "earpiece"
    : [t isEqualToString:AVAudioSessionPortHeadphones] ? "wired" : [t isEqualToString:AVAudioSessionPortLineOut] ? "line out" : [t isEqualToString:AVAudioSessionPortUSBAudio] ? "USB"
    : [t isEqualToString:AVAudioSessionPortBluetoothA2DP] || [t isEqualToString:AVAudioSessionPortBluetoothLE] || [t isEqualToString:AVAudioSessionPortBluetoothHFP] ? "Bluetooth"
    : [t isEqualToString:AVAudioSessionPortAirPlay] ? "AirPlay" : [t isEqualToString:AVAudioSessionPortHDMI] ? "HDMI" : [t isEqualToString:AVAudioSessionPortCarAudio] ? "car" : "other";
  NSInteger ch = AVAudioSession.sharedInstance.outputNumberOfChannels; /* (never the device's name: a person's own, "Sam's AirPods") */
  crashrep_ctx("audio", "out %s (%s), digital %s, passthrough no", nm, t.UTF8String ? t.UTF8String : "?", ch > 2 ? [NSString stringWithFormat:@"PCM %ld ch", (long)ch].UTF8String : "PCM"); }
int ios_air_route(char *name, int cap) { if (routeAt < 0 || CACurrentMediaTime() - routeAt > 0.5) route_read(); if (name && cap > 0) snprintf(name, (size_t)cap, "%s", routeName); return routeKind; }
@interface SBAir : NSObject <AVRoutePickerViewDelegate>
@end
@implementation SBAir
- (void)route:(NSNotification *)n { (void)n; dispatch_async(dispatch_get_main_queue(), ^{ int was = routeKind; route_read(); audio_ctx();
    if (routeKind != was) fprintf(stderr, "[air] the sound now goes to %s%s%s\n", routeKind == 1 ? "AirPlay: " : routeKind == 2 ? "a cable's screen: " : "this device", routeName, "");
    ios_video_route(); }); } /* (its notice comes on a thread of its own) */
- (void)routePickerViewWillBeginPresentingRoutes:(AVRoutePickerView *)v { (void)v; fprintf(stderr, "[air] iOS's AirPlay list open\n"); }
- (void)routePickerViewDidEndPresentingRoutes:(AVRoutePickerView *)v { (void)v; route_read(); fprintf(stderr, "[air] iOS's AirPlay list closed: %s%s\n", routeKind == 1 ? "AirPlay: " : "", routeKind == 1 ? routeName : "this device"); }
@end
static SBAir *air; static AVRouteDetector *det; static AVRoutePickerView *picker; static int sleepWas;

/* the player open (pplat_fullscreen): AirPlay devices looked for only then (iOS's own advice: it costs power) */
/* the app up: the route watched from now on (the reports' audio line), not only while the player is open */
void ios_audio_watch(void) { @autoreleasepool { if (!air) { air = [SBAir new]; [NSNotificationCenter.defaultCenter addObserver:air selector:@selector(route:) name:AVAudioSessionRouteChangeNotification object:nil]; } audio_ctx(); } }
void ios_air_player(int on) { @autoreleasepool {
  if (!air) { air = [SBAir new]; [NSNotificationCenter.defaultCenter addObserver:air selector:@selector(route:) name:AVAudioSessionRouteChangeNotification object:nil]; }
  sleepWas = 0; if (on) { if (!det) det = [AVRouteDetector new]; det.routeDetectionEnabled = YES; route_read(); }
  else { det.routeDetectionEnabled = NO; if (picker) { [picker removeFromSuperview]; picker = nil; } } } }
/* the player's AirPlay button: 0 none (no other place to play), 1 there, 2 lit (the sound goes to AirPlay now) */
int pplat_air_button(void) { if (!det) return 0; int r = ios_air_route(NULL, 0); return r == 1 ? 2 : det.multipleRoutesDetected ? 1 : 0; }
static UIButton *find_button(UIView *v) { for (UIView *s in v.subviews) { if ([s isKindOfClass:UIButton.class]) return (UIButton *)s; UIButton *b = find_button(s); if (b) return b; } return nil; }
/* pressed: iOS's own list, from where the button is (layout units) */
void pplat_air_pick(float x, float y, float w, float h) { @autoreleasepool {
  UIWindow *win = ios_window(); if (!win) return; extern float sb_layout_w, sb_layout_h; CGSize s = win.bounds.size; float kx = (float)s.width / sb_layout_w, ky = (float)s.height / sb_layout_h;
  CGRect r = CGRectMake(x * kx, y * ky, w * kx, h * ky);
  if (!picker) { picker = [[AVRoutePickerView alloc] initWithFrame:r]; picker.delegate = air; picker.alpha = 0.02f; picker.userInteractionEnabled = NO; /* (out of sight, never in the way of a finger: the app's own button is the one seen) */
    if (@available(iOS 13.0, *)) picker.prioritizesVideoDevices = YES; /* (TVs first) */ [win addSubview:picker]; }
  picker.frame = r; [win bringSubviewToFront:picker]; UIButton *b = find_button(picker);
  if (b) [b sendActionsForControlEvents:UIControlEventTouchUpInside]; else fprintf(stderr, "[air] iOS's AirPlay list has no button to press here\n"); } }

/* ---- the relay ---- */
static pthread_mutex_t rlMu = PTHREAD_MUTEX_INITIALIZER; static int rlSock = -1, rlPort; static char rlIp[64];
static struct { char tok[33]; int port; } RL[4]; static int rlN;
/* the Wi-Fi's own address (en0), else one up and running that is not the loopback, a self-assigned 169.254 one, the
   phone network's or a VPN's */
static int wifi_ip(char *out, size_t cap) { out[0] = 0; struct ifaddrs *ifs = NULL; if (getifaddrs(&ifs)) return 0;
  for (int pass = 0; pass < 2 && !out[0]; pass++) for (struct ifaddrs *i = ifs; i && !out[0]; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_RUNNING)) continue;
    if (pass == 0 ? strcmp(i->ifa_name, "en0") : (!strncmp(i->ifa_name, "pdp_ip", 6) || !strncmp(i->ifa_name, "utun", 4) || !strncmp(i->ifa_name, "ipsec", 5))) continue;
    struct in_addr a = ((struct sockaddr_in *)i->ifa_addr)->sin_addr; unsigned hh = ntohl(a.s_addr); if (!hh || (hh >> 16) == 0xa9fe) continue;
    inet_ntop(AF_INET, &a, out, (socklen_t)cap); }
  freeifaddrs(ifs); return out[0] != 0; }
static int send_all(int fd, const char *p, size_t n) { while (n) { ssize_t w = send(fd, p, n, 0); if (w <= 0) { if (w < 0 && errno == EINTR) continue; return -1; } p += w; n -= (size_t)w; } return 0; }
static void sock_opts(int fd, int sec) { struct timeval tv = { sec, 0 }; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); int one = 1; setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); }
static void *rl_conn(void *arg) {
  int c = (int)(intptr_t)arg, u = -1; sock_opts(c, 30); char h[8192]; size_t n = 0; char *end = NULL;
  while (n < sizeof h - 1) { ssize_t r = recv(c, h + n, sizeof h - 1 - n, 0); if (r <= 0) break; n += (size_t)r; h[n] = 0; if ((end = strstr(h, "\r\n\r\n"))) break; }
  char m[8], path[4096]; int port = 0; const char *rest = NULL;
  if (end && sscanf(h, "%7s %4095s", m, path) == 2 && (!strcmp(m, "GET") || !strcmp(m, "HEAD")) && path[0] == '/' && strlen(path) > 34 && path[33] == '/') { rest = path + 33; /* "/<32 hex>/the rest": the rest as it was */
    pthread_mutex_lock(&rlMu); for (int i = 0; i < 4; i++) if (RL[i].port && !strncmp(RL[i].tok, path + 1, 32)) port = RL[i].port; pthread_mutex_unlock(&rlMu); }
  if (!port) { const char *nf = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"; send_all(c, nf, strlen(nf)); close(c); return NULL; } /* (anything else, from anyone: nothing) */
  u = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((unsigned short)port);
  if (u < 0 || connect(u, (struct sockaddr *)&a, sizeof a)) { const char *bg = "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"; send_all(c, bg, strlen(bg)); if (u >= 0) close(u); close(c); return NULL; }
  sock_opts(u, 120);
  /* the request as it came, to the app's own address: its own Host, one request a connection */
  char *o = malloc(sizeof h + 256); if (!o) { close(u); close(c); return NULL; }
  size_t k = (size_t)snprintf(o, sizeof h + 256, "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nConnection: close\r\n", m, rest, port);
  for (const char *ln = strstr(h, "\r\n") + 2; ln < end; ) { const char *e = strstr(ln, "\r\n"); if (!e) break; size_t L = (size_t)(e - ln);
    if (!(L >= 5 && !strncasecmp(ln, "Host:", 5)) && !(L >= 11 && !strncasecmp(ln, "Connection:", 11)) && k + L + 4 < sizeof h + 256) { memcpy(o + k, ln, L); k += L; o[k++] = '\r'; o[k++] = '\n'; }
    ln = e + 2; }
  o[k++] = '\r'; o[k++] = '\n'; int ok = send_all(u, o, k) == 0; free(o);
  /* its answer back until either side is done; the TV asking anything more on this connection ends it (it asks again
     on a new one, each checked as above) */
  char *b = ok ? malloc(1 << 16) : NULL; struct pollfd p[2] = { { u, POLLIN, 0 }, { c, POLLIN, 0 } };
  while (b) { if (poll(p, 2, 120000) <= 0) break;
    if (p[1].revents) break;
    if (p[0].revents) { ssize_t q = recv(u, b, 1 << 16, 0); if (q <= 0 || send_all(c, b, (size_t)q)) break; } }
  free(b); close(u); close(c); return NULL; }
static void *rl_accept(void *arg) { int s = (int)(intptr_t)arg;
  for (;;) { int c = accept(s, NULL, NULL);
    if (c < 0) { int e = errno; if (e == EINTR || e == EAGAIN || e == ECONNABORTED || e == EMFILE || e == ENFILE) { usleep(100000); continue; }
      pthread_mutex_lock(&rlMu); int mine = rlSock == s; if (mine) rlSock = -1; pthread_mutex_unlock(&rlMu); if (mine) close(s); return NULL; } /* (replaced, or iOS took it back: made again on the next use) */
    pthread_t t; if (pthread_create(&t, NULL, rl_conn, (void *)(intptr_t)c) == 0) pthread_detach(t); else close(c); } }
static int rl_alive(void) { int p = socket(AF_INET, SOCK_STREAM, 0); if (p < 0) return 1; struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; inet_pton(AF_INET, rlIp, &a.sin_addr); a.sin_port = htons((unsigned short)rlPort);
  int ok = connect(p, (struct sockaddr *)&a, sizeof a) == 0; close(p); return ok; }
/* listening on the Wi-Fi's address (made again when that address changed or iOS took the socket back while away) */
static int rl_start(const char *ip) {
  pthread_mutex_lock(&rlMu); int s = rlSock, same = s >= 0 && !strcmp(ip, rlIp); pthread_mutex_unlock(&rlMu);
  if (same && rl_alive()) return 1;
  if (s >= 0) { pthread_mutex_lock(&rlMu); rlSock = -1; pthread_mutex_unlock(&rlMu); shutdown(s, SHUT_RDWR); close(s); }
  int l = socket(AF_INET, SOCK_STREAM, 0); if (l < 0) return 0; int one = 1; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; inet_pton(AF_INET, ip, &a.sin_addr); a.sin_port = 0; socklen_t al = sizeof a; /* (the Wi-Fi's address only, any free port) */
  if (bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 16) || getsockname(l, (struct sockaddr *)&a, &al)) { fprintf(stderr, "[air] the relay could not listen on %s: %s\n", ip, strerror(errno)); close(l); return 0; }
  pthread_mutex_lock(&rlMu); rlSock = l; rlPort = ntohs(a.sin_port); snprintf(rlIp, sizeof rlIp, "%s", ip); pthread_mutex_unlock(&rlMu);
  pthread_t t; if (pthread_create(&t, NULL, rl_accept, (void *)(intptr_t)l)) { pthread_mutex_lock(&rlMu); rlSock = -1; pthread_mutex_unlock(&rlMu); close(l); return 0; } pthread_detach(t);
  fprintf(stderr, "[air] the relay for AirPlay on %s:%d\n", ip, rlPort); return 1; }
/* an app's own address (http://127.0.0.1:port/...) as the TV can reach it; 0 when it can't go */
int ios_air_relay(const char *url, char *out, size_t cap) {
  if (strncmp(url, "http://127.0.0.1:", 17)) return 0; int port = atoi(url + 17); const char *p = strchr(url + 17, '/'); if (port <= 0 || !p) return 0;
  if (!strncmp(p, "/s/", 3)) { const char *q = strpbrk(p, "?#"); size_t L = q ? (size_t)(q - p) : strlen(p); if ((L > 5 && !strncasecmp(p + L - 5, ".m3u8", 5)) || (L > 4 && !strncasecmp(p + L - 4, ".m3u", 4))) return 0; } /* (a playlist through the headers' proxy: its lines name 127.0.0.1) */
  char ip[64]; if (!wifi_ip(ip, sizeof ip) || !rl_start(ip)) return 0;
  unsigned char r[16]; arc4random_buf(r, sizeof r); char tok[33]; for (int i = 0; i < 16; i++) snprintf(tok + 2 * i, 3, "%02x", r[i]);
  pthread_mutex_lock(&rlMu); int i = rlN++ % 4; snprintf(RL[i].tok, sizeof RL[i].tok, "%s", tok); RL[i].port = port; int rp = rlPort; pthread_mutex_unlock(&rlMu); /* (the last four kept: a film's fallbacks within it) */
  snprintf(out, cap, "http://%s:%d/%s%s", ip, rp, tok, p); return 1; }

/* ---- what the player shows: 0 the film here, 1 on the other screen (name: the TV's, "" unknown), 2 its sound on
   AirPlay while its picture stays here (libVLC, or an address the TV can't reach), said once that has lasted a moment.
   controlsUp: the controls show (the screen is kept on for them) ---- */
int pplat_ext_film(char *name, int cap, int controlsUp) {
  int w = ios_ext_where(), r = ios_air_route(name, cap), st = w ? 1 : 0; static double hereAt; double n = CACurrentMediaTime();
  if (!w && r == 1 && ios_video_playing()) { if (!hereAt) hereAt = n; if (n - hereAt > 3) st = 2; } else hereAt = 0;
  /* the screen: AirPlay's film plays on with the phone locked, so it may sleep while the controls are away; a film drawn
     here (a cable, mirroring, libVLC) stops when the app leaves the front: kept on */
  int sleepOk = w == 2 && r == 1 && !controlsUp && pplat_fullscreen_on();
  if (sleepOk != sleepWas) { sleepWas = sleepOk; if (sleepOk) SDL_EnableScreenSaver(); else if (pplat_fullscreen_on()) SDL_DisableScreenSaver(); }
  return st; }
