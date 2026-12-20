# Kit patch 0013: PlaybackOptions::speed, the speed every open() starts at

Applies after 0012. Patch: `0013-start-speed.patch` (controller.hpp/.cpp, tests/unit/test_media.cpp, docs).

## Why

CloudStream keeps the playback speed for the next videos (`DataStoreHelper.playBackSpeed`). Calling
`set_speed()` once the media is Ready reloads the decoder (and for DASH/HLS fetches the first segments
again) right at the start of every video.

## What

`PlaybackOptions::speed`: `do_open()` applies it after the source is open and before `select()`, under
`set_speed`'s rules (60 fps fed at most, sources that refuse, audio that cannot be stretched), else
plays at 1x with `speed_refused` and its reason in the snapshot.

## Tests

`unit.media`: 1.5x starts with one load at 1.5x; a refusing source starts at 1x saying why; 3x of a
25 fps stream starts at 1x naming "75 fps".
