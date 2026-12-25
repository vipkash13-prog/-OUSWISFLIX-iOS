/* OUSWISFLIX: the torrent lock's code pad (core/tpin.h), over whatever the torrent was chosen on (the streams list,
   Continue watching, a title page). Six dots, a 3x4 pad in reading order (1 2 3 / 4 5 6 / 7 8 9 / · 0 ⌫), the arrows
   move, OK presses; the sixth digit checks it (off the drawing thread: the hash takes a moment on a TV). Right: the
   stream plays as chosen. Wrong: the dots clear, a line says so. Five wrong: closed 30 seconds. Back: nothing plays. */
#include "screens/tpinask.h"
#include "core/app.h"
#include "core/tpin.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "ui/gfx.h"
#include "ui/icon.h"
#include "ui/text.h"
#include "ui/sound.h"
#include "core/hit.h"
#include <stdio.h>
#include <string.h>
#include <pthread.h>

static struct { int open, pad, nd, busy, msg; char dig[8]; Tween a; Screen *prev; Stream st; char type[16], id[160], vid[160]; int fromStart; } X;
static volatile int res = 2; /* the worker's answer: 2 none yet, 1 right, 0 wrong, -1 closed */
static char work[8];
static void *checker(void *u) { (void)u; int r = tpin_check(work); memset(work, 0, sizeof work); res = r; return NULL; }
static void close_card(void) { X.open = 0; memset(X.dig, 0, sizeof X.dig); X.nd = 0; tween_to(&X.a, 0, 0.16f, EASE_CSS_EASE); app_overlay = X.prev; X.prev = NULL; }
static void digit(int d) {
  if (X.busy) return; if (tpin_wait() > 0) { X.msg = 2; sound_focus(); return; }
  if (X.nd < 6) { X.dig[X.nd++] = (char)('0' + d); X.dig[X.nd] = 0; X.msg = 0; sound_focus(); }
  if (X.nd == 6) { memcpy(work, X.dig, 7); memset(X.dig, 0, sizeof X.dig); X.busy = 1; res = 2; pthread_t t;
    if (pthread_create(&t, NULL, checker, NULL) == 0) pthread_detach(t); else { int r = tpin_check(work); memset(work, 0, sizeof work); res = r; } } }
#ifdef SB_PHONE
/* OUSWISFLIX, iPhone: the pad tapped (a digit, the erase key), and a tap outside the card closes it with nothing played */
static void tap_pad(int p, int b) { (void)b; X.pad = p; int r = p / 3, c = p % 3; if (r < 3) digit(r * 3 + c + 1); else if (c == 1) digit(0); else if (c == 2 && X.nd && !X.busy) { X.dig[--X.nd] = 0; sound_focus(); } }
static void tap_out(int a, int b) { (void)a; (void)b; if (X.busy) return; fprintf(stderr, "[tpin] the code pad closed: nothing played\n"); close_card(); }
#endif
static int key(int k) { /* (the key comes as the reading order sees it: core/app.c mirrors it once in Arabic) */
  if (k == K_BACK) { if (X.busy) return 1; fprintf(stderr, "[tpin] the code pad closed: nothing played\n"); close_card(); return 1; }
  int r = X.pad / 3, c = X.pad % 3;
  if (k == K_LEFT && c > 0) c--; else if (k == K_RIGHT && c < 2) c++; else if (k == K_UP && r > 0) r--; else if (k == K_DOWN && r < 3) r++;
  else if (k == K_OK) { if (r < 3) digit(r * 3 + c + 1); else if (c == 1) digit(0); else if (c == 2 && X.nd && !X.busy) { X.dig[--X.nd] = 0; sound_focus(); } return 1; }
  else return 1;
  if (r * 3 + c != X.pad) { X.pad = r * 3 + c; sound_focus(); } return 1; }
static void tick(float dt) {
  tween_tick(&X.a, dt);
  if (X.busy && res != 2) { int r = res; res = 2; X.busy = 0; X.nd = 0;
    if (r == 1) { Stream s = X.st; char ty[16], id[160], vid[160]; snprintf(ty, sizeof ty, "%s", X.type); snprintf(id, sizeof id, "%s", X.id); snprintf(vid, sizeof vid, "%s", X.vid); int fs = X.fromStart;
      close_card(); app_play(&s, ty, id, vid, fs); return; }
    X.msg = r < 0 || tpin_wait() > 0 ? 2 : 1; X.pad = 0; } }
static void draw(void) {
  if (X.prev && X.prev->draw && X.open) X.prev->draw();
  float a = X.a.v; if (a <= 0.003f) return; gfx_opacity_push(a);
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A(200));
#ifdef SB_PHONE
  hit_act(0, 0, SB_W, SB_H, tap_out, 0, 0);
