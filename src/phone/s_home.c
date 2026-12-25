/* Home and Discover: the wordmark and the Settings gear, chips to narrow the rows (Series, Films, a list of the
   catalogs), a big card for one title, Continue Watching, then the catalogs of the installed addons as rows.
   Discover has the same rows without the big card. */
#include "core/profiles.h"
#include "ui/face.h"
#include "screens/whos.h"
#include "core/notify.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "phone/phone.h"
#include "core/tmdb.h"
#include "core/taste.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/json.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/palette.h"
#include "core/live.h"
float ph_live_row(float y, Scroll *s, int rowIdx, HitFn focus, int focusedIdx); const Item *ph_live_band_item(int i); int ph_live_band(const Item **items);

#include "core/homeslots.h"
#include "core/store.h"
#define MAXR 512 /* (OUSWISFLIX: every catalog, no limit in practice, as the TV's 512) */ /* every catalog its row, as the TV's board (40 left the rest of an account with many addons out) */
typedef struct { CatalogDef def; ItemList list; int got; Scroll s; int retries; double retryAt; int skipAt, skipAlt, more, paging; double pageAt; int failed, why; double askedAt; char who[80]; } HRow; /* skipAt..pageAt: the catalog's further pages, asked as the row is scrolled near its end (as the TVs') */ /* retryAt: no answer, asked again then (8, 20, 45 s) */
typedef struct { HRow rows[MAXR]; int n; ItemList cw, up; Scroll cws, ups, v; unsigned lib, gen; int filter, fr, fi; float lastY[MAXR + 2]; int heroRow; Timer1 in; Timer1 sw; int swDir; double loadAt; int waitTold; int ord[MAXR + 4], nord; unsigned ordKey; } Board; /* ord: the rows in the person's order (-2 Continue Watching, -5 Live TV, -4 Upcoming, i a catalog's row), hidden ones out */
static Board B[2]; /* Home, Discover */
/* Discover's spotlight: this year's films and the trending series, alternating, eight in all; it slides on by itself
   every 5 s (and by the finger), dots under it */
#define NFEAT 8
#include <time.h>
static struct { Item it[NFEAT]; int n, load, gotM, gotS; ItemList m, sr; Scroll s; int idx, dragged; double touchAt; Tween dotW[NFEAT]; } F;
/* the spotlight's picture kept while a page beside this one is shown (Settings, Library): swiped back to, it is there at
   once, never loaded again as it comes in (the pages' many posters would have pushed it out of the budget) */
static char keepUrl[600]; static int keepW, keepH, keepFit = 1;
void ph_home_keep(void) { if (keepUrl[0] && keepW > 0) img_get_shaped(keepUrl, keepW, keepH, 0, keepFit); }
static int feat_keep(const Item *it) { return it->id[0] && (it->background[0] || it->poster[0]); }
static void feat_from_rows(Board *b) { /* the spotlight from Home's own catalogs: the first titles of its rows, in turn */
  if (F.n) return; int at[MAXR] = { 0 }, any = 1;
  while (F.n < NFEAT && any) { any = 0; for (int i = 0; i < b->n && F.n < NFEAT; i++) { HRow *r = &b->rows[i]; if (!r->got) continue; if (b->filter && strcmp(r->def.type, b->filter == 1 ? "series" : "movie")) continue; /* (Series or Movies chosen: only those) */
      if (live_type(r->def.type)) continue; /* (OUSWISFLIX: never a channel in the spotlight) */
      while (at[i] < r->list.n && !feat_keep(&r->list.items[at[i]])) at[i]++;
      if (at[i] < r->list.n) { const Item *c = &r->list.items[at[i]++]; int dup = 0; for (int k = 0; k < F.n; k++) if (!strcmp(F.it[k].id, c->id)) dup = 1; if (!dup) F.it[F.n++] = *c; any = 1; } } }
  if (F.n) { F.touchAt = app_now(); for (int i = 0; i < NFEAT; i++) tween_set(&F.dotW[i], i == 0 ? 34 : 12); } }
static void feat_act(int a, int b2) { if (b2 < 0 || b2 >= F.n) return; Item it = F.it[b2];
  if (a == 1) { DetailParams p; memset(&p, 0, sizeof p); p.it = it; p.openStreams = 1; app_go(SCR_DETAIL, &p, 0); }
  else if (a == 2) { lib_toggle(&it); toast(lib_has(it.id) ? T("Added to Library") : T("Removed from Library"), 1600, NULL); app_refresh_boards(); }
  else app_open_item(&it); }
/* the spotlight, drawn at y: each title a page of the strip; returns its height */
/* a film's backdrop for other pages to show (Settings' previews): the spotlight's one, "" before it has any */
const char *ph_home_backdrop(char *out, size_t cap) { out[0] = 0; if (!F.n) return out; const Item *hi = &F.it[F.idx]; const cJSON *hm = sb_meta_cached(hi->type, hi->id); Item full; if (hm) sb_fill_item(&full, hm, hi->type); else full = *hi; const char *b = sb_bg_mid(&full, out, cap); if (b != out) snprintf(out, cap, "%s", b ? b : ""); return out; }
/* the titles of the spotlight, for Appearance's preview of "from the logo / artwork": i-th one's id, backdrop, logo, poster and name; the count */
int ph_home_demo(int i, Item *out, char *bg, size_t cap) { if (!F.n) return 0; i %= F.n; const Item *hi = &F.it[i]; const cJSON *hm = sb_meta_cached(hi->type, hi->id); Item full; if (hm) { sb_fill_item(&full, hm, hi->type); if (!full.poster[0]) snprintf(full.poster, sizeof full.poster, "%s", hi->poster); } else full = *hi;
  *out = full; const char *b = sb_bg_mid(&full, bg, cap); if (b != bg) snprintf(bg, cap, "%s", b ? b : ""); return F.n; }
static int nf_on(void);
static uint32_t disc_page(void) { if (nf_on()) return 0xff000000u; /* (OUSWISFLIX: black, as Apple's TV app) */ return col_mix(PAGE | 0xff000000u, ACC | 0xff000000u, 0.18f); } /* Discover's page: tinted by the shown title's colour */
/* Series or Movies chosen (or All again): the spotlight's titles change; the picture shown stays until the new one's is
   in, then the new one comes over it, its words with it (no empty box, nothing popping in) */
static char swOld[600]; static double swReadyAt; static int swOn;
static void feat_switch(void) { if (F.n && keepUrl[0]) { snprintf(swOld, sizeof swOld, "%s", keepUrl); swOn = 1; swReadyAt = 0; } F.n = 0; F.idx = 0; F.s.pos = 0; F.s.vel = 0; F.touchAt = app_now(); }
static float sw_k(void) { if (!swOn) return 1; if (!swReadyAt) return 0; float k = (float)((app_now() - swReadyAt) / 0.4); if (k >= 1) { swOn = 0; swOld[0] = 0; return 1; } return k * k * (3 - 2 * k); }
/* OUSWISFLIX: a picture that will not come (an addon's or TMDB's server gone, or none given) gives way to the next one
   that might: the title's other pictures, then IMDb's from metahub (as Stremio's own apps): never a grey box when
   any picture of the title is there to be had */
static int ox_logo_late(int idx) { static int last = -1; static double at; if (idx != last) { last = idx; at = app_now(); } return app_now() - at > 1.5; } /* OUSWISFLIX: a logo not come in 1.5 s: the name meanwhile (never an empty spotlight) */
static int heroUp; /* OUSWISFLIX: the spotlight's picture is up: the start picture may go */
static const char *ox_pick(const char *const *c, int n, int w, int h, float r, int fit) { for (int i = 0; i < n; i++) { const char *u = c[i]; if (!u || !*u) continue;
    if (img_failed(u) || (w > 0 && img_shaped_failed(u, w, h, r, fit))) continue; return u; } return NULL; }
