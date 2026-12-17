#!/bin/bash
# tests/ioscrash/run.sh : the iPhone's crash record (src/phone/ios/ios_crash.m) on the Mac, read back by core/crashrep.c;
# each signature is then named with atos, as a real report is (the program's own load address: -l)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; B="$ROOT/build/ioscrash"; TP="$ROOT/third_party"; mkdir -p "$B"
SDLI="$(sdl2-config --cflags 2>/dev/null | sed 's|/SDL2||' || true)"; [ -n "$SDLI" ] || SDLI="-I/opt/homebrew/include"
F="-O1 -g -fno-omit-frame-pointer -DSB_PHONE=1 -DSB_IOS=1 -DSB_VERSION=\"1.2.0\" -I$ROOT/tests/ioscrash/inc -I$ROOT/src -I$TP/cjson -I$TP/crypto $SDLI"
cc $F -w -c "$TP/cjson/cJSON.c" -o "$B/cJSON.o"; for f in "$TP"/crypto/*.c; do cc -O1 -w -I$TP/crypto -c "$f" -o "$B/crypto_$(basename "${f%.c}").o"; done
cc $F -std=c11 -D_DARWIN_C_SOURCE -Wall -Wextra -Wno-unused-parameter -c "$ROOT/src/core/applog.c" -o "$B/applog.o"
cc $F -std=c11 -D_DARWIN_C_SOURCE -w -c "$ROOT/src/core/logseal.c" -o "$B/logseal.o"
cc $F -fobjc-arc -Wall -Wextra -c "$ROOT/src/phone/ios/ios_crash.m" -o "$B/ios_crash.o"
cc $F -fobjc-arc -c "$ROOT/tests/ioscrash/test_objc.m" -o "$B/test_objc.o"
cc $F -std=c11 -D_DARWIN_C_SOURCE -Wall -Wno-unused-function -c "$ROOT/tests/ioscrash/test.c" -o "$B/test.o"
cc -o "$B/StremioOrigin" "$B"/*.o -framework Foundation -lz   # (named as the app: its map line and signature say StremioOrigin)
"$B/StremioOrigin" | tee "$B/out.txt"
# each signature named from the program's own symbols: the function that crashed (or threw)
fails=0; i=0; for want in crash_here trap_here throw_objc; do i=$((i + 1))
  s=$(grep '^SIG ' "$B/out.txt" | sed -n "${i}p" | cut -d' ' -f2); off=${s#StremioOrigin+}
  got=$(atos -o "$B/StremioOrigin" -l 0x100000000 $(printf '0x%x' $((0x100000000 + off))) 2>/dev/null || true)
  if [[ "$got" == $want* ]]; then echo "ok   $s is $got"; else echo "FAIL $s is \"$got\", not $want"; fails=$((fails + 1)); fi; done
[ $fails = 0 ] && grep -q '^all ok' "$B/out.txt"