#endif
  int rtl = app_rtl(); float W = SB_W < 760 ? SB_W - 40 : 700, H = 760, x = SB_W / 2 - W / 2, y = SB_H / 2 - H / 2 + 14 * (1 - a);
  gfx_rrect(x, y, W, H, 12, RGB(32, 32, 32)); gfx_ring(x, y, W, H, 12, 1, WHITE_A(28));
#ifdef SB_PHONE
  hit_shield(x, y, W, H);
#endif
  icon_draw("pf_lock", SB_W / 2 - 22, y + 34, 44, WHITE_A(230));
  text_draw(T("Enter the torrent code"), SB_W / 2, y + 96, 36, 700, WHITE_A(255), 0, W - 60, ALIGN_CENTER);
  for (int i = 0; i < 6; i++) { float cx = SB_W / 2 + (i - 2.5f) * 50 * (rtl ? -1 : 1), cy = y + 178; /* (the dots fill in reading order) */
    if (i < X.nd || (X.busy && i < 6)) gfx_circle(cx, cy, 11, WHITE_A(255)); else { gfx_circle(cx, cy, 11, WHITE_A(70)); gfx_circle(cx, cy, 8, RGB(32, 32, 32)); } }
  char wl[120]; const char *ml = "";
  if (X.busy) ml = T("Checking\xe2\x80\xa6");
  else if (tpin_wait() > 0) { char n[12]; snprintf(n, sizeof n, "%d", (int)(tpin_wait() + 0.99)); snprintf(wl, sizeof wl, "%s", T1("Too many wrong codes. Try again in {n} s", "n", n)); ml = wl; }
  else if (X.msg == 1) ml = T("Wrong code");
  else if (X.msg == 2) ml = T("Too many wrong codes. Wait a moment");
  if (*ml) text_draw(ml, SB_W / 2, y + 214, 26, 600, X.msg && !X.busy ? WHITE_A(255) : WHITE_A(200) /* (OUSWISFLIX: no red but the logo) */, 0, W - 60, ALIGN_CENTER);
  float bw = 150, bh = 96, gap = 18, gx = SB_W / 2 - (3 * bw + 2 * gap) / 2, gy = y + 270;
  for (int p = 0; p < 12; p++) { int r = p / 3, c = p % 3; if (p == 9) continue; int vc = rtl ? 2 - c : c; float bx = gx + vc * (bw + gap), by = gy + r * (bh + gap); int f = X.pad == p;
#ifdef SB_PHONE
    f = 0; hit_act(bx, by, bw, bh, tap_pad, p, 0); /* (no focus on a touch screen: each key tapped) */
#endif
    gfx_rrect(bx, by, bw, bh, 10, f ? WHITE_A(255) : RGBA(109, 109, 110, 120)); if (f) gfx_ring(bx - 5, by - 5, bw + 10, bh + 10, 14, 3, ACC | 0xff000000u);
    uint32_t fc = f ? RGB(20, 20, 20) : WHITE_A(255);
    if (p == 11) { text_draw("\xe2\x8c\xab", bx + bw / 2, by + bh / 2 - text_line_height(34) / 2.0f, 34, 600, fc, 0, bw - 10, ALIGN_CENTER); continue; }
    char d[4]; snprintf(d, sizeof d, "%d", p == 10 ? 0 : p + 1); text_draw(d, bx + bw / 2, by + bh / 2 - text_line_height(40) / 2.0f, 40, 700, fc, 0, bw - 10, ALIGN_CENTER); }
  gfx_opacity_pop(); }
static Screen card = { NULL, NULL, key, tick, draw, NULL, NULL, NULL, NULL, NULL };
int tpinask_gate(const Stream *s, const char *type, const char *id, const char *vid, int fromStart) {
  if (!tpin_url_locked(s->url, s->p2p)) return 0;
  if (X.open) return 1;
  X.st = *s; snprintf(X.type, sizeof X.type, "%s", type ? type : ""); snprintf(X.id, sizeof X.id, "%s", id ? id : ""); snprintf(X.vid, sizeof X.vid, "%s", vid ? vid : ""); X.fromStart = fromStart;
  X.open = 1; X.pad = 0; X.nd = 0; X.msg = 0; X.busy = 0; memset(X.dig, 0, sizeof X.dig);
  X.prev = app_overlay; tween_to(&X.a, 1, 0.2f, EASE_CSS_EASE); app_overlay_keep(&card); app_overlay = &card; sound_play(SND_TAB);
  fprintf(stderr, "[tpin] a torrent chosen: its code asked for (%s)\n", s->addon[0] ? s->addon : "no addon"); return 1; }
int tpinask_is_open(void) { return X.open; }