static const char *ox_mh(const Item *it, const char *kind, char *buf, size_t cap) { if (strncmp(it->id, "tt", 2)) return NULL; snprintf(buf, cap, "https://images.metahub.space/%s/medium/%s/img", kind, it->id); return buf; }
static float feat_draw(float y) {
  float hh = SB_W * 1.02f + INS_T, W = SB_W, gs = ph_tk(); int wide = SB_W > SB_H, tab = ph_tabw(), tup = ph_tablet() && !wide, big = tab || tup; if (wide) hh = SB_H * 0.74f; if (tab) hh = SB_H * 0.62f; /* (a tablet sideways: a big picture at the top; going down it slides away slower and dims, the rows come up over it) */
  if (tup) hh = fmaxf(SB_H * 0.53f, W * 9 / 16 + INS_T); /* (a tablet upright: about half the screen, never the phone's square two thirds; the picture cut at its sides only) */
  float bh = tab ? W * 9 / 16 : hh, boff = tab ? clampf(bh * 0.35f - hh / 2, 0, bh - hh) : 0, py = big && y < 0 ? y * 0.5f : y, gone = big ? clampf(-y / (hh * 0.8f), 0, 1) : 0; /* (the band: the picture whole, framed a third of the way down where faces are, never cut through the middle) */ /* (sideways: shorter, its words up out of the bar's way) */ /* (sideways: the screen's height, not its width) */
  int ffit = wide && !tab ? 2 : 1; /* (a phone sideways: the poster's own top kept, cut from the bottom only; no notch on top there) */
  if (!F.n) { GLuint ot = swOn && swOld[0] ? img_get_shaped(swOld, (int)W, (int)bh, 0, ffit) : 0; gfx_clip_push(0, y, W, hh); if (ot) gfx_image(ot, 0, y - boff, W, bh, 0, WHITE_A(255), 0, 0, 1, 1); else ph_box(0, y, W, hh, 0); gfx_clip_pop(); return hh; } /* (the new titles not known yet: the picture shown before stays) */
  /* the strip: the finger moves it; let go, it settles on the page it was nearest (a flick goes one on); alone 5 s, it goes on */
  { static double drawnAt; if (drawnAt > 0 && app_now() - drawnAt > 0.3) F.touchAt += app_now() - drawnAt; drawnAt = app_now(); } /* (out of sight, its clock stops: back to it, as it was left, the one a page came from or goes back into still there) */
  ph_drag(0, y, W, hh - 120, &F.s, 0);
  if (F.s.drag) { F.dragged = 1; F.touchAt = app_now(); }
  else { if (F.dragged) { F.dragged = 0; float v = -F.s.vel; int to = (int)floorf(F.s.pos / W + 0.5f); if (v < -600 && F.s.pos / W < F.idx + 0.5f) to = F.idx + 1; else if (v > 600 && F.s.pos / W > F.idx - 0.5f) to = F.idx - 1; F.idx = to < 0 ? 0 : to >= F.n ? F.n - 1 : to; F.s.vel = 0; F.touchAt = app_now(); }
    if (app_now() - F.touchAt > 5) { F.idx = (F.idx + 1) % F.n; F.touchAt = app_now(); }
    float tgt = F.idx * W; F.s.pos += (tgt - F.s.pos) * clampf(phDt * 9, 0, 1); if (fabsf(tgt - F.s.pos) < 0.5f) F.s.pos = tgt; }
  { static float lw; if (lw > 0 && lw != W && !F.s.drag && ph_tablet_seen()) F.s.pos *= W / lw; lw = W; } /* (turned or resized: the same title in place, never sliding to it) */
  F.s.max = (F.n - 1) * W;
  { const Item *c = &F.it[F.idx]; accent_scope(c->id, c->poster, c->logo); } /* (not while drawn as a picture under another page: that page keeps its colour) */ /* the shown title's colour, for the whole page (as the user's colour setting allows; it fades over) */
  /* the titles crossfade as they change (a picture moves a little, never cut by its neighbour's edge): the pictures, the nearest last */
  int ord[NFEAT], no = 0; for (int i = 0; i < F.n; i++) { float d = fabsf((i * W - F.s.pos) / W); if (d < 1) ord[no++] = i; } for (int a1 = 1; a1 < no; a1++) for (int b1 = a1; b1 > 0 && fabsf(ord[b1] * W - F.s.pos) > fabsf(ord[b1 - 1] * W - F.s.pos); b1--) { int tq = ord[b1]; ord[b1] = ord[b1 - 1]; ord[b1 - 1] = tq; }
  gfx_clip_push(0, y < 0 ? 0 : y, W, y < 0 ? hh + y : hh); /* (scrolled down: it ends where the spotlight ends, never below it) */
  float swk = 1; if (swOn) { /* the picture before, under the new one until it has come in */
    GLuint ot = swOld[0] ? img_get_shaped(swOld, (int)W, (int)bh, 0, ffit) : 0; if (ot) gfx_image(ot, 0, y - boff, W, bh, 0, WHITE_A(255), 0, 0, 1, 1);
    if (!swReadyAt) { const Item *hi = &F.it[F.idx]; const cJSON *hm = sb_meta_cached(hi->type, hi->id); Item full; if (hm) sb_fill_item(&full, hm, hi->type); else full = *hi; char nb[600], mb[300]; const char *bg = sb_bg_mid(&full, nb, sizeof nb);
      { const char *c[4] = { bg, full.background, full.poster, ox_mh(hi, "background", mb, sizeof mb) }; const char *u = ox_pick(c, 4, (int)W, (int)bh, 0, ffit); if (u) bg = u; }
      if (!bg || !*bg || img_get_shaped(bg, (int)W, (int)bh, 0, ffit) || img_shaped_failed(bg, (int)W, (int)bh, 0, ffit)) swReadyAt = app_now(); }
    swk = sw_k(); }
  gfx_opacity_push(swk);
  { float f = clampf(F.s.pos / W, 0, (float)(F.n - 1)); int i0 = (int)floorf(f); if (i0 > F.n - 1) i0 = F.n - 1; float t = f - i0; t = t * t * (3 - 2 * t); /* the one going under, the next over it fading in: never an edge between them */
    for (int q = 0; q < 2; q++) { int i = i0 + q; if (i >= F.n || (q == 1 && t < 0.003f)) continue; const Item *hi = &F.it[i]; char buf[600];
      const cJSON *hm = sb_meta_cached(hi->type, hi->id); Item full; if (hm) { sb_fill_item(&full, hm, hi->type); if (!full.poster[0]) snprintf(full.poster, sizeof full.poster, "%s", hi->poster); } else full = *hi;
      const char *bg = sb_bg_mid(&full, buf, sizeof buf); { char mb[300]; static char pk[600]; const char *c[4] = { bg, full.background, full.poster, ox_mh(hi, "background", mb, sizeof mb) }; const char *u = ox_pick(c, 4, (int)W, (int)bh, 0, ffit); if (u && u != bg) { snprintf(pk, sizeof pk, "%s", u); bg = pk; } }
      GLuint tx = bg && *bg ? img_get_shaped(bg, (int)W, (int)bh, 0, ffit) : 0; if (tx && i == F.idx) heroUp = 1; if (i == F.idx && bg) { snprintf(keepUrl, sizeof keepUrl, "%s", bg); keepW = (int)W; keepH = (int)bh; keepFit = ffit; } float k = q ? 1.05f - 0.05f * t : 1 + 0.03f * t; /* the old one drifts a little closer, the new settles in */
      gfx_opacity_push(q ? t : 1); gfx_scale_push(k, k, W / 2, y + hh / 2); if (!tx || !ph_picture(tx, 0, py - boff, W, bh, 0, WHITE_A((int)(255 * (1 - 0.7f * gone))))) ph_box(0, y, W, hh, 0); gfx_scale_pop(); gfx_opacity_pop(); } }
  { int nx = (F.idx + 1) % F.n; if (nx != F.idx) { const Item *ni = &F.it[nx]; const cJSON *nm = sb_meta_cached(ni->type, ni->id); Item nf; if (nm) sb_fill_item(&nf, nm, ni->type); else nf = *ni; char nb[600]; const char *nbg = sb_bg_mid(&nf, nb, sizeof nb); if (nbg && *nbg) img_get_shaped(nbg, (int)W, (int)bh, 0, ffit); } } /* the next title's picture asked ahead: on a big screen it takes a moment, and it is there when its turn comes */
  gfx_opacity_pop();
  { int i = 0; float px = 0; (void)i; (void)px;
    gfx_rrect_v(0, y, W, INS_T + 120, 0, BLACK_A(120), BLACK_A(0)); { uint32_t pg = disc_page(); float g0 = y + hh * 0.30f, gh = hh * 0.62f; /* into the page: eased in eight steps (no edge where a straight fade ends, whatever the picture), solid for the last part */
      for (int q = 0; q < 8; q++) { float u0 = q / 8.0f, u1 = (q + 1) / 8.0f, e0 = u0 * u0 * (3 - 2 * u0), e1 = u1 * u1 * (3 - 2 * u1); gfx_rrect_v(0, g0 + gh * u0, W, gh * (u1 - u0), 0, col_alpha(pg, e0), col_alpha(pg, e1)); /* (edge to edge: an overlap would show as a line) */ }
      gfx_rect(0, g0 + gh, W, hh - (g0 + gh - y) + 2, pg); }
    if (wide || tup) { uint32_t pg2 = disc_page(); float sw = W * (tup ? 0.8f : 0.62f); for (int q = 0; q < 8; q++) { float u0 = q / 8.0f, u1 = (q + 1) / 8.0f, e0 = 1 - u0 * u0 * (3 - 2 * u0), e1 = 1 - u1 * u1 * (3 - 2 * u1); gfx_rrect_h(sw * u0, y, sw * (u1 - u0), hh, 0, col_alpha(pg2, 0.62f * e0), col_alpha(pg2, 0.62f * e1)); } } /* in the page's own colour: where it meets the page there is nothing to see */ /* sideways, as on the TV: a shade from the left that its words sit on */
  }
  /* its words: they move a little more and fade quicker */
  for (int q = 0; q < no; q++) { int i = ord[q]; float px = i * W - F.s.pos, al = clampf(1 - fabsf(px) / W * 1.6f, 0, 1); if (al <= 0.01f) continue; const Item *hi = &F.it[i]; char buf[600]; (void)buf;
    const cJSON *hm = sb_meta_cached(hi->type, hi->id); Item full; if (hm) { sb_fill_item(&full, hm, hi->type); if (!full.poster[0]) snprintf(full.poster, sizeof full.poster, "%s", hi->poster); } else full = *hi;
    gfx_opacity_push(al * swk); gfx_offset_push(px * 0.4f, 0);
    float lw = wide ? W * 0.34f : W * 0.64f, lh = wide ? 170 : 130, ly = wide ? y + hh - 96 - (lh + 60 + 3 * 32) : y + hh - 390, tw0 = wide ? W * 0.42f : W - 2 * PAD, cx = wide ? PAD + 20 : W / 2;
    if (tab) { lw = W * 0.30f; lh = 190; tw0 = fmaxf(W * 0.40f, 720); /* (a smaller window, Stage Manager's: its story kept whole in three lines, it was cut mid-sentence) */ cx = PAD + 36; ly = y + hh - 70 - (lh + 14 + 34 + 12 + 3 * 34); } /* a tablet sideways: a column of its own on the left, its words larger */
    if (tup) { lw = fminf(W * 0.42f, 560 * gs); lh = 190 * gs; tw0 = fminf(W * 0.6f, 820 * gs); cx = PAD + 36; ly = y + hh - 70 * gs - (lh + (14 + 34 + 12 + 3 * 34) * gs); } /* (upright: the same, at the foot of its picture) */ int al0 = wide || tup ? ALIGN_START : ALIGN_CENTER; /* sideways: bottom left over the picture, as on the TV; upright: centred */ if (nf_on()) ly = y + hh - 500; /* (OUSWISFLIX: room under the story for Play) */ char lb[600]; const TmdbLoc *L = tmdb_loc(hi->type, hi->id, 1); /* OUSWISFLIX: the title in the app's language (its logo, story, genres) */ const char *logo = L && L->logo && *L->logo ? L->logo : sb_logo_of(&full, lb, sizeof lb); { char l2[600], mb[300]; static char lk[600]; const char *c[3] = { logo, sb_logo_of(&full, l2, sizeof l2), ox_mh(hi, "logo", mb, sizeof mb) }; const char *u = ox_pick(c, 3, 0, 0, 0, 0); if (u && u != logo) { snprintf(lk, sizeof lk, "%s", u); logo = lk; } } float asp = 0;
    GLuint lt = logo && *logo ? img_get(logo, (int)lw, (int)lh, &asp) : 0;
    if (lt && asp > 0) { float w = lw, h = w / asp; if (h > lh) { h = lh; w = h * asp; } gfx_image(lt, wide || tup ? cx : W / 2 - w / 2, ly + lh - h, w, h, 0, WHITE_A(255), 0, 0, 1, 1); }
    else if (!(logo && *logo) || img_failed(logo) || ox_logo_late(F.idx)) text_draw_wrapped(L && L->name && *L->name ? L->name : hi->name, cx, ly + lh - 108 * gs, wide || tup ? tw0 : W - 2 * PAD, 2, (int)(F_H1 * gs), 800, TXT, -0.6f, al0, 54 * gs); /* (the name only when there is no logo) */
    { char g[200]; const char *kind = !strcmp(hi->type, "series") ? T("Series") : T("Film"); snprintf(g, sizeof g, "%s  \xc2\xb7  %s", T("Trending now"), kind); const cJSON *gg; int k = 0; if (L && L->ngenres) for (int q = 0; q < L->ngenres && k < 2; q++) { size_t l = strlen(g); snprintf(g + l, sizeof g - l, "  \xc2\xb7  %s", L->genres[q]); k++; } if (!k) cJSON_ArrayForEach(gg, js_arr(hm, "genres")) if (cJSON_IsString(gg) && k < 2) { size_t l = strlen(g); snprintf(g + l, sizeof g - l, "  \xc2\xb7  %s", T(gg->valuestring)); k++; }
      text_draw(g, cx, ly + lh + 14 * gs, tab ? F_SMALL + 3 : tup ? (int)((F_SMALL + 3) * gs) : F_SMALL, 600, WHITE_A(205), 0.2f, tw0, al0); }
    { const char *d = tmdb_words(L, js_str(hm, "description", hi->description)); /* (OUSWISFLIX: no Arabic from TMDB: machine-translated, the English kept out until it is in) */ if (d && *d && nf_on()) { int ar = 0; for (const unsigned char *u = (const unsigned char *)d; *u; u++) if (*u == 0xd8 || *u == 0xd9) { ar = 1; break; } if (!ar) d = ""; } /* OUSWISFLIX: an English story stays out (Arabic only) */ if (d && *d) { if (big) text_draw_wrapped(d, cx, ly + lh + (14 + 34 + 12) * gs, tw0 - 20, 3, (int)((F_BODY - 1) * gs), 400, WHITE_A(210), 0, al0, 34 * gs); else text_draw_wrapped(d, cx, ly + lh + 60, tw0 - 20, 3, F_SMALL + 1, 400, WHITE_A(200), 0, al0, 32); } } /* its story, under it */
    if (i == F.idx) hit_act(0, y + INS_T + 60, W, hh - 120 - INS_T, feat_act, 0, i);
    if (nf_on()) { float bw = W - 2 * PAD - 60, bx = W / 2 - bw / 2, bh = 80, by = y + hh - 64 - bh, pk = press_k(bx, by, bw, bh), sc = 1 - 0.03f * pk; /* OUSWISFLIX: Play, a wide white pill under the story, as Apple's TV app */
      gfx_scale_push(sc, sc, bx + bw / 2, by + bh / 2); gfx_rrect(bx, by, bw, bh, bh / 2, WHITE_A(248)); const char *pl = T("Play"); float tw = text_width(pl, F_BODY, 800, 0), gx = bx + bw / 2 - (34 + 12 + tw) / 2;
      icon_draw("play", gx, by + bh / 2 - 17, 34, RGB(16, 16, 18)); text_draw(pl, gx + 46, by + bh / 2 - text_line_height(F_BODY) / 2.0f, F_BODY, 800, RGB(16, 16, 18), 0, 0, ALIGN_LEFT); gfx_scale_pop();
      if (i == F.idx) hit_act(bx, by, bw, bh, feat_act, 1, i); }
    gfx_offset_pop(); gfx_opacity_pop(); }
  gfx_clip_pop();
  /* the dots: the one shown long, the others small, gliding */
  { float dy = y + hh - 34, tot = 0; for (int i = 0; i < F.n; i++) { tween_to(&F.dotW[i], i == F.idx ? 34 : 12, 0.3f, EASE_WEB); tween_tick(&F.dotW[i], phDt); tot += F.dotW[i].v + 10; } tot -= 10;
    float dx = W / 2 - tot / 2; for (int i = 0; i < F.n; i++) { float w = F.dotW[i].v, on = clampf((w - 12) / 22, 0, 1); gfx_rrect(dx, dy, w, 12, 6, col_mix(WHITE_A(80), WHITE_A(240), on)); if (i == F.idx && app_now() - F.touchAt < 5 && !F.s.drag) { float f = (float)((app_now() - F.touchAt) / 5); gfx_clip_push(dx, dy - 1, w * f, 14); gfx_rrect(dx, dy, w, 12, 6, WHITE_A(250)); /* (OUSWISFLIX: white, as Apple's TV app) */ gfx_clip_pop(); } /* (the whole dot revealed from its start: never a rounded shape narrower than its rounding) */ dx += w + 10; } } /* (the one shown fills up until it moves on) */
  return hh;
}
static Board *me(void) { return &B[0]; } /* (one board: Home) */
/* a Home row's titles as Home has them now, by its slot (Arrange rows draws each row with its own posters): kind 0
   Continue Watching, 1 Upcoming, 2 Live TV, 3 a catalog by its key ("c:" + its catalog's key, as core/homeslots.c) */
