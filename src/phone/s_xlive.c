/* OUSWISFLIX, iPhone: Live TV from the user's own Xtream Codes account, as the TV app's (core/xtream.c and
   core/xtguide.c, brought over unchanged): the account added here (server, user name, password: checked with the
   server before it is kept, on this phone only, never printed), its channels by category, what is on now and next,
   a channel's guide, favourites and the recent ones, and the categories the user hides. Drawn over the page it is
   opened from, in the look of the rest of the iPhone app (Apple's TV app). Nothing of the account is read as the app
   opens: only when this page opens (xt_want), each category's channels as it is chosen. Never a category hidden by
   itself: from the first install every one shows, and only the user hides one. */
#include "phone/phone.h"
#include "core/xtream.h"
#include "core/app.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/anim.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>

enum { V_LIST, V_GUIDE, V_SET, V_ADD };
static struct { int open, view, cat, guideSid, field; Tween a; Scroll cs, ls, gs, ss; char srv[300], usr[120], pwd[120], nm[96]; TEd ed[4]; volatile int busy, result; int nIdx; int idx[60000]; unsigned idxGen; int idxCat; } X = { .cat = 0, .idxCat = -99 };
#define MAXIDX ((int)(sizeof X.idx / sizeof X.idx[0]))

static int covers(void);
static Screen scr;
int xt_acc_try(const char *server, const char *user, const char *pass, const char *name);
static void close_page(void) { X.open = 0; phone_keyboard(0); tween_to(&X.a, 0, 0.2f, EASE_CSS_EASE); app_overlay = NULL; fprintf(stderr, "[xlive] closed\n"); }
int xlive_covers(void) { return covers(); }
static int covers(void) { return X.open && app_overlay == &scr && X.a.v >= 0.999f; }

/* ---- the categories: All, Favourites, Recent, then the account's (the hidden ones left out by core/xtream.c) ---- */
static int ncats(void) { return 3 + xt_ncat(XT_LIVE); }
static const char *cat_name(int i) { if (i == 0) return T("All channels"); if (i == 1) return T("Favourites"); if (i == 2) return T("Recently watched"); const XtCat *c = xt_cat(XT_LIVE, i - 3); return c ? c->name : ""; }
static const char *cat_id(int i) { if (i == 0) return ""; if (i == 1) return "__fav"; if (i == 2) return "__rec"; const XtCat *c = xt_cat(XT_LIVE, i - 3); return c ? c->id : ""; }
static void refill(void) { if (X.idxGen == xt_gen() && X.idxCat == X.cat) return; X.idxGen = xt_gen(); X.idxCat = X.cat; X.nIdx = xt_ch_in_cat(cat_id(X.cat), X.idx, MAXIDX); if (X.nIdx < 0) X.nIdx = 0; }
static void cat_act(int i, int b) { (void)b; if (i == X.cat) return; X.cat = i; X.idxCat = -99; scroll_top(&X.ls); pplat_haptic_k(HK_TICK, 0.6f); }

/* ---- a channel played: its address from the account (m3u8: the phone's player) ---- */
static void play_sid(int sid) { int i = xt_ch_by_sid(sid); const XtCh *c = i >= 0 ? xt_ch(i) : NULL; if (!c) return;
  Stream s; memset(&s, 0, sizeof s); if (!xt_live_url(sid, "m3u8", s.url, sizeof s.url)) { toast(T("This channel can't be played now"), 2400, NULL); return; }
  snprintf(s.name, sizeof s.name, "%s", c->name ? c->name : ""); char id[32]; snprintf(id, sizeof id, "xtl:%d", sid); xt_recent_add(sid);
  fprintf(stderr, "[xlive] play channel %d\n", sid); app_play(&s, "tv", id, id, 0); }
