#!/bin/bash
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
# Builds the libraries the iPhone and iPad app links, for arm64, into ~/origin-build/ios/deps (never the repo):
#   tools/ios/build-deps.sh                  -> sdl mbedtls curl engine dl   (what is already built is skipped)
#   tools/ios/build-deps.sh sdl|mbedtls|curl|engine|dl|prev ...   -> only those ("prev": the seek previews' decoders,
#                                               the owner's release decision, as SB_PREVIEW_LIB on Android)
#   FORCE=1 ...                              -> built again
# The same sources and options as the Android phone's (tools/phone/build-deps.sh, tools/build-engine.sh,
# tools/gopeed/build.sh, tools/phone/build-prev.sh): SDL2 2.30.12, curl 8.11.1 on mbedTLS 3.6.2 (WebSockets on, the plain
# resolver), the torrent engine, Gopeed's downloader, FFmpeg's H.264 and HEVC decoders. All static, linked into the
# app itself, except the torrent engine: a library of its own inside the app (its C++ runtime inside it, one name
# shown: sbe_get), as it is a .so of its own on Android.
# SDL is built from a copy with tools/ios/sdl-scenes.patch (its window in iPadOS's first window scene: multiple windows).
# Needs the iPhone SDK (tools/ios/sdk.py), cmake, ninja; go for "dl"; zig for "engine". One job at a time, a few
# threads: the Mac stays usable.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PRIV="${ORIGIN_BUILD:-$HOME/origin-build}"; IOSB="$PRIV/ios"; D="$IOSB/deps"; W="$IOSB/work"; MIN="${IOS_MIN:-12.0}"; J="${JOBS:-4}"
SDK="${IOS_SDK:-$IOSB/sdk/iPhoneOS.sdk}"; [ -d "$SDK" ] || { echo "no iPhone SDK at $SDK: run tools/ios/sdk.py <Xcode_15.x.xip> first"; exit 1; }
mkdir -p "$D/lib" "$D/include" "$W" "$IOSB/tc"
FL="-ffile-prefix-map=$PRIV=/deps -ffile-prefix-map=$ROOT=/app -ffile-prefix-map=$HOME=/src"   # no local paths in the libraries
# the compiler as one command (configure scripts and go want one)
printf '#!/bin/sh\nexec /usr/bin/clang -target arm64-apple-ios%s -isysroot "%s" "$@"\n' "$MIN" "$SDK" > "$IOSB/tc/cc"
printf '#!/bin/sh\nexec /usr/bin/clang++ -target arm64-apple-ios%s -isysroot "%s" "$@"\n' "$MIN" "$SDK" > "$IOSB/tc/c++"; chmod 755 "$IOSB/tc/cc" "$IOSB/tc/c++"
TC=(-G Ninja -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN" -DCMAKE_BUILD_TYPE=MinSizeRel
    -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCMAKE_FIND_ROOT_PATH="$D" -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_INSTALL_PREFIX="$D" -DCMAKE_MACOSX_BUNDLE=OFF
    -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_TRY_COMPILE_TARGET_TYPE=EXECUTABLE)
