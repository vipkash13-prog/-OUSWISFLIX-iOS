#!/bin/bash
# tests/ioscrash/send.sh <scratch dir> [--send] : the iPhone's crash report and one Share logs (reason "other"), built as
# the iPhone build makes them (src/core/crashrep.c, applog.c, logseal.c, src/phone/ios/ios_crash.m; -DSB_PHONE -DSB_IOS;
# the build id written over SBBUILDID as tools/ios/build.sh does) and captured by tests/ioscrash/send.c in
# <scratch dir>/out: req-r.* and req-l.* (path, headers, body) and plain-N.txt (the text each one seals).
# --send captures, then sends; --send-only sends what was captured (and read) before.
# With --send, each captured request is posted ONCE to the real relay: its address is CRASH_URL in the private keys
# file, read here into a variable only; never printed, logged or written (every output line has it taken out).
# Run from a throwaway home (HOME and TMPDIR inside the scratch dir), with SB_LOGS_RELAY / SB_LOGS_L unset.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; B="$ROOT/build/iossend"; TP="$ROOT/third_party"; mkdir -p "$B"
S="${1:?usage: send.sh <scratch dir> [--send]}"; SEND="${2:-}"; mkdir -p "$S"; S="$(cd "$S" && pwd)"
build() {
SDLI="$(sdl2-config --cflags 2>/dev/null | sed 's|/SDL2||' || true)"; [ -n "$SDLI" ] || SDLI="-I/opt/homebrew/include"
F="-O1 -g -fno-omit-frame-pointer -DSB_PHONE=1 -DSB_IOS=1 -DSB_VERSION=\"1.2.0\" -I$ROOT/tests/ioscrash/inc-send -I$ROOT/src -I$TP/cjson -I$TP/crypto $SDLI"
cc $F -w -c "$TP/cjson/cJSON.c" -o "$B/cJSON.o"; for f in "$TP"/crypto/*.c; do cc -O1 -w -I$TP/crypto -c "$f" -o "$B/crypto_$(basename "${f%.c}").o"; done
cc $F -std=c11 -D_DARWIN_C_SOURCE -Wall -Wextra -Wno-unused-parameter -c "$ROOT/src/core/applog.c" -o "$B/applog.o"
cc $F -std=c11 -D_DARWIN_C_SOURCE -w -Dlogseal_seal=logseal_seal_real -c "$ROOT/src/core/logseal.c" -o "$B/logseal.o"   # (send.c's logseal_seal keeps the text, then seals with it)
cc $F -fobjc-arc -Wall -Wextra -c "$ROOT/src/phone/ios/ios_crash.m" -o "$B/ios_crash.o"
cc $F -std=c11 -D_DARWIN_C_SOURCE -Wall -Wno-unused-function -Wno-constant-logical-operand -c "$ROOT/tests/ioscrash/send.c" -o "$B/send.o"
cc -o "$B/StremioOrigin" "$B"/*.o -framework Foundation -lz
python3 - "$B/StremioOrigin" <<'PY'
import sys, struct   # (tools/ios/build.sh's step: the program's LC_UUID over SBBUILDID's dots, X-SB-Build its first 12)
p = sys.argv[1]; d = bytearray(open(p, 'rb').read()); u = None
if struct.unpack_from('<I', d, 0)[0] == 0xfeedfacf:
    off = 32
    for _ in range(struct.unpack_from('<I', d, 16)[0]):
        cmd, size = struct.unpack_from('<II', d, off)
        if cmd == 0x1b: u = bytes(d[off + 8:off + 24]).hex()
        off += size
i = d.find(b'SBBUILDID:' + b'.' * 32)
if u and i >= 0: d[i + 10:i + 42] = u.encode(); open(p, 'wb').write(d)
print('== build id: %s' % (u[:12] if u and i >= 0 else 'not written'))
PY
codesign -f -s - "$B/StremioOrigin" 2>/dev/null || true   # (the patched binary signed again: arm64 Macs run only signed code)
SB_SYM_NO_ENGINE=1 bash "$ROOT/tools/ios/keepsym.sh" "$B/StremioOrigin"   # (its dSYM kept by its build id, as tools/ios/build.sh keeps the app's: the crash it sends is named file:line)
}

O="$S/out"; D="$S/data"; if [ "$SEND" != "--send-only" ]; then
  if ls "$O"/sent-* >/dev/null 2>&1; then echo "$O holds requests already sent: not captured again (a new scratch dir starts over)"; exit 1; fi
  build; rm -rf "$O" "$D" "$S/home" "$S/tmp"; mkdir -p "$O" "$D" "$S/home" "$S/tmp"
  ( unset SB_LOGS_RELAY SB_LOGS_L SB_CRASH_URL; export HOME="$S/home" TMPDIR="$S/tmp/" SB_SEND_OUT="$O"; cd "$S"; "$B/StremioOrigin" "$D" ) | tee "$O/run.txt"
  grep -q '^all ok' "$O/run.txt" || { echo "capture failed: nothing sent"; exit 1; }
  # nothing of this Mac in what is sealed: no user name, no home or scratch path
  for f in "$O"/plain-*.txt; do if grep -n -e "$(id -un)" -e '/Users/' -e '/private/' -e "$S" "$f"; then echo "FAIL $f names this Mac: nothing sent"; exit 1; fi; done
  echo "ok   the sealed texts name nothing of this Mac"
fi
[ "$SEND" = "--send" ] || [ "$SEND" = "--send-only" ] || exit 0

KF="${KEYS:-$HOME/origin-build/keys.env}"
CU="$(grep -E '^CRASH_URL=' "$KF" | head -1 | cut -d= -f2- | tr -d '"'"'"' \r')"
[ -n "$CU" ] && [ "${CU%/r}" != "$CU" ] || { echo "no CRASH_URL ending in /r in the keys file: nothing sent"; exit 1; }
BASE="${CU%/r}"; HOSTN="${BASE#*://}"; HOSTN="${HOSTN%%/*}"
red() { local t="$1"; t="${t//"$BASE"/<relay>}"; t="${t//"$HOSTN"/<relay-host>}"; printf '%s' "$t"; }
for k in r l; do
  [ -f "$O/req-$k.hdr" ] || { echo "no captured /$k request"; exit 1; }
  if [ -f "$O/sent-$k" ]; then echo "/$k was sent already ($(cat "$O/sent-$k")): not again"; continue; fi
  P="$(cat "$O/req-$k.path")"; [ "$P" = "/$k" ] || { echo "captured path is not /$k: nothing sent"; exit 1; }
  args=(); while IFS= read -r h; do [ -n "$h" ] && args+=(-H "$h"); done < "$O/req-$k.hdr"
  set +e; res="$(curl -sS --proto '=https' --max-time 30 -o "$O/resp-$k.body" -w '%{http_code}' -H 'User-Agent:' -H 'Accept:' "${args[@]}" --data-binary @"$O/req-$k.body" "$BASE$P" 2>"$O/curl-$k.err")"; rc=$?; set -e
  e="$(cat "$O/curl-$k.err")"; red "$e" > "$O/curl-$k.err"; b="$(cat "$O/resp-$k.body" 2>/dev/null || true)"; red "$b" > "$O/resp-$k.body"
  echo "$(date -u +%FT%TZ) status $res" > "$O/sent-$k"
  echo "POST /$k -> HTTP $res (curl $rc)$( [ -n "$e" ] && printf ' error: %s' "$(red "$e")")"; echo "   answer: $(red "$b")"
done
