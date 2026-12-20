# Kit patch 0019: SubtitleView::set_text_area

Applies after 0018. Patch: `0019-subtitle-text-area.patch` (media/include/wnk/media/subtitle_view.hpp,
media/src/subtitle_view.cpp, tests/unit/test_subtitle_view.cpp).

## Why

`SubtitleView` centres and wraps text cues across the video rectangle. CSWeb TV opens a side panel over
the right of the playing video (sources, quality and audio, subtitles, speed; 820 px wide), in which
the viewer changes things while the video plays on behind it. The subtitles ran under the panel and
were cut in half by it (seen on the LG B6 with Bob's Burgers).

## What

`set_text_area(rect)`: text cues are centred and wrapped within `rect` instead of the video's width;
their size and their height on screen (the bottom margin) still follow the video. Bitmap (PGS, DVD,
DVB) and ASS subtitles are placed on the picture and keep the video rectangle. An empty rectangle,
the default, is the video's.

## Tests

`unit.subtitle_view`: with a text area of 1100 px a line is centred in it at the usual height and long
text wraps to its width; with the area cleared the line is centred on the video again.

## Seen on the LG B6

With the player's side panel open, subtitles are centred in the picture left of the panel.