static void ch_act(int sid, int b) { (void)b; play_sid(sid); }
static void fav_act(int sid, int b) { (void)b; int on = !xt_fav(sid); xt_fav_set(sid, on); pplat_haptic_k(HK_PICK, 0.8f); toast(on ? T("Added to favourites") : T("Removed from favourites"), 1600, NULL); X.idxCat = -99; }
static void guide_act(int sid, int b) { (void)b; X.view = V_GUIDE; X.guideSid = sid; scroll_top(&X.gs); }
static void back_act(int a, int b) { (void)a; (void)b; phone_keyboard(0); X.field = -1; if (X.view == V_ADD && xt_accounts() == 0) { close_page(); return; } X.view = X.view == V_ADD ? V_SET : V_LIST; }
static void set_act(int a, int b) { (void)a; (void)b; X.view = V_SET; scroll_top(&X.ss); }
static void close_act(int a, int b) { (void)a; (void)b; close_page(); }

/* ---- the account added: checked with its server on a worker (core/xtream.c's own check), kept on success ---- */
static void *add_worker(void *arg) { (void)arg; char s[300], u[120], p[120], n[96]; snprintf(s, sizeof s, "%s", X.srv); snprintf(u, sizeof u, "%s", X.usr); snprintf(p, sizeof p, "%s", X.pwd); snprintf(n, sizeof n, "%s", X.nm);
  X.result = xt_acc_try(s, u, p, n) == 204 ? 1 : 2; X.busy = 0; return NULL; }
static void add_open(int a, int b) { (void)a; (void)b; X.view = V_ADD; X.srv[0] = X.usr[0] = X.pwd[0] = X.nm[0] = 0; char *bufs[4] = { X.srv, X.usr, X.pwd, X.nm }; int caps[4] = { sizeof X.srv, sizeof X.usr, sizeof X.pwd, sizeof X.nm }, kinds[4] = { TED_EMAIL, TED_EMAIL, TED_PASS, TED_NAME };
  for (int i = 0; i < 4; i++) { memset(&X.ed[i], 0, sizeof X.ed[i]); X.ed[i].s = bufs[i]; X.ed[i].cap = caps[i]; X.ed[i].kind = kinds[i]; } X.field = 0; phone_keyboard(1); }
static void field_act(int i, int b) { (void)b; X.field = i; phone_keyboard(1); }
static void add_save(int a, int b) { (void)a; (void)b; if (X.busy || !X.srv[0] || !X.usr[0] || !X.pwd[0]) { if (!X.busy) toast(T("Fill in the server, the user name and the password"), 2200, NULL); return; }
  X.busy = 1; X.result = 0; phone_keyboard(0); X.field = -1; pthread_t t; if (pthread_create(&t, NULL, add_worker, NULL) == 0) pthread_detach(t); else X.busy = 0; }
static void use_act(int i, int b) { (void)b; xt_use(i); X.idxCat = -99; X.cat = 0; xt_want(); pplat_haptic_k(HK_PICK, 0.8f); }
static void rm_act(int i, int b) { (void)b; xt_remove(i); X.idxCat = -99; toast(T("The account is removed from this phone"), 2000, NULL); }
static void hide_act(int i, int b) { (void)b; const XtCat *c = xt_cat_all(XT_LIVE, i); if (!c) return; xt_cat_hide(XT_LIVE, c->id, !xt_cat_hidden(XT_LIVE, c->id)); X.idxCat = -99; X.cat = 0; pplat_haptic_k(HK_TICK, 0.6f); }
static void unhide_all(int a, int b) { (void)a; (void)b; xt_hidden_clear(); X.idxCat = -99; toast(T("Every category shows again"), 1800, NULL); }

