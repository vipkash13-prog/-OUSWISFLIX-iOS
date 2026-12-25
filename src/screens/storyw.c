/* OUSWISFLIX: the Story World (storyw.h): the characters' map over a title page, their bonds, the point reached (no
   spoilers past it), and each character's card */
#include "screens/storyw.h"
#ifdef SB_PHONE
#include "phone/phone.h"
#endif
#include "core/storyw.h"
#include "core/app.h"
#include "core/keys.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/mtrans.h"
#include "core/anim.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/sound.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#ifdef SB_PHONE
#define SB_PHONE_ONLY 1
#else
#define SB_PHONE_ONLY 0
#endif
#define CX 960.0f
#define CY 610.0f
#ifdef SB_PHONE
#define PK_Y 268.0f   /* OUSWISFLIX, iPhone: under the title, clear of the status bar */
#else
#define PK_Y 128.0f   /* the point reached: its pill under the title */
#endif
#define PK_H 52.0f
static struct { int open, sel, card, cardFor, zone, cz, wsel, wn, wAsk, wfit; Tween wo; /* wo: the works row's scroll, in works */ StoryWork wOpen; Tween wk[STORY_MAXW]; Tween a, ca, fk[STORY_MAXC], pk; float x[STORY_MAXC], y[STORY_MAXC], d[STORY_MAXC]; int vis[STORY_MAXC], slot[STORY_MAXC], nv, hidden; unsigned gen; char title[200]; GLuint line; float pkX, pkW; } M;
/* cz: the card's own focus (0 its character, 1 the actor's works, wsel the one in focus of the wn shown); wAsk: a work being opened. zone 0: the faces; 1: the point reached. vis[k]: the character on face k; slot[i]: character i's face, -1 hidden */

static const uint32_t KCOL[5] = { 0, RGB(76, 199, 112), RGB(234, 67, 61), RGB(74, 144, 245), RGB(250, 196, 40) }; /* friend green, enemy red, family blue, key gold */
static int ar(void) { return !strcmp(i18n_lang(), "ar"); }
/* a character's name or actor's in the app's language: in Arabic, Gemini's; when Gemini can't be had now or is slow to
   answer, the app's own machine translation; never the English while it isn't there */
static const char *nm(const StoryChar *c, int actor) {
  if (!ar()) return actor ? c->actor : c->ch;
  const char *a = actor ? c->arActor : c->arName; if (*a) return a;
  if (storyw_ai() == SWA_FAILED || storyw_quick()) { const char *t = mtrans_ar(actor ? c->actor : c->ch); if (storyfmt_pure_arabic(t)) return t; } /* (half translated: not shown) */
  return ""; }
static const char *work_title(const StoryWork *w) { if (!ar() || storyfmt_has_arabic(w->title)) return w->title; const char *t = mtrans_ar(w->title); return storyfmt_has_arabic(t) ? t : ""; }
static void point(int *s, int *e, int *done) { storyw_point(s, e, done); }
static int char_shown(int i) { int s, e, d, fs, fe; point(&s, &e, &d); storyw_first(i, &fs, &fe); return storyfmt_char_shown(storyw_series(), fs, fe, s, e, d); }
static int link_shown(const StoryLink *l) { int s, e, d; point(&s, &e, &d); return storyfmt_link_shown(storyw_series(), l, M.slot[l->a] >= 0, M.slot[l->b] >= 0, s, e, d); }

/* the faces shown (the characters seen by the point reached), laid out; the focus kept on the same character */
static void relayout(void) {
  int keep = M.sel >= 0 && M.sel < M.nv ? M.vis[M.sel] : 0, n = storyw_count(); M.nv = 0; M.hidden = 0;
  for (int i = 0; i < n && i < STORY_MAXC; i++) { M.slot[i] = -1; if (char_shown(i)) { M.slot[i] = M.nv; M.vis[M.nv++] = i; } else M.hidden++; }
  storyfmt_layout(M.nv, CX, CY, M.x, M.y, M.d);
#ifdef SB_PHONE
  /* OUSWISFLIX, iPhone: the TV's map stood upright (its wide rings turned a quarter, to the phone's tall page) and fitted
     between the title and the legend */
  { float pcy = (PK_Y + 150 + SB_H - 230) / 2; for (int i = 0; i < M.nv; i++) { float dx = M.x[i] - CX, dy = M.y[i] - CY; M.x[i] = SB_W / 2 + dy * 0.80f; M.y[i] = pcy + dx * 0.50f; M.d[i] *= 0.74f; } }
#endif
  M.sel = keep < n && M.slot[keep] >= 0 ? M.slot[keep] : 0; }
