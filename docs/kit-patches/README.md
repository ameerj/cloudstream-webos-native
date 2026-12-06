# Kit patches

The project builds on Native App Kit `c8eec8b5bd61b61cb7c8369743bf9b2097694afc` (upstream `main`,
2026-11-23) with this project's patches 0008-0020 applied on top. `external/webos-native-app-kit` is a
checkout of that commit plus the `*.patch` files here, in name order, made or checked by
`tools/fetch-kit.sh` (which holds the pinned commit; CI uses it too):

    tools/fetch-kit.sh

It applies the patches with `git am` under a fixed committer identity and the patches' own dates, so
every checkout gets the same commit ids. A checkout that already is the pinned commit plus exactly these
patches (compared by patch id, so the same commits made by hand count too) is left as it is; one at the
pinned commit alone gets them applied; any other is moved to the pinned commit and patched, but only if
it has no local changes; patches that do not apply leave it at the pinned commit with an error.

| Note | Change | Upstream |
|---|---|---|
| [0008 adaptive speed](0008-adaptive-speed.md) | Playback speed for VOD DASH and HLS (`AdaptiveSource::set_speed`) | not yet offered |
| [0009 stop after reading](0009-segment-stop-after-reading.md) | `SegmentReader::stop_after_reading` | not yet offered |
| [0010 video rendition choice](0010-video-rendition-choice.md) | `video_renditions` / `set_video_rendition` on sources and the controller; `MediaBackend::adaptive_limit` | not yet offered |
| [0011 speed refused](0011-speed-refused.md) | `PlaybackSnapshot::speed_refused` / `speed_refused_why` | not yet offered |
| [0012 re-select hint](0012-reselect-hint.md) | `MediaSource::hint_position`: a re-select opens an adaptive source once | not yet offered |
| [0013 start speed](0013-start-speed.md) | `PlaybackOptions::speed` | not yet offered |
| [0014 image threads](0014-image-threads.md) | `AppConfig::image_threads`: images on worker threads of their own | not yet offered |
| [0015 text caches](0015-text-caches.md) | Glyph lookups and kerning remembered by `Gles2Renderer`, in tables that do not divide | not yet offered |
| [0016 still placeholder](0016-still-placeholder.md) | `ImageView` without a URL: a still placeholder (it pulsed, so its screen never idled) | not yet offered |
| [0017 collection whole lines](0017-collection-whole-lines.md) | `CollectionView` scrolls by whole lines: no cell cut at the start edge | not yet offered |
| [0018 default ignorables](0018-default-ignorables.md) | Zero-width and other default-ignorable characters draw as nothing (`is_default_ignorable`) | not yet offered |
| [0019 subtitle text area](0019-subtitle-text-area.md) | `SubtitleView::set_text_area`: text subtitles laid out in a part of the screen (beside a panel) | not yet offered |
| [0020 subtitle text color](0020-subtitle-text-color.patch) | `SubtitleView::set_text_color`: change text cue foreground without tinting the outline, box or bitmap tracks | not yet offered |

From kit `5f91c56` to `c8eec8b` the project built on upstream commits without local
changes; the notes below are the record of the patches before that, and of later changes made
upstream directly.

Before that the project carried six patches on `e10f35ecd6e27987cc866b28caea6be66a023fcc`. All six were
offered upstream on 2026-10-20 as separate pull requests (one commit each, with extra tests and guide
updates, checked with `tools/test.sh` host-debug and host-asan; 0006 also under ThreadSanitizer) and
were merged:

| Note | Upstream pull request | Merge commit |
|---|---|---|
| [0001 extra app dirs](0001-extra-app-dirs.md) | https://github.com/Native-Webos/webos-native-app-kit/pull/1 | `bb22abc` |
| [0002 private runtimes](0002-private-runtimes.md) | https://github.com/Native-Webos/webos-native-app-kit/pull/2 | `0410e9c` |
| [0003 redact URL queries](0003-redact-url-queries.md) | https://github.com/Native-Webos/webos-native-app-kit/pull/3 | `68cc31f` |
| [0004 label ellipsis cost](0004-label-ellipsis-cost.md) | https://github.com/Native-Webos/webos-native-app-kit/pull/4 | `2dc11f7` |
| [0005 DASH periods, WebM](0005-dash-periods-webm.md) | https://github.com/Native-Webos/webos-native-app-kit/pull/5 | `febd6fa` |
| [0006 HTTP cookies](0006-http-cookies.md) | https://github.com/Native-Webos/webos-native-app-kit/pull/6 | `5f91c56` |