int ph_home_slot_items(int kind, const char *key, const Item **items) { Board *b = &B[0]; *items = NULL;
  if (kind == 0) { *items = b->cw.items; return b->cw.n; } if (kind == 1) { *items = b->up.items; return b->up.n; }
  if (kind == 2) { extern int ph_live_band(const Item **); return ph_live_band(items); }
  if (kind == 4) { extern int ph_foryou_items(const Item **); return ph_foryou_items(items); }
  for (int i = 0; i < b->n; i++) { char k[80]; snprintf(k, sizeof k, "c:%.76s", b->rows[i].def.key[0] ? b->rows[i].def.key : b->rows[i].def.url); if (!strcmp(k, key)) { *items = b->rows[i].list.items; return b->rows[i].list.n; } }
  return 0; }
static void lib_rows(Board *b) { itemlist_clear(&b->cw); lib_cw_items(&b->cw); itemlist_clear(&b->up); notify_upcoming(&b->up); b->lib = lib_version(); } /* Continue Watching (new episodes too) and Upcoming: from the library */

static void got_row(ItemList *l, int cached, void *ud) { (void)cached; unsigned tag = (unsigned)(uintptr_t)ud; Board *b = &B[tag >> 24]; int i = (tag >> 8) & 255; if ((tag & 255) != (b->gen & 255) || i >= b->n) { if (l) itemlist_free(l); return; }
  if (!l) { l = calloc(1, sizeof *l); l->items = calloc(1, sizeof(Item)); l->total = -1; } /* OUSWISFLIX: no list at all is a failed answer, asked again (it left the row grey for good) */
  HRow *r = &b->rows[i]; if (getenv("SB_HOMEDBG")) fprintf(stderr, "[home] %s: %d titles came (total %d, skip %d)\n", r->def.title, l->n, l->total, r->def.skip); /* (development) */ if (l->n > 0) taste_hide_list(l); /* (Not for me: out of every row, as the TVs') */ if (!l->n && l->total < 0 && !r->list.n && r->retries < 3) { static const double W[3] = { 8, 20, 45 }; r->retryAt = app_now() + W[r->retries] + (i % 6) * 2.5; r->retries++; /* (spread: not every row of one addon at the same moment again) */ itemlist_free(l); fprintf(stderr, "[home] %s: no answer, asked again in %.0f s\n", r->def.title, W[r->retries - 1]); return; }
  if (!l->n && l->total < 0 && !r->list.n) { r->failed = 1; r->got = 1; r->retryAt = 0; r->why = l->total <= -1000 ? -l->total - 1000 : 0; sb_addon_name_of_url(r->def.url, r->who, sizeof r->who); itemlist_free(l); { char h[96] = ""; const char *q = strstr(r->def.url, "://"); if (q) { q += 3; size_t k = strcspn(q, "/:?"); if (k > 90) k = 90; memcpy(h, q, k); h[k] = 0; } fprintf(stderr, "[home] %s: no answer after the retries from %s, addon %s (status %d; Retry shown)\n", r->def.title, h, r->who, r->why); } return; } /* OUSWISFLIX: a row that never answered: its name and Retry */
  r->failed = 0; /* (an addon that makes its lists on demand: a slow first answer is not the end of the row) */
  if (!l->n && !r->got) fprintf(stderr, "[home] %s: answered with nothing (row hidden)\n", r->def.title); /* (a catalog empty here: a region's, a service the account lacks) */
  if (l->n > 0 || !r->got) { int got = l->n; itemlist_clear(&r->list); r->list = *l; free(l); r->skipAt = got; r->skipAlt = r->list.total > got ? r->list.total : 0; r->more = r->def.skip && r->list.n > 0; r->paging = 0; } else itemlist_free(l); r->got = 1; }
/* a further page of a row's catalog (the first brought 16): added at its end, the titles already there skipped; a page
   that brings nothing new, or says there is no more, ends it; a failed one is asked again 10 s later */
static void on_page(ItemList *l, int more, void *ud) { unsigned tag = (unsigned)(uintptr_t)ud; Board *b = &B[tag >> 24]; int i = (tag >> 8) & 255;
  if ((tag & 255) != (b->gen & 255) || i >= b->n) { if (l) itemlist_free(l); return; }
  HRow *r = &b->rows[i]; if (!r->paging) { if (l) itemlist_free(l); return; } r->paging = 0; if (!l) { r->pageAt = app_now() + 10; return; }
  int got = l->n; taste_hide_list(l); int add = 0; Item *grow = realloc(r->list.items, (size_t)(r->list.n + l->n + 1) * sizeof(Item));
  if (grow) { r->list.items = grow; for (int k = 0; k < l->n; k++) { int dup = 0; for (int j = 0; j < r->list.n && !dup; j++) dup = sb_item_same(&r->list.items[j], &l->items[k]); if (!dup && l->items[k].id[0]) r->list.items[r->list.n++] = l->items[k], add++; } }
  if (!add && got && r->skipAlt > r->skipAt) { r->skipAt = r->skipAlt; r->skipAlt = 0; itemlist_free(l); r->paging = 1; sb_catalog_page(&r->def, r->skipAt, on_page, ud); return; } /* (the same titles again: this addon pages by its own size) */
  r->skipAlt = 0; r->skipAt += l->total > got ? l->total : got; if (!got || !add || more == 0 || r->list.n >= 1000) r->more = 0;
  if (getenv("SB_HOMEDBG")) fprintf(stderr, "[home] page of %s: %d new, %d in the row%s\n", r->def.title, add, r->list.n, r->more ? "" : " (the end)");
  itemlist_free(l); }
static void row_more(Board *b, int i) { HRow *r = &b->rows[i]; float view = SB_W; /* (scrolled to within a screen and a half of the row's end: its next page) */
  if (!r->more || r->paging || app_now() < r->pageAt || r->s.max <= 0 || r->s.pos < r->s.max - view * 1.5f) return;
  r->paging = 1; sb_catalog_page(&r->def, r->skipAt, on_page, (void *)(uintptr_t)(((unsigned)(b - B) << 24) | ((unsigned)i << 8) | (b->gen & 255))); }
/* the person's order of Home's rows (homeLayout, the same rule as the TVs': core/homeslots.c); none saved: the phone's
   own (Continue Watching, Live TV, Upcoming, then the catalogs) */