static void close_card(void) { if (!M.card) return; M.card = 0; tween_to(&M.ca, 0, 0.16f, EASE_CSS_EASE); }
static void open_card(int k) { if (k < 0 || k >= M.nv) return; StoryChar *c = storyw_char(M.vis[k]); if (!c) return; M.card = 1; M.cz = 0; M.wsel = 0; tween_set(&M.wo, 0); M.cardFor = M.vis[k]; tween_to(&M.ca, 1, 0.2f, EASE_CSS_EASE); sound_play(SND_TAB); fprintf(stderr, "[storyw] card: %d\n", M.vis[k]); const StoryWork *w; storyw_works(c->tid, &w); }
static void focus_to(int k) { if (k == M.sel || k < 0 || k >= M.nv) return; M.sel = k; sound_focus(); fprintf(stderr, "[storyw] focus: %d\n", M.vis[k]); }
static void close_all(void) { M.open = 0; M.card = 0; tween_to(&M.a, 0, 0.18f, EASE_CSS_EASE); tween_to(&M.ca, 0, 0.12f, EASE_CSS_EASE); app_overlay = NULL; fprintf(stderr, "[storyw] closed\n"); }

/* ---- the point reached: one episode on or back (across seasons), the next season's start, the whole work ---- */
static void step_point(int dir) {
  int s, e, d; point(&s, &e, &d);
  if (!storyw_series()) { if ((dir > 0) != (d != 0)) { storyw_set_point(0, 0, dir > 0); sound_focus(); } return; }
  const int *no, *eps; int ns = storyw_seasons(&no, &eps); if (ns <= 0) return; int si = 0; for (int k = 0; k < ns; k++) if (no[k] <= s) si = k;
  if (dir > 0) { if (d) return; if (e < eps[si]) e++; else if (si + 1 < ns) { s = no[si + 1]; e = 1; } else d = 1; }
  else { if (d) { s = no[ns - 1]; e = eps[ns - 1]; d = 0; } else if (e > 1) e--; else if (si > 0) { s = no[si - 1]; e = eps[si - 1]; } else return; }
  storyw_set_point(s, e, d); sound_focus(); }
static void next_season(void) {
  int s, e, d; point(&s, &e, &d); if (!storyw_series()) { storyw_set_point(0, 0, !d); sound_focus(); return; }
  const int *no, *eps; int ns = storyw_seasons(&no, &eps); if (ns <= 0) return;
  if (d) { storyw_set_point(no[0], 1, 0); sound_focus(); return; } int si = -1; for (int k = 0; k < ns; k++) if (no[k] > s) { si = k; break; }
  if (si < 0) storyw_set_point(s, e, 1); else storyw_set_point(no[si], 1, 0); sound_focus(); }

/* an actor's work, opened: its title page (the Story World closes; Back comes back to the page it was opened over) */
static void on_work_imdb(const char *imdb, void *ud) {
  (void)ud; if (!M.wAsk) return; M.wAsk = 0;
  if (!imdb || strncmp(imdb, "tt", 2)) { toast(T("This work can't be opened"), 2400, NULL); fprintf(stderr, "[storyw] open work: none\n"); return; }
  if (!M.open || !M.card) return; fprintf(stderr, "[storyw] open work: %s\n", imdb);
  DetailParams p; memset(&p, 0, sizeof p); snprintf(p.it.type, sizeof p.it.type, "%s", M.wOpen.tv ? "series" : "movie"); snprintf(p.it.id, sizeof p.it.id, "%s", imdb);
  { const char *t = M.wOpen.title; snprintf(p.it.name, sizeof p.it.name, "%s", t); }
  close_all(); app_go(SCR_DETAIL, &p, 0); }
static void open_work(int i) {
  StoryChar *c = storyw_char(M.cardFor); const StoryWork *w = NULL; if (!c || i < 0 || i >= M.wn || storyw_works(c->tid, &w) <= i || !w) return;
  if (M.wAsk) return; M.wAsk = 1; M.wOpen = w[i]; sound_play(SND_TAB); fprintf(stderr, "[storyw] opening work %d (%d)\n", i, w[i].id); storyw_work_imdb(w[i].id, w[i].tv, on_work_imdb, NULL); }
/* the works row scrolls so the one in focus stays in view, one place in from either end while more lie past it */
static void work_scroll(void) { int fit = M.wfit > 0 ? M.wfit : 6; float o = M.wo.to; int lo = (int)o;
  if (M.wsel < lo + 1) lo = M.wsel - 1; else if (M.wsel > lo + fit - 2) lo = M.wsel - fit + 2; if (lo > M.wn - fit) lo = M.wn - fit; if (lo < 0) lo = 0;
  if ((float)lo != o) tween_to(&M.wo, (float)lo, 0.22f, EASE_CSS_EASE); }
