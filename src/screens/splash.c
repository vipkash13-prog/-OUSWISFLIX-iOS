#include "screens/splash.h"
#include "screens/board.h"
#include "core/app.h"
#include "stb_image.h"
#include <stdlib.h>
#include "ui/gfx.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/text.h"
#include "ui/orbs.h"
#include "platform/plat.h"
#include "screens/login.h"
#include "screens/welcome.h"
#include "core/hit.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

/* The start screen, quiet: on the page's own dark, the app's two glows drifting out from the middle to their corners
   as it fades in, and the mark: the circle settling from 0.96, then the play, then
   ORIGIN as its letters close up, still until Home is complete; leaving, it grows a touch and fades. Drawn, no
   picture to load. */
static int on, waitHome, gone; static float outS; static Orbs orbs; static double t0, cap, signedAt; static Timer1 out; 
#ifdef SB_PHONE
#define MIN_UP 2.0  /* OUSWISFLIX: the start picture, two seconds at least */
#else
#define MIN_UP 0.9  /* the entrance has room to finish */
#endif
/* ready = the first two rows' visible posters are in, the hero text is set and the backdrop is up:
   Home is revealed complete, never with empty cards; 2.5 s at most (a slow network), 9 s right after signing in (nothing cached yet) */
void splash_start(int waitForHome, double signedInAt) {
  int justSignedIn = signedInAt > 0; signedAt = signedInAt;
  on = 1; gone = 0; waitHome = waitForHome; memset(&orbs, 0, sizeof orbs); orbs_place(&orbs, 0, 2.2f); /* (drawn in close, then let go) */ t0 = justSignedIn ? app_now() - 2 : app_now(); cap = justSignedIn ? 9.0 : 2.5;
#ifdef SB_PHONE
  if (!justSignedIn) cap = 15.0; /* OUSWISFLIX: the start picture stays until Home is ready (its rows and pictures in), 15 s at most */
#endif
 outS = 1; /* the restart after signing in: already up, no second entrance */
  }
static void splash_end(void) {
  if (gone) return; gone = 1; timer_start(&out, 0.5f); app_splash_done = 1;
  fprintf(stderr, "[start] ready in %.0f ms\n", (app_now() - t0) * 1000);
  if (waitHome) app_reveal_start();
  if (signedAt > 0) welcome_open_now(); /* right after signing in: the guide comes straight from the loading (Home revealed under it) */
}
int splash_up(void) { return on; }
int splash_signed_in(void) { return on && signedAt > 0; }
void splash_tick(float dt) {
  if (!on) return;
  if (gone) { if (timer_tick(&out, dt) >= 1 && !out.on) on = 0; return; }
  double el = app_now() - t0;
  if (el < MIN_UP || (waitHome && el < cap && (!board_home_ready() || (signedAt > 0 && !welcome_ready())))) return; /* (signed in: the guide's pictures in too) */
  splash_end();
}
/* OUSWISFLIX: the brand picture on the page, its red glows behind */
#ifdef SB_PHONE
/* OUSWISFLIX (the phone): the start picture (assets/ox_splash.jpg), filling the screen, fading in from black, up two
   seconds at least, fading out; a touch anywhere skips it */