WANT=("$@"); [ ${#WANT[@]} -gt 0 ] || WANT=(sdl mbedtls curl engine dl dovi prev)
want() { for w in "${WANT[@]}"; do [ "$w" = "$1" ] && return 0; done; return 1; }
todo() { [ -n "${FORCE:-}" ] || [ ! -f "$1" ]; }

# thread-safe TLS: the app's network workers handshake in parallel and TLS 1.3's PSA key slots are process-wide; without
# mbedTLS's own locks they race (aborts and corruption in Android's 1.2.0 reports). A build without them is built again,
# and curl after it (its structures carry mbedTLS's)
MBT_OLD=0; grep -q '^#define MBEDTLS_THREADING_C' "$D/include/mbedtls/mbedtls_config.h" 2>/dev/null || MBT_OLD=1
if want mbedtls && { todo "$D/lib/libmbedtls.a" || [ $MBT_OLD = 1 ]; }; then echo "== mbedTLS (ios)"
  [ -d "$W/mbedtls" ] || { mkdir -p "$W/mbedtls"; tar -xjf "$PRIV/src/mbedtls-3.6.2.tar.bz2" -C "$W/mbedtls" --strip-components 1; }
  python3 "$W/mbedtls/scripts/config.py" -f "$W/mbedtls/include/mbedtls/mbedtls_config.h" set MBEDTLS_THREADING_C
  python3 "$W/mbedtls/scripts/config.py" -f "$W/mbedtls/include/mbedtls/mbedtls_config.h" set MBEDTLS_THREADING_PTHREAD
  rm -rf "$W/mbedtls-build"; cmake -S "$W/mbedtls" -B "$W/mbedtls-build" "${TC[@]}" -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DMBEDTLS_FATAL_WARNINGS=OFF -DCMAKE_C_FLAGS="$FL" >/dev/null
  cmake --build "$W/mbedtls-build" -j "$J" >/dev/null && cmake --install "$W/mbedtls-build" >/dev/null; fi

if want curl && { todo "$D/lib/libcurl.a" || [ $MBT_OLD = 1 ]; }; then echo "== curl (ios)"
  [ -f "$D/lib/libmbedtls.a" ] || { echo "mbedtls first"; exit 1; }
  [ -f "$W/curl/CMakeLists.txt" ] || { rm -rf "$W/curl"; mkdir -p "$W/curl"; tar -xJf "$PRIV/src/curl-8.11.1.tar.xz" -C "$W/curl" --strip-components 1; }
  rm -rf "$W/curl-build"; cmake -S "$W/curl" -B "$W/curl-build" "${TC[@]}" -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF \
    -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DCURL_USE_SECTRANSP=OFF -DMBEDTLS_INCLUDE_DIR="$D/include" -DMBEDTLS_LIBRARY="$D/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$D/lib/libmbedx509.a" -DMBEDCRYPTO_LIBRARY="$D/lib/libmbedcrypto.a" \
    -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_NGHTTP2=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_LIBIDN2=OFF -DUSE_APPLE_IDN=OFF -DCURL_DISABLE_LDAP=ON -DENABLE_WEBSOCKETS=ON -DENABLE_THREADED_RESOLVER=OFF \
    -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none -DCMAKE_C_FLAGS="$FL" >/dev/null
  cmake --build "$W/curl-build" -j "$J" >/dev/null && cmake --install "$W/curl-build" >/dev/null; fi

if want sdl && todo "$D/lib/libSDL2.a"; then echo "== SDL2 (ios)"
  # a copy of the source of its own with tools/ios/sdl-scenes.patch (the window in iPadOS's first window scene): the
  # shared source is the Mac's and Android's, never touched from here; the copy and the build go once installed
  SDLORIG="${SDLSRC:-$PRIV/mac/SDL2-2.30.12}"; SDLSRC="$W/sdl-src"; rm -rf "$SDLSRC" "$W/sdl-build"; mkdir -p "$SDLSRC"
  rsync -a --exclude /build --exclude /test --exclude /VisualC --exclude /VisualC-GDK --exclude /VisualC-WinRT --exclude /Xcode --exclude /Xcode-iOS --exclude /android-project --exclude /android-project-ant --exclude /docs --exclude /visualtest "$SDLORIG/" "$SDLSRC/"
  patch -s -p1 -d "$SDLSRC" < "$ROOT/tools/ios/sdl-scenes.patch" || { echo "tools/ios/sdl-scenes.patch did not apply to $SDLORIG"; exit 1; }
  cmake -S "$SDLSRC" -B "$W/sdl-build" "${TC[@]}" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_HIDAPI=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_SENSOR=OFF \
    -DCMAKE_C_FLAGS="$FL -fobjc-arc" -DCMAKE_OBJC_FLAGS="$FL -fobjc-arc" >/dev/null   # (no game pads, no sensors of SDL's own: the app reads the tilt itself)
  cmake --build "$W/sdl-build" -j "$J" >/dev/null && cmake --install "$W/sdl-build" >/dev/null; rm -rf "$SDLSRC" "$W/sdl-build"; fi

if want dl && todo "$D/lib/libsbdl.a"; then echo "== the downloader (ios)"   # Gopeed (GPL-3.0), as tools/gopeed/build.sh builds it, as an archive: iOS takes no Go shared library
  GOPEED_COMMIT=e0951de270dee2703bb5bea0e81832c7e701aeef; GW="${SB_GOPEED_DIR:-$PRIV/gopeed}"; GS="$GW/src"; GO="${GO:-/opt/homebrew/bin/go}"; HERE="$ROOT/tools/gopeed"
  [ -d "$GS/.git" ] || { echo "no Gopeed source at $GS (tools/gopeed/build.sh fetches it)"; exit 1; }
  [ "$(git -C "$GS" rev-parse HEAD)" = "$GOPEED_COMMIT" ] || { echo "Gopeed's source is not at the pinned commit"; exit 1; }
  mkdir -p "$GS/sbdl"; cp "$HERE/sbdl.go" "$HERE/sbdl_table.c" "$ROOT/src/phone/sbdl.h" "$GS/sbdl/"
  OV="$GW/overlay-ios"; rm -rf "$OV"; mkdir -p "$OV"; DL="$GS/pkg/download"
  sed -E -e '/engine\/webview"/d' -e '/WebViewProvider/d' -e '/internal\/protocol\/(bt|ed2k|hls)"/d' -e '/new\((hls|bt|ed2k)\.FetcherManager\)/d' "$DL/model.go" > "$OV/model.go"
  { echo '{"Replace":{'; for f in "$DL"/extension*.go "$DL"/extract.go "$DL"/extract_7z.go "$DL"/extract_rar.go "$DL"/extract_zip.go; do case "$f" in *_test.go) ;; *) echo "\"$f\":\"\"," ;; esac; done
    echo "\"$DL/model.go\":\"$OV/model.go\","; echo "\"$DL/zz_sbdl_stub.go\":\"$HERE/overlay/download_stub.go\""; echo '}}'; } > "$OV/overlay.json"
  (cd "$GS" && GOTOOLCHAIN=local CGO_ENABLED=1 GOOS=ios GOARCH=arm64 CC="$IOSB/tc/cc" CGO_CFLAGS="-O2 $FL" "$GO" build -overlay "$OV/overlay.json" -buildmode=c-archive -trimpath \
    -ldflags "-s -w -X main.gopeedCommit=$(echo $GOPEED_COMMIT | cut -c1-12)" -o "$D/lib/libsbdl.a" ./sbdl)
  rm -f "$D/lib/libsbdl.h"; fi