The notes stay as the record of why each change was needed and how it was tested on the TV. The
`*.patch` files were removed when the project moved to `5f91c56`; they are in this repository's
history. The upstream versions differ slightly from them: 0001 lives in `cmake/ExtraApps.cmake` with
path checks, 0002's CMake comment is more precise, and every one has more tests.

A kit change goes here as `NNNN-name.md` + `NNNN-name.patch` (`git format-patch --zero-commit
--no-signature --no-numbered` from the pinned commit, one patch per kit commit, numbered on from the last
one), and upstream as a pull request. When upstream has merged them, the pin moves past them and the
`*.patch` files go (the notes stay).

## Later upstream changes from this project

| Change | Pull request | Merge commit |
|---|---|---|
| `HttpClient::send` and `auth::Session::send` are `[[nodiscard]]` (a refused request never calls back; the app's plugin install waited for ever on a URL with a space, fixed in the app in `0d8f40e`) | https://github.com/Native-Webos/webos-native-app-kit/pull/7 | `74f339a` |
| `e2e.shows.back_cancels_details` accepts any cancel before the slow reply (it failed on CI runners at 1.0-1.3 s) | https://github.com/Native-Webos/webos-native-app-kit/pull/8 | `085b06d` |
| Live DASH follows new segments by the clock between MPD updates and keeps every rendition of the bitrate ladder listed (stalls with dropped frames, and switches landing up to 30 s in the past, on the LG C1; test stream: `tools/abr-test/`, project PR #7) | https://github.com/Native-Webos/webos-native-app-kit/pull/9 | `937da4f` |
| The controller reads the source on its own thread, so a waiting read no longer starves the decoder; it pauses the backend and the clock to buffer when a stream runs dry instead of letting Starfish drop every late frame; live DASH joins behind the edge of every rendition by its longest segments (stutter and dropped frames on live DASH, LG C1) | https://github.com/Native-Webos/webos-native-app-kit/pull/10 | `5b07b2d` |
| The controller fails on a backend error instead of playing on over a black picture, names the call a stuck playback thread is in, and reports a seek's target as the position until it is on screen (issues #15 and #18; [0007](0007-backend-error-seek-target.md)) | https://github.com/Native-Webos/webos-native-app-kit/pull/12 | `7fe49ab` |

Kit `8e4f9f7` (2026-11-18, issue #39) joins live DASH as ExoPlayer's `DashMediaSource` does: the
ServiceDescription latency target, else `suggestedPresentationDelay`, else 30 s, but never closer
than `minBufferTime`. PlayZTV's CDN streams say 2 s with a 30 s `minBufferTime`; joining 4 s from
the edge fetched segments still being written, the bitrate fell and playback stalled. It also
brings kit `812ed89` (Starfish counts LOADCOMPLETED by its number).

Kit `a4ca3b6` (2026-11-16) masks URL path segments that are tokens in every log line, so media
lines no longer keep signed CDN paths (`https://<cdn>/<redacted>/v.mp4`).

Kit `862e307` (moved to 2026-11-16 for issue #25) makes directional focus prefer candidates in the
source's beam only as Android's `FocusFinder.beamBeats` does: Up from a card no longer jumps past the
buttons beside its row to the nav bar. It also brings the kit's commits since `312f365`: anchored narrow
dialogs, a chromeless `TextField`, pointer events to the app delegate first, Back/Exit/Home for surface
groups, glibc program trees and `SUPPORT_GIP` in packaging. The app calls none of these yet; the
build tested on the LG C1 on 2026-11-16 included them.

Kit `312f365` (moved to 2026-11-09 for issue #15) also brings the kit's own ACB video plane for webOS
3.x/4.x (`ffb2c20`), a 10 s bound on a Starfish `Unload` that never returns (`6f42268`), the reopen on
the fallback decoder when Starfish refuses a stream before its first picture (`211fe95`) and the
bounded NDL unload (`a2fe228`). The app's own generated `LegacyStarfishBackend` and `legacy_acb.cpp`
were removed then; see [legacy playback](../legacy-playback.md).
