# Kit patch 0010: choose the video rendition of an adaptive source while it plays

Applies after 0009. Patch: `0010-video-rendition-choice.patch` (media.hpp, controller.hpp/.cpp,
adaptive_source.hpp/.cpp, auto_backend.hpp, starfish_backend.hpp/.cpp, tests/unit/test_media.cpp,
tests/unit/test_starfish.cpp, tests/integration/test_adaptive_source.cpp, docs).

## Why

"Selection of tracks in the player" (the fork's fde1f267: Auto or a fixed video quality, applied
while the video keeps playing). `AdaptiveSource` chose one rendition and followed the throughput;
`set_bandwidth_limit` could only cap it.

## What

- `MediaSource::video_renditions(position)` (any thread): the renditions a source can switch between
  while playing, `VideoRendition{width, height, bandwidth, codec, codec_label, frame_rate, playing}`,
  bandwidth ascending, `playing` on the one whose content is at `position` (kNoTime: being read).
  `MediaSource::set_video_rendition(index)` (any thread) pins one, `-1` goes back to the throughput.
- `AdaptiveSource` lists its bitrate ladder. A pin ends the current rendition's reader after the segment
  the demuxer is in (0009) and the chosen one takes over at that boundary as a bitrate switch does
  (replacing one already decided); throughput no longer moves the video until unpinned; seeks reopen
  on the pinned rendition and `select()` starts on it. A rung the backend cannot follow mid-stream
  waits for the next `select()`.
- `PlaybackController::set_video_rendition(index)` leaves the switch to the source while playback goes
  on, and reloads the decoder at the position only for a picture it cannot follow: any other size
  without `adaptive_resolution`, or one larger than `MediaBackend::adaptive_limit()` (Starfish: the
  maxWidth/maxHeight of its Load; H.264 that fits FHD is loaded with a 1920x1080 envelope, so a 4K H.264
  rendition reloads). A rendition the speed in force would feed past 60 fps is refused.
  `PlaybackSnapshot::video_renditions` and `video_rendition_pinned` (-1 automatic) show the choice;
  every `open()` starts on automatic. `do_audio` and `do_speed` share the reload steps
  (`stop_for_reselect`, `restart_at`).

## Tests

`integration.adaptive_source`: on a 3-rung DASH ladder with 12 s read ahead, the lowest rung pinned at
2 s plays from the next segment boundary (2.0 s) to the end although the link would carry the top
one, and `video_renditions` marks what played where; a seek reopens on it; back to automatic the
throughput takes it to the top; `select()` starts on a pin; an HLS TS variant with muxed audio switches
with every AAC frame once, in order; without adaptive resolution another size waits for `select()`.
`unit.media`: no reload within the envelope; reload without adaptive resolution, and with it but no
stated bound only for a larger picture; 50 fps at 1.5x refused; a new open is automatic.
`unit.starfish`: the Load envelope.

## On the TV

LG OLED48B6GUA (webOS 11.2, Starfish), 2026-12-04: a NetMirror HLS link with three variants (1080p
1.0 Mb/s, 720p 0.6 Mb/s, 480p 0.4 Mb/s; H.264, 29.97 fps, MPEG-TS) playing at 1080p. Pinning 480p switched
in the source 1.9 s later (at the segment being read) and the pipeline reported the new picture
(`video info` 960x540, the VO record 960x540) 5.8 s after the choice; 720p: 7.0 s and 10.9 s (VO
1280x720); Auto went back to 1080p by throughput (16 s, after the read-ahead, as any bitrate switch).
No reload, no buffering, 0 frames dropped; every rung stayed within the 1920x1080 envelope the H.264
Load declared.