/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* Google's TV remote (Android TV, Google TV), from an iPhone: what the phone needs to open our app on a box whose
   app is closed, or which sleeps. The twin of AtvRemote.java, in C on mbedTLS (the TLS the app already carries for
   curl). The phone has its own certificate (RSA 2048, self-signed, made once, kept in the app's own data folder: never
   anywhere else). The box trusts it after one pairing: it shows a 6-character code, typed on the phone (port 6467).
   Then, on port 6466, the phone wakes the box if its screen is off and asks it to open stremioorigin://open. Messages
   are protobuf, each preceded by its length, written by hand here (a few small ones). Every call blocks: the cast
   thread calls them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/bignum.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/sha256.h>
#include <mbedtls/error.h>
#include <psa/crypto.h>
#include "platform/plat.h"
#include "phone/phone.h"

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static mbedtls_entropy_context ent; static mbedtls_ctr_drbg_context drbg; static mbedtls_pk_context myKey; static mbedtls_x509_crt myCrt; static int ready;
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void say(const char *what, int rc) { char e[120] = ""; if (rc) mbedtls_strerror(rc, e, sizeof e); fprintf(stderr, "[atv] %s%s%s\n", what, rc ? ": " : "", e); }

static long file_read(const char *p, unsigned char *b, size_t cap) { FILE *f = fopen(p, "rb"); if (!f) return -1; size_t n = fread(b, 1, cap, f); fclose(f); return (long)n; }
static int file_write(const char *p, const unsigned char *b, size_t n) { FILE *f = fopen(p, "wb"); if (!f) return 0; size_t w = fwrite(b, 1, n, f); fclose(f); return w == n; }
/* ---- this phone's certificate: RSA 2048, self-signed, made once ---- */
static int context(void) {
  if (ready) return 1;
  psa_crypto_init(); mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&drbg); mbedtls_pk_init(&myKey); mbedtls_x509_crt_init(&myCrt);
  int rc = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *)"atvremote", 9); if (rc) { say("no random numbers", rc); return 0; }
  char kf[1200], cf[1200]; snprintf(kf, sizeof kf, "%s/atv_remote.key", plat_data_dir()); snprintf(cf, sizeof cf, "%s/atv_remote.crt", plat_data_dir());
  static unsigned char kb[4096], cb[4096]; long kn = file_read(kf, kb, sizeof kb), cn = file_read(cf, cb, sizeof cb);
  if (kn > 0 && cn > 0 && !mbedtls_pk_parse_key(&myKey, kb, (size_t)kn, NULL, 0, mbedtls_ctr_drbg_random, &drbg) && !mbedtls_x509_crt_parse_der(&myCrt, cb, (size_t)cn)) { ready = 1; return 1; }
  mbedtls_pk_free(&myKey); mbedtls_pk_init(&myKey); mbedtls_x509_crt_free(&myCrt); mbedtls_x509_crt_init(&myCrt);
  fprintf(stderr, "[atv] making this phone's certificate (once)\n");
  rc = mbedtls_pk_setup(&myKey, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)); if (!rc) rc = mbedtls_rsa_gen_key(mbedtls_pk_rsa(myKey), mbedtls_ctr_drbg_random, &drbg, 2048, 65537);
  if (rc) { say("no key", rc); return 0; }
  mbedtls_x509write_cert w; mbedtls_x509write_crt_init(&w); unsigned char sn[8]; mbedtls_ctr_drbg_random(&drbg, sn, sizeof sn); sn[0] = (unsigned char)((sn[0] & 0x7f) | 0x01);
  mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256); mbedtls_x509write_crt_set_subject_key(&w, &myKey); mbedtls_x509write_crt_set_issuer_key(&w, &myKey);
  mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
  rc = mbedtls_x509write_crt_set_subject_name(&w, "CN=atvremote"); if (!rc) rc = mbedtls_x509write_crt_set_issuer_name(&w, "CN=atvremote");
  if (!rc) rc = mbedtls_x509write_crt_set_serial_raw(&w, sn, sizeof sn); if (!rc) rc = mbedtls_x509write_crt_set_validity(&w, "20250101000000", "20491231235959");
  int cl = rc ? rc : mbedtls_x509write_crt_der(&w, cb, sizeof cb, mbedtls_ctr_drbg_random, &drbg); mbedtls_x509write_crt_free(&w);
  if (cl <= 0) { say("no certificate", cl); return 0; }
  int kl = mbedtls_pk_write_key_der(&myKey, kb, sizeof kb); if (kl <= 0) { say("the key could not be kept", kl); return 0; }
  const unsigned char *cder = cb + sizeof cb - cl, *kder = kb + sizeof kb - kl; /* (both written at the end of their buffers) */
  rc = mbedtls_x509_crt_parse_der(&myCrt, cder, (size_t)cl); if (rc) { say("the certificate does not read back", rc); return 0; }
  file_write(kf, kder, (size_t)kl); file_write(cf, cder, (size_t)cl); ready = 1; return 1;
}

