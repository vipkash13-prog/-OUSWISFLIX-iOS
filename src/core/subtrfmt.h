#ifndef SB_SUBTRFMT_H
#define SB_SUBTRFMT_H
/* OUSWISFLIX: the plain parts of the subtitles' machine translation into Arabic (core/subtr.c), kept apart so they
   are tested on their own (tests/subtr): a line made ready to send, the request for a batch of lines, the answer read
   back (one Arabic line for each line sent, or nothing), and the lines kept on the device */
#include <stddef.h>
char *subtrfmt_clean(const char *t);          /* a cue's text as sent: no tags, no {..}, spaces tidied, line breaks kept (malloc'd) */
int   subtrfmt_has_arabic(const char *s);
int   subtrfmt_worth(const char *t);           /* a line with letters to translate (a lone "♪" or "..." is not) */
/* the request's JSON body for n lines (Gemini generateContent): malloc'd, NULL when it can't be made */
char *subtrfmt_request(const char *const *lines, int n);
/* the answer's body: out[i] the Arabic of line i (malloc'd each), all n of them or none. Returns n, else -1 (a count
   that doesn't match, an answer that isn't a list of strings, or a line with letters that came back with no Arabic) */
int   subtrfmt_answer(const char *body, size_t len, const char *const *lines, int n, char **out);
/* the device's file: one translated line per line, "index<TAB>text" with \n and \\ escaped */
char *subtrfmt_line(int idx, const char *text);                         /* one line of the file, ending in \n (malloc'd) */
int   subtrfmt_parse(const char *file, size_t len, void (*put)(int idx, char *text, void *ud), void *ud); /* how many read; text malloc'd, the callback's */
#endif