static unsigned lay_key(void) { const char *l = store_get("homeLayout", ""); unsigned h = 2166136261u; for (; *l; l++) h = (h ^ (unsigned char)*l) * 16777619u; return h ^ (unsigned)live_catalogs(); }
static void home_order(Board *b) { b->ordKey = lay_key(); b->nord = 0; const char *lay = store_get("homeLayout", "");
  if (b == &B[1] || !*lay) { b->ord[b->nord++] = -2; if (b == &B[0] && SB_TASTE_ROW) b->ord[b->nord++] = -6; b->ord[b->nord++] = -5; b->ord[b->nord++] = -4; for (int i = 0; i < b->n; i++) b->ord[b->nord++] = i; return; } /* (For you after Continue Watching: the phone's one new row) */
  static CatalogDef defs[MAXR]; static HomeSlot sl[MAXR + 3]; for (int i = 0; i < b->n; i++) defs[i] = b->rows[i].def;
  int n = home_slots(sl, MAXR + 3, defs, b->n, live_catalogs() > 0), live = 0;
  int fyIn = strstr(lay, "\"fy\"") != NULL; /* (For you: on on the phone unless the order says it is hidden; the TVs keep it off until turned on) */
  for (int i = 0; i < n && b->nord < MAXR + 4; i++) { if (sl[i].kind == 2) live = 1; if (sl[i].hidden && !(sl[i].kind == 4 && !fyIn)) continue; b->ord[b->nord++] = sl[i].kind == 0 ? -2 : sl[i].kind == 1 ? -4 : sl[i].kind == 2 ? -5 : sl[i].kind == 4 ? -6 : sl[i].d; }
  if (!live) { int hid = 0; for (int i = 0; i < n; i++) if (sl[i].kind == 2 && sl[i].hidden) hid = 1; if (!hid && b->nord < MAXR + 4) { memmove(b->ord + 2, b->ord + 1, sizeof(int) * (size_t)(b->nord - 1)); b->ord[1] = -5; b->nord++; } } } /* (no live catalogs: its row asks for one) */
static void load(Board *b, int disc) {
  static CatalogDef defs[MAXR]; int n = disc ? /* (static: 128 of them, each with its addon's whole address, too big for the stack) */ sb_disc_defs(defs, MAXR) : sb_home_defs(defs, MAXR);
  live_refresh(0); { int k = 0; for (int i = 0; i < n; i++) if (!live_type(defs[i].type)) defs[k++] = defs[i]; n = k; } /* the live catalogs: in the Live TV row's All channels, never rows of posters (OUSWISFLIX: even before the live list is in: a channel never in a row or the spotlight) */
  for (int i = 0; i < b->n; i++) itemlist_clear(&b->rows[i].list); memset(b->rows, 0, sizeof b->rows); b->n = n; b->gen++;
  for (int i = 0; i < n; i++) { b->rows[i].def = defs[i]; b->rows[i].retries = 0; b->rows[i].retryAt = 0; b->rows[i].failed = 0; b->rows[i].askedAt = app_now(); sb_catalog(&b->rows[i].def, got_row, (void *)(uintptr_t)((disc << 24) | (i << 8) | (b->gen & 255))); }
  lib_rows(b); home_order(b); b->fr = -1; (void)disc; F.n = 0; b->loadAt = app_now(); b->waitTold = 0; fprintf(stderr, "[home] %d rows asked\n", n);
}
static const Item *hero_item(Board *b) { for (int i = 0; i < b->n; i++) if (b->rows[i].list.n > 0 && (b->filter == 0 || !strcmp(b->rows[i].def.type, b->filter == 1 ? "series" : "movie"))) { b->heroRow = i; return &b->rows[i].list.items[0]; } return NULL; }
static ItemList nfRec; static Scroll nfRecS; /* OUSWISFLIX: Recently watched */
static const Item *focused_item(void) { Board *b = me(); if (b->fr == -7) return nfRec.n > b->fi ? &nfRec.items[b->fi] : NULL; if (b->fr == -6) { extern const Item *ph_foryou_item(int); return ph_foryou_item(b->fi); } if (b->fr == -5) return ph_live_band_item(b->fi); if (b->fr == -2) return b->cw.n > b->fi ? &b->cw.items[b->fi] : NULL; if (b->fr == -4) return b->up.n > b->fi ? &b->up.items[b->fi] : NULL; if (b->fr == -3) return hero_item(b); if (b->fr >= 0 && b->fr < b->n && b->fi < b->rows[b->fr].list.n) return &b->rows[b->fr].list.items[b->fi]; return NULL; }
static void focus(int r, int i) { Board *b = me(); b->fr = r; b->fi = i; const Item *it = focused_item(); if (it) { accent_tint_fetch(it->id, it->poster, it->logo); ph_logo_ahead(it); } } /* the title's colour is on its way before its page opens */
static void hero_act(int a, int b2) { (void)b2; Board *b = me(); const Item *it = hero_item(b); if (!it) return;
  if (a == 1) { if (!strcmp(it->type, "series")) { DetailParams p; memset(&p, 0, sizeof p); p.it = *it; p.openStreams = 1; app_go(SCR_DETAIL, &p, 0); } else ph_streams_show(it, it->id, NULL); }
  else if (a == 2) { lib_toggle(it); toast(lib_has(it->id) ? T("Added to Library") : T("Removed from Library"), 1600, NULL); app_refresh_boards(); }
  else { b->fr = -3; b->fi = 0; app_open_item(it); } }
static void filter_act(int a, int b2) { (void)b2; Board *b = me(); int nf = b->filter == a ? 0 : a; b->swDir = nf > b->filter ? 1 : -1; b->filter = nf; timer_start(&b->sw, 0.34f); } /* the rows slide in from the chip's side */
static void cat_pick(int i) { Board *b = me(); if (i >= 0 && i < b->n) { scroll_to(&b->v, b->lastY[i + 2]); } /* (it glides there; the end of the page is as far as it goes) */ }
static void cats_act(int a, int b2);
static int fAll; /* (Series or Movies chosen: an "All" chip first, back to everything) */
static void filter_set(int i, int b2) { (void)b2; Board *b = me(); int nf = fAll ? i : i + 1; if (nf == b->filter) return; b->swDir = nf > b->filter ? 1 : -1; b->filter = nf; timer_start(&b->sw, 0.34f); }
static void ctx_act(int i, int b2) { if (fAll) { if (i == 0) { filter_set(0, b2); return; } i--; } if (i == 2) cats_act(0, 0); else filter_act(i + 1, b2); }
static void cats_act(int a, int b2) { (void)a; (void)b2; Board *b = me(); const char *names[14]; static char buf[14][96]; int n = 0; for (int i = 0; i < b->n && n < 14; i++) { snprintf(buf[n], sizeof buf[n], "%s", T(b->rows[i].def.title)); names[n] = buf[n]; n++; } choices_open(T("Categories"), names, n, -1, cat_pick); }

static void enter(const void *params) { (void)params; Board *b = me(); bg_clear(); if (!b->n || b->lib != lib_version()) load(b, 0); else lib_rows(b); { extern int app_entered_by_swipe; if (app_entered_by_swipe) b->in.on = 0; else timer_start(&b->in, 0.4f); } } /* swiped back to: already in place */
static void leave(void) {}
/* OUSWISFLIX: a row that never answered: its name, a line, and Retry (asked again at once) */
static void retry_act(int a, int i) { Board *b = &B[a]; if (i < 0 || i >= b->n) return; HRow *r = &b->rows[i]; pplat_haptic_k(HK_TICK, 0.5f);
  r->failed = 0; r->got = 0; r->retries = 0; r->retryAt = 0; r->askedAt = app_now(); sb_catalog(&r->def, got_row, (void *)(uintptr_t)((a << 24) | (i << 8) | (b->gen & 255))); }
static float row_failed(Board *b, int i, float y) { HRow *r = &b->rows[i]; char t[200]; snprintf(t, sizeof t, "%s", T(r->def.title));
  float lh = text_line_height(F_H2 - 2); text_draw(t, PAD, y + 10, F_H2 - 2, 800, TXT, -0.2f, SB_W - 2 * PAD, ALIGN_START);
  float by = y + 10 + lh + 14, bw = 260; char why[160]; if (r->why > 0) { char n[16]; snprintf(n, sizeof n, "%d", r->why); snprintf(why, sizeof why, "%s", T1("Didn't load (the server answered {n})", "n", n)); } else snprintf(why, sizeof why, "%s", T(r->why < 0 ? "Didn't load (the answer was lost)" : "Didn't load (no answer in time)"));
  float sl = text_line_height(F_SMALL), tw = SB_W - 2 * PAD - bw - 20; int two = r->who[0] != 0; float ty = by + (two ? 40 - sl - 2 : 40 - sl / 2.0f);
  text_draw(why, PAD, ty, F_SMALL, 600, WHITE_A(170), 0, tw, ALIGN_START);
  if (two) text_draw(T1("Addon: {name}", "name", r->who), PAD, ty + sl + 4, F_SMALL, 700, WHITE_A(220), 0, tw, ALIGN_START); /* (which addon: the owner removes it, or tells which) */
  button(SB_W - PAD - bw, by + 8, bw, 64, NULL, T("Retry"), 0, retry_act, (int)(b - B), i); return 10 + lh + 14 + 80 + 30; }
static void tick(float dt) { (void)dt; { double now = app_now(); for (int k = 0; k < 2; k++) { Board *bb = &B[k]; for (int i = 0; i < bb->n; i++) { HRow *r = &bb->rows[i]; if (!r->got && !r->retryAt && r->askedAt > 0 && now - r->askedAt > 100) { r->failed = 1; r->got = 1; r->why = -1; sb_addon_name_of_url(r->def.url, r->who, sizeof r->who); fprintf(stderr, "[home] %s: no answer in 100 s (Retry shown)\n", r->def.title); } /* OUSWISFLIX: an answer lost on the way: not grey for ever */
      if (r->retryAt > 0 && now >= r->retryAt) { r->retryAt = 0; r->askedAt = now; sb_catalog(&r->def, got_row, (void *)(uintptr_t)((k << 24) | (i << 8) | (bb->gen & 255))); } } } } Board *b = me(); if (!b->waitTold && b->loadAt > 0 && app_now() - b->loadAt > 30) { b->waitTold = 1; int w = 0; char names[400] = ""; size_t k = 0; for (int i = 0; i < b->n; i++) if (!b->rows[i].got) { w++; if (k + 60 < sizeof names) k += (size_t)snprintf(names + k, sizeof names - k, "%s%s", k ? ", " : "", b->rows[i].def.title); } if (w) fprintf(stderr, "[home] after 30 s, %d of %d rows still unanswered: %s\n", w, b->n, names); } /* (a row that never answers: which) */ timer_tick(&b->sw, dt); if (b->lib != lib_version()) lib_rows(b); timer_tick(&b->in, dt);
  { static unsigned adSig; static int seen; unsigned sg = sb_addons_sig(); if (!seen) { seen = 1; adSig = sg; } else if (sg != adSig) { adSig = sg; fprintf(stderr, "[home] the addons on changed (a profile switched, or one turned on or off): the rows made again\n"); app_refresh_boards(); } } } /* (each profile its own addons: its own rows, as the TVs' board does with sb_addons_sig) */