static int key(int k) {
  if (M.card) {
    if (M.cz == 1) { /* the actor's works: Left and Right along them, OK opens one, Up or Back to the character */
      if (k == K_UP || k == K_BACK) { M.cz = 0; sound_focus(); return 1; }
      if (k == K_OK) { open_work(M.wsel); return 1; }
      if (k == K_LEFT || k == K_RIGHT) { int to = M.wsel + (k == K_RIGHT ? 1 : -1); /* (mirrored in Arabic: Right is forward) */ if (to >= 0 && to < M.wn) { M.wsel = to; sound_focus(); fprintf(stderr, "[storyw] work focus: %d\n", to); work_scroll(); } }
      return 1; }
    if (k == K_DOWN) { if (M.wn > 0) { M.cz = 1; if (M.wsel >= M.wn) M.wsel = 0; sound_focus(); fprintf(stderr, "[storyw] work focus: %d\n", M.wsel); } return 1; }
    if (k == K_BACK || k == K_OK) { close_card(); return 1; }
    if ((k == K_LEFT || k == K_RIGHT) && M.nv > 1) { int fw = k == K_RIGHT; /* (the keys come mirrored in Arabic: Right is the reading direction's forward, core/app.c) */ int c = M.slot[M.cardFor]; if (c < 0) c = 0; int i = (c + (fw ? 1 : M.nv - 1)) % M.nv; M.sel = i; open_card(i); } /* (along the characters, in the reading direction) */
    return 1; }
  if (k == K_BACK) { if (M.zone == 1) { M.zone = 0; sound_focus(); return 1; } close_all(); return 1; }
  if (M.zone == 1) { /* the point reached */
    if (k == K_DOWN) { if (M.nv) { M.zone = 0; sound_focus(); } return 1; }
    if (k == K_OK) { next_season(); return 1; }
    if (k == K_LEFT || k == K_RIGHT) { int fw = k == K_RIGHT; /* (the keys come mirrored in Arabic: Right is the reading direction's forward, core/app.c) */ step_point(fw ? 1 : -1); }
    return 1; }
  if (k == K_OK) { if (M.nv) open_card(M.sel); return 1; }
  int pk = app_mirror_key(k), dx = pk == K_RIGHT ? 1 : pk == K_LEFT ? -1 : 0, dy = k == K_DOWN ? 1 : k == K_UP ? -1 : 0; /* (the faces lie on the screen: the arrow as pressed) */
  if (dx || dy) { int to = M.nv ? storyfmt_nav(M.x, M.y, M.nv, M.sel, dx, dy) : M.sel; if (to == M.sel && dy < 0 && storyw_state() == SW_READY) { M.zone = 1; sound_focus(); fprintf(stderr, "[storyw] the point reached\n"); } else focus_to(to); } /* (up from the top: the point reached) */
  return 1; }
static void tick(float dt) {
  tween_tick(&M.a, dt); tween_tick(&M.ca, dt); tween_tick(&M.wo, dt); tween_tick(&M.pk, dt); if (!M.open && M.a.v <= 0.001f) return;
  storyw_tick(); if (M.gen != storyw_gen()) { M.gen = storyw_gen(); relayout(); }
  { float want = M.zone == 1 && !M.card ? 1 : 0; if (M.pk.to != want) tween_to(&M.pk, want, 0.18f, EASE_CSS_EASE); }
  for (int i = 0; i < STORY_MAXW; i++) { float want = M.card && M.cz == 1 && i == M.wsel ? 1 : 0; if (M.wk[i].to != want) tween_to(&M.wk[i], want, 0.16f, EASE_CSS_EASE); tween_tick(&M.wk[i], dt); }
  for (int i = 0; i < STORY_MAXC; i++) { float want = i == M.sel && M.zone == 0 && !M.card ? 1 : 0; if (M.fk[i].to != want) tween_to(&M.fk[i], want, 0.18f, EASE_CSS_EASE); tween_tick(&M.fk[i], dt); } }

static void hit_focus(int a, int b) { (void)b; if (!M.card) { M.zone = 0; focus_to(a); } }
static void hit_open(int a, int b) { (void)b; if (M.card) return; M.zone = 0; M.sel = a; open_card(a); }
static void hit_close_card(int a, int b) { (void)a; (void)b; close_card(); }
static void hit_close_all(int a, int b) { (void)a; (void)b; close_all(); } /* (OUSWISFLIX, iPhone: its close button) */
static void hit_work_focus(int a, int b) { (void)b; if (M.card && a < M.wn) { M.cz = 1; M.wsel = a; work_scroll(); } }
static void hit_work(int a, int b) { (void)b; if (M.card && a < M.wn) { M.cz = 1; M.wsel = a; open_work(a); } }
static void hit_pk_focus(int a, int b) { (void)a; (void)b; if (!M.card) M.zone = 1; }
static void hit_pk(int a, int b) { (void)b; if (M.card) return; M.zone = 1; if (a == 0) next_season(); else step_point(a); } /* (the pill's ends: an episode on or back; its middle: the next season) */

/* ---- drawing ---- */
static GLuint line_tex(void) { if (!M.line) { unsigned char px[8 * 8]; static const unsigned char P[8] = { 0, 150, 255, 255, 255, 255, 150, 0 }; for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) px[r * 8 + c] = P[r]; M.line = gfx_tex_create(px, 8, 8, 1, 1); } return M.line; }
static void seg(float x0, float y0, float x1, float y1, float th, uint32_t col) { float dx = x1 - x0, dy = y1 - y0, L = sqrtf(dx * dx + dy * dy); if (L < 1) return;
  gfx_alpha_tex_rot(line_tex(), (x0 + x1) / 2 - L / 2, (y0 + y1) / 2 - th / 2, L, th, atan2f(dy, dx) * 57.29578f, col, 0, 0, 1, 1); }