/* ---- drawing ---- */
static float header(const char *title, int back) {
  float y = INS_T + 20; int rtl = app_rtl();
  text_draw(title, rtl ? SB_W - PAD - (back ? 76 : 0) : PAD + (back ? 76 : 0), y + 8, 46, 800, WHITE_A(250), 0, SB_W - 260, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  float cx = rtl ? PAD + 34 : SB_W - PAD - 34, cy = y + 36; gfx_circle(cx, cy, 34, WHITE_A(36)); icon_draw("ph_x", cx - 17, cy - 17, 34, WHITE_A(235)); hit_act(cx - 40, cy - 40, 80, 80, close_act, 0, 0);
  if (back) { float bx = rtl ? SB_W - PAD - 34 : PAD + 34; gfx_circle(bx, cy, 34, WHITE_A(36)); icon_draw_rot("ph_chev", bx - 17, cy - 17, 34, WHITE_A(235), rtl ? 0 : 180); hit_act(bx - 40, cy - 40, 80, 80, back_act, 0, 0); }
  else if (xt_has()) { float gx = rtl ? PAD + 34 + 84 : SB_W - PAD - 34 - 84; gfx_circle(gx, cy, 34, WHITE_A(36)); icon_draw("ph_gear", gx - 18, cy - 18, 36, WHITE_A(235)); hit_act(gx - 40, cy - 40, 80, 80, set_act, 0, 0); }
  return y + 100; }
static void times(const XtProg *p, char *out, size_t cap) { struct tm a, b; localtime_r(&p->st, &a); localtime_r(&p->en, &b); snprintf(out, cap, "%02d:%02d \xe2\x80\x93 %02d:%02d", a.tm_hour, a.tm_min, b.tm_hour, b.tm_min); }
static void draw_list(void) {
  int rtl = app_rtl(); float y = header(T("Live TV"), 0);
  if (!xt_ready()) { spinner(SB_W / 2, SB_H / 2 - 40, 26); text_draw(xt_loading() ? T("Loading the channels\xe2\x80\xa6") : T("Getting the account ready\xe2\x80\xa6"), SB_W / 2, SB_H / 2, F_BODY, 600, TXT3, 0, SB_W - 80, ALIGN_CENTER); return; }
  refill();
  /* the categories: chips in a row that scrolls sideways */
  { float h = 62, x0 = PAD, cx = 0; ph_drag(0, y, SB_W, h + 10, &X.cs, 0); scroll_tick(&X.cs); int n = ncats();
    for (int i = 0; i < n; i++) { const char *nm = cat_name(i); float w = text_width(nm, F_SMALL, 700, 0) + 44; if (w > 420) w = 420; float px = x0 + cx - X.cs.pos, rx = rtl ? SB_W - px - w : px;
      if (rx + w > -20 && rx < SB_W + 20) { int on = i == X.cat; gfx_rrect(rx, y, w, h, h / 2, on ? WHITE_A(240) : WHITE_A(30)); text_draw(nm, rx + w / 2, y + (h - text_line_height(F_SMALL)) / 2, F_SMALL, 700, on ? RGB(14, 12, 20) : WHITE_A(230), 0, w - 24, ALIGN_CENTER); hit_act(rx, y, w, h, cat_act, i, 0); }
      cx += w + 12; }
    X.cs.max = cx - (SB_W - 2 * PAD); if (X.cs.max < 0) X.cs.max = 0; y += h + 24; }
  /* the channels: logo, number and name, what is on now with how far along, what comes next */
  float top = y, bot = SB_H - INS_B - 20, rh = 132; ph_drag(0, top, SB_W, bot - top, &X.ls, 1); scroll_tick(&X.ls); X.ls.max = X.nIdx * rh - (bot - top) + 40; if (X.ls.max < 0) X.ls.max = 0;
  if (!X.nIdx) { text_draw(X.cat == 1 ? T("No favourite channels yet") : X.cat == 2 ? T("No channel watched yet") : T("No channels in this category"), SB_W / 2, top + 120, F_BODY, 600, TXT3, 0, SB_W - 80, ALIGN_CENTER); return; }
  gfx_clip_push(0, top, SB_W, bot - top); int i0 = (int)(X.ls.pos / rh); if (i0 < 0) i0 = 0;
  for (int k = i0; k < X.nIdx; k++) { float ry = top + k * rh - X.ls.pos; if (ry > bot) break; const XtCh *c = xt_ch(X.idx[k]); if (!c) continue;
    float pk = press_k(PAD, ry, SB_W - 2 * PAD, rh - 12); gfx_rrect(PAD, ry, SB_W - 2 * PAD, rh - 12, 22, WHITE_A(pk > 0 ? (int)(22 + 20 * pk) : 16));
    float lw = 96, lx = rtl ? SB_W - PAD - 16 - lw : PAD + 16, ly = ry + (rh - 12 - lw) / 2; gfx_rrect(lx, ly, lw, lw, 16, WHITE_A(20));
    GLuint t = c->icon && *c->icon ? img_get_shaped(c->icon, (int)lw - 12, (int)lw - 12, 10, 0) : 0; if (t) gfx_image(t, lx + 6, ly + 6, lw - 12, lw - 12, 0, WHITE_A(255), 0, 0, 1, 1); else icon_draw("ph_tv", lx + lw / 2 - 24, ly + lw / 2 - 24, 48, WHITE_A(110));
    float tx = rtl ? lx - 18 : lx + lw + 18, tw = SB_W - 2 * PAD - lw - 32 - 18 - 120; int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
    char nm[160]; if (c->num > 0) snprintf(nm, sizeof nm, "%d  %s", c->num, c->name ? c->name : ""); else snprintf(nm, sizeof nm, "%s", c->name ? c->name : "");
    text_draw(nm, tx, ry + 16, F_BODY, 800, WHITE_A(245), 0, tw, al);
    float pr = 0; const XtProg *now = xt_now(c->sid, &pr), *nx = xt_next(c->sid);
    if (now) { text_draw(now->title, tx, ry + 52, F_SMALL, 600, WHITE_A(200), 0, tw, al); float bw = tw * 0.6f, bx = rtl ? tx - bw : tx; gfx_rrect(bx, ry + 88, bw, 5, 2.5f, WHITE_A(40)); float fw = bw * pr; gfx_rrect(rtl ? bx + bw - fw : bx, ry + 88, fw, 5, 2.5f, WHITE_A(235));
      if (nx) { char l[200]; snprintf(l, sizeof l, "%s %s", T("Next:"), nx->title); text_draw(l, rtl ? bx - 12 : bx + bw + 12, ry + 80, 17, 500, TXT3, 0, tw - bw - 12, al); } }
    else text_draw(T("No guide for this channel"), tx, ry + 54, F_SMALL, 500, TXT3, 0, tw, al);
    /* its two signs: the guide, a favourite */
    float sx = rtl ? PAD + 20 : SB_W - PAD - 20 - 44, sy = ry + (rh - 12) / 2 - 22; int fv = xt_fav(c->sid);
    icon_draw(fv ? "ph_heart" : "g_heart", sx, sy - 26, 44, fv ? WHITE_A(245) : WHITE_A(150)); hit_act(sx - 12, sy - 38, 68, 64, fav_act, c->sid, 0);
    icon_draw("info", sx, sy + 30, 44, WHITE_A(170)); hit_act(sx - 12, sy + 20, 68, 64, guide_act, c->sid, 0);
    hit_act(PAD, ry, SB_W - 2 * PAD, rh - 12, ch_act, c->sid, 0); }
  gfx_clip_pop(); }
static void draw_guide(void) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; int i = xt_ch_by_sid(X.guideSid); const XtCh *c = i >= 0 ? xt_ch(i) : NULL;
  float y = header(c && c->name ? c->name : T("Guide"), 1); const XtEpg *e = xt_epg(X.guideSid);
  y = y + 4; button(PAD, y, SB_W - 2 * PAD, 78, "play", T("Watch now"), 2, ch_act, X.guideSid, 0); y += 104;
  if (!e || e->state == 0) { spinner(SB_W / 2, y + 60, 20); return; }
  if (e->state < 0 || e->n == 0) { text_draw(T("No guide for this channel"), SB_W / 2, y + 40, F_BODY, 600, TXT3, 0, SB_W - 80, ALIGN_CENTER); return; }
  float top = y, bot = SB_H - INS_B - 20, rh = 150; ph_drag(0, top, SB_W, bot - top, &X.gs, 1); scroll_tick(&X.gs); X.gs.max = e->n * rh - (bot - top); if (X.gs.max < 0) X.gs.max = 0;
  gfx_clip_push(0, top, SB_W, bot - top); time_t now = time(NULL);
  for (int k = 0; k < e->n; k++) { const XtProg *p = &e->p[k]; float ry = top + k * rh - X.gs.pos; if (ry > bot) break; if (ry + rh < top) continue; int on = p->st <= now && now < p->en;
    gfx_rrect(PAD, ry, SB_W - 2 * PAD, rh - 14, 22, WHITE_A(on ? 34 : 14)); char tm[40]; times(p, tm, sizeof tm); float tx = rtl ? SB_W - PAD - 22 : PAD + 22, tw = SB_W - 2 * PAD - 44;
    text_draw(on ? T("On now") : tm, tx, ry + 14, 17, 700, on ? WHITE_A(240) : TXT3, 0, tw, al); if (on) text_draw(tm, rtl ? PAD + 22 : SB_W - PAD - 22, ry + 14, 17, 600, TXT3, 0, tw / 2, rtl ? ALIGN_LEFT : ALIGN_RIGHT);
    text_draw(p->title, tx, ry + 42, F_BODY, 800, WHITE_A(245), 0, tw, al); if (p->desc[0]) text_draw_wrapped(p->desc, rtl ? PAD + 22 : tx, ry + 80, tw, 2, 18, 500, WHITE_A(170), 0, al, 26); }
  gfx_clip_pop(); }
