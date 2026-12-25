/* OUSWISFLIX: the keys of the built-in subtitle sources SubDL and Subsource: the user's own (from the phone, checked
   with the source before it is kept) first, else the build's (SUBDL_API_KEY, SUBSOURCE_API_KEY, scrambled in
   sbkeys.h). Never printed, never in an address that is logged. Any thread. */
#ifndef SB_SUBKEYS_H
#define SB_SUBKEYS_H
enum { SK_SUBDL = 0, SK_SUBSRC = 1 };
void subkeys_init(void);
int  subkeys_get(int which, char *out, unsigned cap); /* 1 when there is one */
int  subkeys_own(int which);                          /* the user's own is in use */
int  subkeys_builtin(int which);                      /* the build has one */
void subkeys_clear(int which);                        /* the user's own removed: the build's again */
unsigned subkeys_generation(void);
int  subkeys_try(int which, const char *raw); /* OUSWISFLIX: the key typed on the phone: 1 = the source accepted it and it is kept (blocking) */
#endif