static void bond(const StoryLink *l, float alpha, float th) {
  int a = M.slot[l->a], b = M.slot[l->b]; float ax = M.x[a], ay = M.y[a], bx = M.x[b], by = M.y[b], dx = bx - ax, dy = by - ay, L = sqrtf(dx * dx + dy * dy); if (L < 1) return;
  float ux = dx / L, uy = dy / L, ra = M.d[a] / 2 + 6, rb = M.d[b] / 2 + 6; if (L <= ra + rb) return;
  float x0 = ax + ux * ra, y0 = ay + uy * ra, x1 = bx - ux * rb, y1 = by - uy * rb; uint32_t col = col_alpha(KCOL[l->kind >= 1 && l->kind <= 4 ? l->kind : 4], alpha);
  if (l->doc) { seg(x0, y0, x1, y1, th, col); return; } /* documented: a whole line; Gemini's estimate: a broken one */
  float len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)); for (float t = 0; t < len; t += 26) { float t1 = fminf(t + 16, len); seg(x0 + ux * t, y0 + uy * t, x0 + ux * t1, y0 + uy * t1, th, col); } }
static void face(const char *url, float x, float y, float d, float alpha) {
  GLuint t = url && *url ? img_get_shaped(url, (int)d, (int)d, d / 2, 1) : 0;
  gfx_circle(x, y, d / 2, RGBA(58, 58, 58, (int)(255 * alpha)));
  if (t) gfx_image(t, x - d / 2, y - d / 2, d, d, 0, WHITE_A((int)(255 * alpha)), 0, 0, 1, 1);
  else icon_draw("wn_people", x - d * 0.25f, y - d * 0.25f, d * 0.5f, WHITE_A((int)(110 * alpha))); }
static void point_words(char *out, size_t cap) {
  int s, e, d; point(&s, &e, &d); char a[8], b[8]; snprintf(a, sizeof a, "%d", s); snprintf(b, sizeof b, "%d", e);
  if (!storyw_series()) snprintf(out, cap, "%s", T(d ? "I finished the film" : "I haven't finished the film"));
  else if (d) snprintf(out, cap, "%s", T("I finished the series"));
  else snprintf(out, cap, "%s", T2("Reached: season {s} · episode {e}", "s", a, "e", b)); }
static void draw_point(float hx, int al) {
  char w[200]; point_words(w, sizeof w); float f = M.pk.v, tw = text_width(w, 26, 700, 0), W = tw + 120, x = al == ALIGN_RIGHT ? hx - W : hx;
#ifdef SB_PHONE
  x = (SB_W - W) / 2; hx = al == ALIGN_RIGHT ? x + W : x; /* (OUSWISFLIX, iPhone: in the middle; its ends tapped move an episode, its middle the next season) */
#endif
  M.pkX = x; M.pkW = W;
  gfx_rrect(x, PK_Y, W, PK_H, PK_H / 2, col_mix(RGBA(255, 255, 255, 26), ACC, f)); if (f > 0.01f) gfx_ring_out(x, PK_Y, W, PK_H, PK_H / 2, 3, col_alpha(WHITE_A(230), f));
  icon_draw("p_chev_l", x + 14, PK_Y + 12, 28, WHITE_A(200)); icon_draw("p_chev_r", x + W - 42, PK_Y + 12, 28, WHITE_A(200));
  text_draw(w, x + W / 2, PK_Y + (PK_H - text_line_height(26)) / 2, 26, 700, WHITE_A(250), 0, tw + 10, ALIGN_CENTER);
  int rtl = app_rtl(); hit_add(x, PK_Y, 56, PK_H, hit_pk_focus, hit_pk, rtl ? 1 : -1, 0); hit_add(x + W - 56, PK_Y, 56, PK_H, hit_pk_focus, hit_pk, rtl ? -1 : 1, 0); hit_add(x + 56, PK_Y, W - 112, PK_H, hit_pk_focus, hit_pk, 0, 0);
  float ny = PK_Y + PK_H + 10;
#ifdef SB_PHONE
  f = 0; al = ALIGN_CENTER; x = SB_W / 2 - W / 2; /* (no remote: no arrows' hint; the count of those to come, in the middle) */
  if (M.hidden > 0) { char nb[8]; snprintf(nb, sizeof nb, "%d", M.hidden); text_draw(T1("{n} more characters come later", "n", nb), SB_W / 2, ny, 20, 500, WHITE_A(150), 0, SB_W - 80, ALIGN_CENTER); } return;
#endif
  if (f > 0.01f) text_draw(T(storyw_series() ? "Left and right move an episode · OK the next season" : "Left and right or OK change it"), al == ALIGN_RIGHT ? x + W : x, ny, 20, 500, WHITE_A((int)(170 * f)), 0, 900, al);
  else if (M.hidden > 0) { char nb[8]; snprintf(nb, sizeof nb, "%d", M.hidden); text_draw(T1("{n} more characters come later", "n", nb), al == ALIGN_RIGHT ? x + W : x, ny, 20, 500, WHITE_A(150), 0, 900, al); } }
