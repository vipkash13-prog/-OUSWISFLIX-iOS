#ifndef SB_SUBTR_H
#define SB_SUBTR_H
/* OUSWISFLIX: a film's subtitles machine-translated into Arabic while it plays, for a film, series or anime with no
   Arabic subtitles: the lines just ahead of the playhead first, a batch at a time, by Gemini (the key the app already
   has for descriptions: the user's from the phone, else the build's), each batch kept on the device so a subtitle
   is translated once. Any line not translated yet, or that can't be, shows as it is: the player never waits on it.
   The main thread only. */
#include "core/subs.h"
void subtr_begin(const Cue *cues, int n);     /* the subtitle to translate (its texts copied: the times may move with a sync) */
void subtr_begin_keyed(const Cue *cues, int n, const char *key); /* a film's own track, its lines still coming: key names the track (its lines kept in Arabic by line) */
int  subtr_busy(void);                        /* a batch on its way (begun again now, its answer would be lost) */
void subtr_end(void);
int  subtr_on(void);
void subtr_tick(double t);                    /* every frame while it is on: t the film's time (the next batch, when one is due) */
const char *subtr_text(int i);                /* cue i in Arabic, or NULL (the original shows) */
unsigned subtr_gen(void);                     /* changes as translated lines come in */
int  subtr_state(void);                       /* 0 off, 1 translating, 2 every line done, -1 stopped (no key, a key refused, no answers): the rest stays as it is */
int  subtr_done(void);                        /* lines in Arabic so far */
int  subtr_total(void);
int  subtr_why(void);                         /* when stopped: 1 no key, 2 the key refused, 3 no answers */
#endif
