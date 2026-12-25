#!/usr/bin/env bash
# OUSWISFLIX: builds the iPhone and iPad install file (.ipa, NOT signed: the owner signs it himself) on a Mac build
# machine (GitHub Actions, macos-15), from nothing:
#   - lays out the private build folder ($ORIGIN_BUILD) that the original scripts expect (SDK, sources, video engine, keys)
#   - builds the libraries (tools/ios/build-deps.sh), the app (tools/ios/build.sh) and packs it (tools/ios/ipa.sh)
#   - the parts that are not needed to start the app (torrent engine, downloader, Dolby Vision, sound converter and seek
#     previews) are tried one by one: one that fails is left out, said in dist/parts.txt, and the build goes on
# Usage: tools/ouswisflix/ci-build-ios.sh            Output: dist/OUSWISFLIX.ipa, dist/parts.txt
# Environment (optional): TMDB_API_KEY, TRAKT_CLIENT_ID, FANART_API_KEY, GEMINI_API_KEY, SUBDL_API_KEY, SUBSOURCE_API_KEY (keys built into the app), SB_EXTRA_CFLAGS (the build's number)
# Never here: a crash relay address (crash and device reports are off for good) or the source project's account secret.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
export ORIGIN_BUILD="${ORIGIN_BUILD:-$HOME/origin-build}"; PRIV="$ORIGIN_BUILD"; IOSB="$PRIV/ios"
mkdir -p "$PRIV/src" "$PRIV/mac" "$IOSB/sdk" "$ROOT/dist"
PARTS="$ROOT/dist/parts.txt"; : > "$PARTS"
say() { echo; echo "==== $*"; }
part() { echo "$1: $2" >> "$PARTS"; echo "== $1: $2"; }

fetch() { # url file sha256 (every download pinned by its checksum)
  [ -f "$2" ] || curl -fsSL --retry 3 -o "$2" "$1"
  got=$(shasum -a 256 "$2" | cut -c1-64); echo "$(basename "$2"): $got"
  [ "$got" = "$3" ] || { echo "error: checksum of $2 is $got, expected $3" >&2; rm -f "$2"; exit 1; }
}

# ---- tools ----------------------------------------------------------------------------------------------
say "tools"
command -v ninja >/dev/null || brew install ninja >/dev/null
command -v cmake >/dev/null || brew install cmake >/dev/null
xcodebuild -version | head -2
SDKP="$(xcrun --sdk iphoneos --show-sdk-path)"; echo "iPhone SDK: $SDKP ($(xcrun --sdk iphoneos --show-sdk-version))"
ln -sfn "$SDKP" "$IOSB/sdk/iPhoneOS.sdk"

# ---- sources the dependency build unpacks (the same pins as the TV app's build) --------------------------------
say "sources"
fetch https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.2/mbedtls-3.6.2.tar.bz2 "$PRIV/src/mbedtls-3.6.2.tar.bz2" 8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca
fetch https://curl.se/download/curl-8.11.1.tar.xz "$PRIV/src/curl-8.11.1.tar.xz" c7ca7db48b0909743eaef34250da02c19bc61d4f1dcedd6603f109409536ab56
if [ ! -f "$PRIV/mac/SDL2-2.30.12/CMakeLists.txt" ]; then
  fetch https://github.com/libsdl-org/SDL/releases/download/release-2.30.12/SDL2-2.30.12.tar.gz "$PRIV/src/SDL2-2.30.12.tar.gz" ac356ea55e8b9dd0b2d1fa27da40ef7e238267ccf9324704850d5d47375b48ea
  tar -xzf "$PRIV/src/SDL2-2.30.12.tar.gz" -C "$PRIV/mac"
fi

# ---- the video engine (MobileVLCKit, LGPL-2.1+): the binary package its CocoaPods entry names ---------------------
say "video engine"
VLCVER="${VLCKIT_VERSION:-3.6.0}"
if [ -z "$(find "$IOSB/vlckit" -type d -name 'MobileVLCKit.xcframework' 2>/dev/null | head -1)" ]; then
  SPEC="https://raw.githubusercontent.com/CocoaPods/Specs/master/Specs/b/f/7/MobileVLCKit/$VLCVER/MobileVLCKit.podspec.json"
  URL="$(curl -fsSL --retry 3 "$SPEC" | python3 -c 'import json,sys; print(json.load(sys.stdin)["source"]["http"])')"
  echo "MobileVLCKit $VLCVER: $URL"
  rm -rf "$IOSB/vlckit"; mkdir -p "$IOSB/vlckit"; curl -fsSL --retry 3 -o "$PRIV/src/vlckit.tar.xz" "$URL"
  echo "vlckit: $(shasum -a 256 "$PRIV/src/vlckit.tar.xz" | cut -c1-64)"
  tar -xJf "$PRIV/src/vlckit.tar.xz" -C "$IOSB/vlckit"; rm -f "$PRIV/src/vlckit.tar.xz"
fi
XCF="$(find "$IOSB/vlckit" -type d -name 'MobileVLCKit.xcframework' | head -1)"
VLCKIT="$(ls -d "$XCF"/ios-arm64* 2>/dev/null | grep -v simulator | head -1)"   # (the device slice: ios-arm64_armv7_armv7s)
[ -n "$VLCKIT" ] && [ -d "$VLCKIT/MobileVLCKit.framework" ] || { echo "error: no device slice of MobileVLCKit.xcframework" >&2; find "$IOSB/vlckit" -maxdepth 3; exit 1; }
export VLCKIT; echo "video engine: $VLCKIT"