if want dovi && todo "$D/lib/libsbdovi.a"; then echo "== Dolby Vision 7 -> 8.1 (ios)"   # tools/dovi (libdovi, MIT): Rust's aarch64-apple-ios target (rustup target add aarch64-apple-ios)
  (cd "$ROOT/tools/dovi" && RUSTFLAGS="--remap-path-prefix=$HOME=/src --remap-path-prefix=$ROOT=/app" SDKROOT="$SDK" IPHONEOS_DEPLOYMENT_TARGET=13.0 CC_aarch64_apple_ios="$IOSB/tc/cc" CARGO_TARGET_DIR="$W/dovi-target" "$HOME/.cargo/bin/cargo" build --release --target aarch64-apple-ios >/dev/null) \
    && cp "$W/dovi-target/aarch64-apple-ios/release/libsbdovi.a" "$D/lib/libsbdovi.a"; rm -f "$D/lib/libsbprev.a"; fi   # (the converter linked again with it)

if want prev && todo "$D/lib/libsbprev.a"; then echo "== the converter and the seek previews' decoders (ios)"   # FFmpeg (LGPL-2.1+): the seek previews' H.264/HEVC decoders and the player's converter (tools/dts/sbdts.c): Matroska in, fragmented MP4 out for iOS's own player (HDR10, HLG, Dolby Vision as they are), DTS and TrueHD decoded and made lossless ALAC; two names shown: sbd_prev_get, sbd_get
  FS="$PRIV/ffmpeg/ffmpeg-7.1.1"; [ -f "$FS/configure" ] || { echo "no FFmpeg source at $FS"; exit 1; }
  HP="$ROOT/tools/dts/ffmpeg-hevc-ps-order.patch"; HS="$(shasum "$HP" | cut -c1-40)"; FSP="$W/ffmpeg-src"   # (#131, as on LG: a header's stale HEVC parameter set no longer overrides a keyframe's own; patched in a copy, the shared source left as released)
  if [ "$(cat "$FSP/.sb-hevc-patch" 2>/dev/null)" != "$HS" ]; then rm -rf "$FSP" "$W/ffmpeg-dts-build" "$W/ffmpeg-dts"; mkdir -p "$FSP" && cp -R "$FS/." "$FSP/" && patch -s -d "$FSP" -p1 < "$HP" && echo "$HS" > "$FSP/.sb-hevc-patch" || { echo "the FFmpeg patch did not apply"; exit 1; }; fi; FS="$FSP"
  FB="$W/ffmpeg-dts-build"; FP="$W/ffmpeg-dts"; mkdir -p "$FB"; XC="-O2 -fPIC -ffunction-sections -fdata-sections $FL"
  [ "$(cat "$FP/.sb-decoders" 2>/dev/null)" = "subs1" ] || rm -rf "$FP" "$FB"; mkdir -p "$FB"   # (the picture subtitles' decoders added: FFmpeg built again once)
  [ -f "$FP/lib/libavcodec.a" ] || (cd "$FB" && "$FS/configure" --prefix="$FP" --disable-autodetect --disable-shared --enable-static --enable-pic \
      --disable-programs --disable-doc --disable-debug --disable-network --disable-avdevice --disable-avfilter --disable-swscale --disable-postproc \
      --enable-avcodec --enable-avformat --enable-avutil --enable-swresample --disable-iconv --enable-zlib --disable-everything \
      --enable-decoder=h264,hevc,pgssub,dvdsub,dvbsub,dca,truehd,mlp,aac,aac_latm,opus,vorbis,mp3,mp2,flac,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le,pcm_s16be,pcm_s24be --enable-encoder=flac,alac,ac3 --enable-demuxer=matroska,mov --enable-muxer=mp4,mpegts,adts \
      --enable-parser=dca,h264,hevc,ac3,aac,mlp,opus,vorbis,mpegaudio,flac --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,dca_core \
      --enable-cross-compile --arch=arm64 --target-os=darwin --cc="$IOSB/tc/cc" --as="$IOSB/tc/cc" --ar=ar --ranlib=ranlib --nm=nm --strip=strip \
      --extra-cflags="$XC" --extra-ldflags="-target arm64-apple-ios$MIN -isysroot $SDK" >/dev/null \
      && sed -i '' 's|^#define FFMPEG_CONFIGURATION .*|#define FFMPEG_CONFIGURATION ""|' config.h && make -j"$J" >/dev/null && make install >/dev/null && echo subs1 > "$FP/.sb-decoders")   # (its configure line, kept in the library as text, names this Mac's folders: left out)
  "$IOSB/tc/cc" -std=c11 -O2 -fvisibility=hidden -ffunction-sections -fdata-sections -D_GNU_SOURCE -D_DARWIN_C_SOURCE -DSBD_PREVIEW -DSBD_SUBS $( [ -f "$D/lib/libsbdovi.a" ] || echo -DSBD_NODOVI ) -I"$FP/include" -I"$ROOT/src" $FL -c "$ROOT/tools/dts/sbdts.c" -o "$W/sbprev_main.o"
  # Dolby Vision profile 7 -> 8.1 (libdovi, tools/dovi) once its iOS build is there; until then the helper answers "no"
  if [ -f "$D/lib/libsbdovi.a" ]; then DOVI="$D/lib/libsbdovi.a"; else
    printf '#include <stddef.h>\n#include <stdint.h>\n__attribute__((visibility("hidden"))) ptrdiff_t sbdovi_to81(const uint8_t *s, size_t l, uint8_t *d, size_t c) { (void)s; (void)l; (void)d; (void)c; return -1; }\n' > "$W/sbprev_nodovi.c"
    "$IOSB/tc/cc" -O2 -c "$W/sbprev_nodovi.c" -o "$W/sbprev_nodovi.o"; DOVI="$W/sbprev_nodovi.o"; fi
  ld -r -arch arm64 -exported_symbol _sbd_prev_get -exported_symbol _sbd_get -exported_symbol _sbd_sub_get -o "$W/sbprev.o" "$W/sbprev_main.o" "$DOVI" -L"$FP/lib" -lavformat -lavcodec -lswresample -lavutil   # one object, everything but its two names kept to itself
  rm -f "$D/lib/libsbprev.a"; ar rcs "$D/lib/libsbprev.a" "$W/sbprev.o"; fi