/* ---- protobuf, the little needed ---- */
typedef struct { unsigned char b[640]; size_t n; } Pb;
static void pb_varint(Pb *p, uint64_t v) { while (v & ~0x7fULL) { if (p->n < sizeof p->b) p->b[p->n++] = (unsigned char)((v & 0x7f) | 0x80); v >>= 7; } if (p->n < sizeof p->b) p->b[p->n++] = (unsigned char)v; }
static Pb *pb_num(Pb *p, int f, uint64_t v) { pb_varint(p, (uint64_t)f << 3); pb_varint(p, v); return p; }
static Pb *pb_bytes(Pb *p, int f, const unsigned char *b, size_t l) { pb_varint(p, ((uint64_t)f << 3) | 2); pb_varint(p, l); if (p->n + l <= sizeof p->b) { memcpy(p->b + p->n, b, l); p->n += l; } return p; }
static Pb *pb_str(Pb *p, int f, const char *s) { return pb_bytes(p, f, (const unsigned char *)s, strlen(s)); }
static Pb *pb_msg(Pb *p, int f, const Pb *m) { return pb_bytes(p, f, m->b, m->n); }
/* a message's field by its number: 1 when there (its number value, or where its bytes are) */
typedef struct { uint64_t v; const unsigned char *b; size_t l; int has; } Field;
static Field pb_get(const unsigned char *m, size_t len, int num) {
  Field out; memset(&out, 0, sizeof out); size_t i = 0;
  while (i < len) { uint64_t key = 0; int sh = 0; while (i < len) { int c = m[i++]; key |= (uint64_t)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; }
    int fn = (int)(key >> 3), wt = (int)(key & 7); Field f; memset(&f, 0, sizeof f); f.has = 1;
    if (wt == 0) { uint64_t v = 0; sh = 0; while (i < len) { int c = m[i++]; v |= (uint64_t)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; } f.v = v; }
    else if (wt == 2) { uint64_t l = 0; sh = 0; while (i < len) { int c = m[i++]; l |= (uint64_t)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; } size_t n = l < len - i ? (size_t)l : len - i; f.b = m + i; f.l = n; i += n; }
    else if (wt == 5) i += 4; else if (wt == 1) i += 8; else break;
    if (fn == num && !out.has) out = f; }
  return out; }

