# OUSWISFLIX للآيفون والآيباد

نسخة أوسويس فليكس للآيفون، مبنية على [Stremio Origin for iPhone and iPad](https://github.com/stremio-origin/ios) برخصة GPL-3.0 (انظر LICENSE). الكود الأصلي غير المعدّل هو أول التزام في الفرع الرئيسي، وتعديلات أوسويس فليكس في فرع مستقل.

- معرّف التطبيق: `io.ouswis.flix.ios`
- ملف التثبيت يُبنى غير موقّع (`.github/workflows/build-ios.yml` ← `tools/ouswisflix/ci-build-ios.sh`)، ويُوقَّع عند التثبيت.
- التقارير اليومية وتقارير الأعطال معطّلة نهائياً.
- لا يستخدم أي شعار أو اسم أو صورة لـ Netflix.

---

![Stremio Origin](docs/header-rounded.png)

<p align="center">
  <img src="docs/logo-pill.png" width="200" alt="Stremio Origin" align="middle">
  &nbsp;&nbsp;&nbsp;&nbsp;
  <img src="docs/platform-ios.svg" height="72" alt="Apple" align="middle">
</p>

<h1 align="center">Stremio Origin for iPhone and iPad</h1>

<p align="center">A native app for Stremio addons, written in C.</p>

<p align="center"><em>Stremio™ is a trademark of its owner. Stremio Origin is independent and unofficial, and is not affiliated with, endorsed by or sponsored by Stremio. Apple, iPhone and iPad are trademarks of their owner; its logo only shows which platform this is for.</em></p>

<p align="center">You bring your own Stremio account and your own addons. The app ships empty and plays only the stream links your addons return.</p>

## Features
- Home, Discover, Library and Search, with the addons from your Stremio account
- Profiles: up to five people per account, with faces and an optional lock. They follow your Stremio account, and addons can be on or off per profile
- Taste: Love, Like or Not for me, and a For you row on Home
- Made for iPad too: a floating tab bar and a sidebar, Settings in two panes, Split View, Slide Over and Stage Manager, a second window for the film, an external display, trackpad and keyboard shortcuts
- Picture in picture when you leave the app, and AirPlay
- Plays with iOS's own player where it can, so HDR10 and Dolby Vision show as the film has them; DTS and TrueHD sound is decoded in the app, lossless
- Seek previews: a picture of the film on the seek bar, for debrid and direct links
- Styled subtitles as the film made them, with fonts (Arabic too), size up to 300%, colour, position and sync; a format tag on every track (ASS, PGS, VobSub); picture subtitles drawn by the app
- Trakt: link with a code, scrobbling, rows on Home, watched marks and Continue Watching from Trakt
- The best stream picked in one press, a sources tray with a tab for each addon, and speed from 0.5× to 2×
- Downloads to watch offline: torrents and direct links, a whole season at once, kept in the app and visible in the Files app, and watchable while still downloading
- Cast to a TV running Stremio Origin, or pair with an Android TV: the TV plays and the iPhone is the full remote, with a lock-screen card
- Torrents through a bundled engine, for playing and for downloads
- Open a stream in VLC, Infuse, Outplayer, nPlayer, VidHub or SenPlayer if you have one
- iOS's own keyboard and paste, haptics, the Dynamic Island, and 120 Hz on ProMotion screens
- Live TV and sports from your addons, collections in order, skip intro and recap, and a next-episode card
- 28 languages, Arabic included (right to left); updates and Share logs from the app

## Install
Install the `.ipa` from [Releases](https://github.com/stremio-origin/ios/releases) with Sideloadly, AltStore or SideStore. [Step by step](docs/install.md).

## Compatibility
iOS and iPadOS 15 or later, on iPhone and iPad. Developed and tested on an iPhone running iOS 18. The iPhone Duo and other foldables are not supported for now. [More](docs/compatibility.md).

## Privacy
- Sign-in goes directly to Stremio. Your account stays on the iPhone.
- A short, scrubbed device report goes out once a day, and crash reports when the app crashes, so problems can be fixed per device. One switch turns them off: Settings > About. Never titles, links or accounts. [More](https://stremioorigin.com/privacy/)
- Share logs are sent only when you press Share logs.
- Casting talks only to TVs on your own network.

## Trakt
Trakt is optional. You link it with a code and the sign-in stays on the iPhone. While it is linked, what you watch is added to your Trakt history. The app also reads your Trakt name and stats, history, watchlist, recommendations, watched marks and paused positions, only to show them in the app. Unlink any time: Settings > Trakt > Disconnect Trakt.

Stremio Origin uses Trakt but is not endorsed or certified by Trakt.

## Support
- <img src="docs/heart.svg" height="18" align="top"> Support the project / Request a feature: [Ko-fi](https://ko-fi.com/simussu) <img src="docs/heart.svg" height="18" align="top">
- <img src="docs/discord.svg" height="18" align="top"> [Discord](https://discord.gg/SJEtyV3kW6)
- Report bugs/issues: [stremio-origin/ios/issues](https://github.com/stremio-origin/ios/issues)

## Credits
- Interface sounds: [Interface Sounds](https://kenney.nl/assets/interface-sounds) by Kenney (CC0).
- The glass look: [liquid-glass-react](https://github.com/rdev/liquid-glass-react) by rdev; the app ships a modified version.
- Torrents: [Nuvio Engine](https://github.com/NuvioMedia/nuvio-engine) (GPL-3.0); the app ships a modified version.
- Country flags: [Twemoji](https://github.com/jdecked/twemoji) by Twitter, Inc. and other contributors (CC-BY 4.0).
- Video: libVLC (LGPL-2.1 or later). Downloads: Gopeed's HTTP downloader (GPL-3.0). The full list is in `third_party/licenses/README.txt`.

## Licence
GPL-3.0, see [LICENSE](LICENSE). Third-party components and their licences: [third_party/licenses/README.txt](third_party/licenses/README.txt).

Provided as is, for personal use on devices you own.
