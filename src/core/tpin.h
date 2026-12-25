/* OUSWISFLIX: the torrent lock. Only what plays through the app's own torrent engine (p2p://, a magnet) asks for a
   6-digit code; debrid, Live TV and direct links never do. The code itself is never in the app: the build turns the
   repo secret TORRENT_PIN into a salted PBKDF2-HMAC-SHA256 hash (tools/build.sh), and only that hash is built in. No
   secret: no lock, torrents play as before. The right code once: this TV remembers it (a file kept out of Android's
   backups), until the app is installed again. Five wrong codes: closed 30 seconds, as the profiles' lock. */
#ifndef SB_TPIN_H
#define SB_TPIN_H
int    tpin_on(void);                 /* this build has a code */
int    tpin_locked(void);             /* a code, not yet given on this TV */
int    tpin_url_locked(const char *url, int p2p); /* this stream asks for the code (a torrent, and locked) */
int    tpin_check(const char *digits6); /* 1 right (remembered from now on), 0 wrong, -1 closed for a while */
double tpin_wait(void);               /* seconds still closed after five wrong ones (0: open) */
#endif