# ---- the keys file (never committed): only the optional TMDB / Trakt keys; no CRASH_URL, no account secret -------
{ for k in TRAKT_CLIENT_ID TMDB_API_KEY FANART_API_KEY GEMINI_API_KEY SUBDL_API_KEY SUBSOURCE_API_KEY GROQ_API_KEY OPENROUTER_API_KEY TORRENT_PIN; do v="${!k:-}"; [ -n "$v" ] && echo "$k=$v"; done; true; } > "$PRIV/keys.env" # (OUSWISFLIX: the TV app's keys, by the same names)

# ---- the libraries the app cannot start without ----------------------------------------------------------------
say "libraries: TLS, curl, SDL"
bash "$ROOT/tools/ios/build-deps.sh" mbedtls curl sdl

# ---- the optional parts, one by one --------------------------------------------------------------------------
if [ "${SB_ENGINE:-1}" = 1 ]; then say "torrent engine"
  EW="$PRIV/engine"; DEPS="$EW/deps"; mkdir -p "$DEPS"
  ok=1
  { [ -d "$EW/src/.git" ] || git clone -q https://github.com/NuvioMedia/nuvio-engine "$EW/src"; } || ok=0
  if [ $ok = 1 ] && [ ! -f "$DEPS/nuvio_boost-src/boost/version.hpp" ]; then
    curl -fsSL --retry 3 -o "$DEPS/boost.tar.bz2" https://archives.boost.io/release/1.86.0/source/boost_1_86_0.tar.bz2 \
      && echo "1bed88e40401b2cb7a1f76d4bab499e352fa4d0c5f31c0dbae64e24d34d7513b  $DEPS/boost.tar.bz2" | shasum -a 256 -c - \
      && rm -rf "$DEPS/nuvio_boost-src" && mkdir -p "$DEPS/nuvio_boost-src" && tar -xjf "$DEPS/boost.tar.bz2" -C "$DEPS/nuvio_boost-src" --strip-components 1 && rm -f "$DEPS/boost.tar.bz2" || ok=0
  fi
  if [ $ok = 1 ] && [ ! -d "$DEPS/nuvio_libtorrent-src/.git" ]; then
    { git clone -q https://github.com/arvidn/libtorrent.git "$DEPS/nuvio_libtorrent-src" && git -C "$DEPS/nuvio_libtorrent-src" checkout -q 740a0b9aeabe00e762cc0efe4a0f27593db2550b \
      && git -C "$DEPS/nuvio_libtorrent-src" submodule update -q --init deps/try_signal; } || ok=0
  fi
  if [ $ok = 1 ] && bash "$ROOT/tools/ios/build-deps.sh" engine; then part engine built; else part engine "FAILED: left out (torrents will not play; direct and debrid links do)"; fi
fi

if [ "${SB_DL:-1}" = 1 ]; then say "downloader"
  GS="$PRIV/gopeed/src"; ok=1
  { [ -d "$GS/.git" ] || git clone -q https://github.com/GopeedLab/gopeed.git "$GS"; } || ok=0
  [ $ok = 1 ] && { git -C "$GS" checkout -q --detach e0951de270dee2703bb5bea0e81832c7e701aeef 2>/dev/null || { git -C "$GS" fetch -q origin && git -C "$GS" checkout -q --detach e0951de270dee2703bb5bea0e81832c7e701aeef; }; } || ok=0
  if [ $ok = 1 ] && command -v go >/dev/null && GO="$(command -v go)" bash "$ROOT/tools/ios/build-deps.sh" dl; then part downloader built; else part downloader "FAILED: left out (downloads of direct links)"; fi
fi

if [ "${SB_DOVI:-1}" = 1 ]; then say "Dolby Vision converter"
  [ -x "$HOME/.cargo/bin/cargo" ] || { curl -fsSL --retry 3 https://sh.rustup.rs | sh -s -- -y --profile minimal >/dev/null 2>&1 || true; }   # (Rust, for the converter: not on every build machine)
  if [ -x "$HOME/.cargo/bin/rustup" ]; then "$HOME/.cargo/bin/rustup" target add aarch64-apple-ios >/dev/null 2>&1 || true; fi
  if [ -x "$HOME/.cargo/bin/cargo" ] && bash "$ROOT/tools/ios/build-deps.sh" dovi; then part dovi built; else part dovi "FAILED: left out (Dolby Vision profile 7 plays as HDR10)"; fi
fi

if [ "${SB_FFMPEG:-1}" = 1 ]; then say "sound converter and seek previews"
  mkdir -p "$PRIV/ffmpeg"; ok=1
  if [ ! -f "$PRIV/ffmpeg/ffmpeg-7.1.1/configure" ]; then
    fetch https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz "$PRIV/src/ffmpeg-7.1.1.tar.xz" 733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1 && tar -xJf "$PRIV/src/ffmpeg-7.1.1.tar.xz" -C "$PRIV/ffmpeg" || ok=0
  fi
  if [ $ok = 1 ] && bash "$ROOT/tools/ios/build-deps.sh" prev; then part converter built; else part converter "FAILED: left out (DTS and TrueHD sound, picture subtitles, seek previews)"; fi
fi

# ---- the app, and its install file -----------------------------------------------------------------------------
say "app"
bash "$ROOT/tools/ios/build.sh"
say "install file"
bash "$ROOT/tools/ios/ipa.sh"
IPA="$(ls -t "$ROOT"/dist/stremio-origin-ios-*.ipa | head -1)"; cp "$IPA" "$ROOT/dist/OUSWISFLIX.ipa"
echo; echo "==== parts"; cat "$PARTS"
ls -l "$ROOT/dist/OUSWISFLIX.ipa"
