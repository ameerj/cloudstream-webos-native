# CSWeb TV

The native LG webOS app: browse, search and play from CloudStream plugins (`.cs3`) that the user
adds, run unchanged on the bundled ART runtime (`runtime/`, docs/runtime/). Built on the Native App
Kit (`external/webos-native-app-kit`) through `WNK_EXTRA_APP_DIRS`. Designs: `docs/design/screens/`.

The app ships no plugins and no content. Repositories and plugins are added by the user.

## Layout

```
apps/csweb-tv/
  README.md            this file: layout, naming, build
  CMakeLists.txt       targets: csweb_core (no UI), csweb_player (media), csweb-tv (executable), tests
  assets/icons/        SVG icons, white and "-dark" variants (packaged as icons/)
  packaging/           expected-needed.txt, icons/ (80×80 icon.png, 130×130 largeIcon.png)
  src/
    main.cpp           AppConfig and wnk::app::run only
    app/               the Delegate, the service bundle handed to screens, screen routing
    core/              small utilities with no kit UI dependency (sha256, child process, zip check,
                       signals, guarded callbacks, URL redaction)
    runtime/           the plugin runtime: launching ART, the JSON-lines service protocol, typed results,
                       CloudStream's episode grouping
    player/            which link plays (CloudStream's priorities), link lengths (probes), subtitle files,
                       kit media pipeline
    plugins/           repositories, plugin lists, install/update/remove, persistence of .cs3 files
    library/           bookmarks, watch progress, history
    settings/          user settings (DB8-backed)
    ui/theme/          colours, sizes, type scale (one place)
    ui/widgets/        reusable views: nav bar, poster card, hero, shelf, buttons, badges, the player's
                       side panel
    ui/dialogs/        plugin dialogs (dialog-protocol.md) drawn with kit widgets
    ui/screens/        one file pair per screen
  tests/               host unit tests, one file per module: test_<module>.cpp
```

## Naming

- Directories and files: `lower_snake_case`. One main type per file pair, `foo_bar.hpp` / `foo_bar.cpp`
  declaring `FooBar`.
- Namespaces follow directories: `csweb::core`, `csweb::runtime`, `csweb::plugins`, `csweb::ui`.
- Screens end in `Screen` (`HomeScreen` in `ui/screens/home_screen.cpp`); widgets are nouns
  (`NavBar`, `PosterCard`).
- Members: `snake_case_` with a trailing underscore; constants `kName`; log category `"csweb"`.
- Store keys (DB8): `csweb.<area>.<name>` in `[a-z0-9._-]`; blob names `<area>-<id>` in `[a-z0-9_-]`.
- Every file starts with `// SPDX-License-Identifier: GPL-3.0-or-later` and a comment saying why it
  exists.

## Rules

- Kit rules apply (docs/AGENT-APP-GUIDE.md in the kit): one main thread for UI, blocking work on the
  pool, `Lifetime::Weak` in callbacks, DB8 for anything durable (no writable filesystem besides
  tmpfs in Developer Mode).
- Plugins are installed only with a SHA-256 recorded at install time and passed to the runtime on
  every load; downloads are size-limited and checked as ZIP archives before they are stored.
- Never log URLs with credentials, cookies, tokens or dialog answers.

## Behaviour and CloudStream

Each screen follows the CloudStream source it corresponds to (external/cloudstream, commit eb962b4);
the comment at the top of each screen names the classes. Known differences:

- Navigation: Home, Search, Library, Settings (CloudStream's destinations), not the mockups'
  Movies/Series/Anime/Live tabs. No Downloads: a Developer Mode TV can write only to RAM (tmpfs)
  and to DB8, neither of which can hold video.
- Home's source picker lists every provider with a home page; CloudStream also filters by the
  media-type chips and puts pinned providers first.
- Up on Home goes to the line of the page above (a row at the card it remembers, Clear history, the
  hero), also while that line is scrolled under the top bar, and to the top bar from the top line;
  Up from the top bar stays there. Left and Right stay on their line, as in CloudStream's rows: a row
  moves card by card and stops at its ends, the hero's buttons and Clear history move among their own.
  Down from Clear history goes to the Continue watching card below it.
- Back to Home focuses the card that was opened, as the user's Fire TV fork does (FocusRestorer): when
  Continue watching was rebuilt meanwhile (an episode played from it), the same show, which may have
  moved to the front, else the same place in its row. Back from Search, Library or Settings with
  Home's focus in the top bar focuses that page's tab, as CloudStream's navigation rail stays on the
  item that opened the page (also when the TV's search opened Search while Home was elsewhere in the
  bar).
- Links are ordered with CloudStream's default quality profile; per-profile priorities, hidden
  sources and quality profiles are not built yet. Torrent and magnet links are listed but cannot
  play (CloudStream's torrent server is not available). As in the fork, some sources have a
  built-in source priority: Castle (CineStream), which looks titles up by name and nearly always
  plays another video, is -10, so it ranks last and is a "last resort": never picked by the player
  itself (first pick, Skip loading, next link, auto start) while another usable link is left
  ("last resort, not picked:" in the "start:" line).
- Each link's length and picture size are read as links arrive, as the user's CloudStream fork for
  Fire TV does (LinkDurationProber): the link is opened the way the player would (same transport,
  headers, referer and proxy), which for HLS/DASH reads only the playlists and for a file its header,
  three at a time, best links first. A probe not done in 20 s counts as "timed out" (length unknown)
  but goes on for up to 25 s more, so a late length still shows. The Sources tab shows them on every
  link (a picture size and a length chip); events.log has a "probe:" line per link. The probe leaves
  the source open (only the one the player would start with is kept open, reading ahead; none once
  playing), and the player takes it over when it plays that link, also while the probe is still
  opening it ("link N: opened by its probe already" / "taking over its probe's open"), instead of
  opening the link a second time (a slow server took as long again: 19 s, then 14.5 s more).
- The length an episode or movie should be is the plugin's runtime (Episode.runTime, a movie's
  duration), else TMDB's, as in the fork (ExpectedRuntimeLookup): by the TMDB or IMDb id found in
  the link data (CineStream's is JSON with both; the runtime passes it unchanged), else by a TMDB
  search for the title and year. Kept for the session ("runtime:" in events.log).
- Sources of another length (Settings → Player → "Hide sources of a different length", on by
  default; the fork's HideWrongDurationSources): the reference length is the expected runtime when a
  source agrees with it or the sources do not agree, else what a strict majority of the sources
  agree on (within 25 %, at least 5 minutes). Once one usable source fits it, sources of another
  length are listed under "Different video" in Sources and are not picked, tried as the next link or
  counted on Skip loading. The pick is the best ranked source that fits, else the one nearest the
  expected runtime (within 3x), else the best ranked; before it, the player waits up to 4 s for the
  lengths of better ranked sources. A source the player picked that turns out to be of another
  length is replaced by one that fits (at most twice), from where the episode resumed; sources the
  viewer picks are left alone. Logged as "sources:", "start:", "next:" and "switch:".
- Auto start (Settings → Player → "Start once a suitable source is found", on by default; the fork's
  AutoSkipLoading): playback starts with the first seemingly valid source, without waiting for
  loading to end, for Skip loading or for the lengths of better ranked sources ("auto start:"): the
  best ranked source whose video could be read and that fits the reference; when there is no
  reference (no runtime from the plugin or TMDB, once TMDB has answered, and no majority among the
  sources), the best ranked source whose video could be read at all (live streams too). Last-resort
  sources never start it. A later majority of another length still switches an automatically
  picked source away ("switch:"), and the panel lists the other sources as they come.
  A source the player picked that has not started playing 20 s after it was opened is marked failed
  and the next is tried, if there is one ("watchdog:"). A source whose length could not be read in
  20 s (a slow server; a probe that fails at once is a broken link) counts as of unknown length: once
  no length is still being read and none fits, auto start does not wait for the remaining links
  either (CineStream went on loading links for two more minutes) and starts the best ranked source.
- The player's side panel (the fork's SourcePanel, aebbe482 and after; `ui/widgets/player_panel`,
  rows from `player/panel_page`): sources, video quality and audio, subtitles and speed are chosen in
  one panel on the right of the video, which plays on full screen behind it, never paused or dimmed;
  the control bar hides while it is open. Its tabs are Sources, Quality & audio, Subtitles and Speed;
  the bar's buttons open the matching tab, and so do the remote's colour keys in that order (red,
  green, yellow, blue; the fork has S for Sources), the same key closing it again. Left/Right switch
  tabs, Up/Down move in the list (Up from its top onto the tabs), OK applies a row at once and the
  panel stays open with the check mark moved, Back closes the panel only. Sources lists every link
  best first with its picture size (probed, else stated), its length (green when it fits the
  reference, orange when not), DV/HDR/Atmos and "Starting…", "Playing now", "Failed" or "Not
  supported (…)"; sources of another length are apart under "Different video" with the length
  expected, those that cannot play last, and the expected length heads the list. Rows update as links
  arrive and lengths are read. A source picked there plays from where the playing one was. While
  links load, the loading screen shows the same list beside it, without tabs (Right goes there from
  Skip loading, OK plays a source at once); when playback starts from the loading screen the panel
  stays over the video showing that source starting and closes 1.5 s after the first frame unless a
  key was pressed in it. While the panel is open, subtitles are centred in the picture left of it.
  **Subtitles → Appearance** changes text size (50–250%, in one-percentage-point steps) and color live, with a sample caption.
  Set **Text color → Grayscale**, then use Left/Right on **Gray shade** to choose any of 256 levels
  from black (`#000000`) to white (`#FFFFFF`). The last shade is remembered separately from the color presets. The same choices
  are saved under **Settings → Subtitles** for later playback. Image-based subtitles keep their original appearance.
  The Subtitles tab also offers Off, the plugin's files, the stream's tracks and Sync.
  Press OK on the checked subtitle to turn it off without leaving its row; press OK again to turn it back on.
  Holding Up in the subtitle list stops on Off and keeps the panel open. Left/Right still switch tabs; Back closes the panel.
- Plugin settings take effect by reloading the plugin when its settings dialog ends.
- Poster cards (Home rows, Continue watching, Search, Library, More like this) show the title's
  release year in a badge at the top left of the artwork, as the user's Fire TV fork of CloudStream
  does (`PosterCard`); upstream CloudStream shows no year on cards. Cards whose plugin gave no year get
  it from the catalog their id belongs to, as the fork's CardYearLookup does (`search::CardYears`):
  TMDB ids from TMDB, IMDb ids from TMDB's find, Kitsu ids from the Kitsu API, Simkl urls from Simkl
  (CineStream's cards carry these ids); at most 3 lookups at once, cards on screen first. What they
  learn, also that a title has no year, is kept in DB8 (blob "card-years", the newest 5000 titles), so
  a later launch asks nothing twice; a failed lookup is retried after 10 minutes. Cards with neither a
  year nor a catalog id ask their own plugin for the title's details and use its year (the fork
  scraped NetMirror's site instead); only for cards on screen while the runtime is otherwise idle,
  cancelled when the card leaves the screen or another runtime request starts. The year a details
  page loads is kept for its card as well.
- Artwork is fetched at the size it is drawn where the image host can resize, as the user's Fire TV fork
  does (ImageSizeInterceptor; `core::sized_image_url`, used by every image widget and the backdrop
  blur): TMDB images at the smallest TMDB width at least as wide as the view, wsrv.nl images with
  `w`/`h` of the view rounded up to 60 px, `fit=inside` and no enlargement (up to 1280 px; full-screen
  backdrops keep the source size). Plugins link full-size artwork (TMDB `original`, wsrv.nl without a
  size), which the app used to download whole and then shrink. A picture that cannot be had (404, 410 or
  another 4xx, not an image, too large) is not asked for again until the app restarts.
- Plugin data (SharedPreferences, files) lives on tmpfs while the runtime runs and is copied to
  DB8 (blob "plugin-data", 2 MiB at most) and restored before the runtime starts. Plugin caches are
  not kept. Settings, library, repositories and plugins are in DB8.
- Playback speed (the panel's Speed tab, 0.5x-2x): applied at once while the video plays on beside
  the panel, undimmed (the fork's c6ab50e1), and kept for the next videos as
  `playback_speed` per profile (DataStoreHelper.playBackSpeed). Unlike ExoPlayer it is done in the
  app (the kit time-stretches the audio, pitch kept), so a change reloads the decoder (a short gap),
  the sound is stereo while sped up, and a live stream or a speed that would show more than 60 frames
  a second stays at 1x with a toast saying why.
- Video quality (the panel's Quality & audio tab, the fork's fde1f267): Auto or one of an HLS/DASH link's
  video renditions, largest first, with the one on screen marked; a choice applies while the video
  plays on, from the next segment boundary (a few seconds), for that link only. The list stops at the
  preferred quality setting (quality_pref_key), as ExoPlayer's maximum video size does; a single file
  has one quality. The quality badge follows the rendition on screen.

## Kit notes

- `Dialog::add_button` dismisses the dialog before its handler runs (navigation.hpp says the
  opposite). Dialogs that must tell an answer from a dismissal (plugin dialogs) use their own
  buttons.

## Host test runs

Scripted runs drive the real app with `WNK_CSWEB_KEYS` (kit `Script`), e.g. under Xvfb with
`vblank_mode=0 SDL_VIDEODRIVER=x11` so frames are not throttled. SDL text events carry at most 31
bytes: split typed text into several `text@` steps. `SDL_VIDEODRIVER=offscreen` needs no X server.
`<prefix>_SHOT` saves the frame drawn about 60 frames after the last step (a trailing `wait@` needs a
step after it). `CSWEB_RUNTIME_DIR` points the app at another runtime: a directory whose
`lib/ld-musl-x86_64.so.1` is a script speaking docs/runtime/service-protocol.md (as
`tests/fixtures/fake_runtime.py` does for the runtime client's test) lets plugin flows, the player's
included, run on the host against local media; the app starts it with its own environment (`PATH`,
`HOME`, `ANDROID_DATA`), so it takes its settings from files.

## Build

```
export WNK_EXTRA_APP_DIRS=$PWD/apps/csweb-tv
cd external/webos-native-app-kit
tools/test.sh                     # host build + kit tests + csweb tests
tools/build-webos.sh              # ARM build and ipk (bundles runtime/dist/runtime-aarch64)
```

The runtime directory must be built first (`runtime/build.sh`, `runtime/make_dist.py`,
`runtime/make-aot.sh aarch64 /tmp/org.csweb.tv/rt`).

Older TVs with a 32-bit kernel (`armv7l` in the log, `runtime: exited (code 127)`) need the legacy
package instead: `-DCSWEB_LEGACY=ON`, app id `org.csweb.tv.legacy`, with `runtime-armv7` and a bundled
libcurl. See `docs/legacy-build.md`; without the option nothing in this build changes.
