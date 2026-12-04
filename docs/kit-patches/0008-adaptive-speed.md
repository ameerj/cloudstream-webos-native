# Kit patch 0008: playback speed for VOD DASH and HLS

Applies to Native App Kit `c8eec8b5bd61b61cb7c8369743bf9b2097694afc` (first of 0008-0013, in order).
Patch: `0008-adaptive-speed.patch` (`git am`; media/include/wnk/media/{adaptive_source,controller,media}.hpp,
media/src/{adaptive_source,controller}.cpp, tests/integration/test_adaptive_source.cpp, docs).

## Why

"Allow for playback speed configuration, live within the player, no pausing" (the user's fork,
c6ab50e1). The kit already played files faster or slower without LG's SetPlayRate (the source
time-stretches stereo PCM, the backend divides timestamps), but only `FfmpegSource` implemented
`MediaSource::set_speed`, so every HLS and DASH link (most of what CineStream and NetMirror return)
refused it.

## What

- `AdaptiveSource::set_speed` (0.25-4, VOD only; a live presentation stays at 1x) applies the speed to
  every inner `FfmpegSource` it opens from the next `select()`: seeks, bitrate switches, Period
  changes and another audio track all go through `open_lane`, so audio in its own rendition and audio
  muxed into the video's segments are decoded to stereo PCM and stretched, pitch kept.
- While sped up, bitrate switching leaves out rungs whose frame rate times the speed passes
  `kMaxFedFrameRate` (60.5, the controller's bound, now shared in media.hpp).
- A lane whose demuxer states no frame rate (MPEG-TS often does not) takes the manifest's, so the
  controller's 60 fps check has something to check.

## Tests

`integration.adaptive_source`: DASH (separate audio), HLS fMP4 (separate audio) and HLS TS (muxed)
at 2x give 5.0 s of PCM for 10 s of content, every packet stretched, and 3.0 s for the 6 s after a
seek; a muxed HLS variant switch and a DASH audio-ladder switch keep every packet stretched (13.33 s of
sound for 20 s at 1.5x); a live playlist refuses 2x. Host `unit.media` unchanged.

## On the TV

LG OLED48B6GUA (webOS 11.2, Starfish), 2026-12-04, CSWeb TV with 0008-0013, the panel off (timed
screenshots and the logs): CineStream's "Castle" HLS link (720p H.264 at 23.976 fps, AAC muxed in
MPEG-TS) at 1.5x, 2x, 0.5x and 1.25x, and a NetMirror HLS link (1080p H.264 at 29.97 fps, AAC in its own
rendition) at 1.25x, 0.75x, 1.5x and back to 1x. Each change reloaded the decoder: the first picture at
the new speed came 0.57-0.78 s after the choice and playback went on by itself. The sink displayed 36,
48, 12 and 30 frames a second of the 23.976 fps link at 1.5, 2, 0.5 and 1.25x, 0 frames dropped in any
run, and the time shown advanced 32 s in 21.5 s at 1.5x and 27 s in 21.5 s at 1.25x. A seek at 1.25x
landed in 155 ms. Audio went to Starfish as PCM (`pcm: audio stamped +0 ms`); lip sync was not judged
by ear.