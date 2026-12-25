/* OUSWISFLIX: Live TV's full guide, for the channels the short request (get_short_epg) leaves without one.
   - Where from: the account's own server first (its xmltv.php, with the account's user name and password, nothing for
     the user to add), then the account's own guide link when one was added from the phone (Settings › Live TV), for
     the channels still without one.
   - A channel finds its programmes by the guide number the server gives with it (epg_channel_id), else by its name.
   - Light: read in the background once a day (never as the app opens, never while the remote moves), as it arrives,
     a piece at a time, whatever its size; only today's and the next two days' programmes are kept, and only for the
     channels of the categories shown (a hidden category's are never kept). Kept on the TV (two files per account);
     a channel's programmes read from them on a worker when it is on screen.
   - Arabic: what is on screen is machine translated (Gemini, the user's key from the phone; MyMemory without one),
     kept on the TV so nothing is translated twice; an Arabic title stays as it is, and "no broadcast" in any
     language reads «لا يوجد بث».
   - Never printed: the links (they hold the user name and the password). */
#ifndef SB_XTGUIDE_H
#define SB_XTGUIDE_H
#include <stddef.h>
#include "core/xtream.h"

void xtg_tick(void);                 /* the drawing thread, once a frame (from xt_tick) */
void xtg_account_changed(void);      /* another account in use (or none): its own guide files */
void xtg_link_changed(void);         /* the account's own guide link added or removed: read again soon */
void xtg_cats_changed(int shownMore);/* categories hidden or shown again (shownMore: one came back: read again a while later) */
void xtg_refresh(void);              /* read again now (Settings › Live TV › Update the lists now) */
int  xtg_want(int sid);              /* a channel's programmes asked of the TV's copy: 1 they are coming (xt_epg_fill), 0 none */
int  xtg_channels(void);             /* channels with a schedule in the TV's copy (-1: none read yet) */
int  xtg_status(char *out, size_t cap); /* a line for Settings: how many channels have one, when it was read; 0 when none yet */
const char *xtg_ar(const char *text);/* a title or story to show: in Arabic when the app is (the translation once it is in) */
int  xtg_no_broadcast(const char *text); /* "Geen uitzending", "No broadcast", …: 1 */
#endif