if want engine && todo "$D/lib/sbengine.framework/sbengine"; then echo "== the torrent engine (ios)"   # as tools/build-engine.sh: nuvio-engine (GPL-3.0) at its pinned commit, libtorrent 2.0.12, Boost 1.86, tools/engine/engine.patch; no OpenSSL
  EW="${ENGINE_WORK:-$PRIV/engine}"; ES="$EW/src"; ED="${ENGINE_DEPS:-$EW/deps}"; ZIG="${ZIG:-$PRIV/zig-aarch64-macos-0.17.0/zig}"; COMMIT=99a1860
  [ -d "$ES/.git" ] && [ -f "$ED/nuvio_boost-src/boost/version.hpp" ] && [ -d "$ED/nuvio_libtorrent-src" ] || { echo "no engine sources under $EW (tools/build-engine.sh fetches them)"; exit 1; }
  # a copy of the engine's source of its own (the shared checkout is reset and patched by the other platforms' builds: never touched from here)
  EC="$W/engine-src"; [ -d "$EC/.git" ] || git clone -q --no-hardlinks "$ES" "$EC"; git -C "$EC" fetch -q "$ES" 2>/dev/null || true
  git -C "$EC" checkout -q "$COMMIT"; git -C "$EC" reset -q --hard "$COMMIT"; git -C "$EC" clean -qfd -- src include tests cmake; git -C "$EC" apply --whitespace=nowarn "$ROOT/tools/engine/engine.patch"; ES="$EC"
  # two of the engine's Apple settings are the Mac preview's, not a phone's (in this copy only): no OpenSSL and the
  # system's trust store (it has no HTTPS trackers here, as on the TVs and Android), and a listening port open to peers
  # as on Android (the Mac preview keeps to this machine)
  sed -i '' 's/^    if(APPLE)$/    if(APPLE AND NOT NUVIO_IOS)/' "$ES/CMakeLists.txt"
  sed -i '' 's|^#ifdef __APPLE__$|#if defined(__APPLE__) \&\& !defined(NUVIO_IOS)|' "$ES/src/torrent/libtorrent_backend.cpp"
  # Apple's compiler of Xcode 15 does not yet let a lambda use a name unpacked by a range-for (C++20): that loop spelled out
  python3 - "$ES/src/torrent/libtorrent_stream_bridge.cpp" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
