# Kit patch 0011: the snapshot says why a playback speed was refused

Applies after 0010. Patch: `0011-speed-refused.patch` (controller.hpp/.cpp, tests/unit/test_media.cpp).

## Why

The app is to tell the viewer when a link cannot change speed. `set_speed()` is a queued command; a
refusal (more than 60 fps fed, a live stream, audio that cannot be decoded, nothing open yet) was
only logged.

## What

`PlaybackSnapshot::speed_refused` (the speed asked, 0 for none) and `speed_refused_why`; a speed applied
clears them.

## Tests

`unit.media`: 3x of a 25 fps stream is refused naming "75 fps", a source refusal carries its reason,
and a later speed applied clears it.
