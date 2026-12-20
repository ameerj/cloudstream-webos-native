# Kit patch 0016: an ImageView without a URL shows a still placeholder

Applies after 0015. Patch: `0016-still-placeholder.patch` (ui/src/widgets.cpp, tests/unit/test_ui.cpp).

## Why

`ImageView` draws a pulsing placeholder while its picture loads (`State::Loading`, or `Empty` before the
load starts). A view with an empty URL stays `Empty` for good, so it pulsed for as long as it was on
screen. The shell presents a frame only when it differs from the last (`redraw_on_change`), so a screen
with such a view (CSWeb TV: a cast member without a photo, a card without a poster) was drawn and
presented at the display rate instead of idling.

## What

The placeholder pulses while loading, or `Empty` with a URL (about to load); `Empty` without a URL draws
the still placeholder a failed load draws.

## Tests

`unit.ui`: a view without a URL draws the same placeholder 300 ms apart; given a URL, it pulses. The fake
renderer now records fill colours.

## Measured (LG B6, CSWeb TV)

A movie's details page whose cast has no photos, left alone for 10 s: 1.81 s of the app's CPU (plus
0.21 s in the GPU driver's thread) and ~53 frames presented a second; now 0.66 s, nothing presented.