old = "for (const auto& [key, waiters] : piece_waiters) {\n            static_cast<void>(waiters);\n"
if old in s: s = s.replace(old, "for (const auto& piece_waiter_entry : piece_waiters) {\n            const auto& key = piece_waiter_entry.first;\n"); open(p, "w").write(s)
PY
  grep -q "APPLE AND NOT NUVIO_IOS" "$ES/CMakeLists.txt" && grep -q "!defined(NUVIO_IOS)" "$ES/src/torrent/libtorrent_backend.cpp" || { echo "the engine's Apple settings were not found where expected"; exit 1; }
  ET="$W/engine-tc"; EB="$W/engine-build"; mkdir -p "$ET"
  # Apple's compiler and the iPhone SDK's C++ library (zig cannot build its own C++ library against the iPhone SDK);
  # the two C++20 parts that library lacks (stop requests, joining threads) from tools/ios/jthread_compat.h
  # iOS 13 and later: the engine keeps its files with C++'s file system part, which iOS 12 lacks. On iOS 12 the app
  # opens without it (p2p_available says no: torrents are not offered there)
  EMIN=13.0; CX="-target arm64-apple-ios$EMIN -isysroot $SDK -include $ROOT/tools/ios/jthread_compat.h"
  printf '#!/bin/sh\nexec /usr/bin/clang -target arm64-apple-ios%s -isysroot "%s" "$@"\n' "$EMIN" "$SDK" > "$ET/cc"; printf '#!/bin/sh\nexec /usr/bin/clang++ %s "$@"\n' "$CX" > "$ET/c++"
  printf '#!/bin/sh\nexec /usr/bin/ar "$@"\n' > "$ET/ar"; printf '#!/bin/sh\nexec /usr/bin/ranlib "$@"\n' > "$ET/ranlib"; chmod 755 "$ET/cc" "$ET/c++" "$ET/ar" "$ET/ranlib"
  [ "$(cat "$ET/kind" 2>/dev/null)" = apple13 ] || { rm -rf "$EB"; echo apple13 > "$ET/kind"; }   # (built before with another compiler: from scratch)
  cat > "$ET/toolchain.cmake" <<T
