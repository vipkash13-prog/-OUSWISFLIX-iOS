/* OUSWISFLIX: Live TV from the user's own Xtream Codes account (server, user name, password). The app carries no
   server and no content: the user adds an account from the phone (Settings › Live TV), it is checked before it is
   kept, and kept on this TV alone (xtream.json in the app's data, never in the store, never synced, never printed).
   Several accounts, one in use.

   Nothing big is ever read, parsed or sorted on the drawing thread (an account can hold 57,000 channels and 187,000
   films): a worker reads the lists as they arrive, a piece at a time, into small files on the TV (one line a title),
   and the screen only ever swaps in what is ready. The channels and every category are kept in memory, compactly;
   a category of films or series is read when its row or page asks for it (from the server, until the account's full
   list is on the TV: that one comes in the background, once a day, for search, the counts and "Recently added").
   The guide (now / next) is asked per channel.

   The films and series reach the rest of the app as an addon of its own, answered here and never on the network
   ("xtream://ox/…": catalogs, titles, streams): the title page, the player, Continue Watching and Search take them as
   any addon's. Channels too ("xtl:<id>", type tv): the player's channel switching plays them. */
#ifndef SB_XTREAM_H
#define SB_XTREAM_H
#include <stddef.h>
#include <time.h>
#include "core/net.h"
#include "core/stremio.h"
#include "core/live.h"

enum { XT_LIVE = 0, XT_VOD = 1, XT_SER = 2 };
#define XT_ADDON_ID "ouswisflix.xtream"

typedef struct { char id[16], name[96]; int n, adult, hid, shut; } XtCat; /* n: its titles (-1: not counted yet); shut: hidden, or adult and locked */
typedef struct { int sid, num, ci; const char *name, *icon, *epg; char cat[16]; } XtCh; /* ci: its category's place (-1: none) */
typedef struct { time_t st, en; char title[128], desc[400]; } XtProg;
typedef struct { int n, state; double at; XtProg p[16]; } XtEpg; /* state 0 asked, 1 known, -1 none */
typedef struct { char name[96], status[24]; long exp; int days, active, maxc, has; time_t updated; } XtInfo;

void xt_init(void);                 /* the accounts read, the phone page's Save set; the account in use loaded */
void xt_tick(void);                 /* once a frame (from net_pump): answers waiting, the 6-hour refresh */
unsigned xt_gen(void);
unsigned xt_addon_gen(void);
unsigned xt_acc_gen(void);         /* changes when an account is added from the phone or the code is set */       /* changes when the account in use does (its addon with it) */              /* changes whenever an account, its lists or the hidden / locked categories do */

/* accounts */
int  xt_accounts(void);
const char *xt_acc_name(int i);      /* a name to show (the user's, else the server's host): never the password */
int  xt_active(void);                /* -1: none */
void xt_use(int i);
void xt_remove(int i);
int  xt_has(void);                   /* an account in use */
int  xt_ready(void);                 /* its lists are here (from the TV's copy or the server) */
int  xt_loading(void);
void xt_refresh(void);               /* asked again now */
/* a film's or episode's id ("xtv:5000", "xts:7:1:2") as the subtitle sources know it ("tt0133093", "tt0903747:1:2"),
   from the TMDB number the server gives: 1 (out* filled), 0 still being asked (try again shortly), -1 none */
int  xt_sub_id(const char *type, const char *vid, char *outType, size_t tcap, char *outVid, size_t vcap);
void xt_want(void);                  /* its lists wanted now (Live TV opened): read on a worker, never as the app opens */
void xt_info(XtInfo *o);

/* lists (the hidden categories left out; the locked ones in, xt_cat_locked says) */
int  xt_ncat(int kind);
const XtCat *xt_cat(int kind, int i);
int  xt_ncat_all(int kind);          /* every category, the hidden ones too (Settings lists them) */
const XtCat *xt_cat_all(int kind, int i);
int  xt_count(int kind);             /* channels / films / series, the hidden categories' left out (-1: not counted yet) */
int  xt_nch(void);
const XtCh *xt_ch(int i);
int  xt_ch_by_sid(int sid);          /* index, -1 */
int  xt_ch_by_num(int num);
int  xt_ch_in_cat(const char *cat, int *out, int max); /* indices; cat "" all, "__fav" favourites, "__rec" recent */
void xt_ch_item(const XtCh *c, Item *it);
void xt_ch_livech(const XtCh *c, LiveCh *lc);
int  xt_sid_of(const char *id);      /* "xtl:123" → 123, else 0 */
int  xt_live_url(int sid, const char *ext, char *out, size_t cap); /* a channel's address ("ts" or "m3u8"): 0 none (no account in use) */

/* favourites and recent (per account, on this TV) */
int  xt_fav(int sid);
void xt_fav_set(int sid, int on);
void xt_recent_add(int sid);
int  xt_nfav(void), xt_nrecent(void);

/* the guide: what is on now and next (asked when wanted, kept 10 minutes) */
const XtEpg *xt_epg(int sid);
const XtProg *xt_now(int sid, float *progress); /* the programme on now, how far along (0..1) */
const XtProg *xt_next(int sid);

/* hidden categories and the adult lock */
int  xt_cat_hidden(int kind, const char *id);
void xt_cat_hide(int kind, const char *id, int on);
int  xt_hidden_count(void);
void xt_hidden_clear(void);
int  xt_cat_adult(int kind, const char *id);
int  xt_cat_locked(int kind, const char *id); /* adult and not opened with the code this time */
int  xt_pin_set(void);
int  xt_pin_ok(const char *pin);              /* right: the adult categories open until the app closes */
void xt_pin_clear(void);
void xt_lock_again(void);

/* the films and series as an addon (core/net.c sends "xtream://" requests here) */
int  xt_addon_is(const char *url);
unsigned xt_addon_get(const char *url, NetCb cb, void *ud);
void xt_cancel(unsigned id);
const struct cJSON *xt_addon_entry(void);    /* the addon as the addon list holds it (NULL: no account) */
int  xt_board_defs(CatalogDef *out, int max, int kind); /* a row per category (films or series), for their page */
void xt_watch_frames(void);          /* from Live TV on: a frame that waits over 3 s is logged (the test looks for it) */
/* OUSWISFLIX: for the full guide (core/xtguide.c) */
const char *xt_key(void);            /* the account in use's own short key ("" none): its files on the TV */
int  xt_guide_urls(char *srv, size_t scap, char *ext, size_t ecap); /* its server's full guide (xmltv.php) and its own guide link ("" none); never printed */
void *xt_snap_take(void);            /* the channels as they are now, held for a worker */
void xt_snap_drop(void *s);
int  xt_snap_n(void *s);
const XtCh *xt_snap_ch(void *s, int i);
int  xt_snap_hidden(void *s, int i); /* its category hidden by the user */
void xt_epg_fill(int sid, const XtProg *p, int n); /* the TV's copy's programmes for a channel */
void xt_epg_forget(void);            /* a new copy came: the channels without a guide asked again */
int  xt_acc_epg_set(void);           /* the account in use has its own guide link */
void xt_acc_epg_clear(void);
/* OUSWISFLIX: the channel categories shown (Settings › Live TV › Categories shown, on the TV or the phone) */
int  xt_cat_group(const char *name, char *code, size_t cap); /* the country (or language) a category's name starts with: 1 */
const char *xt_group_name(const char *code);                 /* its name, in the app's language */
void xt_group_show(const char *code, int show);              /* all of a country's categories shown or hidden at once */
void xt_cats_page_update(void);                              /* the phone's page made again from the TV's categories */
#endif
