#!/usr/bin/env bash
# OUSWISFLIX: pictures of the phone's screens, from the phone app's Mac preview (the same screens, drawn by the same
# code as on the iPhone), at an iPhone's size: 393 x 852 points with its status bar (59) and gesture bar (34), in
# Arabic, without an account (the default rows). Run on the Mac build machine after tools/ouswisflix/ci-build-ios.sh
# has built SDL's sources there. Output: dist/shots/*.png
# Usage: tools/ouswisflix/shots-ios.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; PRIV="${ORIGIN_BUILD:-$HOME/origin-build}"
OUT="$ROOT/dist/shots"; rm -rf "$OUT"; mkdir -p "$OUT"

# SDL for the Mac, once (the preview links it as tools/phone/build.sh expects: $PRIV/mac/sdl2 with its sdl2-config)
if [ ! -x "$PRIV/mac/sdl2/bin/sdl2-config" ]; then echo "== SDL2 (mac)"
  cmake -S "$PRIV/mac/SDL2-2.30.12" -B "$PRIV/mac/sdl2-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PRIV/mac/sdl2" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DCMAKE_OSX_ARCHITECTURES=arm64 >/dev/null
  cmake --build "$PRIV/mac/sdl2-build" >/dev/null && cmake --install "$PRIV/mac/sdl2-build" >/dev/null; fi
echo "== phone preview (mac)"; SB_TPIN_TESTBUILD=1 KEYS="$PRIV/keys.env" bash "$ROOT/tools/phone/build.sh" mac | tail -3   # (the torrent lock: the preview's own test code, never the owner's)

# one run: its pictures at the frames asked (60 a second), its scripted taps and scrolls (layout units: 720 wide)
shoot() { # name seconds script shots
  local name="$1" secs="$2" script="$3" shots="$4"
  ( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=393x852 SB_DENSITY=2 SB_INSETS=59,34 SB_ALARM="$secs" \
      SB_SCRIPT="$script" SB_SHOTS="$shots" ./build/phone-mac/stremioorigin-phone > "$OUT/$name.log" 2>&1 ) || true
  echo "== $name: $(ls "$OUT" | grep -c png) pictures so far"; }
# (the build machine draws without a graphics card: about 3 frames a second, so the frames below are ~0.33 s each;
#  the pictures come from the network by the clock, so they are in long before frame 90)
# Home: its top, scrolled to its rows, back up; a tap on its big card: the title's page, then scrolled
shoot home 170 "95:mwheel 360 900 0 -6,128:mwheel 360 900 0 14,150:mclick 360 600,190:mwheel 360 900 0 -6" "90:$OUT/1-home.png,125:$OUT/2-home-rows.png,185:$OUT/3-title.png,220:$OUT/4-title-down.png"
# the bar's other places and Settings, by the keyboard's shortcuts (as an iPad with a keyboard: ⌘2, ⌘3, ⌘F, ⌘,)
shoot tabs 150 "80:key cmd+2,125:key cmd+3,170:key cmd+f,215:key cmd+w,225:key cmd+comma" "120:$OUT/5-library.png,165:$OUT/6-downloads.png,210:$OUT/7-search.png,260:$OUT/8-settings.png"
# OUSWISFLIX: Search's kinds and a kind's page (a tap on the first tile), then the player over a film (the preview's own stand-in for a stream): its controls, Info, the subtitles' menu
shoot genre 150 "80:key cmd+f,165:mclick 534 389" "160:$OUT/9-search-kinds.png,235:$OUT/10-kind-page.png"
# the start picture from the first frames (it stays until Home is ready)
shoot splash 60 "300:mmove 1 1" "6:$OUT/0-splash.png,24:$OUT/0-splash-2.png,75:$OUT/0-home-first.png"
# OUSWISFLIX: the sources of a known film and a known series (episode 1), as the title page's button opens them, with
# public stream addons installed (the preview has no account): their list as it stands after about a minute
ADDONS="https://torrentio.strem.fun/manifest.json https://thepiratebay-plus.strem.fun/manifest.json https://mediafusion.elfhosted.com/manifest.json"
# the Keys page, and a key being added (its field and buttons)
shootk() { ( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=393x852 SB_DENSITY=2 SB_INSETS=59,34 SB_ALARM=80 \
      SB_OPEN=keys SB_OPEN_AT=40 SB_SCRIPT="90:mclick 300 652" SB_SHOTS="80:$OUT/21-keys.png,110:$OUT/22-keys-add.png" ./build/phone-mac/stremioorigin-phone > "$OUT/keys.log" 2>&1 ) || true; }
