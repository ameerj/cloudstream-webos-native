# Kit patch 0012: a re-select during playback opens an adaptive source once

Applies after 0011. Patch: `0012-reselect-hint.patch` (media.hpp, adaptive_source.hpp/.cpp, controller.cpp,
tests).

## Why

A speed change (and an audio track change, and a rendition reload) re-selects the tracks and then
seeks to the playback position. `AdaptiveSource` opens its renditions in `select()`, where it was last
opened or sought (the start of the video, or the resume point), so it fetched an initialisation and a
media segment there only to drop them at the seek: twice the gap on a slow CDN.

## What

`MediaSource::hint_position(at)` (default: nothing) tells a source where the next `select()` starts;
the controller calls it before every re-select. `AdaptiveSource` opens there, and a seek to the same
time before any `read()` has nothing left to do.

## Tests

`integration.adaptive_source`: after reading from the start, a hinted re-select at 6.5 s then the seek
fetch the first segment only once (at the start) and nothing at the seek; playback resumes at the 6 s
keyframe with every frame after it. `unit.media`: the controller hints the position it then seeks to.
