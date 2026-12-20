# Kit patch 0017: a collection scrolls by whole lines

Applies after 0016. Patch: `0017-collection-whole-lines.patch` (ui/src/collection.cpp,
ui/include/wnk/ui/collection.hpp, tests/unit/test_ui.cpp).

## Why

`CollectionView` kept the focused cell visible with half a line of margin on both sides. Going forwards
that shows half of the next card (there is more); going back it left the card before the focused one
cut in half at the start edge, its title clipped away, also where the start of the rail fit on screen.
CSWeb TV's Continue watching row with five cards, focused on the second, showed half of the first card
instead of all of it, and looked broken (seen on the LG B6).

## What

`ensure_visible` stops scrolling at line edges: forwards at the next line edge that still shows the
half-line margin after the focused cell, backwards at the edge of the line before the focused one
(that line is then whole). The line at the start edge is whole whenever the view is scrolled, except
at the end of the content, where the last line stands against the far edge. Wheel scrolling is
unchanged.

## Tests

`unit.ui`: a rail of 12 cells, 5.3 on screen, along and back: the scroll position is a line edge (or
the end) after every move; going back to the fifth cell shows the fourth whole; the second cell
scrolls the rail back to its start.

## Seen on the LG B6

Continue watching and the Home rows: going back along a row leaves no half card at the left edge; a
row whose start fits on screen goes back to its start.
