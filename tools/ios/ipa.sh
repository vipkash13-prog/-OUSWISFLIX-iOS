#!/bin/bash
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
# Packs the iPhone and iPad app: build/ios/StremioOrigin (tools/ios/build.sh) -> dist/stremio-origin-ios-<version>.ipa
# The package is not signed: the tool that installs it (Sideloadly, AltStore, SideStore, TrollStore...) signs it with
# the user's own Apple ID as it puts it on the device. No Xcode: the icons and launch pictures are plain files.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; PRIV="${ORIGIN_BUILD:-$HOME/origin-build}"; IOSB="$PRIV/ios"
B="$ROOT/build/ios"; MIN="${IOS_MIN:-15.0}"
VLC="${VLCKIT:-$IOSB/vlckit/MobileVLCKit-binary/MobileVLCKit.xcframework/ios-arm64_armv7_armv7s}/MobileVLCKit.framework"
[ -f "$B/StremioOrigin" ] || { echo "build first: tools/ios/build.sh"; exit 1; }
VER="$(sed -n 's/.*"version" *: *"\([^"]*\)".*/\1/p' "$ROOT/ios/appinfo.json" | head -1)"; IFS=. read -r X Y Z <<< "$VER"; BUILD=$((X * 10000 + Y * 100 + Z))
ART="$B/art"; [ -f "$ART/launchimages.plistpart" ] && [ "$ART/launchimages.plistpart" -nt "$ROOT/tools/ios/make-icons.py" ] || python3 "$ROOT/tools/ios/make-icons.py" "$ART"
P="$B/pkg"; APP="$P/Payload/StremioOrigin.app"; rm -rf "$P"; mkdir -p "$APP/Frameworks"
cp "$B/StremioOrigin" "$APP/StremioOrigin"; chmod 755 "$APP/StremioOrigin"; printf 'APPL????' > "$APP/PkgInfo"
python3 - "$ROOT/ios/Info.plist" "$APP/Info.plist" "$VER" "$BUILD" "$MIN" "$ART/launchimages.plistpart" <<'PY'
import sys, plistlib
src, dst, ver, build, minos, part = sys.argv[1:7]
s = open(src).read().replace('@VERSION@', ver).replace('@BUILD@', build).replace('@MINOS@', minos).replace('@LAUNCHIMAGES@', open(part).read())
plistlib.dump(plistlib.loads(s.encode()), open(dst, 'wb'), fmt=plistlib.FMT_BINARY)
PY
python3 - "$ROOT/ios/infoplist-strings.json" "$APP" <<'PY'   # Info.plist's words (the local network question) in each language: <lproj>.lproj/InfoPlist.strings
import sys, json, os, plistlib
src, app = sys.argv[1:3]; per = {}
for key, langs in json.load(open(src)).items():
    if key.startswith('_'): continue
    for lp, text in langs.items(): per.setdefault(lp, {})[key] = text
for lp, d in per.items():
    os.makedirs(os.path.join(app, lp + '.lproj'), exist_ok=True); plistlib.dump(d, open(os.path.join(app, lp + '.lproj', 'InfoPlist.strings'), 'wb'), fmt=plistlib.FMT_BINARY)
PY
cp "$ROOT/ios/appinfo.json" "$APP/appinfo.json"                       # the version the app reads (core/update.c: beside its assets)
cp -R "$ROOT/assets" "$APP/assets"; rm -f "$APP/assets/.DS_Store"     # fonts, dictionaries, icons: read where they are
cp "$ART"/AppIcon*.png "$ART"/LaunchMark*.png "$ART"/Default-*.png "$ART/splash_mark.png" "$APP/"
# the video engine, the 64-bit part only
mkdir -p "$APP/Frameworks/MobileVLCKit.framework"; cp "$VLC/Info.plist" "$APP/Frameworks/MobileVLCKit.framework/"
if lipo -info "$VLC/MobileVLCKit" | grep -q "Non-fat"; then cp "$VLC/MobileVLCKit" "$APP/Frameworks/MobileVLCKit.framework/MobileVLCKit"; else lipo "$VLC/MobileVLCKit" -thin arm64 -output "$APP/Frameworks/MobileVLCKit.framework/MobileVLCKit"; fi
[ -f "$(dirname "$VLC")/../COPYING.txt" ] && cp "$(dirname "$VLC")/../COPYING.txt" "$APP/Frameworks/MobileVLCKit.framework/COPYING.txt" || true
# the torrent engine, when built (tools/ios/build-deps.sh engine)
[ -f "$IOSB/deps/lib/sbengine.framework/sbengine" ] && cp -R "$IOSB/deps/lib/sbengine.framework" "$APP/Frameworks/" || echo "   (packed without the torrent engine)"
mkdir -p "$ROOT/dist"; OUT="$ROOT/dist/stremio-origin-ios-$VER.ipa"; rm -f "$OUT"; (cd "$P" && zip -qry "$OUT" Payload)
# the unstripped program, kept by build: a crash's addresses are named from it
mkdir -p "$ROOT/dist/dbg/ios"; cp "$B/StremioOrigin.dbg" "$ROOT/dist/dbg/ios/StremioOrigin-$VER.dbg" 2>/dev/null || true
# the packed program's build id, and its dSYM kept under it (tools/ios/keepsym.sh) with the very same UUID
U="$(dwarfdump --uuid "$APP/StremioOrigin" | awk '$3 == "(arm64)" {print $2; exit}')"; ID="$(printf '%s' "$U" | tr -d - | tr 'A-F' 'a-f' | cut -c1-12)"
DW="$PRIV/symbols/ios/$ID/StremioOrigin.dSYM/Contents/Resources/DWARF/StremioOrigin"
if [ -n "$U" ] && [ -f "$DW" ] && [ "$(dwarfdump --uuid "$DW" | awk '$3 == "(arm64)" {print $2; exit}')" = "$U" ]; then echo "== build id $ID: dSYM kept (symbols/ios/$ID)"; else echo "== build id ${ID:-?}: NO dSYM kept for it (its crashes give addresses only)"; fi
ls -l "$OUT" | awk '{printf "%s  %.1f MB\n", $NF, $5/1048576}'; shasum -a 256 "$OUT" | cut -c1-64