/* ---- a TLS connection with this phone's certificate; the box's own is self-signed: on this home network it is taken as it is ---- */
typedef struct { mbedtls_net_context net; mbedtls_ssl_context ssl; mbedtls_ssl_config conf; int up; } Conn;
static void conn_close(Conn *c) { if (!c->up) return; mbedtls_ssl_close_notify(&c->ssl); mbedtls_ssl_free(&c->ssl); mbedtls_ssl_config_free(&c->conf); mbedtls_net_free(&c->net); c->up = 0; }
/* 0 open; -1 not reachable (refused, no answer); 1 reached but the TLS greeting failed (the box does not know this phone) */
static int conn_open(Conn *c, const char *ip, int port, int ms) {
  memset(c, 0, sizeof *c); if (!context()) return -1;
  int fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) return -1; struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port);
  if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) { close(fd); return -1; }
  int one = 1; setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
  if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) { close(fd); return -1; }
  struct pollfd p = { fd, POLLOUT, 0 }; int err = 0; socklen_t el = sizeof err;
  if (poll(&p, 1, ms) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err) { close(fd); return -1; }
  fcntl(fd, F_SETFL, fl);
  mbedtls_net_init(&c->net); c->net.fd = fd; mbedtls_ssl_init(&c->ssl); mbedtls_ssl_config_init(&c->conf); c->up = 1;
  int rc = mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
  mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE); mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &drbg);
  mbedtls_ssl_conf_max_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2); mbedtls_ssl_conf_read_timeout(&c->conf, 10000);
  if (!rc) rc = mbedtls_ssl_conf_own_cert(&c->conf, &myCrt, &myKey); if (!rc) rc = mbedtls_ssl_setup(&c->ssl, &c->conf);
  if (rc) { say("TLS set-up", rc); conn_close(c); return -1; }
  mbedtls_ssl_set_bio(&c->ssl, &c->net, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);
  while ((rc = mbedtls_ssl_handshake(&c->ssl)) != 0) if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) { say("TLS greeting", rc); conn_close(c); return rc == MBEDTLS_ERR_SSL_TIMEOUT ? -1 : 1; }
  return 0;
}
static int conn_send(Conn *c, const Pb *m) { Pb o; o.n = 0; pb_varint(&o, m->n); if (o.n + m->n > sizeof o.b) return 0; memcpy(o.b + o.n, m->b, m->n); o.n += m->n;
  size_t at = 0; while (at < o.n) { int w = mbedtls_ssl_write(&c->ssl, o.b + at, o.n - at); if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue; if (w <= 0) return 0; at += (size_t)w; } return 1; }
/* a whole message: its length, or 0 the wait ran out, -1 closed or failed */
static int conn_recv(Conn *c, unsigned char *m, size_t cap) {
  uint64_t l = 0; int sh = 0;
  for (;;) { unsigned char ch; int r = mbedtls_ssl_read(&c->ssl, &ch, 1); if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue; if (r == MBEDTLS_ERR_SSL_TIMEOUT) return sh ? -1 : 0; if (r <= 0) return -1;
    l |= (uint64_t)(ch & 0x7f) << sh; sh += 7; if (!(ch & 0x80)) break; if (sh > 28) return -1; }
  if (l > cap) return -1; size_t got = 0;
  while (got < l) { int r = mbedtls_ssl_read(&c->ssl, m + got, (size_t)l - got); if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue; if (r <= 0) return -1; got += (size_t)r; }
  return l ? (int)l : -2; /* (-2: an empty message, which is one) */
}

/* ---- pairing (6467): the box shows a code; then the code's secret ---- */
static Conn pair;
static Pb polo(const Pb *inner, int field) { Pb p; p.n = 0; pb_num(&p, 1, 2); pb_num(&p, 2, 200); pb_msg(&p, field, inner); return p; }
static int polo_step(Conn *c, int want) { static unsigned char m[4096]; int n = conn_recv(c, m, sizeof m); if (n == -2) n = 0; else if (n <= 0) return -1;
  Field st = pb_get(m, (size_t)n, 2); if (st.has && st.v != 200) return (int)st.v; return pb_get(m, (size_t)n, want).has ? 0 : -1; }