static void face_act(int a, int b) { (void)a; (void)b; pplat_haptic_k(HK_TICK, 0.5f); whos_open(0); }
/* ---- OUSWISFLIX: Home as the Netflix iPhone app (its 2025 design) lays it out, on a phone held upright:
   at the top its mark, the page's name and the TV and Downloads buttons, under them the chips (Series, Movies,
   Categories), both staying at the top as the page scrolls; then one title in a big rounded card (its poster, its
   logo, its genres, Play and My List), the page behind it tinted in that title's colour; then the rows. No Netflix
   name, logo or picture: the app's own mark, and the titles' own art. A tablet, or a phone sideways: as before. ---- */
static int nf_on(void) { return !ph_tablet() && SB_W < SB_H; }
#define NF_HDR 100.0f   /* the mark, the name and the buttons */
#define NF_CHIPS 0.0f  /* (OUSWISFLIX: Apple's TV app look: no chips; Movies and Series are places of the bar) */
float ph_status_top(void);
static float nf_top(void) { return ph_status_top() + NF_HDR + NF_CHIPS; }
static void nf_tv(int a, int b2) { (void)a; (void)b2; cast_open(); }
static void nf_dl(int a, int b2) { (void)a; (void)b2; extern void ph_go_downloads(void); ph_go_downloads(); }
static void nf_me(int a, int b2) { (void)a; (void)b2; extern void ph_open_myspace(void); ph_open_myspace(); }
/* OUSWISFLIX: the bar's Movies and Series: Home with that kind only (0 all, 1 series, 2 films) */
int ph_home_filter(void) { return B[0].filter; }
void ph_home_set_filter(int f) { Board *b = &B[0]; if (b->filter == f) return; b->swDir = f > b->filter ? 1 : -1; b->filter = f; timer_start(&b->sw, 0.34f); scroll_top(&b->v); }
static void nf_act(int a, int b2) { (void)b2; if (!F.n) return; const Item *it = &F.it[0]; Item c = *it;
  if (a == 1) { if (!strcmp(c.type, "series")) { DetailParams p; memset(&p, 0, sizeof p); p.it = c; p.openStreams = 1; app_go(SCR_DETAIL, &p, 0); } else ph_streams_show(&c, c.id, NULL); }
  else if (a == 2) { lib_toggle(&c); toast(lib_has(c.id) ? T("Added to Library") : T("Removed from Library"), 1600, NULL); app_refresh_boards(); }
  else { focus(-3, 0); app_open_item(&c); } }
/* the page's colour behind the card: the title's own, darkened, fading into the page */
static void nf_tint(float y, float h) { uint32_t pg = PAGE | 0xff000000u, top = col_mix(pg, ACC | 0xff000000u, 0.42f);
  gfx_rect(0, 0, SB_W, SB_H, pg); if (y + h < 0) return;
  for (int q = 0; q < 8; q++) { float u0 = q / 8.0f, u1 = (q + 1) / 8.0f, e0 = u0 * u0 * (3 - 2 * u0), e1 = u1 * u1 * (3 - 2 * u1); gfx_rrect_v(0, y + h * u0, SB_W, h * (u1 - u0) + 1, 0, col_mix(top, pg, e0), col_mix(top, pg, e1)); }
  if (y > 0) gfx_rect(0, 0, SB_W, y + 1, top); }
/* the big card: returns its height with the room under it */
static float nf_banner(float y) {
  float mx = 44, cw = SB_W - 2 * mx, ch = cw * 1.36f, cx = mx, r = 26;
  if (!F.n) { ph_box(cx, y, cw, ch, r); return ch + 40; }
  const Item *hi = &F.it[0]; const cJSON *hm = sb_meta_cached(hi->type, hi->id); Item full; if (hm) { sb_fill_item(&full, hm, hi->type); if (!full.poster[0]) snprintf(full.poster, sizeof full.poster, "%s", hi->poster); } else full = *hi;
  accent_scope(hi->id, full.poster, full.logo); /* (the page in this title's colour) */
  float pk = press_k(cx, y, cw, ch - 130), sc = 1 - 0.015f * pk; gfx_scale_push(sc, sc, cx + cw / 2, y + ch / 2);
  gfx_shadow(cx, y + 14, cw, ch, r, 44, BLACK_A(150));
  /* its picture: the title's poster; one that does not come (none, or it fails), its other poster, then its backdrop cut to the card */
  const TmdbLoc *L = tmdb_loc(hi->type, hi->id, 1); /* OUSWISFLIX: the title in the app's language when TMDB has it: its poster, logo and name */
  char bb[600], mh[300]; const char *cand[5] = { L && L->poster && *L->poster ? L->poster : "", full.poster, hi->poster, ox_mh(hi, "poster", mh, sizeof mh), sb_bg_mid(&full, bb, sizeof bb) }; GLuint tx = 0; /* (OUSWISFLIX: IMDb's poster from metahub too) */
  for (int q = 0; q < 5 && !tx; q++) { const char *pic = cand[q]; if (!pic || !*pic || (q == 2 && !strcmp(pic, full.poster))) continue;
    tx = img_get_shaped(pic, (int)cw, (int)ch, r, 1); if (!tx && !img_shaped_failed(pic, (int)cw, (int)ch, r, 1)) break; } if (tx) heroUp = 1; /* (still coming: wait for it, the placeholder meanwhile) */
  if (!tx || !ph_picture(tx, cx, y, cw, ch, r, WHITE_A(255))) ph_box(cx, y, cw, ch, r);
  /* its foot darkened for its words, in steps (no edge where a straight fade ends) */
  gfx_rrect_v(cx, y, cw, ch, r, BLACK_A(0), BLACK_A(120)); gfx_rrect_v(cx, y + ch * 0.45f, cw, ch * 0.55f, r, BLACK_A(0), BLACK_A(170)); /* (whole shapes, each its own rounding: no steps, no seams) */
  gfx_ring(cx, y, cw, ch, r, 1.5f, WHITE_A(34));
  float by = y + ch - 32 - 76, gy = by - 26 - 32, lh = 150, lw = cw * 0.72f, ly = gy - 16 - lh;
  char lb[600]; const char *logo = L && L->logo && *L->logo ? L->logo : sb_logo_of(&full, lb, sizeof lb); { char l2[600], mb[300]; static char lk[600]; const char *c[3] = { logo, sb_logo_of(&full, l2, sizeof l2), ox_mh(hi, "logo", mb, sizeof mb) }; const char *u = ox_pick(c, 3, 0, 0, 0, 0); if (u && u != logo) { snprintf(lk, sizeof lk, "%s", u); logo = lk; } } float asp = 0; GLuint lt = logo && *logo ? img_get(logo, (int)lw, (int)lh, &asp) : 0;
  const char *hname = L && L->name && *L->name ? L->name : hi->name;
  if (lt && asp > 0) { float w = lw, h = w / asp; if (h > lh) { h = lh; w = h * asp; } gfx_image(lt, SB_W / 2 - w / 2, ly + lh - h, w, h, 0, WHITE_A(255), 0, 0, 1, 1); }
  else if (!(logo && *logo) || img_failed(logo)) { int fp = (int)ph_fit_px(hname, F_H1 + 4, 800, -0.6f, cw - 60); text_draw(hname, SB_W / 2, ly + lh - text_line_height(fp), fp, 800, WHITE_A(250), -0.6f, cw - 60, ALIGN_CENTER); } /* (one line, made smaller to fit) */
  { char g[220] = ""; const cJSON *gg; int k = 0; if (L && L->ngenres) for (int q = 0; q < L->ngenres && k < 3; q++) { size_t l = strlen(g); snprintf(g + l, sizeof g - l, "%s%s", k ? "  \xe2\x80\xa2  " : "", L->genres[q]); k++; }
    if (!k) cJSON_ArrayForEach(gg, js_arr(hm, "genres")) if (cJSON_IsString(gg) && k < 3) { size_t l = strlen(g); snprintf(g + l, sizeof g - l, "%s%s", k ? "  \xe2\x80\xa2  " : "", T(gg->valuestring)); k++; }
    if (!g[0]) snprintf(g, sizeof g, "%s", !strcmp(hi->type, "series") ? T("Series") : T("Film"));
    text_draw(g, SB_W / 2, gy, F_SMALL, 600, WHITE_A(225), 0.1f, cw - 60, ALIGN_CENTER); }
  hit_act(cx, y, cw, by - y - 8, nf_act, 0, 0);
  { float bw = (cw - 2 * 30 - 18) / 2; button(cx + 30, by, bw, 76, "play", T("Play"), 2, nf_act, 1, 0); button(cx + 30 + bw + 18, by, bw, 76, lib_has(hi->id) ? "ph_check" : "ph_plus", T("My List"), 0, nf_act, 2, 0); }
  gfx_scale_pop();
  return ch + 40; }
/* a chip at the top: plain glass, the chosen one white (tapped again: everything) */
static float nf_chip(float x, float y, const char *label, int on, int caret, HitFn act, int a) {
  int fpx = F_SMALL + 2; float h = 60, tw = text_width(label, fpx, 700, 0), w = tw + 56 + (caret ? 30 : 0), pk = press_k(x, y, w, h), sc = 1 - 0.05f * pk;
  gfx_scale_push(sc, sc, x + w / 2, y + h / 2);
  if (on) gfx_rrect(x, y, w, h, h / 2, WHITE_A(240)); else { gfx_rrect(x, y, w, h, h / 2, WHITE_A(26)); gfx_ring(x, y, w, h, h / 2, 1.5f, WHITE_A(70)); }
  uint32_t c = on ? RGB(20, 20, 20) : WHITE_A(240); text_draw(label, x + 28, y + h / 2 - text_line_height(fpx) / 2.0f, fpx, 700, c, 0, 0, ALIGN_LEFT);
  if (caret) icon_draw_rot("ph_chev", x + 28 + tw + 6, y + h / 2 - 12, 24, c, 90);
  gfx_scale_pop(); hit_act(x, y, w, h, act, a, 0); return w; }
