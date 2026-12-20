# Kit patch 0009: SegmentReader::stop_after_reading

Applies after 0008. Patch: `0009-segment-stop-after-reading.patch` (net/include/wnk/net/segment_reader.hpp,
net/src/segment_reader.cpp, tests/unit/test_segment_reader.cpp).

## Why

A bitrate switch ends the current rendition's reader with `stop_after_current()`: after the part being
*downloaded*, which with an adaptive source's read-ahead (12 s by default) is several segments past
what the demuxer reads. For a quality the viewer picks (0010) that is a 12-20 s wait before anything
changes.

## What

`stop_after_reading()` ends the stream after the part being *read* (at once when the reader stands
exactly between two parts), drops what was downloaded beyond it and stops a later transfer in flight
(`store()` refuses it, the download thread ends cleanly), so the demuxer still meets a clean end at a
segment boundary.

## Tests

`unit.segment_reader`: everything downloaded and the reader inside part 1 ends after part 1 (the rest
of part 1 exactly, a clean end, idempotent); at a part boundary nothing more; part 0 still downloading
completes and ends; a later part in transfer is abandoned with a clean end. Repeated 8 times.