static void skip_act(int a, int b) { (void)a; (void)b; if (on && !gone) splash_end(); }
static int picUp; /* the picture drawn: the system's cover (the same picture) can go, with no black between */
int splash_pic_ready(void) { return picUp || !on; }
static void ox_splash_draw(void) {
  float lv = gone ? ease_apply(EASE_CSS_EASE, timer_x(&out)) : 0, fin = 1, a = fin * (1 - lv); /* (OUSWISFLIX: there at once, as the cover under it showed it from the launch) */
  gfx_opacity_push(1 - lv); gfx_rect(0, 0, SB_W, SB_H, 0xff000000u); gfx_opacity_pop();
  /* OUSWISFLIX: the picture read at once, on the first frame (a few tens of ms), never left to the picture queue: the logo
     is there from the first frame, not a black screen while the queue gets to it */
  static GLuint tex; static float asp; static int tried;
  if (!tried) { tried = 1; char p[1100]; snprintf(p, sizeof p, "%s/ox_splash.jpg", plat_asset_dir()); FILE *f = fopen(p, "rb");
    if (f) { fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); unsigned char *d = n > 0 ? malloc((size_t)n) : NULL;
      if (d && fread(d, 1, (size_t)n, f) == (size_t)n) { int w = 0, h = 0, ch = 0; unsigned char *px = stbi_load_from_memory(d, (int)n, &w, &h, &ch, 4); if (px) { tex = gfx_tex_create(px, w, h, 4, 1); asp = h > 0 ? (float)w / h : 0; stbi_image_free(px); } }
      free(d); fclose(f); }
    fprintf(stderr, "[start] the start picture: %s\n", tex ? "read" : "not found"); }
  if (tex) picUp = 1;
  if (tex && a > 0.001f) { if (asp <= 0) asp = 1290.0f / 2796.0f; float w = SB_W, h = w / asp; if (h < SB_H) { h = SB_H; w = h * asp; } float s = 1.03f - 0.03f * fin + 0.02f * lv;
    gfx_scale_push(s, s, SB_W / 2, SB_H / 2); gfx_opacity_push(a); gfx_image(tex, SB_W / 2 - w / 2, SB_H / 2 - h / 2, w, h, 0, WHITE_A(255), 0, 0, 1, 1); gfx_opacity_pop(); gfx_scale_pop(); }
  hit_shield(0, 0, SB_W, SB_H); if (!gone) hit_act(0, 0, SB_W, SB_H, skip_act, 0, 0); }
#endif
void splash_draw(void) {
  if (!on) return;
#ifdef SB_PHONE
  if (signedAt <= 0) { ox_splash_draw(); return; }
#endif
  float lv = gone ? ease_apply(EASE_CSS_EASE, timer_x(&out)) : 0, a = 1 - lv; gfx_opacity_push(a);
  float t = (float)(app_now() - t0), cx = SB_W / 2, cy = SB_H / 2 - 40, R = 118;
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  if (signedAt > 0) { login_backdrop_draw(); login_loading_draw(signedAt, 1); gfx_opacity_pop(); return; } /* right after signing in: the same loading carries on, no mark */
  { float g = ease_apply(EASE_IN_OUT, t / 1.1f), sp = 1 + 0.9f * (1 - ease_apply(EASE_OUT, t / 1.6f)); /* OUSWISFLIX: the glows, in its red */
    orbs_step(&orbs, app_dt() * 2.2f, 0, sp, 2.2f); orbs_draw_col(&orbs, g * 0.55f, 0xff3b30, 0x8a0710); }
  /* OUSWISFLIX: the brand's own picture (assets/brand.png, the logo with its name, as the TV app's), settling as it fades in */
  float k = ease_apply(EASE_OUT, (t - 0.05f) / 0.8f), s = 0.94f + 0.06f * k;
#ifdef SB_PHONE
  k = 1; s = 1; /* (a phone: there from the first frame, after the system's own start card with the same mark) */
#endif
  if (gone) { s = outS + (1.05f - outS) * lv; } else outS = s;
  static char bu[1100]; if (!bu[0]) snprintf(bu, sizeof bu, "file://%s/brand.png", plat_asset_dir());
  { float asp = 0; GLuint tex = img_get(bu, 1100, 551, &asp); (void)R;
    if (tex) { float w = fminf(780, SB_W * 0.82f), h = asp > 0 ? w / asp : w * 551 / 1100.0f;
      gfx_scale_push(s, s, cx, cy + 40); gfx_opacity_push(k); gfx_image(tex, cx - w / 2, cy + 40 - h / 2, w, h, 0, WHITE_A(255), 0, 0, 1, 1); gfx_opacity_pop(); gfx_scale_pop(); } }
  gfx_opacity_pop();
}