/* the top: drawn last, over the page; its shade comes in as the page moves under it */
static void nf_header(Board *b) {
  float k = clampf(b->v.pos / 28.0f, 0, 1), top = ph_status_top() + NF_HDR; k = k * k * (3 - 2 * k); /* OUSWISFLIX: Apple's TV app: the face alone at the top; a dark band once the page moves */
  if (k > 0.001f) gfx_rect(0, 0, SB_W, top, col_alpha(0xff000000u, k)); else gfx_rrect_v(0, 0, SB_W, INS_T + 60, 0, BLACK_A(90), BLACK_A(0));
  float cy = ph_status_top() + NF_HDR / 2, bs = 64, xf = SB_W - PAD - bs; hit_shield(xf - 10, cy - bs / 2 - 10, bs + 20, bs + 20);
  if (b->filter) { const char *pn = b->filter == 2 ? T("The movies") : T("The series"); gfx_opacity_push(k); text_draw(pn, PAD, cy - text_line_height(F_H2 + 2) / 2.0f, F_H2 + 2, 800, WHITE_A(250), -0.3f, SB_W - 2 * PAD - 100, ALIGN_START); gfx_opacity_pop(); }
  { float pk = press_k(xf, cy - bs / 2, bs, bs), sc = 1 - 0.08f * pk; const Profile *pp = profiles_on() ? profiles_get(profiles_active()) : NULL; gfx_scale_push(sc, sc, xf + bs / 2, cy);
    if (pp) { face_draw(pp->seed, pp->pal, xf + bs / 2, cy, 56, NULL, 1); gfx_ring(xf + bs / 2 - 28, cy - 28, 56, 56, 28, 1.5f, WHITE_A(60)); } else { gfx_circle(xf + bs / 2, cy, 28, WHITE_A(40)); icon_draw("ph_user", xf + bs / 2 - 18, cy - 18, 36, WHITE_A(235)); }
    { extern const char *update_avail(void); if (update_avail()) gfx_circle(xf + bs - 8, cy - 24, 7, WHITE_A(250)); } gfx_scale_pop(); hit_act(xf, cy - bs / 2, bs, bs, nf_me, 0, 0); }
  (void)nf_chip; (void)filter_act; (void)nf_dl; (void)nf_tv; }

/* ---- OUSWISFLIX: Apple's TV app's rows on a phone upright ---- */
static void nf_genre_of(const Item *it, char *out, size_t cap) { out[0] = 0; const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (L && L->ngenres) { snprintf(out, cap, "%s", L->genres[0]); return; }
  const cJSON *hm = sb_meta_cached(it->type, it->id); const cJSON *g = cJSON_GetArrayItem(js_arr(hm, "genres"), 0); if (cJSON_IsString(g)) snprintf(out, cap, "%s", T(g->valuestring)); }
static const char *nf_logo(const Item *it, char *buf, size_t cap) { const TmdbLoc *L = tmdb_loc(it->type, it->id, 1); const cJSON *hm = sb_meta_cached(it->type, it->id); Item full; if (hm) sb_fill_item(&full, hm, it->type); else full = *it;
  char b2[600], mb[300]; const char *c[3] = { L && L->logo ? L->logo : NULL, sb_logo_of(&full, b2, sizeof b2), ox_mh(it, "logo", mb, sizeof mb) }; const char *u = ox_pick(c, 3, 0, 0, 0, 0);
  if (!u) { for (int i = 0; i < 3; i++) if (c[i] && *c[i]) { u = c[i]; break; } } if (!u) return NULL; snprintf(buf, cap, "%s", u); return buf; } /* (OUSWISFLIX: the next logo when one will not come) */
static const char *nf_name(const Item *it) { const TmdbLoc *L = tmdb_loc(it->type, it->id, 1); return L && L->name && *L->name ? L->name : it->name; }
/* the logo (else the name) in a box, its middle at cx */
static void nf_logo_in(const Item *it, float cx, float y, float w, float h, float a) { char lb[600]; const char *lg = nf_logo(it, lb, sizeof lb); float asp = 0; GLuint t = lg && *lg ? img_get(lg, (int)w, (int)h, &asp) : 0;
  if (t && asp > 0) { float lw = w, lh = lw / asp; if (lh > h) { lh = h; lw = lh * asp; } gfx_image(t, cx - lw / 2, y + h - lh, lw, lh, 0, WHITE_A((int)(255 * a)), 0, 0, 1, 1); }
  else if (!(lg && *lg) || img_failed(lg)) text_draw_wrapped(nf_name(it), cx, y + h - 2 * 34, w, 2, F_BODY + 2, 800, WHITE_A((int)(250 * a)), -0.3f, ALIGN_CENTER, 34); }
static GLuint nf_pic(const Item *it, int wide, int w, int h, int r) { char bb[600]; const char *pic = NULL; const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  const cJSON *hm = sb_meta_cached(it->type, it->id); Item full; if (hm) { sb_fill_item(&full, hm, it->type); if (!full.poster[0]) snprintf(full.poster, sizeof full.poster, "%s", it->poster); } else full = *it; char mb[300], mb2[300];
  if (wide) { pic = sb_bg_mid(&full, bb, sizeof bb); const char *c[6] = { pic, it->background, full.background, it->poster, ox_mh(it, "background", mb, sizeof mb), ox_mh(it, "poster", mb2, sizeof mb2) }; pic = ox_pick(c, 6, w, h, r, 1); }
  else { const char *c[5] = { L && L->poster ? L->poster : NULL, it->poster, full.poster, ox_mh(it, "poster", mb, sizeof mb), it->background }; pic = ox_pick(c, 5, w, h, r, 1); } /* (OUSWISFLIX: the next picture when one will not come: never a grey box) */
  return pic && *pic ? img_get_shaped(pic, w, h, r, 1) : 0; }
/* a row's name with its small arrow; a tap on them: the whole row (def given) */
static CatalogDef nfDefs[8]; static char nfTitles[8][160]; static int nfNDefs;
static void nf_more(int a, int b2) { (void)b2; if (a >= 0 && a < nfNDefs) ph_open_row(&nfDefs[a], nfTitles[a]); }
static float nf_title(const char *t, float y, const CatalogDef *def) { int fpx = F_H2 - 2; float tw = fminf(text_width(t, fpx, 800, -0.3f), SB_W - 2 * PAD - 50);
  text_draw(t, PAD, y + 6, fpx, 800, TXT, -0.3f, SB_W - 2 * PAD - 50, ALIGN_START);
  if (def && nfNDefs < 8) { int k = nfNDefs++; nfDefs[k] = *def; snprintf(nfTitles[k], sizeof nfTitles[k], "%s", t); float cy = y + 6 + text_line_height(fpx) / 2;
    icon_draw_rot("ph_chev", PAD + tw + 8, cy - 15, 30, WHITE_A(170), gfx_mirrored() ? 180 : 0); hit_act(PAD - 10, y, tw + 60, 52, nf_more, k, 0); }
  return 52; }
/* the wide card (Continue Watching, Recently watched): the title's picture, its logo, then a play sign, a thin white line of how far and the time left, and three dots */
static void nf_wide(const Item *it, float x, float y, float w, float h, int prog) {
  GLuint t = nf_pic(it, 1, (int)w, (int)h, 22); if (!t || !ph_picture(t, x, y, w, h, 22, WHITE_A(255))) ph_box(x, y, w, h, 22);
  gfx_rrect_v(x, y + h * 0.45f, w, h * 0.55f, 22, BLACK_A(0), BLACK_A(185)); gfx_ring(x, y, w, h, 22, 1.2f, WHITE_A(26));
  nf_logo_in(it, x + w / 2, y + h * 0.18f, w * 0.6f, h * 0.38f, 1);
  float by = y + h - 40; icon_draw("play", x + 22, by - 15, 30, WHITE_A(245)); float bx = x + 64;
  if (prog && it->progress > 0.005f) { gfx_rrect(bx, by - 3, 70, 6, 3, WHITE_A(70)); gfx_rrect(bx, by - 3, fmaxf(6, 70 * it->progress), 6, 3, WHITE_A(245)); bx += 84; }
  char tl[64] = ""; if (prog && it->left > 0) sb_fmt_runtime((int)(it->left + 0.5f) < 1 ? 1 : (int)(it->left + 0.5f), tl, sizeof tl); else nf_genre_of(it, tl, sizeof tl);
  if (tl[0]) text_draw(tl, bx, by - text_line_height(F_SMALL) / 2.0f, F_SMALL, 700, WHITE_A(235), 0, w - (bx - x) - 70, ALIGN_LEFT);
  for (int q = 0; q < 3; q++) gfx_circle(x + w - 26 - q * 13, by, 4, WHITE_A(200)); }
static float nf_wide_row(const char *t, const ItemList *l, float y, Scroll *s, int rowIdx, int prog) { if (!l || l->n <= 0) return 0;
  float cw = (SB_W - 2 * PAD) * 0.84f, ch = cw * 0.5625f, gap = 16, top = nf_title(t, y, NULL);
  if (y + top + ch < -10 || y > SB_H + 10) { scroll_tick(s); return top + ch + 40; }
  s->max = l->n * (cw + gap) - gap + 2 * PAD - SB_W; scroll_tick(s); ph_drag(0, y + top, SB_W, ch + 8, s, 0); int rtl = app_rtl();
  for (int i = 0; i < l->n; i++) { float x = PAD + i * (cw + gap) - s->pos; if (rtl) x = SB_W - x - cw; if (x > SB_W || x + cw < 0) continue; float pk = press_k(x, y + top, cw, ch), sc = 1 - 0.03f * pk;
    gfx_scale_push(sc, sc, x + cw / 2, y + top + ch / 2); nf_wide(&l->items[i], x, y + top, cw, ch, prog); gfx_scale_pop(); hit_add(x, y + top, cw, ch, focus, NULL, rowIdx, i); }
  return top + ch + 40; }
/* Top 10: tall posters, a big number in the top corner, the logo and the kind at the foot */
static float nf_top10(const char *t, const ItemList *l, float y, Scroll *s, int rowIdx, const CatalogDef *def) { if (!l || l->n <= 0 || strncmp(l->items[0].id, "tt", 2)) return 0; /* (OUSWISFLIX: TMDB's titles of the day only; nothing else in their place) */
  float cw = 270, ch = 405, gap = 16, top = nf_title(t, y, def); int n = l->n < 10 ? l->n : 10;
  if (y + top + ch < -10 || y > SB_H + 10) { scroll_tick(s); return top + ch + 40; }
  s->max = n * (cw + gap) - gap + 2 * PAD - SB_W; scroll_tick(s); ph_drag(0, y + top, SB_W, ch + 8, s, 0); int rtl = app_rtl();
  for (int i = 0; i < n; i++) { const Item *it = &l->items[i]; float x = PAD + i * (cw + gap) - s->pos; if (rtl) x = SB_W - x - cw; if (x > SB_W || x + cw < 0) continue; float yy = y + top, pk = press_k(x, yy, cw, ch), sc = 1 - 0.03f * pk;
    gfx_scale_push(sc, sc, x + cw / 2, yy + ch / 2); GLuint pt = nf_pic(it, 0, (int)cw, (int)ch, 18); if (!pt || !ph_picture(pt, x, yy, cw, ch, 18, WHITE_A(255))) ph_box(x, yy, cw, ch, 18);
    gfx_rrect_v(x, yy + ch * 0.55f, cw, ch * 0.45f, 18, BLACK_A(0), BLACK_A(200)); gfx_ring(x, yy, cw, ch, 18, 1.2f, WHITE_A(26));
    char nb[8]; snprintf(nb, sizeof nb, "%d", i + 1); float nx = gfx_mirrored() ? x + 40 : x + cw - 40; text_draw(nb, nx + 2, yy + 8, 84, 800, BLACK_A(120), -2, 0, ALIGN_CENTER); text_draw(nb, nx, yy + 6, 84, 800, WHITE_A(250), -2, 0, ALIGN_CENTER);
    char g[80]; nf_genre_of(it, g, sizeof g); nf_logo_in(it, x + cw / 2, yy + ch - 54 - 90, cw - 40, 90, 1); if (g[0]) text_draw(g, x + cw / 2, yy + ch - 44, F_SMALL, 600, WHITE_A(220), 0, cw - 20, ALIGN_CENTER);
    ph_new_badge(it, x, yy - ch + 70, cw, ch); gfx_scale_pop(); hit_add(x, yy, cw, ch, focus, NULL, rowIdx, i); }
  return top + ch + 40; }