static void draw_legend(int rtl) {
#ifdef SB_PHONE
  { static const char *const K2[4] = { "Friendship", "Enmity", "Family bond", "Important bond" }; float y0 = SB_H - 196, cw = (SB_W - 80) / 2; /* OUSWISFLIX, iPhone: two by two, the note under them */
    for (int k = 0; k < 4; k++) { float cx = rtl ? SB_W - 40 - (k % 2) * cw : 40 + (k % 2) * cw, y = y0 + (k / 2) * 40; gfx_circle(rtl ? cx - 9 : cx + 9, y + 13, 7, KCOL[k + 1]); text_draw(T(K2[k]), rtl ? cx - 26 : cx + 26, y, 20, 600, WHITE_A(200), 0, cw - 30, rtl ? ALIGN_RIGHT : ALIGN_LEFT); }
    text_draw(T("Broken line: machine estimate · whole line: documented"), SB_W / 2, y0 + 90, 18, 500, WHITE_A(140), 0, SB_W - 60, ALIGN_CENTER); return; }
#endif
  static const char *const K[4] = { "Friendship", "Enmity", "Family bond", "Important bond" }; float y = SB_H - 52, x = rtl ? SB_W - 70 : 70;
  for (int k = 0; k < 4; k++) { const char *w = T(K[k]); float tw = text_width(w, 20, 600, 0); float dx = rtl ? x - 14 : x + 14; gfx_circle(dx, y + 13, 7, KCOL[k + 1]);
    text_draw(w, rtl ? x - 30 : x + 30, y, 20, 600, WHITE_A(200), 0, 300, rtl ? ALIGN_RIGHT : ALIGN_LEFT); x += (rtl ? -1 : 1) * (tw + 62); }
  text_draw(T("Broken line: machine estimate · whole line: documented"), rtl ? 70 : SB_W - 70, y, 19, 500, WHITE_A(140), 0, 500, rtl ? ALIGN_LEFT : ALIGN_RIGHT); }
static void draw_map(void) {
#ifdef SB_PHONE
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float hx = rtl ? SB_W - 40 : 40; /* OUSWISFLIX, iPhone: the title under the status bar, a close button across from it */
  text_draw(T("Story World"), hx, 120, 26, 800, WHITE_A(170), 0, SB_W - 200, al);
  text_draw(M.title, hx, 156, 44, 800, WHITE_A(250), 0, SB_W - 200, al);
  { float cx = rtl ? 70 : SB_W - 70, cy = 160; gfx_circle(cx, cy, 34, WHITE_A(36)); icon_draw("ph_x", cx - 17, cy - 17, 34, WHITE_A(235)); hit_act(cx - 40, cy - 40, 80, 80, hit_close_all, 0, 0); }
#else
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float hx = rtl ? SB_W - 90 : 90;
  text_draw(T("Story World"), hx, 30, 26, 800, ACC, 0, 900, al);
  text_draw(M.title, hx, 62, 44, 800, WHITE_A(250), 0, 1000, al);
  text_draw(T("Arrows move between characters · OK opens a card · Back closes"), rtl ? 90 : SB_W - 90, 44, 22, 500, WHITE_A(140), 0, 700, rtl ? ALIGN_LEFT : ALIGN_RIGHT);
#endif
  int st = storyw_state();
  if (st != SW_READY) { const char *m = st == SW_LOADING || st == SW_IDLE ? T("Gathering the characters…") : st == SW_NOKEY ? T("The characters need a TMDB key under Keys") : T("No characters for this title yet");
    text_draw(m, SB_W / 2, SB_H / 2 - 20, 32, 600, WHITE_A(200), 0, 1400, ALIGN_CENTER); return; }
  draw_point(hx, al);
  { const char *w = NULL; if (ar() && storyw_ai() == SWA_WAIT) w = T("Writing the names in Arabic…"); else if (storyw_rel() == SWA_WAIT) w = T("Working out the bonds…");
#ifdef SB_PHONE
    if (w) text_draw(w, SB_W / 2, PK_Y + PK_H + 48, 20, 500, WHITE_A(150), 0, SB_W - 80, ALIGN_CENTER); }
#else
    if (w) text_draw(w, rtl ? 90 : SB_W - 90, 84, 20, 500, WHITE_A(150), 0, 700, rtl ? ALIGN_LEFT : ALIGN_RIGHT); }
