#!/bin/bash
# tests/lanfile/e2e.sh : a download cast from the phone's Mac preview (tools/phone/build.sh mac first) to a stand-in TV
# (fake_tv.py, the TV's cast receiver's messages): the real cast code (src/phone/cast.c) and file server
# (src/phone/lanfile.c) on this Mac's Wi-Fi address. The preview runs hidden from an empty HOME (signed out: no account,
# nothing synced) and asks nothing else on the network (SB_CASTFILE: no TV search). The Mac's own libcurl has no
# WebSockets: CURLWS=<a folder with a libcurl.4.dylib that has them> (e.g. curl 8.11 built for macOS) is put first.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; BIN="$ROOT/build/phone-mac/stremioorigin-phone"; [ -x "$BIN" ] || { echo "build the Mac preview first"; exit 1; }
[ -n "${CURLWS:-}" ] && [ -f "$CURLWS/libcurl.4.dylib" ] || { echo "skip: CURLWS=<folder with a libcurl.4.dylib with WebSockets> (the Mac's own has none)"; exit 0; }
T=$(mktemp -d "${TMPDIR:-/tmp}/lancast.XXXXXX"); APP=""; TV=""
cleanup() { [ -n "$APP" ] && kill "$APP" 2>/dev/null; [ -n "$TV" ] && kill "$TV" 2>/dev/null; wait 2>/dev/null; rm -rf "$T"; }; trap cleanup EXIT
IP=$(ipconfig getifaddr en0 2>/dev/null || ipconfig getifaddr en1 2>/dev/null); [ -n "$IP" ] || { echo "skip: this Mac has no Wi-Fi address"; exit 0; }
PORT=18765; FILM="$T/Show S01E02.mkv"; head -c 8000000 /dev/urandom > "$FILM"; mkdir -p "$T/home"
python3 -I "$ROOT/tests/lanfile/fake_tv.py" "$IP" $PORT "$FILM" tt0000002 > "$T/tv.log" 2>&1 & TV=$!
perl -e 'select(undef,undef,undef,0.5)'
(cd "$ROOT" && exec env DYLD_LIBRARY_PATH="$CURLWS" HOME="$T/home" SB_WINDOW=430x932 SB_DENSITY=2 SB_NO_WHOS=1 SB_CASTFILE="$IP|$PORT|$FILM|series|tt0000002|tt0000002:1:2|30" "$BIN" > "$T/app.log" 2>&1) & APP=$!
wait "$TV"; R=$?; TV=""
kill "$APP" 2>/dev/null; wait "$APP" 2>/dev/null; APP=""
cat "$T/tv.log"; echo "--- the phone's log (cast and server lines)"; grep -E "^\[cast\]|^\[lan\]" "$T/app.log" | head -40
if pgrep -f build/phone-mac/stremioorigin-phone >/dev/null; then echo "a preview still runs"; R=1; fi
exit $R