/* one big card across the page: the first title of a row, its logo and "Film · kind" */
static float nf_feature(const char *t, const ItemList *l, float y, int rowIdx, const CatalogDef *def) { if (!l || l->n <= 0) return 0; const Item *it = &l->items[0];
  float top = nf_title(t, y, def), w = SB_W - 2 * PAD, h = w * 1.18f, yy = y + top; if (yy + h < -10 || y > SB_H + 10) return top + h + 40;
  float pk = press_k(PAD, yy, w, h), sc = 1 - 0.02f * pk; gfx_scale_push(sc, sc, PAD + w / 2, yy + h / 2);
  GLuint pt = nf_pic(it, 0, (int)w, (int)h, 26); if (!pt || !ph_picture(pt, PAD, yy, w, h, 26, WHITE_A(255))) ph_box(PAD, yy, w, h, 26);
  gfx_rrect_v(PAD, yy + h * 0.5f, w, h * 0.5f, 26, BLACK_A(0), BLACK_A(200)); gfx_ring(PAD, yy, w, h, 26, 1.2f, WHITE_A(30));
  nf_logo_in(it, PAD + w / 2, yy + h - 74 - 130, w * 0.7f, 130, 1);
  { char g[80], ln[160]; nf_genre_of(it, g, sizeof g); snprintf(ln, sizeof ln, "%s%s%s", !strcmp(it->type, "series") ? T("Series") : T("Film"), g[0] ? "  \xc2\xb7  " : "", g); text_draw(ln, PAD + w / 2, yy + h - 56, F_SMALL + 1, 600, WHITE_A(225), 0, w - 40, ALIGN_CENTER); }
  gfx_scale_pop(); hit_add(PAD, yy, w, h, focus, NULL, rowIdx, 0); return top + h + 40; }
/* Browse by kind: tall cards with a title of that kind behind each name */
static void nf_genre_act(int i, int b2) { (void)b2; ph_search_genre(i); }
static float nf_genres(float y) { static Scroll gs; float cw = 270, ch = 380, gap = 16, top = nf_title(T("Browse by kind"), y, NULL); int n = ph_qg_count();
  if (y + top + ch < -10 || y > SB_H + 10) { scroll_tick(&gs); return top + ch + 40; }
  gs.max = n * (cw + gap) - gap + 2 * PAD - SB_W; scroll_tick(&gs); ph_drag(0, y + top, SB_W, ch + 8, &gs, 0); int rtl = app_rtl();
  for (int i = 0; i < n; i++) { float x = PAD + i * (cw + gap) - gs.pos; if (rtl) x = SB_W - x - cw; if (x > SB_W || x + cw < 0) continue; float yy = y + top, pk = press_k(x, yy, cw, ch), sc = 1 - 0.03f * pk; gfx_scale_push(sc, sc, x + cw / 2, yy + ch / 2);
    gfx_rrect_v(x, yy, cw, ch, 18, ph_qg_col(i, 0), ph_qg_col(i, 1)); const char *pic = ph_qg_pic(i); GLuint pt = pic && *pic ? img_get_shaped(pic, (int)cw, (int)ch, 18, 1) : 0; if (pt) ph_picture(pt, x, yy, cw, ch, 18, WHITE_A(255));
    gfx_rrect_v(x, yy + ch * 0.45f, cw, ch * 0.55f, 18, BLACK_A(0), BLACK_A(190)); gfx_ring(x, yy, cw, ch, 18, 1.2f, WHITE_A(26));
    text_draw_wrapped(ph_qg_name(i), x + 22, yy + ch - 22 - 2 * 40, cw - 44, 2, F_H2, 800, WHITE_A(250), -0.3f, ALIGN_START, 40);
    gfx_scale_pop(); hit_act(x, yy, cw, ch, nf_genre_act, i, 0); }
  return top + ch + 40; }

