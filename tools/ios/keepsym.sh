#!/bin/bash
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
# tools/ios/keepsym.sh <program> [shipped program]: the program's dSYM, kept by build id where getlogs.js and crashlist.js
# look for it: <private folder>/symbols/ios/<build id>/StremioOrigin.dSYM (the build id: the first 12 hex digits of the
# program's UUID, what a crash record's "version .. build <id>" line says). <program> is the linked one before any strip
# (its debug map points at the objects, still there). With a shipped program (the stripped one), its UUID must be the
# dSYM's. The torrent engine (no DWARF, a symbol table only) is kept once per UUID beside: symbols/ios/engine/<id>/sbengine.
# Only the newest 10 builds are kept (disk). Used by tools/ios/build.sh and tests/ioscrash/send.sh.
set -euo pipefail
P="${1:?usage: keepsym.sh <program> [shipped program]}"; SHIP="${2:-}"
PRIV="${ORIGIN_BUILD:-$HOME/origin-build}"; SYM="$PRIV/symbols/ios"; KEEP="${SB_SYM_KEEP:-10}"
uuid() { dwarfdump --uuid "$1" 2>/dev/null | awk '$3 == "(arm64)" {print $2; exit}'; }
U="$(uuid "$P")"; [ -n "$U" ] || { echo "   (keepsym: no arm64 UUID in $P: no dSYM kept)"; exit 1; }
ID="$(printf '%s' "$U" | tr -d - | tr 'A-F' 'a-f' | cut -c1-12)"
N="$(basename "$P" .dbg)"; DS="$(dirname "$P")/$N.dSYM"; rm -rf "$DS"; dsymutil "$P" -o "$DS" 2> "$P.dsymutil.txt" || { cat "$P.dsymutil.txt"; echo "   (keepsym: dsymutil failed)"; exit 1; }
# (a warning per object it could not read: a dSYM without those lines; said, not hidden)
grep -i -E "warning|error" "$P.dsymutil.txt" | head -3 | sed 's/^/   dsymutil: /' || true
DW="$DS/Contents/Resources/DWARF/$N"; [ -f "$DW" ] || mv "$DS/Contents/Resources/DWARF/$(basename "$P")" "$DW"   # (StremioOrigin.dSYM/.../DWARF/StremioOrigin, from StremioOrigin.dbg too)
[ "$(uuid "$DW")" = "$U" ] || { echo "   (keepsym: the dSYM's UUID is not the program's: not kept)"; exit 1; }
[ -z "$SHIP" ] || [ "$(uuid "$SHIP")" = "$U" ] || { echo "   (keepsym: the shipped program $(basename "$SHIP") is another build than its dSYM: not kept)"; exit 1; }
{ dwarfdump --debug-line "$DW" 2>/dev/null || true; } | grep -q -m1 'include_directories\|file_names' || { echo "   (keepsym: the dSYM has no line tables: built without -g?)"; exit 1; }
mkdir -p "$SYM/$ID"; rm -rf "$SYM/$ID/$N.dSYM"; cp -R "$DS" "$SYM/$ID/"; touch "$SYM/$ID"
# the torrent engine the app carries: once per UUID (it changes only when tools/ios/build-deps.sh engine runs)
EN="$PRIV/ios/deps/lib/sbengine.framework/sbengine"
if [ -f "$EN" ] && [ -z "${SB_SYM_NO_ENGINE:-}" ]; then EU="$(uuid "$EN")"; EI="$(printf '%s' "$EU" | tr -d - | tr 'A-F' 'a-f' | cut -c1-12)"
  [ -n "$EI" ] && [ ! -f "$SYM/engine/$EI/sbengine" ] && { mkdir -p "$SYM/engine/$EI"; cp "$EN" "$SYM/engine/$EI/sbengine"; echo "   engine symbols kept: engine/$EI"; } || true; fi
# the newest $KEEP builds stay (by when each was kept); older ones go
ls -1dt "$SYM"/*/ 2>/dev/null | grep -v '/engine/$' | tail -n +$((KEEP + 1)) | while IFS= read -r d; do rm -rf "$d"; echo "   pruned symbols/ios/$(basename "$d")"; done
echo "== symbols kept: symbols/ios/$ID ($(du -sh "$SYM/$ID" | cut -f1 | tr -d ' '), uuid $U)"
