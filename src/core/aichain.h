/* OUSWISFLIX: the translations' and the Story World's AI asked in a chain that doesn't stop when Gemini's allowance is
   spent: Gemini first (core/mtrans.c keeps its key), then Groq, then OpenRouter (its free models only), then DeepSeek,
   each with the same request. A caller builds Gemini's request as before and gets Gemini's answer shape back, whichever
   one answered: it never knows. Groq's and OpenRouter's keys: the user's own (from the phone, checked before it is
   kept) first, else the build's (GROQ_API_KEY, OPENROUTER_API_KEY, scrambled in sbkeys.h). DeepSeek is paid: never in
   a build, only a key the user adds from the phone. No key is ever printed or put in an address. Main thread, except
   the key functions (any thread). */
#ifndef SB_AICHAIN_H
#define SB_AICHAIN_H
#include "core/net.h"
enum { AI_GROQ = 0, AI_OPENROUTER = 1, AI_DEEPSEEK = 2, AI_NALT = 3 };
void ai_init(void);
int  ai_alt_any(void);                 /* one of the others has a key */
int  ai_alt_ready(void);               /* one of the others has a key and can be asked now (not resting) */
int  ai_alt_own(int which);            /* the user's own key is in use */
int  ai_alt_builtin(int which);        /* the build has one (Groq, OpenRouter; never DeepSeek) */
void ai_alt_clear(int which);          /* the user's own removed: the build's again (or none) */
unsigned ai_alt_generation(void);
/* Gemini's request (its JSON, as the caller always built it). geminiUrl and geminiHdr: Gemini asked first with them;
   NULL: Gemini can't be asked now (no key, every model resting), the others straight away. cb gets Gemini's answer, or
   the first other's answer in Gemini's shape (200); when none answers, Gemini's own failure (or 503 when it wasn't
   asked). Gemini's 404 (a model gone) goes back to the caller as it is: it asks its next model. who: for the log. */
unsigned ai_post(const char *who, const char *geminiUrl, const char *geminiHdr, const char *geminiBody, int timeoutMs, NetCb cb, void *ud);
int  ai_key_try(int which, const char *raw); /* OUSWISFLIX: a key typed on the phone (AI_GROQ, AI_OPENROUTER): 1 = accepted and kept (blocking) */
#endif