static void draw_set(void) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float y = header(T("Live TV settings"), 1), x0 = PAD, w = SB_W - 2 * PAD;
  float top = y, bot = SB_H - INS_B - 20; ph_drag(0, top, SB_W, bot - top, &X.ss, 1); scroll_tick(&X.ss); gfx_clip_push(0, top, SB_W, bot - top); y -= X.ss.pos; float y0 = y;
  text_draw(T("Accounts"), rtl ? SB_W - PAD : PAD, y, F_SMALL, 700, TXT3, 0, w, al); y += 44;
  for (int i = 0; i < xt_accounts(); i++) { int act = i == xt_active(); gfx_rrect(x0, y, w, 96, 22, WHITE_A(act ? 30 : 16));
    text_draw(xt_acc_name(i), rtl ? SB_W - PAD - 24 : PAD + 24, y + 16, F_BODY, 800, WHITE_A(245), 0, w - 300, al); text_draw(act ? T("In use") : T("Tap to use it"), rtl ? SB_W - PAD - 24 : PAD + 24, y + 54, 17, 500, TXT3, 0, w - 300, al);
    if (!act) hit_act(x0, y, w - 150, 96, use_act, i, 0); button(rtl ? x0 + 16 : x0 + w - 16 - 130, y + 18, 130, 60, NULL, T("Remove"), 0, rm_act, i, 0); y += 110; }
  button(x0, y, w, 78, NULL, T("Add an account"), 2, add_open, 0, 0); y += 112;
  if (xt_ready()) { text_draw(T("Categories shown"), rtl ? SB_W - PAD : PAD, y, F_SMALL, 700, TXT3, 0, w, al); y += 40;
    text_draw(T("Every category shows unless you hide it"), rtl ? SB_W - PAD : PAD, y, 17, 500, TXT3, 0, w, al); y += 40;
    if (xt_hidden_count() > 0) { button(x0, y, w, 70, NULL, T("Show every category again"), 0, unhide_all, 0, 0); y += 90; }
    int n = xt_ncat_all(XT_LIVE); for (int i = 0; i < n; i++) { const XtCat *c = xt_cat_all(XT_LIVE, i); if (!c) continue; float ry = y; y += 84; if (ry > bot || y < top) continue;
      int hid = xt_cat_hidden(XT_LIVE, c->id); gfx_rrect(x0, ry, w, 74, 18, WHITE_A(14)); text_draw(c->name, rtl ? SB_W - PAD - 22 : PAD + 22, ry + (74 - text_line_height(F_SMALL)) / 2, F_SMALL, 600, hid ? TXT3 : WHITE_A(240), 0, w - 160, al);
      float sw = 84, sh = 46, sx = rtl ? x0 + 20 : x0 + w - 20 - sw, sy = ry + 14; gfx_rrect(sx, sy, sw, sh, sh / 2, hid ? WHITE_A(40) : WHITE_A(235)); gfx_circle(hid == rtl ? sx + sw - sh / 2 : sx + sh / 2, sy + sh / 2, sh / 2 - 5, hid ? WHITE_A(200) : RGB(14, 12, 20));
      hit_act(x0, ry, w, 74, hide_act, i, 0); } }
  X.ss.max = (y - y0) - (bot - top) + 40; if (X.ss.max < 0) X.ss.max = 0; gfx_clip_pop(); }
