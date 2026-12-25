#ifndef SB_STORYW_H
#define SB_STORYW_H
/* OUSWISFLIX: the Story World's data (screens/storyw.c draws it). One title at a time: its TMDB id from its IMDb id,
   its characters from TMDB's credits (a series: every season's, with the episodes each part is in), then one request
   to Gemini (the free key the app already has, no other) for their names in Arabic letters and a short introduction
   that gives nothing away. Each answer is kept on the device, so a title is asked once. An actor's other works come
   from TMDB when their card opens. Main thread only; nothing blocks. */
#include "core/storyfmt.h"

enum { SW_IDLE, SW_LOADING, SW_READY, SW_NONE, SW_NOKEY };   /* the characters: being asked, here, none, no TMDB key */
enum { SWA_WAIT, SWA_DONE, SWA_FAILED };                     /* Gemini's names and introductions: asked, in, not to be had now */
void storyw_load(const char *type, const char *imdbId, const char *title, const char *year);
int  storyw_state(void);
int  storyw_ai(void);
int  storyw_quick(void);     /* 1 when Gemini's names have been asked a while: the app's own machine translation shows until they come */
int  storyw_count(void);
StoryChar *storyw_char(int i);
int  storyw_series(void);
unsigned storyw_gen(void);   /* moves when something comes in */
void storyw_tick(void);      /* per frame while the page is open: Gemini's turn and its retries */
/* the bonds (the map's lines): Gemini's estimate, merged with Wikidata's documented family links; their state as storyw_ai's */
int  storyw_rel(void);
int  storyw_links(const StoryLink **out);
/* where a character first appears (a series): TMDB's season (each season's own credits), Gemini's episode in it; 0 0 not known */
void storyw_first(int i, int *season, int *episode);
/* a series' seasons (their numbers and episodes): the count, -1 while asked */
int  storyw_seasons(const int **num, const int **eps);
/* the point the viewer reached (kept per title on the device): a series' season and episode, or done (the whole work
   seen; a film: seen or not). At first: where the library says they stopped, else the first episode */
void storyw_point(int *season, int *episode, int *done);
void storyw_set_point(int season, int episode, int done);
/* the actor's other works (the character's card): their count, -1 while asked */
int  storyw_works(int tid, const StoryWork **out);
/* an actor's work opened from the card: its IMDb id asked of TMDB (cb on the main thread, "" when it has none) */
void storyw_work_imdb(int id, int tv, void (*cb)(const char *imdbId, void *ud), void *ud);
#endif
