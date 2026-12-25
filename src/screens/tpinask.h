/* OUSWISFLIX: the torrent lock's code pad (see tpinask.c, core/tpin.h) */
#ifndef SB_TPINASK_H
#define SB_TPINASK_H
#include "core/stremio.h"
int tpinask_gate(const Stream *s, const char *type, const char *id, const char *vid, int fromStart); /* 1: a locked torrent, the pad opened (app_play again once right) */
int tpinask_is_open(void);
#endif