#endif
  /* the bonds: under the faces; the focused character's bright, the rest faint */
  const StoryLink *L; int nl = storyw_links(&L); int fc = M.zone == 0 && M.sel < M.nv ? M.vis[M.sel] : -1, any = 0;
  for (int pass = 0; pass < 2; pass++) for (int i = 0; i < nl; i++) { if (!link_shown(&L[i])) continue; any = 1; int mine = L[i].a == fc || L[i].b == fc; if (mine != pass) continue;
    bond(&L[i], mine ? 0.95f : fc >= 0 ? 0.22f : 0.5f, mine ? 5 : 3); }
  for (int pass = 0; pass < 2; pass++) for (int k = 0; k < M.nv; k++) { /* (the focused face last, over its neighbours) */
    if ((k == M.sel) != (pass == 1)) continue; StoryChar *c = storyw_char(M.vis[k]); if (!c) continue;
    float f = M.fk[k].v, s = 1 + 0.12f * f, x = M.x[k], y = M.y[k], d = M.d[k];
    gfx_scale_push(s, s, x, y);
    gfx_shadow(x - d / 2, y - d / 2, d, d, d / 2, 22, BLACK_A(150));
    face(c->img, x, y, d, 1);
    if (f > 0.01f) gfx_ring_out(x - d / 2, y - d / 2, d, d, d / 2, 5, col_alpha(ACC, f));
    else if (k == 0) gfx_ring_out(x - d / 2, y - d / 2, d, d, d / 2, 2, WHITE_A(120));
    const char *n1 = nm(c, 0), *n2 = nm(c, 1); float ly = y + d / 2 + 12; int px = k == 0 ? 28 : 23;
#ifdef SB_PHONE
    float nw = d + 70; px = k == 0 ? 24 : 19; /* (OUSWISFLIX, iPhone: the names as wide as their faces allow) */
#else
    float nw = 250;
#endif
    if (*n1) text_draw(n1, x, ly, px, 800, k == 0 ? RGB(255, 214, 102) : WHITE_A(245), 0, nw, ALIGN_CENTER); else text_draw("…", x, ly, px, 800, WHITE_A(150), 0, nw, ALIGN_CENTER);
    if (*n2) text_draw(n2, x, ly + text_line_height(px) + 2, 17, 500, WHITE_A(160), 0, nw, ALIGN_CENTER);
    gfx_scale_pop();
    hit_add(x - d / 2, y - d / 2, d, d, hit_focus, hit_open, k, 0); }
  /* the focused character's bonds named, at the middle of each line */
  if (fc >= 0) for (int i = 0; i < nl; i++) { if (!link_shown(&L[i]) || !(L[i].a == fc || L[i].b == fc) || !L[i].label[0]) continue;
    int a = M.slot[L[i].a], b = M.slot[L[i].b]; float mx = (M.x[a] + M.x[b]) / 2, my = (M.y[a] + M.y[b]) / 2, tw = text_width(L[i].label, 19, 600, 0) + 22;
    gfx_rrect(mx - tw / 2, my - 16, tw, 32, 16, RGBA(20, 20, 20, 230)); gfx_ring(mx - tw / 2, my - 16, tw, 32, 16, 1.5f, col_alpha(KCOL[L[i].kind], 0.9f));
    text_draw(L[i].label, mx, my - text_line_height(19) / 2.0f, 19, 600, WHITE_A(240), 0, tw, ALIGN_CENTER); }
  if (any) draw_legend(rtl);
  if (!M.nv) text_draw(T("No characters yet at this point"), SB_W / 2, SB_H / 2, 30, 600, WHITE_A(190), 0, 1400, ALIGN_CENTER); }
static void draw_card(float a) {
  StoryChar *c = storyw_char(M.cardFor); if (!c) return; int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  gfx_opacity_push(a); hit_act(0, 0, SB_W, SB_H, hit_close_card, 0, 0);
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A(150));
#ifdef SB_PHONE
  float W = SB_W - 32, H = SB_H - 300, x0 = 16, y0 = 200 + 20 * (1 - a); /* OUSWISFLIX, iPhone: the card the phone's width, the photo over the words */
#else
  float W = 1320, H = 840, x0 = (SB_W - W) / 2, y0 = (SB_H - H) / 2 + 20 * (1 - a);
#endif
  gfx_shadow(x0, y0, W, H, 28, 40, BLACK_A(200)); gfx_rrect(x0, y0, W, H, 28, RGB(24, 24, 24)); gfx_ring(x0, y0, W, H, 28, 1.5f, WHITE_A(30)); hit_shield(x0, y0, W, H);
#ifdef SB_PHONE
  float PW = 220, PH = 330, px = rtl ? x0 + W - 32 - PW : x0 + 32, py = y0 + 32;
#else
  float PW = 300, PH = 450, px = rtl ? x0 + W - 40 - PW : x0 + 40, py = y0 + 40;
#endif
  { char big[320]; snprintf(big, sizeof big, "%s", c->img); char *w = strstr(big, "/w185/"); if (w) memcpy(w, "/h632/", 6); GLuint t = big[0] ? img_get_shaped(big, (int)PW, (int)PH, 18, 1) : 0;
    gfx_rrect(px, py, PW, PH, 18, RGB(48, 48, 48)); if (t) gfx_image(t, px, py, PW, PH, 0, WHITE_A(255), 0, 0, 1, 1); else icon_draw("wn_people", px + PW / 2 - 60, py + PH / 2 - 60, 120, WHITE_A(90)); }
