/* OUSWISFLIX: a link's user name and password never reach a log. Every line on its way to the TV's system log, the
   start's own log and the kept log passes here: in each link, the user name and password before "@", the two path
   parts after /live/, /movie/, /series/ or /timeshift/, any path part that is an account's user name or password,
   and a query that carries them (username=, password=, ...) become "…". */
#ifndef SB_LOGCREDS_H
#define SB_LOGCREDS_H
/* an account's user name or password, to be hidden wherever it appears in a link (3 characters or more) */
void  logcreds_add(const char *secret);
/* the line with those hidden (malloc'd), or NULL when the line has no link in it to change */
char *logcreds_line(const char *line);
#endif