static void draw(void) {
  Board *b = me(); int disc = 1; float in = ease_apply(EASE_OUT, timer_x(&b->in));
  b->v.stopTop = 1; ph_drag(0, 0, SB_W, SB_H - INS_B - BAR_H, &b->v, 1); scroll_tick(&b->v); /* (never pulled down past its top: nothing is there) */
  /* Home: the cover of one title across the top (under the status bar), its logo, its genres, Play and My List on it;
     Discover: its rows from the top. No wordmark: the page is the content. */
  float y = -b->v.pos; int nf = nf_on(); /* OUSWISFLIX: the Netflix layout (a phone upright) */
  if (nf) { gfx_rect(0, 0, SB_W, SB_H, 0xff000000u); (void)nf_tint; (void)nf_banner; } else if (disc) gfx_rect(0, 0, SB_W, SB_H, disc_page()); /* (OUSWISFLIX: black, as Apple's TV app; the spotlight from the very top) */ /* the page in the shown title's colour */
  if (!nf) { static Tween allT; static int seen; if (!seen) { seen = 1; tween_set(&allT, b->filter != 0); } /* the All chip: grows in beside Series when one is chosen, shrinks away (lit, as chosen) when All is */
    tween_to(&allT, b->filter != 0 ? 1 : 0, 0.3f, EASE_WEB); tween_tick(&allT, phDt);
    fAll = b->filter != 0 || allT.v > 0.01f; ctx_row(ctx_act); if (fAll) ctx_add_k(T("All"), b->filter == 0, allT.v); }
  if (!nf) { ctx_add(T("Series"), b->filter == 1); ctx_add(T("Movies"), b->filter == 2); if (b->n) ctx_add(T("Categories"), 0); ctx_slide(filter_set, fAll ? 3 : 2); ctx_scrolled(b->v.pos); } /* (OUSWISFLIX: the Netflix layout has its chips at the top, nf_header) */
  const Item *hi = disc ? NULL : hero_item(b);
  if (!disc) {
    float hh = SB_W * 0.86f + INS_T; char buf[600];
    const cJSON *hm = hi ? sb_meta_cached(hi->type, hi->id) : NULL; Item full; if (hm) { sb_fill_item(&full, hm, hi->type); if (!full.poster[0]) snprintf(full.poster, sizeof full.poster, "%s", hi->poster); } else if (hi) full = *hi;
    const char *bg = hi ? sb_bg_mid(&full, buf, sizeof buf) : NULL; GLuint t = bg && *bg ? img_get_shaped(bg, (int)SB_W, (int)hh, 0, 1) : 0;
    float py = y < 0 ? y * 0.5f : y; /* the cover moves at half the speed */
    /* as the page goes up, the cover dims, darkens at its edges and draws back a little; it fades in when it arrives */
    float gone = clampf(b->v.pos / (hh * 0.8f), 0, 1); static GLuint lastT; static Tween heroIn; if (t && t != lastT) { lastT = t; tween_set(&heroIn, 0); tween_to(&heroIn, 1, 0.6f, EASE_OUT); } tween_tick(&heroIn, phDt);
    float zs = 1.06f - 0.06f * ease_apply(EASE_OUT, heroIn.v) + 0.05f * gone; gfx_scale_push(zs, zs, SB_W / 2, py + hh * 0.45f);
    if (!t || !ph_picture(t, 0, py, SB_W, hh, 0, WHITE_A((int)(255 * heroIn.v * (1 - 0.85f * gone))))) ph_box(0, py, SB_W, hh, 0);
    gfx_scale_pop();
    if (gone > 0) { uint32_t pg = PAGE | 0xff000000u; float e = SB_W * 0.35f; /* the vignette closes in from the sides as it goes */
      gfx_rrect_h(0, py, e, hh, 0, col_alpha(pg, 0.9f * gone), col_alpha(pg, 0)); gfx_rrect_h(SB_W - e, py, e, hh, 0, col_alpha(pg, 0), col_alpha(pg, 0.9f * gone)); gfx_rect(0, py, SB_W, hh, col_alpha(pg, 0.45f * gone)); }
    if (hi) hit_add(0, y, SB_W, hh - 150, focus, NULL, -3, 0);
    gfx_rrect_v(0, py, SB_W, INS_T + 90, 0, BLACK_A(110), BLACK_A(0));
    gfx_rrect_v(0, y + hh * 0.38f, SB_W, hh * 0.62f + 2, 0, col_alpha(PAGE | 0xff000000u, 0), PAGE | 0xff000000u);
    float ly = y + hh - 250; char lb[600]; const char *logo = hi ? sb_logo_of(&full, lb, sizeof lb) : NULL; float lw = SB_W * 0.62f, lh = 120, asp = 0;
    GLuint lt = logo && *logo ? img_get(logo, (int)lw, (int)lh, &asp) : 0;
    if (lt && asp > 0) { float w = lw, h = w / asp; if (h > lh) { h = lh; w = h * asp; } gfx_image(lt, SB_W / 2 - w / 2, ly + lh - h, w, h, 0, WHITE_A(255), 0, 0, 1, 1); }
    else if (hi) text_draw_wrapped(hi->name, SB_W / 2, ly + 20, SB_W - 2 * PAD, 2, F_H1, 800, TXT, -0.6f, ALIGN_CENTER, 54);
    if (hi) { char g[200] = ""; const cJSON *gg; int k = 0; cJSON_ArrayForEach(gg, js_arr(hm, "genres")) if (cJSON_IsString(gg) && k < 3) { size_t l = strlen(g); snprintf(g + l, sizeof g - l, "%s%s", k ? "  \xc2\xb7  " : "", gg->valuestring); k++; }
      if (g[0]) text_draw(g, SB_W / 2, ly + lh + 12, F_SMALL, 600, WHITE_A(200), 0.2f, SB_W - 2 * PAD, ALIGN_CENTER); }
    float by = y + hh - 88, bw = (SB_W - 2 * PAD - 16) / 2;
    button(PAD, by, bw, 76, "play", T("Play"), 2, hero_act, 1, 0); button(PAD + bw + 16, by, bw, 76, hi && lib_has(hi->id) ? "ph_lib" : "ph_plus", T("My List"), 0, hero_act, 2, 0);
    y += hh + 30; }
  else { int ready = 0, total = 0; for (int i = 0; i < b->n; i++) { total++; ready += b->rows[i].got; }
    { static int fWas; if (fWas != b->filter) { fWas = b->filter; feat_switch(); } } /* (another choice: the spotlight's titles taken again, of that kind) */
    if (!F.n && (ready >= 2 || (total && ready == total))) feat_from_rows(b); y += feat_draw(y) + 24; } /* (OUSWISFLIX: the spotlight across the page, as Apple's TV app's) */ /* the spotlight across the top, from the first rows that came (OUSWISFLIX: one title in its card) */
  float sk = b->sw.on ? ease_apply(EASE_OUT, timer_x(&b->sw)) : 1; gfx_opacity_push((0.3f + 0.7f * in) * (0.2f + 0.8f * sk)); gfx_offset_push(110 * b->swDir * (1 - sk), 0);
  if (b->ordKey != lay_key()) home_order(b); /* (the order changed: Settings, another device, a switch of profile) */
  int waiting = 0; int nfTopS = 0, nfTopM = 0, nfFeat = 0; nfNDefs = 0;
  if (nf) { static unsigned recV = ~0u; if (recV != lib_version()) { recV = lib_version(); itemlist_clear(&nfRec); lib_recent_items(&nfRec, 15); } }
  for (int oi = 0; oi < b->nord; oi++) { int o = b->ord[oi];
    if (o == -2) { /* Continue Watching, always: with Series or Films picked, only that kind */
      static ItemList cwF; static int fKey = -1, fN = -1; static const Item *fP;
      if (fKey != b->filter || fN != b->cw.n || fP != b->cw.items) { fKey = b->filter; fN = b->cw.n; fP = b->cw.items; itemlist_clear(&cwF); cwF.items = calloc(b->cw.n ? b->cw.n : 1, sizeof(Item)); cwF.n = 0;
        for (int i = 0; i < b->cw.n; i++) if (b->filter == 0 || !strcmp(b->cw.items[i].type, b->filter == 1 ? "series" : "movie")) cwF.items[cwF.n++] = b->cw.items[i]; }
      if (nf) { y += nf_wide_row(T("Continue Watching"), b->filter ? &cwF : &b->cw, y, &b->cws, -2, 1); continue; } /* OUSWISFLIX: Apple's wide cards */
      { static float cwK = -1; if (cwF.n > 0) b->lastY[0] = y + b->v.pos; y += row_draw_k(T("Continue Watching"), b->filter ? &cwF : &b->cw, 1, y, &b->cws, -2, focus, b->fr == -2 ? b->fi : -1, &cwK); } continue; }
    if (o == -6 && nf) continue; /* (OUSWISFLIX: no mood chips, as Apple's TV app) */
    if (o == -6) { extern float ph_foryou_row(float, HitFn, int, int, int); if (b == &B[0] && SB_TASTE_ROW) y += ph_foryou_row(y, focus, -6, b->fr == -6 ? b->fi : -1, b->filter); continue; } /* For you: Taste's picks for now */
    if (o == -5) { static Scroll lvS; if (!b->filter) y += ph_live_row(y, &lvS, -5, focus, b->fr == -5 ? b->fi : -1); continue; } /* a live addon on: its channels, All channels first */
    if (o == -4) { static float upK = -1; if (b->filter != 2) y += row_draw_k(T("Upcoming episodes"), &b->up, 1, y, &b->ups, -4, focus, b->fr == -4 ? b->fi : -1, &upK); continue; } /* the library's series airing in the next two weeks */
    if (o < 0 || o >= b->n) continue; int i = o; HRow *r = &b->rows[i]; b->lastY[i + 2] = y + b->v.pos - INS_T - 20;
    if (b->filter && strcmp(r->def.type, b->filter == 1 ? "series" : "movie")) continue;
    if (!r->got) { if (app_now() - r->askedAt < 20) waiting++; continue; } /* OUSWISFLIX: grey boxes only while the first answers come; a slow row shows when it comes */
    if (r->failed) { y += row_failed(b, i, y); continue; }
    char t[200]; snprintf(t, sizeof t, "%s", T(r->def.title));
    if (nf) { int isS = !strcmp(r->def.type, "series"), isM = !strcmp(r->def.type, "movie"); /* OUSWISFLIX: Apple's order: Top 10 series, Top 10 films, one big card, Browse by kind, Recently watched, then the rest */
      (void)isS; (void)isM; (void)nfTopS; (void)nfTopM; if (!strncmp(r->def.key, "ox_top10", 8)) { y += nf_top10(t, &r->list, y, &r->s, i, &r->def); continue; } /* (the TV's daily Top 10s: series, films, anime) */
      if (!nfFeat) { nfFeat = 1; y += nf_feature(t, &r->list, y, i, &r->def); y += nf_genres(y); y += nf_wide_row(T("Recently watched"), &nfRec, y, &nfRecS, -7, 0); continue; }
      nf_title(t, y, &r->def); y += row_draw("", &r->list, 0, y, &r->s, i, focus, b->fr == i ? b->fi : -1); row_more(b, i); continue; }
    y += row_draw(t, &r->list, 0, y, &r->s, i, focus, b->fr == i ? b->fi : -1); row_more(b, i); }
  if (nf && !nfFeat) { nfFeat = 1; y += nf_genres(y); y += nf_wide_row(T("Recently watched"), &nfRec, y, &nfRecS, -7, 0); } /* (few rows: still there) */
  gfx_offset_pop();
  if (waiting) { float g = ph_tk(), pw = POSTER_W * g, ph = POSTER_H * g; for (int k = 0; k < 2 && y < SB_H; k++) { ph_text(PAD, y + 10, 260, 1, F_H2 - 2, 40, ALIGN_START); for (int c = 0; c < 4 || (ph_tablet() && PAD + c * (pw + 14 * g) < SB_W); c++) ph_box(PAD + c * (pw + 14 * g), y + 52 * g, pw, ph, 14); y += (52 + 36) * g + ph; } } /* (a tablet: across its width) */
  gfx_opacity_pop();
  b->v.max = y + b->v.pos - (SB_H - INS_B - BAR_H - ctx_room()) + 24;
  /* who is watching: their face at the top right, on the picture (it scrolls with it); a tap: Who's watching */
  if (0 && SCR == SCR_HOME && profiles_on()) { /* (now on the bar's profile button) */ const Profile *p = profiles_get(profiles_active()); float d = 64, cx = SB_W - PAD - d / 2, cy = -b->v.pos + INS_T + 52, pk = press_k(cx - d / 2 - 12, cy - d / 2 - 12, d + 24, d + 24), sc = 1 - 0.08f * pk;
    if (p && cy > -d) { gfx_scale_push(sc, sc, cx, cy); gfx_shadow(cx - d / 2, cy - d / 2 + 4, d, d, d / 2, 18, BLACK_A(110)); face_draw(p->seed, p->pal, cx, cy, d, NULL, 1); gfx_ring(cx - d / 2, cy - d / 2, d, d, d / 2, 2, WHITE_A(70)); gfx_scale_pop();
      hit_act(cx - d / 2 - 12, cy - d / 2 - 12, d + 24, d + 24, face_act, 0, 0); } }
  /* the top: a shade under the status bar once the page has moved; Discover's name */
  if (nf) { nf_header(b); return; } /* OUSWISFLIX: its own top, over the page */
  float hk = b->v.pos > 120 ? 1 : b->v.pos / 120; hk = hk * hk * (3 - 2 * hk); gfx_rrect_v(0, 0, SB_W, INS_T + 30, 0, BLACK_A((int)(60 * hk)), BLACK_A(0)); /* (no blur on top: nothing there needs glass; a faint shade behind the clock) */
}
static int key(int k) { Board *b = me();
  if (k == K_OK) { const Item *it = focused_item(); if (it) { if (b->fr == -6) { extern void ph_foryou_opened(int); ph_foryou_opened(b->fi); } app_open_item(it); } return 1; }
  if (k == K_CH_UP) { scroll_top(&b->v); return 1; }
  if (k == K_BACK) { if (b->v.pos > 20) { scroll_top(&b->v); return 1; } return 0; }
  return 0;
}
static const Item *focused(void) { return focused_item(); }
static int origin(float *x, float *y) { *x = SB_W / 2; *y = SB_H / 2; return 0; }
Screen phHome = { enter, leave, key, tick, draw, focused, NULL, NULL, origin };
/* the TV's boards' hooks the core calls when the library changed */
void board_invalidate(void) { B[0].lib = B[1].lib = ~0u; }
/* a row family changed elsewhere (Trakt's watchlist): its rows asked again where they are (core/sync.c) */
void board_reask_url_prefix(const char *pfx) { size_t n = strlen(pfx); for (int k = 0; k < 2; k++) { Board *b = &B[k];
  for (int i = 0; i < b->n; i++) if (!strncmp(b->rows[i].def.url, pfx, n)) sb_catalog(&b->rows[i].def, got_row, (void *)(uintptr_t)((k << 24) | (i << 8) | (b->gen & 255))); } }
/* the row a card is in (live TV: the channels beside the one played, for the next and the previous) */
int board_row_items(const char *id, const Item **items) { Board *b = me(); *items = NULL;
  { const Item *bi; int n = ph_live_band(&bi); for (int i = 0; i < n; i++) if (!strcmp(bi[i].id, id)) { *items = bi; return n; } } /* a channel of the Live TV row: that row is its line-up */
  for (int r = 0; r < b->n; r++) for (int i = 0; i < b->rows[r].list.n; i++) if (!strcmp(b->rows[r].list.items[i].id, id)) { *items = b->rows[r].list.items; return b->rows[r].list.n; }
  return 0; }
void board_rebuild(void) { lib_rows(me()); }
void board_refresh_quiet(void) { board_rebuild(); }
void board_from_bar(void) {}
void lib_from_bar(void) {}
void tabs_warm_tick(void) {}
/* the splash waits for Home's first rows; the screensaver and the background trailer ask the boards */
int board_home_ready(void) { Board *b = &B[0]; int got = 0; for (int i = 0; i < b->n; i++) if (b->rows[i].got) got++; if (b->n == 0) return 1;
  if (nf_on()) return heroUp && (got >= 3 || got == b->n); /* OUSWISFLIX: the start picture stays until the spotlight's picture and the first rows are in (15 s at most) */
  return got > 0; }
int board_spot_up(void) { return 0; }
int board_saver_items(Item *out, int max) { Board *b = &B[0]; int n = 0; for (int i = 0; i < b->n && n < max; i++) for (int k = 0; k < b->rows[i].list.n && n < max && k < 8; k++) out[n++] = b->rows[i].list.items[k]; return n; }
/* titles from Home's first poster rows (Discover's when Home has none) and the first row's name: the guide's and
   Settings' pictures */
int board_sample(Item *out, int max, char *rowTitle, int cap) { for (int d = 0; d < 2; d++) { Board *b = &B[d]; for (int i = 0; i < b->n; i++) if (b->rows[i].list.n > 0) {
      int n = 0; for (int k = 0; k < b->rows[i].list.n && n < max; k++) out[n++] = b->rows[i].list.items[k]; if (rowTitle && cap > 0) snprintf(rowTitle, cap, "%s", T(b->rows[i].def.title)); return n; } } return 0; }
