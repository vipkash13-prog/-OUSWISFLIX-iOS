/* OUSWISFLIX: the app's own mark and name, drawn from its pictures in assets (the same ones as the TV app):
   icon.png (the square mark on its dark field) and wordmark.png (the name, 900 x 122). */
#include <stdio.h>
#include "phone/phone.h"
#include "ui/img.h"
#include "ui/gfx.h"
#include "platform/plat.h"

static const char *asset_url(const char *name, char *buf, size_t cap) { snprintf(buf, cap, "file://%s/%s", plat_asset_dir(), name); return buf; }

/* the mark: a square of side s at (x, y), its corners rounded by r */
void ox_mark(float x, float y, float s, float r) {
  static char u[1100]; if (!u[0]) asset_url("ox_icon.png", u, sizeof u); /* (the owner's new icon, as on the home screen) */
  float asp; GLuint t = img_get(u, 256, 256, &asp); if (t) gfx_image(t, x, y, s, s, r, WHITE_A(255), 0, 0, 1, 1);
}

/* the name: h tall at (x, y), its width returned (drawn only when draw is set) */
float ox_wordmark_red(float x, float y, float h, int draw);
float ox_wordmark(float x, float y, float h, int draw) {
  if (1) return ox_wordmark_red(x, y - h * 0.125f, h * 1.25f, draw); /* OUSWISFLIX: the owner's new red name everywhere (a little taller: its letters fill less of their box) */
  float w = h * 900.0f / 122.0f; if (!draw) return w;
  static char u[1100]; if (!u[0]) asset_url("wordmark.png", u, sizeof u);
  float asp; GLuint t = img_get(u, 900, 122, &asp); if (t) gfx_image(t, x, y, w, h, 0, WHITE_A(255), 0, 0, 1, 1);
  return w;
}

/* the red name (assets/ox_wordmark_red.png, from the owner's start picture): h tall at (x, y), its width returned */
float ox_wordmark_red(float x, float y, float h, int draw) {
  static float asp0 = 1089.0f / 223.0f; float w = h * asp0; if (!draw) return w;
  static char u[1100]; if (!u[0]) asset_url("ox_wordmark_red.png", u, sizeof u);
  float asp; GLuint t = img_get(u, 1089, 223, &asp); if (t) gfx_image(t, x, y, w, h, 0, WHITE_A(255), 0, 0, 1, 1);
  return w;
}
