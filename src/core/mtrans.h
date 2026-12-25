#ifndef SB_MTRANS_H
#define SB_MTRANS_H
/* OUSWISFLIX: machine translation into Arabic of what no source has in Arabic (descriptions, episode names).
   mtrans_ar(text): in Arabic, the translation once it is in (kept on the device), else text itself, queued; the
   main thread only. Gemini first (the user's key from the phone, else the build's), MyMemory (no key) after it. */
const char *mtrans_ar(const char *text);
void mtrans_init(void);
int  mtrans_has_key(void);
int  mtrans_builtin(void);
int  mtrans_own_key(void);
void mtrans_key_clear(void);
const char *mtrans_gemini_base(void); /* OUSWISFLIX: where Gemini is asked (Google; the emulator's build: the test's stand-in) */
int  mtrans_key_get(char *out, unsigned cap); /* OUSWISFLIX: the key in use (the user's, else the build's) for the subtitles' translation (core/subtr.c): 1 when there is one */
unsigned mtrans_generation(void);
unsigned mtrans_arrived(void); /* how many translations came in so far: a page that keeps its words made once makes them again when it moves */
int  mtrans_key_try(const char *raw); /* OUSWISFLIX: the Gemini key typed on the phone: 1 = Google accepted it and it is kept (blocking) */
#endif
