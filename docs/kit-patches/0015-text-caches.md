# Kit patch 0015: glyph lookups and kerning remembered, in tables that do not divide

Applies after 0014. Patch: `0015-text-caches.patch` (gles2_renderer.hpp/.cpp, tests/integration/test_renderer_gl.cpp).

## Why

The kit draws text immediately: every Label draws its lines every frame, and `draw_text()` /
`measure_text()` asked stb_truetype, per character, for the glyph (`stbtt_FindGlyphIndex`, a cmap
search, then each fallback font's), its advance, and the kerning against the previous glyph
(`stbtt_GetGlyphKernAdvance`, which scans the font's GPOS lookups and coverage tables). The atlas entry
was then looked up in an `std::unordered_map`, which divides for every lookup; the ARMv7 builds have no
hardware divide, so that is a call to `__aeabi_uidivmod`. A sampling profile of the main thread on the
LG B6 (pc, lr and return addresses from a SIGUSR2 every 10 ms) had the stb_truetype functions at ~11% of
the samples while Home scrolled and ~25% while the player's Sources list loaded.

## What

`Gles2Renderer` remembers, per font and code point, the glyph (fallback font included) and its advance
at a pixel size of 1, and per pair of glyphs of one font the kerning at a pixel size of 1 (stb_truetype's
scale is linear in the pixel size). These two tables and the glyph atlas table are a small open-addressed
`FlatCache` with a power-of-two size (a multiply-shift hash, no division). The code point table is
emptied when the fallback chain changes (`set_fallback_fonts`, `add_fallback_font`), so a character
remembered as missing is looked up again in a font added later (the shell adds system fonts that way).
Fonts are never unloaded, so the remembered face pointers stay valid.

## Tests

`integration.renderer_gl`: text measured twice gives the same width, equal to `FontFace::measure()`
(uncached stb_truetype) for a string with kerned pairs, and `draw_text()` advances the same; a Hebrew
letter missing from Atkinson Hyperlegible is measured again, wider, once DejaVu Sans is added as a
fallback (skipped without DejaVu). Removing the reset in `add_fallback_font` fails it.

## Measured (LG B6, CSWeb TV)

Scrolling Home (Down 8, Right 6, Down 4, Up 14): main-thread CPU 11.9 s -> 10.3 s; an idle Home 1.31 s ->
1.17 s per 10 s; the stb_truetype functions no longer appear in the profile.