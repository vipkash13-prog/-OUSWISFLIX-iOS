/* The phone's platform part on the Mac preview: players that only say what they would play. */
#include <stdio.h>
#include <stdlib.h>
#include "phone/phone.h"
float pplat_density(void) { const char *d = getenv("SB_DENSITY"); return d && atof(d) > 0 ? (float)atof(d) : 2; } /* SB_DENSITY: another device in a window that fits the screen (1.4: a 10-inch tablet in a 560x896 window) */
void pplat_insets(float *top, float *bottom) { *top = 0; *bottom = 0; const char *e = getenv("SB_INSETS"); if (e) sscanf(e, "%f,%f", top, bottom); } /* OUSWISFLIX: SB_INSETS="59,34": an iPhone's status bar and gesture bar, in the window's pixels (its screenshots) */
int pplat_open_player(const char *url, const char *title, const char *headers, double startSec, const char *key) {
  fprintf(stderr, "[play] phone player: %s (%s) from %.0f s, key %s%s%s\n", url, title, startSec, key, headers && *headers ? ", headers " : "", headers ? headers : ""); return 1; }
int pplat_open_external_with(const char *url, const char *title, const char *pkg) { fprintf(stderr, "[play] another app (%s): %s (%s)\n", pkg && *pkg ? pkg : "ask", url, title); return 1; }
int pplat_video_players(char *out, int cap) { snprintf(out, cap, "VLC\torg.videolan.vlc\nMX Player\tcom.mxtech.videoplayer.ad\n"); return 1; }
int pplat_tablet_device(void) { const char *e = getenv("SB_PAD"); return e ? atoi(e) : -1; } /* (SB_PAD=1: an iPad in a narrow window; else the window's size decides) */
int pplat_ipad(void) { const char *e = getenv("SB_IPAD"); return e && atoi(e) > 0; } /* (SB_IPAD=1: the iPad's words, "On this iPad"...) */
float ph_vid_rect[4]; /* (the preview: no copies of the film) */
void pplat_cast_notify(const char *title, const char *sub, const char *art, int playing, double pos, double dur) { (void)title; (void)sub; (void)art; (void)playing; (void)pos; (void)dur; }
int pplat_cast_take(int *kind, double *val) { (void)kind; (void)val; return 0; }
int pplat_open_external(const char *url, const char *title) { fprintf(stderr, "[play] another app: %s (%s)\n", url, title); return 1; }
void pplat_multicast(int on) { (void)on; }
int pplat_progress(char *key, int cap, double *pos, double *dur, int *state) { (void)key; (void)cap; (void)pos; (void)dur; (void)state; return 0; }
int pplat_open_url(const char *url) { fprintf(stderr, "[open] %s\n", url); return 1; }
int pplat_share_text(const char *fileName, const char *text) { char p[600]; snprintf(p, sizeof p, "/tmp/%s", fileName); FILE *f = fopen(p, "w"); if (!f) return 0; fputs(text, f); fclose(f); fprintf(stderr, "[share] %s\n", p); return 1; } /* (the preview: the file in /tmp) */
float pplat_keyboard(void) { return 0; }
float pplat_brightness(float set) { return set >= 0 ? set : 0.5f; }
float pplat_volume(float set) { return set >= 0 ? set : 0.5f; }
void pplat_haptic(void) {}
void pplat_rate(float r) { (void)r; }
void pplat_fullscreen(int on) { (void)on; } int pplat_fullscreen_on(void) { return 0; }
void video_size_mode(const char *mode) { (void)mode; }
void video_pinch(float k) { (void)k; }
void video_pinch_end(float k, char *out, size_t cap) { snprintf(out, cap, "%s", k > 1.1f ? "fill" : "fit"); }
void video_snap_ask(int w, int h) { (void)w; (void)h; }
int video_snap_take(unsigned char *rgba, int cap, int *w, int *h) { (void)rgba; (void)cap; (void)w; (void)h; return 0; }
void video_drag(float tx, float ty, float k) { (void)tx; (void)ty; (void)k; }
int pplat_on_wifi(void) { return 1; }
void pplat_dl_dirs(char *out, size_t cap) { snprintf(out, cap, "phone\t%s/Movies\t0\n", getenv("HOME") ? getenv("HOME") : "/tmp"); }
int pplat_media_caps(void) { return 1 | 32 | 128; }
static int macPick; void pplat_pick_folder(void) { macPick = 1; }
int pplat_folder_take(char *out, size_t cap) { if (!macPick) return 0; macPick = 0; snprintf(out, cap, "%s/Movies/Stremio Origin", getenv("HOME") ? getenv("HOME") : "/tmp"); return 1; }
void pplat_haptic_k(int kind, float s) { (void)kind; (void)s; }
void pplat_app_ended(void) {}
void pplat_tilt(float *x, float *y) { *x = 0; *y = 0; }
void pplat_first_frame(void) {}
void pplat_dl_notify(const char *title, const char *text, int pct) { (void)title; (void)text; (void)pct; }
void pplat_dl_finished(const char *title, const char *text) { (void)title; (void)text; }
void pplat_ask_notifications(void) {}
int pplat_take_open_downloads(void) { return 0; }
void pplat_dl_notify2(const char *title, const char *text, int pct, const char *sub, const char *lines, const char *art) { (void)title; (void)text; (void)pct; (void)sub; (void)lines; (void)art; }
void pplat_dl_finished2(const char *t, const char *x, const char *art) { (void)t; (void)x; (void)art; }

int video_has_picture(void) { return 1; } /* (the Mac preview: always taken as having one) */
int pplat_held(void) { return -1; }
int pplat_atv_open(const char *ip, const char *link) { (void)ip; (void)link; return -1; }
int pplat_atv_pair_start(const char *ip, const char *name) { (void)ip; (void)name; return -1; }
int pplat_atv_pair_finish(const char *code) { (void)code; return -1; }
void pplat_atv_pair_close(void) {}

/* picture in picture: none on the Mac */
int pplat_pip(void) { return 0; }
/* iOS's AirPlay (src/phone/ios/air_ios.m), faked for the preview's look: SB_AIRPLAY=1 its button, 2 the film on a TV
   (the button lit, "Playing on" over the art), 3 the sound on a TV and the picture here (the note) */
static int air_fake(void) { const char *e = getenv("SB_AIRPLAY"); return e ? atoi(e) : 0; }
int pplat_air_button(void) { int v = air_fake(); return v >= 2 ? 2 : v; }
void pplat_air_pick(float x, float y, float w, float h) { fprintf(stderr, "[air] iOS's AirPlay list would open at %.0f,%.0f %.0fx%.0f\n", x, y, w, h); }
int pplat_ext_film(char *name, int cap, int controlsUp) { (void)controlsUp; int v = air_fake(); snprintf(name, (size_t)cap, "%s", v >= 2 ? "Living Room TV" : ""); return v == 2 ? 1 : v == 3 ? 2 : 0; }
/* an iPad's film window (src/phone/ios/film_ios.m), faked for the preview's look: SB_FILMWIN=1 its button in the
   player and Open in new window in the hold menu; pressed, nothing opens (the Mac has one window) */
int pplat_film_window_can(void) { const char *e = getenv("SB_FILMWIN"); return e && atoi(e) > 0; }
void pplat_film_window_open(const char *title) { fprintf(stderr, "[film] iPadOS would open \"%s\" in a window of its own\n", title ? title : ""); }
void pplat_pip_sub(const char *t) { (void)t; }
