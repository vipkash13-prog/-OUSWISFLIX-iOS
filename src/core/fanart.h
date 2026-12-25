#ifndef SB_FANART_H
#define SB_FANART_H
#include <stddef.h>
/* OUSWISFLIX: Fanart.tv after TMDB (logos in the app's language, backdrops); the key as TMDB's: the user's own
   from the phone first, else the app's own (the build's) */
void fanart_init(void);
int  fanart_has_key(void);
int  fanart_builtin(void);       /* the build carries the app's own key */
int  fanart_own_key(void);       /* a key added from the phone is the one in use */
void fanart_key_clear(void);     /* "Remove your Fanart.tv key": back to the app's own, or none */
unsigned fanart_generation(void);/* changes when the key does */
/* (a worker thread) kind "movie" (id: TMDB's or IMDb's) or "tv" (id: TheTVDB's): the logo in lang (else "") and
   the backdrop (textless first); 0 with no key or no answer */
int  fanart_art(const char *kind, const char *id, const char *lang, char *logo, size_t lcap, char *bg, size_t bcap);
int  fanart_key_try(const char *raw); /* OUSWISFLIX: the key typed on the phone: 1 = Fanart.tv accepted it and it is kept (blocking) */
#endif