static void draw_add(void) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float y = header(T("Add an account"), 1), w = SB_W - 2 * PAD;
  if (X.result && !X.busy) { int ok = X.result == 1; toast(ok ? T("The account is added") : T("The server didn\xe2\x80\x99t accept these details. Check them and try again"), 2800, NULL); X.result = 0; if (ok) { X.view = V_LIST; X.cat = 0; X.idxCat = -99; xt_want(); return; } }
  text_draw_wrapped(T("Your own Xtream Codes account. It is checked with its server before it is kept, and stays on this phone only."), rtl ? PAD : PAD, y, w, 3, F_SMALL, 500, TXT3, 0, al, 30); y += 100;
  static const char *const L[4] = { "Server (with http:// and its port)", "User name", "Password", "A name for it (optional)" };
  for (int i = 0; i < 4; i++) { text_draw(T(L[i]), rtl ? SB_W - PAD : PAD, y, 17, 700, TXT3, 0, w, al); y += 32; gfx_rrect(PAD, y, w, 78, 20, WHITE_A(X.field == i ? 34 : 18));
    if (ted_field(&X.ed[i], PAD + 22, y, w - 44, 78, F_BODY, 500, WHITE_A(245), "", WHITE_A(90), X.field == i, i == 2)) field_act(i, 0); y += 98; }
  if (X.busy) { spinner(SB_W / 2, y + 40, 22); text_draw(T("Checking with the server\xe2\x80\xa6"), SB_W / 2, y + 80, F_SMALL, 600, TXT3, 0, w, ALIGN_CENTER); }
  else button(PAD, y + 10, w, 80, NULL, T("Add"), 2, add_save, 0, 0); }