static void pair_close_(void) { conn_close(&pair); }
/* 0: the code is on the TV; -1: no pairing here */
int pplat_atv_pair_start(const char *ip, const char *name) {
  pthread_mutex_lock(&mu); pair_close_(); int out = -1;
  if (conn_open(&pair, ip, 6467, 4000) == 0) {
    Pb a, m, enc; a.n = 0; pb_str(&a, 1, "atvremote"); pb_str(&a, 2, name && *name ? name : "iPhone"); m = polo(&a, 10);
    if (conn_send(&pair, &m) && polo_step(&pair, 11) == 0) {
      enc.n = 0; pb_num(&enc, 1, 3); pb_num(&enc, 2, 6); /* hexadecimal, 6 */
      a.n = 0; pb_msg(&a, 1, &enc); pb_num(&a, 3, 1); m = polo(&a, 20);
      if (conn_send(&pair, &m) && polo_step(&pair, 20) == 0) {
        a.n = 0; pb_msg(&a, 1, &enc); pb_num(&a, 2, 1); m = polo(&a, 30);
        if (conn_send(&pair, &m) && polo_step(&pair, 31) == 0) { mbedtls_ssl_conf_read_timeout(&pair.conf, 15000); fprintf(stderr, "[atv] pairing: the code is on the TV\n"); out = 0; } } } }
  if (out) { fprintf(stderr, "[atv] pairing did not start\n"); pair_close_(); }
  pthread_mutex_unlock(&mu); return out;
}
/* a key's modulus and exponent as the bytes of the numbers, no leading zero */
static int rsa_feed(mbedtls_sha256_context *h, const mbedtls_pk_context *pk) {
  if (!mbedtls_pk_can_do(pk, MBEDTLS_PK_RSA)) return 0; mbedtls_mpi N, E; mbedtls_mpi_init(&N); mbedtls_mpi_init(&E); int ok = 0; static unsigned char b[1100];
  if (!mbedtls_rsa_export(mbedtls_pk_rsa(*pk), &N, NULL, NULL, NULL, &E)) { size_t n = mbedtls_mpi_size(&N), e = mbedtls_mpi_size(&E);
    if (n <= sizeof b && e <= sizeof b && !mbedtls_mpi_write_binary(&N, b, n)) { mbedtls_sha256_update(h, b, n); if (!mbedtls_mpi_write_binary(&E, b, e)) { mbedtls_sha256_update(h, b, e); ok = 1; } } }
  mbedtls_mpi_free(&N); mbedtls_mpi_free(&E); return ok; }
static int hex2(const char *s) { int v = 0; for (int i = 0; i < 2; i++) { int c = s[i], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d < 0) return -1; v = v * 16 + d; } return v; }
/* 0: paired; 1: not the code shown (try again); -1: failed */
int pplat_atv_pair_finish(const char *code) {
  pthread_mutex_lock(&mu); int out = -1;
  if (pair.up && code && strlen(code) == 6) { int c0 = hex2(code), c1 = hex2(code + 2), c2 = hex2(code + 4);
    if (c0 < 0 || c1 < 0 || c2 < 0) out = 1;
    else { const mbedtls_x509_crt *tv = mbedtls_ssl_get_peer_cert(&pair.ssl); unsigned char sec[32], cc[2] = { (unsigned char)c1, (unsigned char)c2 };
      mbedtls_sha256_context h; mbedtls_sha256_init(&h); mbedtls_sha256_starts(&h, 0);
      int ok = tv && rsa_feed(&h, &myKey) && rsa_feed(&h, &tv->pk); mbedtls_sha256_update(&h, cc, 2); mbedtls_sha256_finish(&h, sec); mbedtls_sha256_free(&h);
      if (!ok) fprintf(stderr, "[atv] pairing failed: the box's key was not read\n");
      else if (sec[0] != (unsigned char)c0) { fprintf(stderr, "[atv] pairing: not the code shown\n"); out = 1; } /* (the code's first byte is a check on the rest) */
      else { Pb a, m; a.n = 0; pb_bytes(&a, 1, sec, 32); m = polo(&a, 40); int r = conn_send(&pair, &m) ? polo_step(&pair, 41) : -1;
        pair_close_(); fprintf(stderr, "[atv] pairing %s (%d)\n", r == 0 ? "done" : "refused", r); out = r == 0 ? 0 : r == 402 ? 1 : -1; } } }
  if (out == -1) pair_close_();
  pthread_mutex_unlock(&mu); return out;
}
void pplat_atv_pair_close(void) { pthread_mutex_lock(&mu); pair_close_(); pthread_mutex_unlock(&mu); }