shootk
shoots() { local name="$1" secs="$2" open="$3" shots="$4"
  ( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=393x852 SB_DENSITY=2 SB_INSETS=59,34 SB_ALARM="$secs" \
      SB_ADDONS="$ADDONS" SB_OPEN="$open" SB_OPEN_AT=60 SB_STREAMS_AT=110 SB_SCRIPT="900:mmove 1 1" SB_SHOTS="$shots" ./build/phone-mac/stremioorigin-phone > "$OUT/$name.log" 2>&1 ) || true
  echo "== $name: $(ls "$OUT" | grep -c png) pictures so far"; }
# the Story World over a known series' page (no Gemini key in the preview: the names by the app's machine translation)
( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=393x852 SB_DENSITY=2 SB_INSETS=59,34 SB_ALARM=120 \
    SB_OPEN="detail:series:tt0944947" SB_OPEN_AT=60 SB_STORY_AT=110 SB_SCRIPT="230:mclick 360 820,262:swipe 150 1270 600 1270" SB_SHOTS="220:$OUT/23-story.png,250:$OUT/24-story-card.png,300:$OUT/24b-story-works-swiped.png" ./build/phone-mac/stremioorigin-phone > "$OUT/story.log" 2>&1 ) || true
# Live TV: no account in the preview: its page to add one
( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=393x852 SB_DENSITY=2 SB_INSETS=59,34 SB_ALARM=60 \
    SB_OPEN=xlive SB_OPEN_AT=40 SB_SCRIPT="300:mmove 1 1" SB_SHOTS="70:$OUT/25-live-add.png" ./build/phone-mac/stremioorigin-phone > "$OUT/xlive.log" 2>&1 ) || true
# the torrent lock's code pad (the preview's own test code: never the owner's), over Home
( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=393x852 SB_DENSITY=2 SB_INSETS=59,34 SB_ALARM=50 SB_TPIN_TEST=1 \
    SB_TPIN_SHOW=40 SB_SCRIPT="55:mclick 360 1000,60:mclick 360 1000" SB_SHOTS="52:$OUT/26-tpin.png,70:$OUT/27-tpin-typing.png" ./build/phone-mac/stremioorigin-phone > "$OUT/tpin.log" 2>&1 ) || true
shoots srcmovie 140 "detail:movie:tt0468569" "105:$OUT/15-film-page.png,200:$OUT/16-film-sources.png,330:$OUT/17-film-sources-later.png"
shoots srcseries 140 "detail:series:tt0903747" "105:$OUT/18-series-page.png,200:$OUT/19-series-sources.png,330:$OUT/20-series-sources-later.png"
shootp() { local name="$1" secs="$2" script="$3" shots="$4"
  ( cd "$ROOT" && SB_ASSETS=assets SB_SKIP_LOGIN=1 SB_PROFSYNC=0 SB_WINDOW=852x393 SB_DENSITY=2 SB_INSETS=0,21 SB_SAFE_SIDES=59,59 SB_ALARM="$secs" SB_PLAY="http://127.0.0.1:9/film.mp4" SB_PLAY_AT=70 SB_PLAY_TITLE="Film" SB_VID_DUR=3600 SB_VID_SUBS=1 \
      SB_SCRIPT="$script" SB_SHOTS="$shots" ./build/phone-mac/stremioorigin-phone > "$OUT/$name.log" 2>&1 ) || true
  echo "== $name: $(ls "$OUT" | grep -c png) pictures so far"; }
# (the controls go after 3 s: about 9 frames here; the layout sideways is 900 high. A keyboard's I opens Info, S the subtitles' menu)
shootp player 120 "140:mmove 975 300,175:key i" "147:$OUT/11-player.png,182:$OUT/12-player-info.png"
shootp playermenu 120 "140:key s,160:mdrag 420 680 420 260" "150:$OUT/13-player-menu.png,190:$OUT/14-player-menu-down.png"
ls -l "$OUT"
