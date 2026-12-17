#!/bin/bash
# tests/lanfile/run.sh : the phone's file server for casting a download (src/phone/lanfile.c), against real files with
# curl: HEAD, byte ranges (start, open end, the last bytes, past the end), the whole file, a wrong token or name, two
# readers at once, bound to one address, its socket taken away and made again on the same port, stopped -> refused
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; B="$ROOT/build"; mkdir -p "$B"
T=$(mktemp -d "${TMPDIR:-/tmp}/lanfile.XXXXXX"); PID=""
cleanup() { exec 3>&- 2>/dev/null; [ -n "$PID" ] && kill "$PID" 2>/dev/null; rm -rf "$T"; }; trap cleanup EXIT
cc -std=c11 -D_GNU_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -Wno-unused-parameter -O2 ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/lanfile/test_lanfile.c" "$ROOT/src/core/sbrand.c" -lpthread -o "$B/lanfile_test" || exit 1
FILM="$T/My Film (2020) [1080p].mkv"; SUB="$T/My Film.en.srt"; SIZE=20000000
head -c $SIZE /dev/urandom > "$FILM"; printf '1\n00:00:01,000 --> 00:00:02,000\nHello\n' > "$SUB"
mkfifo "$T/in"; "$B/lanfile_test" < "$T/in" > "$T/out" 2> "$T/log" & PID=$!; exec 3> "$T/in"
OK=0; BAD=0; pass() { echo "ok   $1"; OK=$((OK + 1)); }; fail() { echo "FAIL $1"; BAD=$((BAD + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
say() { printf '%s\n' "$1" | tr '|' '\t' >&3; } # (fields apart by |, sent as tabs)
got() { local n; for n in $(seq 1 60); do grep -q "$1" "$T/out" && return 0; perl -e 'select(undef,undef,undef,0.05)'; done; return 1; } # (a line from the server, 3 s at most)
last() { grep "$1" "$T/out" | tail -1 | cut -d' ' -f3; }
fetch() { curl -s --max-time 20 -o "$T/r" -D "$T/h" -w '%{http_code}' "$@"; } # (the status; body in r, headers in h)
hdr() { tr -d '\r' < "$T/h" | grep -i "^$1:" | head -1 | cut -d' ' -f2-; }

say "start|127.0.0.1|$FILM|$SUB"; got "^URL1 " || { echo "no start"; cat "$T/log"; exit 1; }
U=$(last "^URL0 "); S=$(last "^URL1 "); echo "film: $U"; echo "sub:  $S"
check "the URL: http://ip:port/<32 hex>/<plain name>" '[[ "$U" =~ ^http://127\.0\.0\.1:[0-9]+/[0-9a-f]{32}/My_Film__2020___1080p_\.mkv$ ]]'
c=$(curl -s -I --max-time 5 -D "$T/h" -o /dev/null -w '%{http_code}' "$U"); check "HEAD: 200, the whole size, ranges, Matroska" '[ "$c" = 200 ] && [ "$(hdr Content-Length)" = $SIZE ] && [ "$(hdr Accept-Ranges)" = bytes ] && [ "$(hdr Content-Type)" = video/x-matroska ]'
c=$(fetch -r 0-99 "$U"); check "Range 0-99: 206, 100 bytes, Content-Range, the right bytes" '[ "$c" = 206 ] && [ "$(hdr Content-Length)" = 100 ] && [ "$(hdr Content-Range)" = "bytes 0-99/$SIZE" ] && head -c 100 "$FILM" | cmp -s - "$T/r"'
c=$(fetch -r 5000000-5999999 "$U"); check "Range in the middle: the right MB" '[ "$c" = 206 ] && [ "$(hdr Content-Range)" = "bytes 5000000-5999999/$SIZE" ] && dd if="$FILM" bs=1000000 skip=5 count=1 2>/dev/null | cmp -s - "$T/r"'
c=$(fetch -r 19000000- "$U"); check "Range open end: to the end" '[ "$c" = 206 ] && [ "$(hdr Content-Length)" = 1000000 ] && tail -c 1000000 "$FILM" | cmp -s - "$T/r"'
c=$(fetch -r -500 "$U"); check "Range the last 500 bytes" '[ "$c" = 206 ] && [ "$(hdr Content-Range)" = "bytes $((SIZE - 500))-$((SIZE - 1))/$SIZE" ] && tail -c 500 "$FILM" | cmp -s - "$T/r"'
c=$(fetch -r 19999990-30000000 "$U"); check "Range past the end trimmed to the file" '[ "$c" = 206 ] && [ "$(hdr Content-Length)" = 10 ]'
c=$(fetch -r 20000000- "$U"); check "Range from past the end: 416 with the size" '[ "$c" = 416 ] && [ "$(hdr Content-Range)" = "bytes */$SIZE" ]'
c=$(fetch "$U"); check "GET: 200, the whole file" '[ "$c" = 200 ] && cmp -s "$FILM" "$T/r"'
c=$(fetch "$S"); check "the subtitle: 200, SubRip, its bytes" '[ "$c" = 200 ] && [ "$(hdr Content-Type)" = application/x-subrip ] && cmp -s "$SUB" "$T/r"'
W=$(echo "$U" | sed -E 's#/[0-9a-f]{32}/#/0123456789abcdef0123456789abcdef/#'); c=$(fetch "$W"); check "a wrong token: 404" '[ "$c" = 404 ]'
c=$(fetch "${U%/*}/other.mkv"); check "the right token, another name: 404" '[ "$c" = 404 ]'
c=$(fetch "${U%/*}/../../etc/passwd"); check "a path out of it: 404" '[ "$c" = 404 ]'
c=$(fetch "http://127.0.0.1:$(echo "$U" | cut -d: -f3 | cut -d/ -f1)/"); check "the bare address: 404" '[ "$c" = 404 ]'
c=$(fetch -X POST "$U"); check "POST: 405" '[ "$c" = 405 ]'
curl -s --max-time 20 --limit-rate 8M -o "$T/a" "$U" & A=$!; curl -s --max-time 20 --limit-rate 8M -r 1000000- -o "$T/b" "$U" & Bp=$!
perl -e 'select(undef,undef,undef,0.5)'; n=$(lsof -nP -iTCP -sTCP:ESTABLISHED -a -p "$PID" 2>/dev/null | grep -c TCP); wait $A $Bp
check "two readers at once (both open together: $n), both whole" '[ "$n" -ge 2 ] && cmp -s "$FILM" "$T/a" && tail -c +1000001 "$FILM" | cmp -s - "$T/b"'
say "check"; got "^CHECK" && check "check while it answers: fine (0)" '[ "$(last "^CHECK")" = "" ] && grep -q "^CHECK 0" "$T/out"'
say "drop"; got "^DROPPED"; c=$(fetch -r 0-9 "$U"); check "its socket taken away: nothing answers" '[ "$c" = 000 ]'
say "check"; got "^CHECK 1" && check "check: made again on the same port (1)" 'true' || fail "check after drop: $(grep ^CHECK "$T/out" | tail -1)"
c=$(fetch -r 0-9 "$U"); check "the same URL answers again" '[ "$c" = 206 ] && head -c 10 "$FILM" | cmp -s - "$T/r"'
say "stats"; got "^STATS"; echo "     $(grep ^STATS "$T/out" | tail -1)"
say "stop"; got "^STOPPED"; c=$(fetch -r 0-9 "$U"); e=$?; check "stopped: the connection refused" '[ "$c" = 000 ]'
# a film past 4 GB (sparse): its size and a range near its end right (64-bit offsets, a 32-bit phone too)
BIG="$T/big.mkv"; dd if=/dev/zero of="$BIG" bs=1 count=0 seek=5000000000 2>/dev/null; printf 'END!' | dd of="$BIG" bs=1 seek=4999999996 conv=notrunc 2>/dev/null
say "start|127.0.0.1|$BIG"; perl -e 'select(undef,undef,undef,0.3)'; UB=$(grep "^URL0 1 .*big.mkv" "$T/out" | tail -1 | cut -d' ' -f3)
c=$(fetch -r 4999999996- "$UB"); check "a 5 GB file: Range at its end, 206, its last bytes" '[ "$c" = 206 ] && [ "$(hdr Content-Range)" = "bytes 4999999996-4999999999/5000000000" ] && [ "$(cat "$T/r")" = "END!" ]'
say "stop"; got "^STOPPED"
# bound to one address: this Mac's Wi-Fi (as en0 on an iPhone), never every interface
say "lanip|203.0.113.5"; got "^LANIP"; check "a TV on another network: no address (the toast)" 'grep -q "^LANIP 0" "$T/out"'
say "lanip"; perl -e 'select(undef,undef,undef,0.2)'; L=$(grep "^LANIP 1" "$T/out" | tail -1 | cut -d' ' -f3)
if [ -n "$L" ]; then NET="${L%.*}.1"; say "lanip|$NET"; perl -e 'select(undef,undef,undef,0.2)'; check "a TV on the Wi-Fi ($NET): this Mac's address $L" '[ "$(grep "^LANIP 1" "$T/out" | tail -1 | cut -d" " -f3)" = "$L" ]'
  say "start|$L|$FILM"; perl -e 'select(undef,undef,undef,0.3)'; U2=$(grep "^URL0 1 http://$L" "$T/out" | tail -1 | cut -d' ' -f3); P2=$(echo "$U2" | cut -d: -f3 | cut -d/ -f1)
  c=$(fetch -r 0-9 "$U2"); check "bound to $L: answers there" '[ "$c" = 206 ]'
  c=$(fetch -r 0-9 "http://127.0.0.1:$P2/${U2#http://*/}"); check "bound to $L: not on 127.0.0.1" '[ "$c" = 000 ]'
  say "stop"; else echo "skip (no Wi-Fi address on this Mac)"; fi
say "quit"; wait "$PID" 2>/dev/null; PID=""
echo "--- server log (first lines)"; head -8 "$T/log"; echo "..."; tail -3 "$T/log"
echo "$OK passed, $BAD failed"; [ "$BAD" = 0 ]
