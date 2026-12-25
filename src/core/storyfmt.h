#ifndef SB_STORYFMT_H
#define SB_STORYFMT_H
/* OUSWISFLIX: the plain parts of the Story World (core/storyw.c, screens/storyw.c), kept apart so they are tested on
   their own (tests/storyw): a title's characters picked from TMDB's credits, the request that asks Gemini (the free
   key the app already has) for their names in Arabic letters and a short spoiler-free introduction, its answer read
   back, the places on the map, the remote's move from one face to the next, and an actor's other works. */
#include <stddef.h>

#define STORY_MAXC 17   /* the faces on the map: one in the middle, six round it, ten on the outer ring */
#define STORY_MAXW 80   /* an actor's other works on the character's card (a row that scrolls) */
typedef struct {
  int tid, eps, order, tier;   /* tid: TMDB's person; eps: the episodes the part is in (a series; 0 a film); tier: 1 the hero, 2 main, 3 the rest (0 not known yet) */
  char ch[128], actor[128], img[300];      /* the part and the actor as TMDB writes them (not shown in Arabic), the photo's address ("" none) */
  char arName[160], arActor[160], bio[1200]; /* Gemini's: in Arabic letters (each "" until it answers, or when it does not know) */
} StoryChar;
typedef struct { int id, tv; double votes; char title[200], poster[300]; } StoryWork; /* a work of the actor's: TMDB's id, a series or not, its votes (the order), its name (TMDB's in Arabic when it has one), its poster */

int   storyfmt_has_arabic(const char *s);
int   storyfmt_pure_arabic(const char *s); /* a name in Arabic letters alone (spaces, hyphens, marks too): no other letters, digits or punctuation */
#define STORY_QUICK_SECS 15     /* how long the map waits for Gemini's names before it shows the app's own translation */
int   storyfmt_quick_names(int waiting, double waited); /* 1: names still asked, and asked that long */
/* the characters of a credits answer (a film's /credits, a series' /aggregate_credits): parts with a name only (no
   "Himself"), each once, a series' by the episodes they are in, a film's in billing order; at most max. Their count */
int   storyfmt_cast(const char *json, size_t len, int series, StoryChar *out, int max);
/* the request's JSON body (Gemini generateContent) for the n characters: malloc'd, NULL when it can't be made */
char *storyfmt_request(const char *title, const char *year, int series, const StoryChar *c, int n);
/* Gemini's answer into the characters (arName, arActor, bio, tier): how many came back with a name in Arabic, -1 when
   the answer can't be read. A name or a word without Arabic letters is left out, never kept in English */
int   storyfmt_answer(const char *body, size_t len, StoryChar *c, int n);
/* the answer as kept on the device (the "characters" list alone) and read back: the same as storyfmt_answer */
char *storyfmt_keep(const StoryChar *c, int n);
int   storyfmt_restore(const char *kept, size_t len, StoryChar *c, int n);
/* the map: where each face goes (its centre) and its size, on a 1920 x 1080 page; the first in the middle */
void  storyfmt_layout(int n, float cx, float cy, float *x, float *y, float *d);
/* the remote: from face cur in direction (dx, dy) (screen units: right +x, down +y), the next face, or cur when none */
int   storyfmt_nav(const float *x, const float *y, int n, int cur, int dx, int dy);
/* an actor's other works from /person/{id}/combined_credits: with a poster, not the title itself (skipId), by votes */
int   storyfmt_works(const char *json, size_t len, int skipId, int skipTv, StoryWork *out, int max);

/* ---- relationships (the map's lines) and what is shown up to the point the viewer reached ---- */
#define STORY_MAXL 48
enum { SL_FRIEND = 1, SL_ENEMY, SL_FAMILY, SL_KEY };   /* green, red, blue, gold */
typedef struct {
  int a, b, kind;           /* the two characters (indexes) and what binds them */
  int season, episode;      /* a series: where it is first shown or revealed (0: not known); a film: early 1 = known from its first part */
  int early, doc;           /* doc: documented (Wikidata's family links); else Gemini's estimate */
  char label[160];          /* a few words in Arabic ("" none) */
} StoryLink;
/* the second request: who is bound to whom, and where each character first appears (a series) */
char *storyfmt_rel_request(const char *title, const char *year, int series, const StoryChar *c, int n, const char *wiki); /* wiki: the work's Wikipedia text, or NULL */
/* the work's Wikipedia page, for works newer than Gemini knows: Wikidata's search answer → its item (Q...); the item's
   sitelinks → the article (English first, then the app's language, then any); the article's wikitext (or extract) → its text, at most max, without its references */
int   storyfmt_wiki_qid(const char *json, size_t len, char *out, size_t cap);
int   storyfmt_wiki_pick(const char *json, size_t len, const char *lang, char *site, size_t sc, char *title, size_t tc);
char *storyfmt_wiki_text(const char *json, size_t len, size_t max);
int   storyfmt_wiki_site(const char *json, size_t len, const char *lang, char *title, size_t tc); /* the article in that language (tr: trwiki), if the item has one */
/* its answer: the links (at most max, each pair once, both ends among the n) and each character's first season and
   episode as Gemini gives them (fs, fe: 0 not known); the links' count, -1 when it can't be read */
int   storyfmt_rel_answer(const char *body, size_t len, int n, StoryLink *out, int max, int *fs, int *fe);
char *storyfmt_rel_keep(const StoryLink *l, int nl, const int *fs, const int *fe, int n);
int   storyfmt_rel_restore(const char *kept, size_t len, int n, StoryLink *out, int max, int *fs, int *fe);
/* Wikidata: the family links between the work's characters (by the actors' TMDB ids): the query, and its answer as
   links (doc 1, no time); the count */
int   storyfmt_wd_query(int tmdbId, int series, char *out, size_t cap);
int   storyfmt_wd_links(const char *json, size_t len, const StoryChar *c, int n, StoryLink *out, int max);
/* the documented links merged with Gemini's: a family pair Gemini also names takes its time (and stays documented);
   one it doesn't keeps no time (shown only to one who finished the work). The total */
int   storyfmt_merge(StoryLink *g, int ng, const StoryLink *w, int nw, int max);
/* what shows at the point reached (a series: season s, episode e; done: the whole work seen; a film: done or not) */
int   storyfmt_point_le(int s1, int e1, int s2, int e2);     /* (s1, e1) at or before (s2, e2) */
int   storyfmt_char_shown(int series, int fs, int fe, int s, int e, int done);
int   storyfmt_link_shown(int series, const StoryLink *l, int aShown, int bShown, int s, int e, int done);
#endif
