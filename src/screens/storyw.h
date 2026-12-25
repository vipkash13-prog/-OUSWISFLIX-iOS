#ifndef SB_SCREEN_STORYW_H
#define SB_SCREEN_STORYW_H
/* OUSWISFLIX: the Story World over a title page (its button «عالم القصة»): the map of its characters, the hero in the
   middle and the others round it, each with their photo and name; OK on one opens their card (the photo, the actor,
   a short introduction that gives nothing away, the actor's other works). Arrows move between the faces as they lie
   on the screen, Back closes the card and then the map. A touch screen taps a face. */
void storyw_open(const char *type, const char *imdbId, const char *title, const char *origTitle, const char *year); /* title: as the page shows it; origTitle: the addon's own (Gemini knows the work by it) */
int  storyw_is_open(void);
#endif
