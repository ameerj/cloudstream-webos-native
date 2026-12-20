# Kit patch 0018: default-ignorable characters draw as nothing

Applies after 0017. Patch: `0018-default-ignorables.patch` (render/include/wnk/render/font.hpp,
render/src/font.cpp, render/gles2/src/gles2_renderer.cpp, render/gles2/include/wnk/render/gles2_renderer.hpp,
tests/unit/test_font.cpp, tests/integration/test_renderer_gl.cpp).

## Why

A zero-width space (U+200B), a joiner, a bidi mark, a variation selector and the like drew the font's
.notdef glyph, a box, with the box's width. The renderer skipped the fallback search for a few of them
but still drew the box. NetMirror (a CloudStream plugin) names its providers with a zero-width space in
front, so CSWeb TV showed "□Netflix", "□PrimeVideo" in the source picker and the search results.

## What

`is_default_ignorable(codepoint)`: Unicode's Default_Ignorable_Code_Point (DerivedCoreProperties.txt,
Unicode 15.1). `Gles2Renderer` draws and measures those code points as nothing, with kerning going
across them as if they were absent, and never searches the fallback fonts for them or reports them
missing; `FontFace::measure` skips them the same way.

## Tests

`unit.font`: the property for code points in and around the ranges; `measure` of "\u200BNetflix"
equals "Netflix", and of "AV\u2060A\u200D" equals "AVA". `integration.renderer_gl`: the same text
measures and draws the same pixels as the text without them, and nothing is reported missing.

## Seen on the LG B6

NetMirror's providers in Home's source picker and in the search results show their names without the
box.