#ifndef SB_PHONE
  /* its bonds seen so far, under the photo */
  { const StoryLink *L; int nl = storyw_links(&L), shown = 0; float by = py + PH + 22; float bx = rtl ? px + PW : px;
    for (int i = 0; i < nl && shown < 6; i++) { if (!link_shown(&L[i]) || !(L[i].a == M.cardFor || L[i].b == M.cardFor)) continue; StoryChar *o = storyw_char(L[i].a == M.cardFor ? L[i].b : L[i].a); if (!o) continue;
      const char *on = nm(o, 0); if (!*on) continue; char line[400]; if (L[i].label[0]) snprintf(line, sizeof line, "%s · %s", on, L[i].label); else snprintf(line, sizeof line, "%s", on);
      float cx = rtl ? bx - 9 : bx + 9; gfx_circle(cx, by + 14, 7, KCOL[L[i].kind]); text_draw(line, rtl ? bx - 26 : bx + 26, by, 21, 600, WHITE_A(215), 0, PW - 26, al); by += 40; shown++; }
    if (!shown && storyw_rel() == SWA_DONE) text_draw(T("No bonds shown yet at this point"), rtl ? bx : bx, by, 20, 500, WHITE_A(140), 0, PW, al); }
#endif
#ifdef SB_PHONE
  float tw = W - 32 - PW - 28 - 32, tx = rtl ? px - 28 : px + PW + 28, y = y0 + 36;
#else
  float tw = W - 40 - PW - 40 - 40, tx = rtl ? px - 40 : px + PW + 40, y = y0 + 44;
#endif
  const char *n1 = nm(c, 0), *n2 = nm(c, 1);
  text_draw(*n1 ? n1 : "…", tx, y, 48, 800, WHITE_A(255), 0, tw, al); y += text_line_height(48) + 10;
  if (*n2) { text_draw(T1("Played by {name}", "name", n2), tx, y, 28, 600, WHITE_A(190), 0, tw, al); y += text_line_height(28) + 6; }
  if (c->eps > 0) { char nb[16]; snprintf(nb, sizeof nb, "%d", c->eps); text_draw(T1("In {n} episodes", "n", nb), tx, y, 24, 500, WHITE_A(150), 0, tw, al); y += text_line_height(24) + 6; }
  y += 18;
#ifdef SB_PHONE
  /* OUSWISFLIX, iPhone: under the photo, the card's whole width: the introduction, then its bonds, then the actor's works */
  if (y < py + PH + 24) y = py + PH + 24; tx = rtl ? x0 + W - 32 : x0 + 32; tw = W - 64;
#endif
  if (ar()) { if (c->bio[0]) { int l = text_draw_wrapped(c->bio, tx, y, tw, 6, 28, 500, WHITE_A(230), 0, al, 44); y += (l > 0 ? l : 1) * 44 + 8; text_draw(T("Introduction written by machine, with nothing that comes later"), tx, y, 19, 500, WHITE_A(120), 0, tw, al); y += 34; }
    else if (storyw_ai() == SWA_WAIT) { text_draw(T("Writing the introduction…"), tx, y, 24, 500, WHITE_A(150), 0, tw, al); y += 40; } }
#ifdef SB_PHONE
  { const StoryLink *L; int nl = storyw_links(&L), shown = 0; float by = y + 6, bx = tx; /* (its bonds: under the introduction) */
    for (int i = 0; i < nl && shown < 4; i++) { if (!link_shown(&L[i]) || !(L[i].a == M.cardFor || L[i].b == M.cardFor)) continue; StoryChar *o = storyw_char(L[i].a == M.cardFor ? L[i].b : L[i].a); if (!o) continue;
      const char *on = nm(o, 0); if (!*on) continue; char line[400]; if (L[i].label[0]) snprintf(line, sizeof line, "%s · %s", on, L[i].label); else snprintf(line, sizeof line, "%s", on);
      gfx_circle(rtl ? bx - 9 : bx + 9, by + 14, 7, KCOL[L[i].kind]); text_draw(line, rtl ? bx - 26 : bx + 26, by, 21, 600, WHITE_A(215), 0, tw - 26, al); by += 40; shown++; }
    y = by + 6; }