static void draw(void) { float a = X.a.v; if (a <= 0.003f) return; gfx_opacity_push(a); hit_shield(0, 0, SB_W, SB_H); gfx_rect(0, 0, SB_W, SB_H, RGB(0, 0, 0));
  if (X.view == V_ADD || (!xt_has() && X.view != V_SET)) { if (X.view != V_ADD) add_open(0, 0); draw_add(); } else if (X.view == V_GUIDE) draw_guide(); else if (X.view == V_SET) draw_set(); else draw_list();
  gfx_opacity_pop(); }
static void tick(float dt) { tween_tick(&X.a, dt); }
static int key(int k) { if (k == K_BACK) { if (X.view != V_LIST && !(X.view == V_ADD && !xt_has())) back_act(0, 0); else close_page(); return 1; } return 1; }
static Screen scr = { NULL, NULL, key, tick, draw, NULL, NULL, NULL, NULL, NULL };
void xlive_open(void) { xt_init(); xt_want(); X.open = 1; X.view = xt_has() ? V_LIST : V_ADD; X.field = -1; X.idxCat = -99; if (!xt_has()) add_open(0, 0); tween_to(&X.a, 1, 0.22f, EASE_CSS_EASE); app_overlay_keep(&scr); app_overlay = &scr; fprintf(stderr, "[xlive] open (%d account%s)\n", xt_accounts(), xt_accounts() == 1 ? "" : "s"); }
