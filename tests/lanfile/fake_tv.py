#!/usr/bin/env python3
# tests/lanfile/fake_tv.py : a stand-in for the TV's cast receiver (WebSocket, Cast/CONTRACT.md) for e2e.sh. It pairs the
# phone, takes its play message for a download, checks it, then fetches the URL as a TV player would (HEAD, ranges, a
# wrong token), says it plays, says it stopped on an error (the phone sends it again where it was), plays, ends, and
# checks the phone stopped serving. Exit 0 when all is right.
import base64, hashlib, json, os, re, socket, struct, sys, time, urllib.request, urllib.error

HOST, PORT, FILM, TID = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
DATA = open(FILM, 'rb').read(); FAILS = []
def ok(name, cond, more=''):
    print(('ok   ' if cond else 'FAIL ') + name + (f'  ({more})' if more and not cond else ''), flush=True)
    if not cond: FAILS.append(name)

def recv_exact(c, n):
    b = b''
    while len(b) < n:
        p = c.recv(n - len(b))
        if not p: raise EOFError
        b += p
    return b
def ws_recv(c):  # one whole text message (pings answered)
    while True:
        h = recv_exact(c, 2); op = h[0] & 15; n = h[1] & 127
        if n == 126: n = struct.unpack('>H', recv_exact(c, 2))[0]
        elif n == 127: n = struct.unpack('>Q', recv_exact(c, 8))[0]
        mk = recv_exact(c, 4) if h[1] & 128 else b'\0\0\0\0'; d = bytes(x ^ mk[i % 4] for i, x in enumerate(recv_exact(c, n)))
        if op == 9: c.sendall(bytes([0x8A, len(d)]) + d); continue
        if op == 8: raise EOFError
        if op == 1: return d.decode()
def ws_send(c, o):
    d = json.dumps(o).encode(); h = bytes([0x81]) + (bytes([len(d)]) if len(d) < 126 else bytes([126]) + struct.pack('>H', len(d))); c.sendall(h + d)
def next_t(c, want, secs):  # the next message of a kind (others skipped), None after secs
    c.settimeout(secs); end = time.time() + secs
    try:
        while time.time() < end:
            m = json.loads(ws_recv(c))
            if m.get('t') in want: return m
            if m.get('t') not in ('account', 'settings'): print('     (the phone sent %s)' % m.get('t'), flush=True)
    except socket.timeout: return None
    finally: c.settimeout(None)
def http(url, rng=None, method='GET'):
    rq = urllib.request.Request(url, method=method)
    if rng: rq.add_header('Range', 'bytes=' + rng)
    try:
        r = urllib.request.urlopen(rq, timeout=10); return r.status, dict(r.headers), r.read()
    except urllib.error.HTTPError as e: return e.code, dict(e.headers), b''
    except Exception as e: return 0, {}, str(e).encode()

srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind((HOST, PORT)); srv.listen(1); srv.settimeout(40)
print(f'fake TV on {HOST}:{PORT}', flush=True)
c, _ = srv.accept(); req = b''
while b'\r\n\r\n' not in req: req += c.recv(4096)
key = re.search(rb'Sec-WebSocket-Key: *(\S+)', req, re.I).group(1)
acc = base64.b64encode(hashlib.sha1(key + b'258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest())
c.sendall(b'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' + acc + b'\r\n\r\n')
m = next_t(c, ('pair', 'hello'), 10); ok('the phone asks to pair', m is not None and m['t'] == 'pair')
ws_send(c, {'t': 'paired', 'token': 'e2etoken'}); m = next_t(c, ('hello',), 10); ok('then says hello with the token', m is not None and m.get('token') == 'e2etoken')
ws_send(c, {'t': 'ready', 'caps': ['best'], 'name': 'Fake TV'})  # (a TV that finds its own streams: a download must still come as its file)
m = next_t(c, ('play', 'playbest'), 15); ok('a play message (not playbest) for the download', m is not None and m['t'] == 'play', str(m))
if not m or m['t'] != 'play': sys.exit(1)
print('     play: ' + json.dumps(m), flush=True)
url = m.get('url', ''); mt = m.get('meta', {})
ok('its url: http://<phone LAN ip>:<port>/<128-bit token>/<file>', re.match(r'^http://%s:\d+/[0-9a-f]{32}/[A-Za-z0-9._-]+$' % re.escape(HOST), url) is not None, url)
ok('meta: the real type, id, season, episode', mt.get('type') == 'series' and mt.get('id') == TID and mt.get('season') == 1 and mt.get('episode') == 2, str(mt))
ok('pos: where it was asked to start', abs(m.get('pos', -1) - 30) < 0.5, str(m.get('pos')))
ok('subs: a list (none kept for downloads yet)', isinstance(m.get('subs'), list))
st, h, b = http(url, method='HEAD'); ok('HEAD: 200, the size, Accept-Ranges', st == 200 and h.get('Content-Length') == str(len(DATA)) and h.get('Accept-Ranges') == 'bytes', f'{st} {h}')
st, h, b = http(url, '0-65535'); ok('Range 0-65535: 206, the right bytes', st == 206 and b == DATA[:65536] and h.get('Content-Range') == 'bytes 0-65535/%d' % len(DATA), f'{st}')
st, h, b = http(url, '%d-' % (len(DATA) - 4096)); ok('Range the end (an MKV index): 206, the right bytes', st == 206 and b == DATA[-4096:], f'{st}')
st, h, b = http(url); ok('GET: the whole file', st == 200 and b == DATA, f'{st} {len(b)}')
st, h, b = http(re.sub(r'/[0-9a-f]{32}/', '/' + 'f' * 32 + '/', url)); ok('a wrong token: 404', st == 404, str(st))
for k in range(3): ws_send(c, {'t': 'state', 's': 'playing', 'pos': 40 + k, 'dur': 2700, 'title': 'x', 'type': 'series', 'id': TID, 'vid': TID + ':1:2'}); time.sleep(1)
ws_send(c, {'t': 'state', 's': 'error', 'pos': 42, 'dur': 2700, 'type': 'series', 'id': TID, 'vid': TID + ':1:2'})
m2 = next_t(c, ('play',), 8); ok('an error on the TV after it played: sent again where it was', m2 is not None and abs(m2.get('pos', 0) - 42) < 1 and m2.get('url') == url, str(m2 and {k: m2[k] for k in ('pos', 'url')}))
for k in range(3): ws_send(c, {'t': 'state', 's': 'playing', 'pos': 50 + k, 'dur': 2700, 'type': 'series', 'id': TID, 'vid': TID + ':1:2'}); time.sleep(1)
st, h, b = http(url, '100-199'); ok('still served while it plays', st == 206 and b == DATA[100:200], str(st))
ws_send(c, {'t': 'state', 's': 'ended', 'pos': 2700, 'dur': 2700, 'type': 'series', 'id': TID, 'vid': TID + ':1:2'})
for k in range(9): ws_send(c, {'t': 'state', 's': 'idle', 'pos': 0, 'dur': 0}); time.sleep(1)
st, h, b = http(url, '0-9'); ok('ended on the TV: the phone serves it no more (refused)', st == 0, f'{st} {b[:80]}')
c.close(); print('%d failed' % len(FAILS), flush=True); sys.exit(1 if FAILS else 0)