#endif
  float wy = y0 + H - 40 - 195 - 32 - 40; if (wy < y + 20) wy = y + 20;
  const StoryWork *w = NULL; int nw = storyw_works(c->tid, &w); M.wn = 0;
  if (nw != 0) { text_draw(T("The actor's other works"), tx, wy, 26, 700, WHITE_A(230), 0, tw, al);
#ifndef SB_PHONE
    if (nw > 0) { char nb[16]; snprintf(nb, sizeof nb, "%d", nw); float hw = text_width(T("The actor's other works"), 26, 700, 0); text_draw(T1("{n} works by the actor", "n", nb), rtl ? tx - hw - 14 : tx + hw + 14, wy + 5, 20, 500, WHITE_A(140), 0, 300, al); } /* (how many: all of them, in a row that scrolls) */
#endif
    wy += 44;
    if (nw < 0) text_draw("…", tx, wy, 26, 700, WHITE_A(150), 0, tw, al);
    else { float pw = 130, ph = 195, gap = 22; int fit = (int)((tw + gap) / (pw + gap)); if (nw > STORY_MAXW) nw = STORY_MAXW; M.wn = nw; M.wfit = fit; if (M.wsel >= nw) M.wsel = nw - 1;
      float o = M.wo.v, cx0 = rtl ? tx - tw : tx;
#ifdef SB_PHONE
      { /* OUSWISFLIX, iPhone: the row moved with the finger, sideways (the remote's focus steps it on a TV) */
        static Scroll wS; static int wFor = -1; if (wFor != M.cardFor) { wFor = M.cardFor; memset(&wS, 0, sizeof wS); }
        extern void ph_drag(float, float, float, float, Scroll *, int); extern void scroll_tick(Scroll *);
        ph_drag(cx0 - 16, wy - 16, tw + 32, ph + 70, &wS, 0); scroll_tick(&wS); wS.max = nw > fit ? (nw - fit) * (pw + gap) : 0;
        o = wS.pos / (pw + gap); if (o < -0.5f) o = -0.5f; }
#endif
      gfx_clip_push(cx0 - 16, wy - 16, tw + 32, ph + 70); /* (the row inside the card: what scrolls out is cut at its edges) */
      int i0 = (int)o - 1, i1 = (int)o + fit + 1; if (i0 < 0) i0 = 0; if (i1 > nw) i1 = nw;
      for (int i = i0; i < i1; i++) { float sl = i - o, wx = rtl ? tx - (sl + 1) * pw - sl * gap : tx + sl * (pw + gap); GLuint t = img_get_shaped(w[i].poster, (int)pw, (int)ph, 10, 1);
        float f = M.wk[i].v, sc = 1 + 0.07f * f; gfx_scale_push(sc, sc, wx + pw / 2, wy + ph / 2);
        gfx_rrect(wx, wy, pw, ph, 10, RGB(48, 48, 48)); if (t) gfx_image(t, wx, wy, pw, ph, 0, WHITE_A(255), 0, 0, 1, 1);
        if (f > 0.01f) gfx_ring_out(wx, wy, pw, ph, 10, 4, col_alpha(ACC, f)); /* (the work in focus: the accent round it) */
        gfx_scale_pop();
        const char *tt = work_title(&w[i]); if (*tt) text_draw(tt, wx + pw / 2, wy + ph + 6 + 8 * f, 18, f > 0.5f ? 700 : 500, WHITE_A(180 + (int)(75 * f)), 0, pw + 10, ALIGN_CENTER);
        if (wx >= cx0 - 2 && wx + pw <= cx0 + tw + 2) hit_add(wx, wy, pw, ph, hit_work_focus, hit_work, i, 0); }
      gfx_clip_pop();
      /* more past either end: a chevron there (the reading start's side: the ones before) */
      if (o > 0.05f) icon_draw(rtl ? "p_chev_r" : "p_chev_l", rtl ? tx + 6 : tx - 38, wy + ph / 2 - 16, 32, WHITE_A(200));
      if (o + fit < nw - 0.05f) icon_draw(rtl ? "p_chev_l" : "p_chev_r", rtl ? tx - tw - 38 : tx + tw + 6, wy + ph / 2 - 16, 32, WHITE_A(200));
      if (M.cz == 0 && nw > 0 && !SB_PHONE_ONLY) text_draw(T("Down to choose one of the works"), rtl ? tx - tw : tx + tw, wy - 44 + 4, 19, 500, WHITE_A(120), 0, tw / 2, rtl ? ALIGN_LEFT : ALIGN_RIGHT); /* (at the row's other end, across from its heading) */ } }
  gfx_opacity_pop(); }
static void draw(void) {
  float a = M.a.v; if (a <= 0.003f) return; gfx_opacity_push(a); hit_shield(0, 0, SB_W, SB_H);
  gfx_rect(0, 0, SB_W, SB_H, RGB(12, 12, 12));
  draw_map(); gfx_opacity_pop();
  if (M.ca.v > 0.003f) draw_card(M.ca.v * a); }
static Screen scr = { NULL, NULL, key, tick, draw, NULL, NULL, NULL, NULL, NULL };

int storyw_is_open(void) { return M.open; }
int storyw_covers(void) { return M.open && app_overlay == &scr && M.a.v >= 0.999f; } /* (the page under it is not drawn: core/app.c) */
void storyw_open(const char *type, const char *imdbId, const char *title, const char *origTitle, const char *year) {
  if (!imdbId || !*imdbId) return; snprintf(M.title, sizeof M.title, "%s", title ? title : "");
  storyw_load(type, imdbId, origTitle && *origTitle ? origTitle : title, year); M.sel = 0; M.zone = 0; M.card = 0; M.cz = 0; M.wAsk = 0; tween_set(&M.ca, 0); for (int i = 0; i < STORY_MAXW; i++) tween_set(&M.wk[i], 0); tween_set(&M.pk, 0); for (int i = 0; i < STORY_MAXC; i++) tween_set(&M.fk[i], 0);
  if (M.line) { gfx_tex_free(M.line); M.line = 0; } /* (made again: a texture from an earlier visit may be gone with the GPU's state) */
  M.gen = storyw_gen() - 1; relayout(); M.open = 1; tween_to(&M.a, 1, 0.22f, EASE_CSS_EASE); app_overlay_keep(&scr); app_overlay = &scr; sound_play(SND_TAB);
  { int s, e, d; storyw_point(&s, &e, &d); fprintf(stderr, "[storyw] open: %s (%s) at %d:%d%s\n", imdbId, type ? type : "", s, e, d ? " done" : ""); } }
