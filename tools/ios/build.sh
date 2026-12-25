#!/bin/bash
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
# Builds the iPhone and iPad app's program (arm64):
#   tools/ios/build.sh            -> build/ios/StremioOrigin      (tools/ios/sdk.py and tools/ios/build-deps.sh first)
#   CHECK=1 tools/ios/build.sh    -> compiles everything against the Mac's own SDK and lists what is still missing
#                                    (no iPhone SDK needed: finds compile errors early; nothing is linked)
# The same sources as the Android phone app (src/core, src/ui, src/screens, src/main.c, src/phone) with the iOS
# layer in src/phone/ios in place of src/phone/android. Packing: tools/ios/ipa.sh.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; TP="$ROOT/third_party"
PRIV="${ORIGIN_BUILD:-$HOME/origin-build}"; IOSB="$PRIV/ios"; D="$IOSB/deps"
MIN="${IOS_MIN:-15.0}"; CHECK="${CHECK:-}"
SDK="${IOS_SDK:-$IOSB/sdk/iPhoneOS.sdk}"
VLC="${VLCKIT:-$IOSB/vlckit/MobileVLCKit-binary/MobileVLCKit.xcframework/ios-arm64_armv7_armv7s}"
B="$ROOT/build/ios${CHECK:+-check}"; mkdir -p "$B/tp/ass" "$B/obj"
OPT="-O2 -gline-tables-only -fno-strict-aliasing -ffunction-sections -fdata-sections -ffile-prefix-map=$ROOT=/app -ffile-prefix-map=$PRIV=/deps"
if [ -n "$CHECK" ]; then MSDK="$(xcrun --show-sdk-path 2>/dev/null || echo /Library/Developer/CommandLineTools/SDKs/MacOSX.sdk)"
  TGT="-target arm64-apple-ios$MIN -isysroot $MSDK -Wno-incompatible-sysroot"
  TGTM="-target arm64-apple-ios14.0-macabi -isysroot $MSDK -iframework $MSDK/System/iOSSupport/System/Library/Frameworks -fsyntax-only"   # (the Mac's SDK has UIKit only as Mac Catalyst: enough to check the Objective-C)
  # stand-ins for what the Mac's SDK lacks: "this is an iPhone" for the C sources, and the OpenGL ES 2 headers (Khronos's own, from the Android NDK)
  CHK="$B/chk/include"; CHKGL="$B/chk/gl"; mkdir -p "$CHK" "$CHKGL/OpenGLES/ES2"; NDKINC="${NDK:-$PRIV/android/sdk/ndk/27.2.12479018}/toolchains/llvm/prebuilt/darwin-x86_64/sysroot/usr/include"
  [ -f "$CHKGL/KHR/khrplatform.h" ] || { mkdir -p "$CHKGL/KHR" "$CHKGL/GLES2"; cp "$NDKINC/KHR/khrplatform.h" "$CHKGL/KHR/"; cp "$NDKINC"/GLES2/*.h "$CHKGL/GLES2/"; mv "$CHKGL/GLES2/gl2.h" "$CHKGL/OpenGLES/ES2/gl.h"; mv "$CHKGL/GLES2/gl2ext.h" "$CHKGL/OpenGLES/ES2/glext.h"; sed -i '' 's|<GLES2/gl2platform.h>|"../../GLES2/gl2platform.h"|' "$CHKGL/OpenGLES/ES2/gl.h"; }
  cat > "$CHK/TargetConditionals.h" <<'TC'
#ifndef __TARGETCONDITIONALS__
#define __TARGETCONDITIONALS__
#define TARGET_OS_MAC 1
#define TARGET_OS_OSX 0
#define TARGET_OS_IPHONE 1
#define TARGET_OS_IOS 1
#define TARGET_OS_TV 0
#define TARGET_OS_WATCH 0
#define TARGET_OS_VISION 0
#define TARGET_OS_BRIDGE 0
#define TARGET_OS_MACCATALYST 0
#define TARGET_OS_UIKITFORMAC 0
#define TARGET_OS_SIMULATOR 0
#define TARGET_OS_EMBEDDED 1
#define TARGET_OS_NANO 0
#define TARGET_OS_DRIVERKIT 0
#define TARGET_OS_WIN32 0
#define TARGET_OS_WINDOWS 0
#define TARGET_OS_UNIX 0
#define TARGET_OS_LINUX 0
#define TARGET_IPHONE_SIMULATOR 0
#define TARGET_CPU_ARM64 1
#define TARGET_CPU_ARM 0
#define TARGET_CPU_X86 0
#define TARGET_CPU_X86_64 0
#define TARGET_CPU_PPC 0
#define TARGET_CPU_PPC64 0
#define TARGET_RT_MAC_CFM 0
#define TARGET_RT_MAC_MACHO 1
#define TARGET_RT_LITTLE_ENDIAN 1
#define TARGET_RT_BIG_ENDIAN 0
#define TARGET_RT_64_BIT 1
#endif
TC
  CHKINC="-I$CHK -I$CHKGL"; CHKINCM="-I$CHKGL"   # (the Objective-C is checked as Mac Catalyst: the SDK's own word on what it is)
else [ -d "$SDK" ] || { echo "no iPhone SDK at $SDK: run tools/ios/sdk.py <Xcode_15.x.xip> first (or CHECK=1 to compile-check without it)"; exit 1; }
  TGT="-target arm64-apple-ios$MIN -isysroot $SDK"; TGTM="$TGT"; CHKINC=""; CHKINCM=""; fi
CC="cc $TGT"; CXX="c++ $TGT"; AR=ar
grep -q "SDL_GetPerformanceCounter(); if (pc0) dt" "$ROOT/src/main.c" || { echo "src/main.c: the phone's real-time frame clock (#ifdef SB_PHONE before the 60 Hz snap) is missing"; exit 1; }
GITREV=$(git -C "$ROOT" rev-parse --short=10 HEAD 2>/dev/null || echo unknown)$(git -C "$ROOT" diff --quiet HEAD -- src 2>/dev/null || echo "+$(git -C "$ROOT" diff HEAD -- src | shasum | cut -c1-6)")
VER="$(sed -n 's/.*"version" *: *"\([^"]*\)".*/\1/p' "$ROOT/ios/appinfo.json" | head -1)"
DEFS="-DSB_GITREV=\"$GITREV\" -DSB_PHONE=1 -DSB_IOS=1 -DSB_APP_ID=\"io.ouswis.flix.ios\" -DSB_VERSION=\"$VER\" -DSB_GH_OWNER=\"vipkash13-prog\" -DSB_REPO=\"-OUSWISFLIX-iOS\" -DSB_PKG_PREFIX=\"OUSWISFLIX-ios-\" -DSB_PKG_SUFFIX=\".ipa\""   # OUSWISFLIX: its own id, and its own releases for updates
DEFS="$DEFS ${SB_EXTRA_CFLAGS:-}"   # OUSWISFLIX: the build machine adds the test build's number (-DSB_BUILD_NO=...)
[ "${SB_RELEASE:-0}" = 1 ] && DEFS="$DEFS -DSB_RELEASE=1"   # (a release: no development launch switches such as devPlay)
INC="-I$B $CHKINC -I$ROOT/src/phone/ios/include -I$D/include -I$ROOT/src -I$TP/freetype/include -I$TP/harfbuzz/src -I$TP/fribidi/lib -I$TP/config/fribidi -I$TP/cjson -I$TP/stb -I$TP/qrcodegen -I$TP/webp -I$TP/crypto -I$TP/libass"
CFLAGS="$OPT -std=c11 -D_GNU_SOURCE -D_DARWIN_C_SOURCE $DEFS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -include $ROOT/src/phone/ios/dlshim.h $INC"

# ---- built-in keys (as tools/phone/build.sh: from the private keys file, scrambled, never committed) ----
KEYS="${KEYS:-$PRIV/keys.env}"
python3 - "$KEYS" "$B/sbkeys.h" <<'PY'
import os, sys, hashlib
src, out = sys.argv[1], sys.argv[2]; kv = {}
if os.path.isfile(src):
    for ln in open(src):
        ln = ln.strip()
        if ln and not ln.startswith('#') and '=' in ln: k, v = ln.split('=', 1); kv[k.strip()] = v.strip().strip('"\'')
def arr(name):
    v = kv.get(name, '').encode(); pad = hashlib.sha256(b'sb:' + name.encode()).digest()
    return 'static const unsigned char SBK_%s[] = { %s0 }, SBK_%s_PAD[32] = { %s };\n#define SBK_%s_LEN %d\n' % (name, ''.join('%d,' % (c ^ pad[i % 32]) for i, c in enumerate(v)), name, ','.join(str(x) for x in pad), name, len(v))
body = '/* made by tools/build.sh from the private keys file: never commit */\n' + arr('TRAKT_CLIENT_ID') + arr('TMDB_API_KEY') + arr('FANART_API_KEY') + arr('GEMINI_API_KEY') + arr('SUBDL_API_KEY') + arr('SUBSOURCE_API_KEY') + arr('GROQ_API_KEY') + arr('OPENROUTER_API_KEY') # (OUSWISFLIX: the same keys as the TV app's)
body += '#define SB_GEMINI_BASE "https://generativelanguage.googleapis.com"\n'
# OUSWISFLIX: the torrent lock's code (TORRENT_PIN, 6 digits), as the TV app's: only its salted PBKDF2-HMAC-SHA256 hash
# goes in, never the code (core/tpin.c checks against it). No code (or not 6 digits): no lock. The preview's own test
# code (SB_TPIN_TESTBUILD=1: never the owner's) in a header of its own, only in the preview's build
tp = kv.get('TORRENT_PIN', '')
tsalt = hashlib.sha256(b'ouswisflix-torrent-pin-v1').digest()[:16]; titer = 120000
if tp and not (len(tp) == 6 and tp.isdigit()): print('== warning: TORRENT_PIN is not 6 digits: no torrent lock in this build'); tp = ''
th = hashlib.pbkdf2_hmac('sha256', tp.encode(), tsalt, titer) if tp else bytes(32)
body += '#define SB_TPIN_ON %d\n#define SB_TPIN_ITER %du\nstatic const unsigned char SB_TPIN_SALT[16] = { %s }, SB_TPIN_HASH[32] = { %s };\n' % (1 if tp else 0, titer, ','.join(str(x) for x in tsalt), ','.join(str(x) for x in th))
out3 = os.path.join(os.path.dirname(out), 'sbtpin.h')
body3 = '#define SB_TPIN_TESTBUILD 1\nstatic const unsigned char SB_TPIN_TEST_HASH[32] = { %s };\n' % ','.join(str(x) for x in hashlib.pbkdf2_hmac('sha256', b'583027', tsalt, titer)) if os.environ.get('SB_TPIN_TESTBUILD') == '1' else '#define SB_TPIN_TESTBUILD 0\n'
if not os.path.isfile(out3) or open(out3).read() != body3: open(out3, 'w').write(body3)
print('== torrent lock: %s' % ('on (only its hash built in)' if tp else 'off (no TORRENT_PIN)') + (', the preview\'s own test code built in' if os.environ.get('SB_TPIN_TESTBUILD') == '1' else ''))
# the crash relay's address (tools/crashrelay): only in a build asked to send (SB_IOS_CRASH=1: CRASH_URL from the keys
# file; or $SB_CRASH_URL), never by default: no build that sends goes on a device until the owner says so (SHARE 38)
crash = ''   # OUSWISFLIX: crash and device reports off for good: no relay address in any build
if crash and not ((crash.startswith('https://') or crash.startswith('http://127.0.0.1:')) and all(c.isalnum() or c in ':/.-_' for c in crash)): crash = ''
body += '#define SB_CRASH_URL "%s"\n' % crash
if not os.path.isfile(out) or open(out).read() != body: open(out, 'w').write(body)
print('== crash reports: %s' % ('ON (this build sends)' if crash else 'off'))
print('== keys built in: %s' % (', '.join(n for n in ('TRAKT_CLIENT_ID', 'TMDB_API_KEY', 'FANART_API_KEY', 'GEMINI_API_KEY', 'SUBDL_API_KEY', 'SUBSOURCE_API_KEY', 'GROQ_API_KEY', 'OPENROUTER_API_KEY') if kv.get(n)) or 'none (%s)' % src))
# the account entries' secret (SBX_G1, SBX_G2...: one per generation): never whole in the binary. A table of 256
# bytes that look random, and per generation two index rows and a correction row: byte i of the secret is
# T[A[i]] ^ T[B[i]] ^ C[i] (core/sbx.c). The layout is drawn from the secrets themselves, so the header is the same
# for the same file. No SBX_G1: SBX_GEN 0, and the account entries are never read or written.
import hmac
gens = []
g = 1
while kv.get('SBX_G%d' % g): gens.append(bytes.fromhex(kv['SBX_G%d' % g])); g += 1
out2 = os.path.join(os.path.dirname(out), 'sbxk.h')
if gens:
    seed = hashlib.sha256(b''.join(gens)).digest(); ctr = [0]
    def stream(n):
        o = b''
        while len(o) < n: ctr[0] += 1; o += hmac.new(seed, b'L' + ctr[0].to_bytes(4, 'big'), hashlib.sha256).digest()
        return o[:n]
    T = stream(256); rows = []
    for s in gens:
        A = stream(32); B = stream(32); C = bytes(s[i] ^ T[A[i]] ^ T[B[i]] for i in range(32)); rows.append((A, B, C))
    L = lambda b: ','.join(str(x) for x in b)
    body2 = '/* made by tools/build.sh from the private keys file: never commit */\n#define SBX_GEN %d\nstatic const unsigned char SBX_T[256] = { %s };\n' % (len(gens), L(T))
    body2 += 'static const unsigned char SBX_R[%d][3][32] = { %s };\n' % (len(gens), ', '.join('{ { %s }, { %s }, { %s } }' % (L(a), L(b), L(c)) for a, b, c in rows))
else: body2 = '/* made by tools/build.sh: no account secret in the keys file */\n#define SBX_GEN 0\n'
if not os.path.isfile(out2) or open(out2).read() != body2: open(out2, 'w').write(body2)
print('== account entries: %s' % ('generation %d' % len(gens) if gens else 'off (no secret)'))
PY

# ---- third-party, once (as tools/phone/build.sh builds it) ----
if [ ! -f "$B/tp/libtp.a" ]; then echo "== third-party (ios)"; TPQ="-w $OPT"
  FT="-DFT2_BUILD_LIBRARY -DFT_CONFIG_MODULES_H=<ftmodule-sb.h> -I$TP/config -I$TP/freetype/include"
  for f in base/ftbase base/ftinit base/ftsystem base/ftdebug base/ftbitmap base/ftglyph base/ftmm base/ftbbox base/ftsynth base/ftstroke gzip/ftgzip truetype/truetype sfnt/sfnt smooth/smooth autofit/autofit psnames/psnames pshinter/pshinter cff/cff psaux/psaux; do
    $CC $TPQ $FT -c "$TP/freetype/src/$f.c" -o "$B/tp/ft_$(basename $f).o"; done
  $CXX -w $OPT -std=c++11 -fno-exceptions -fno-rtti -DHAVE_FREETYPE=1 -DHAVE_PTHREAD=1 -I$TP/freetype/include -I$TP/harfbuzz/src -c "$TP/harfbuzz/src/harfbuzz.cc" -o "$B/tp/harfbuzz.o"
  for f in "$TP"/fribidi/lib/fribidi*.c; do $CC $TPQ -DHAVE_CONFIG_H -I$TP/config/fribidi -I$TP/fribidi/lib -c "$f" -o "$B/tp/fb_$(basename "${f%.c}").o"; done
  $CC $TPQ -c "$TP/cjson/cJSON.c" -o "$B/tp/cJSON.o"; $CC $TPQ -c "$TP/qrcodegen/qrcodegen.c" -o "$B/tp/qrcodegen.o"
  for f in "$TP"/webp/src/dec/*.c "$TP"/webp/src/dsp/*.c "$TP"/webp/src/utils/*.c; do case "$(basename "$f")" in *enc*|*writer*|*quant_levels_utils*|*_sse*|*_msa*|*_mips*) continue;; esac
    $CC $TPQ -DWEBP_REDUCE_CSP -I$TP/webp -c "$f" -o "$B/tp/webp_$(basename "${f%.c}").o"; done
  $AR rcs "$B/tp/libtp.a" "$B"/tp/*.o; fi
if [ ! -f "$B/tp/libass.a" ]; then echo "== libass (ios)"
  for f in "$TP"/libass/libass/*.c "$TP"/libass/libass/c/*.c; do $CC -w $OPT -std=gnu11 -DHAVE_CONFIG_H -I$TP/config/libass -I$TP/libass/libass -I$TP/freetype/include -I$TP/harfbuzz/src -I$TP/fribidi/lib -I$TP/config/fribidi -c "$f" -o "$B/tp/ass/$(basename "${f%.c}").o"; done
  $CC -w $OPT -DFT2_BUILD_LIBRARY -DFT_CONFIG_MODULES_H="<ftmodule-sb.h>" -I$TP/config -I$TP/freetype/include -c "$TP/freetype/src/base/fttype1.c" -o "$B/tp/ass/ft_fttype1.o"
  $AR rcs "$B/tp/libass.a" "$B"/tp/ass/*.o; fi

# ---- which of the big libraries are built (tools/ios/build-deps.sh): the ones missing answer "not there" at run time ----
HAVE=""; for l in sbprev:SB_HAVE_PREV sbdl:SB_HAVE_DL; do [ -f "$D/lib/lib${l%%:*}.a" ] && HAVE="$HAVE -D${l##*:}=1" || echo "   (no lib${l%%:*}.a yet: built without it)"; done
CFLAGS="$CFLAGS$HAVE"
[ "$(cat "$B/have.txt" 2>/dev/null)" = "$HAVE" ] || { rm -f "$B/obj/phone_ios_dlshim.c.o"; printf "%s" "$HAVE" > "$B/have.txt"; }   # (a library built or gone since: the table of names made again)
# ---- the app ----
echo "== app (ios${CHECK:+, check})"; OBJS=()
for f in "$TP"/crypto/*.c; do o="$B/tp/crypto_$(basename "${f%.c}").o"; [ -f "$o" ] && [ "$o" -nt "$f" ] || $CC -w $OPT -I$TP/crypto -c "$f" -o "$o"; OBJS+=("$o"); done
SCREENS=$(ls "$ROOT"/src/screens/*.c | grep -v -E '/(board|detail|cwmenu|lib|search|settings|login|livehub|whos|crashcard|pstudio|tasteoffer)\.c$')   # the phone has its own in their places
CORE=$(ls "$ROOT"/src/core/*.c | grep -v -E '/(castlink)\.c$')   # (the TV's cast receiver: a phone is never one)
PLATSRC=$(ls "$ROOT"/src/phone/ios/*.c "$ROOT"/src/phone/ios/*.m 2>/dev/null || true)
# the flags each file is built with (version, release, the defines): changed since the last build, every object again (dates alone kept 1.2.0 in a 1.2.1 build)
DEFS_NOW="$( { printf '%s' "$CFLAGS" | sed 's/-DSB_GITREV=[^ ]* //'; cat "$D/include/mbedtls/mbedtls_config.h" 2>/dev/null; } | shasum | cut -c1-40)"; # (and the TLS library's own settings: atv_ios.c reads its structures)
 [ "$(cat "$B/obj/.defs" 2>/dev/null)" = "$DEFS_NOW" ] || { rm -f "$B"/obj/*.o; mkdir -p "$B/obj"; echo "$DEFS_NOW" > "$B/obj/.defs"; echo "== build flags changed: every object built again"; }
for f in $CORE "$ROOT"/src/ui/*.c $SCREENS "$ROOT"/src/main.c "$ROOT"/src/phone/*.c $PLATSRC; do
  o="$B/obj/$(echo "${f#$ROOT/src/}" | tr / _).o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$f" = "$ROOT/src/core/applog.c" ] || [ -n "$(find "$ROOT/src" \( -name '*.h' -o -name '*.inc' \) -newer "$o" | head -1)" ] || [ "$B/sbkeys.h" -nt "$o" ] || [ "$B/sbxk.h" -nt "$o" ]; then
    case "$f" in
      *.m) MF="${CFLAGS/-std=c11/}"; [ -n "$CHECK" ] && MF="${MF/$CHKINC/$CHKINCM}"; cc $TGTM $MF -fobjc-arc -Wno-deprecated-declarations -F"$VLC" -I"$VLC/MobileVLCKit.framework/Headers" -c "$f" -o "$o"; [ -n "$CHECK" ] && touch "$o" ;;
      *) $CC $CFLAGS -c "$f" -o "$o" ;;
    esac
  fi; OBJS+=("$o"); done
if [ -n "$CHECK" ]; then   # what the C objects still ask for that none of them (nor the two bundled libraries) has: the iOS layer's list, plus the libraries of build-deps.sh
  COBJ=(); for o in "${OBJS[@]}"; do [ -s "$o" ] && COBJ+=("$o"); done
  nm -g -U "${COBJ[@]}" "$B/tp/libass.a" "$B/tp/libtp.a" 2>/dev/null | awk 'NF==3{print $3}' | sort -u > "$B/defined.txt"
  nm -g -u "${COBJ[@]}" "$B/tp/libass.a" "$B/tp/libtp.a" 2>/dev/null | awk 'NF==1 && $1 !~ /:$/{print $1}' | sort -u > "$B/wanted.txt"
  comm -23 "$B/wanted.txt" "$B/defined.txt" > "$B/missing.txt"; echo "== compiled; names asked for and not in the app's own objects: $B/missing.txt ($(wc -l < "$B/missing.txt" | tr -d ' '))"; exit 0; fi
[ -f "$D/lib/libcurl.a" ] || { echo "run tools/ios/build-deps.sh first"; exit 1; }
FW="-framework UIKit -framework Foundation -framework CoreGraphics -framework QuartzCore -framework OpenGLES -framework AVFoundation -framework AVKit -framework AudioToolbox -framework CoreAudio -framework CoreMedia -framework CoreVideo -framework VideoToolbox -framework CoreMotion  -framework GameController -framework Metal -framework CoreBluetooth -framework MediaPlayer -framework UserNotifications -framework Network -framework Security -framework SystemConfiguration -framework CoreServices -framework CoreText -framework CoreFoundation -framework MobileCoreServices"
LIBS="$D/lib/libSDL2.a $D/lib/libcurl.a $D/lib/libmbedtls.a $D/lib/libmbedx509.a $D/lib/libmbedcrypto.a"; for l in everest p256m; do [ -f "$D/lib/lib$l.a" ] && LIBS="$LIBS $D/lib/lib$l.a"; done
for l in sbprev sbdl; do [ -f "$D/lib/lib$l.a" ] && LIBS="$LIBS $D/lib/lib$l.a"; done
[ -f "$D/lib/libSDL2main.a" ] && LIBS="$LIBS $D/lib/libSDL2main.a"
[ -f "$D/lib/sbengine.framework/sbengine" ] || echo "   (no torrent engine yet: tools/ios/build-deps.sh engine)"
$CXX $OPT -fobjc-arc -fobjc-link-runtime -o "$B/StremioOrigin.dbg" "${OBJS[@]}" "$B/tp/libass.a" "$B/tp/libtp.a" $LIBS -F"$VLC" -framework MobileVLCKit $FW -weak_framework CoreHaptics -lz -liconv -lresolv -lc++ -Wl,-dead_strip -Wl,-rpath,@executable_path/Frameworks
# the build's id: the program's own UUID (LC_UUID: what atos and dwarfdump --uuid match) over SBBUILDID's dots
# (core/applog.c), so Share logs, a crash report (X-SB-Build) and its record name the build its addresses belong to
python3 - "$B/StremioOrigin.dbg" <<'PY'
import sys, struct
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
strip -x -o "$B/StremioOrigin" "$B/StremioOrigin.dbg"
# its dSYM (from the unstripped program: its debug map reads the objects), kept by build id where getlogs.js and
# crashlist.js name a crash's addresses (tools/ios/keepsym.sh); a build that sends crash reports never goes without one
bash "$ROOT/tools/ios/keepsym.sh" "$B/StremioOrigin.dbg" "$B/StremioOrigin" || { grep -q 'SB_CRASH_URL "[^"]' "$B/sbkeys.h" && { echo "a build that sends crash reports and no dSYM kept: stopped"; exit 1; }; echo "   (no dSYM kept for this build: its crashes give addresses only)"; }
ls -l "$B/StremioOrigin" | awk '{printf "%s  %.1f MB\n", $NF, $5/1048576}'