set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER $ET/cc)
set(CMAKE_CXX_COMPILER $ET/c++)
set(CMAKE_AR $ET/ar)
set(CMAKE_RANLIB $ET/ranlib)
set(CMAKE_OSX_SYSROOT "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
T
  EFL="-ffunction-sections -fdata-sections -fvisibility=hidden -fvisibility-inlines-hidden -ffile-prefix-map=$EW=/engine -ffile-prefix-map=$HOME=/src -ffile-prefix-map=$ROOT=/app"
  cmake -S "$ES" -B "$EB" -G Ninja -DNUVIO_ENGINE_ENABLE_LIBTORRENT=ON -DNUVIO_ENGINE_BUILD_TESTS=OFF \
    -DFETCHCONTENT_SOURCE_DIR_NUVIO_BOOST="$ED/nuvio_boost-src" -DFETCHCONTENT_SOURCE_DIR_NUVIO_LIBTORRENT="$ED/nuvio_libtorrent-src" \
    -DCMAKE_TOOLCHAIN_FILE="$ET/toolchain.cmake" -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DNUVIO_IOS=ON -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON -DCMAKE_DISABLE_FIND_PACKAGE_GnuTLS=ON -DCMAKE_DISABLE_FIND_PACKAGE_LibGcrypt=ON -DCMAKE_C_FLAGS="$EFL -DNUVIO_IOS=1" -DCMAKE_CXX_FLAGS="$EFL -DNUVIO_IOS=1" >/dev/null
  ninja -j "$J" -C "$EB" nuvio_engine
  FWK="$D/lib/sbengine.framework"; rm -rf "$FWK"; mkdir -p "$FWK"
  "$ET/c++" -std=c++20 -Os $EFL -DNUVIO_IOS=1 -shared -I"$ES/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" "$EB/libnuvio_engine.a" "$EB/_deps/nuvio_libtorrent-build/libtorrent-rasterbar.a" \
    -framework Security -framework CoreFoundation -framework SystemConfiguration -Wl,-dead_strip -Wl,-exported_symbol,_sbe_get -Wl,-install_name,@rpath/sbengine.framework/sbengine -o "$FWK/sbengine"
  cat > "$FWK/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>CFBundleExecutable</key><string>sbengine</string><key>CFBundleIdentifier</key><string>io.ouswis.flix.ios.sbengine</string><key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
<key>CFBundleName</key><string>sbengine</string><key>CFBundlePackageType</key><string>FMWK</string><key>CFBundleShortVersionString</key><string>1.0</string><key>CFBundleVersion</key><string>1</string>
<key>CFBundleSupportedPlatforms</key><array><string>iPhoneOS</string></array><key>MinimumOSVersion</key><string>$EMIN</string></dict></plist>
P
fi
echo "== in $D/lib:"; ls -l "$D/lib" | awk 'NR>1{printf "   %-28s %.1f MB\n", $NF, $5/1048576}'
