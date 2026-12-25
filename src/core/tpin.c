/* OUSWISFLIX: the torrent lock (see tpin.h). The code is never written down here, never logged. */
#include "core/tpin.h"
#include "platform/plat.h"
#include "sbkeys.h"
#include "sbtpin.h"
#include "sha256.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <sys/stat.h>

/* the code's hash: the owner's (TORRENT_PIN). The emulator test's own code has a hash only in the emulator's build
   (sbtpin.h, tools/build.sh with SB_TPIN_TESTBUILD=1), taken there when the test asks (SB_TPIN_TEST); in every other
   build it isn't there at all and the setting does nothing */
#if SB_TPIN_TESTBUILD
static int testCode(void) { static int t = -1; if (t < 0) { t = getenv("SB_TPIN_TEST") != NULL; if (t) fprintf(stderr, "[tpin] the emulator test's own code in use (not the owner's)\n"); } return t; }
static const unsigned char *HASH(void) { return testCode() ? SB_TPIN_TEST_HASH : SB_TPIN_HASH; }
#else
static int testCode(void) { return 0; }
static const unsigned char *HASH(void) { return SB_TPIN_HASH; }
#endif
int tpin_on(void) { return SB_TPIN_ON || testCode(); }

/* PBKDF2-HMAC-SHA256, one block (32 bytes): as Python's hashlib.pbkdf2_hmac at the build */
static void pbkdf2(const unsigned char *pw, size_t pl, const unsigned char *salt, size_t sl, unsigned iters, unsigned char out[32]) {
  unsigned char k[64] = { 0 }, ip[64], op[64], u[32];
  if (pl > 64) { SHA256_CTX c; sha256_init(&c); sha256_update(&c, pw, pl); sha256_final(&c, k); } else memcpy(k, pw, pl);
  for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
  SHA256_CTX ci, co, c; sha256_init(&ci); sha256_update(&ci, ip, 64); sha256_init(&co); sha256_update(&co, op, 64);
  static const unsigned char one[4] = { 0, 0, 0, 1 };
  c = ci; sha256_update(&c, salt, sl); sha256_update(&c, one, 4); sha256_final(&c, u); c = co; sha256_update(&c, u, 32); sha256_final(&c, u);
  memcpy(out, u, 32);
  for (unsigned n = 1; n < iters; n++) { c = ci; sha256_update(&c, u, 32); sha256_final(&c, u); c = co; sha256_update(&c, u, 32); sha256_final(&c, u); for (int i = 0; i < 32; i++) out[i] ^= u[i]; }
  memset(k, 0, sizeof k); memset(ip, 0, sizeof ip); memset(op, 0, sizeof op); memset(u, 0, sizeof u); }

/* this TV's memory of the right code: the hash's first bytes (no secret: they are in the app anyway), in no_backup
   (Android never backs that folder up, so a new install asks again) */
static void ok_path(char *out, size_t cap) {
#ifdef SB_PHONE
  snprintf(out, cap, "%s/tpin.ok", plat_data_dir()); /* (OUSWISFLIX, iPhone: the app's own data, gone when the app is deleted: asked again after a new install) */
#else
  snprintf(out, cap, "%s/../../no_backup", plat_data_dir()); mkdir(out, 0700); size_t n = strlen(out); snprintf(out + n, cap - n, "/tpin.ok");
#endif
}
static void mark(char *out) { static const char *h = "0123456789abcdef"; for (int i = 0; i < 12; i++) { out[i * 2] = h[HASH()[i] >> 4]; out[i * 2 + 1] = h[HASH()[i] & 15]; } out[24] = 0; }
static int okState = -1; /* -1 not read yet */
static int remembered(void) {
  if (okState >= 0) return okState; okState = 0; char p[1200]; ok_path(p, sizeof p); FILE *f = fopen(p, "rb");
  if (f) { char b[40] = { 0 }, m[25]; size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0; mark(m); okState = !strncmp(b, m, 24); }
  fprintf(stderr, "[tpin] the torrent lock: %s\n", okState ? "the code was given on this TV before" : "the code is asked for"); return okState; }
int tpin_locked(void) { return tpin_on() && !remembered(); }
int tpin_url_locked(const char *url, int p2p) { return (p2p || (url && (!strncmp(url, "p2p://", 6) || !strncmp(url, "magnet:", 7)))) && tpin_locked(); }

static int wrongN; static double closedUntil;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
double tpin_wait(void) { double w = closedUntil - now_s(); return w > 0 ? w : 0; }
int tpin_check(const char *d) {
  if (!tpin_on()) return 1; if (tpin_wait() > 0) { fprintf(stderr, "[tpin] a code while closed: not checked (%.0f s left)\n", tpin_wait()); return -1; }
  int form = d && strlen(d) == 6; for (int i = 0; form && i < 6; i++) if (d[i] < '0' || d[i] > '9') form = 0;
  unsigned char h[32]; int ok = 0;
  if (form) { pbkdf2((const unsigned char *)d, 6, SB_TPIN_SALT, sizeof SB_TPIN_SALT, SB_TPIN_ITER, h); unsigned char x = 0; for (int i = 0; i < 32; i++) x |= h[i] ^ HASH()[i]; ok = !x; memset(h, 0, sizeof h); }
  if (ok) { wrongN = 0; okState = 1; char p[1200], m[25]; ok_path(p, sizeof p); mark(m); FILE *f = fopen(p, "wb"); if (f) { fputs(m, f); fclose(f); }
    fprintf(stderr, "[tpin] the right code: torrents open on this TV from now on%s\n", f ? "" : " (not kept: asked again next start)"); return 1; }
  if (++wrongN >= 5) { wrongN = 0; closedUntil = now_s() + 30; fprintf(stderr, "[tpin] a wrong code, the fifth: closed for 30 s\n"); }
  else fprintf(stderr, "[tpin] a wrong code (%d of 5)\n", wrongN);
  return 0; }