/* ---- the remote (6466): wake it, open the link. 0: asked; 1: pairing needed; -1: not reachable ---- */
int pplat_atv_open(const char *ip, const char *link) {
  pthread_mutex_lock(&mu); Conn c; int rc = conn_open(&c, ip, 6466, 3000);
  if (rc) { fprintf(stderr, rc < 0 ? "[atv] remote not reachable\n" : "[atv] remote refused this phone (pairing needed)\n"); pthread_mutex_unlock(&mu); return rc < 0 ? -1 : 1; }
  mbedtls_ssl_conf_read_timeout(&c.conf, 6000);
  uint64_t feats = 1 | 2 | 32 | 64 | 512; /* ping, keys, power, volume, app links */ int configured = 0, sent = 0, out; double end = mono() + 9; static unsigned char m[8192];
  char model[64] = "iPhone"; { size_t n = sizeof model; if (sysctlbyname("hw.machine", model, &n, NULL, 0)) snprintf(model, sizeof model, "iPhone"); }
  Pb lk, o; lk.n = 0; pb_str(&lk, 1, link);
  while (mono() < end) {
    int n = conn_recv(&c, m, sizeof m);
    if (n == 0) { if (configured && !sent) { o.n = 0; pb_msg(&o, 90, &lk); conn_send(&c, &o); sent = 1; end = mono() + 1.5; continue; } break; } /* (nothing more said: asked now) */
    if (n == -1) { conn_close(&c); if (!configured) { fprintf(stderr, "[atv] remote closed (pairing needed)\n"); pthread_mutex_unlock(&mu); return 1; } out = sent ? 0 : -1; pthread_mutex_unlock(&mu); return out; }
    if (n == -2) continue; size_t len = (size_t)n;
    Field cfg = pb_get(m, len, 1), act = pb_get(m, len, 2), ping = pb_get(m, len, 8), start = pb_get(m, len, 40);
    if (cfg.has && cfg.b) { Field c1 = pb_get(cfg.b, cfg.l, 1); uint64_t both = c1.has ? (c1.v & feats) : feats; configured = 1;
      Pb dev, in; dev.n = 0; pb_str(&dev, 1, model); pb_str(&dev, 2, "Apple"); pb_num(&dev, 3, 1); pb_str(&dev, 4, "1"); pb_str(&dev, 5, "atvremote"); pb_str(&dev, 6, "1.0.0");
      in.n = 0; pb_num(&in, 1, both); pb_msg(&in, 2, &dev); o.n = 0; pb_msg(&o, 1, &in); conn_send(&c, &o); }
    else if (act.has) { Pb in; in.n = 0; pb_num(&in, 1, feats); o.n = 0; pb_msg(&o, 2, &in); conn_send(&c, &o); }
    else if (ping.has && ping.b) { Field v = pb_get(ping.b, ping.l, 1); Pb in; in.n = 0; pb_num(&in, 1, v.has ? v.v : 0); o.n = 0; pb_msg(&o, 9, &in); conn_send(&c, &o); }
    else if (start.has && !sent) { Field on = start.b ? pb_get(start.b, start.l, 1) : (Field){ 0 }; int isOn = on.has && on.v != 0;
      if (!isOn) { fprintf(stderr, "[atv] the screen is off: waking it\n"); Pb in; in.n = 0; pb_num(&in, 1, 26); pb_num(&in, 2, 3); o.n = 0; pb_msg(&o, 10, &in); conn_send(&c, &o); usleep(1500000); } /* (power, a short press) */
      o.n = 0; pb_msg(&o, 90, &lk); conn_send(&c, &o); sent = 1; end = mono() + 1.5; fprintf(stderr, "[atv] asked to open %s\n", link); }
    else if (pb_get(m, len, 3).has) fprintf(stderr, "[atv] the remote said an error\n");
  }
  conn_close(&c); if (!configured) { fprintf(stderr, "[atv] remote closed before talking (pairing needed)\n"); out = 1; } else out = sent ? 0 : -1;
  pthread_mutex_unlock(&mu); return out;
}
