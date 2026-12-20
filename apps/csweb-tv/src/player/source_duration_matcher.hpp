// SPDX-License-Identifier: GPL-3.0-or-later
//
// Whether a source's video is as long as the episode or movie that should be playing, as the
// CloudStream fork for Fire TV decides it (SourceDurationMatcher): sources that play something else
// (another episode, a whole movie, a trailer) are a very different length from the rest. Lengths are
// in milliseconds; 0 means unknown.
#pragma once

#include <cstdint>
#include <vector>

namespace csweb::player::duration_match {

// Within 25 % (and at least 5 minutes) of `reference_ms`: cuts, intros and credits vary.
bool is_close(int64_t duration_ms, int64_t reference_ms);

// The length sources are compared against: `expected_ms` (the runtime from the plugin or TMDB) if
// some source agrees with it or the sources do not agree among themselves; otherwise the length a
// strict majority (at least 2) of the known `durations_ms` agree on, so wrong runtime metadata does not
// flag every source. 0 when there is none.
int64_t reference_ms(const std::vector<int64_t> &durations_ms, int64_t expected_ms);

// Index of the length nearest to `expected_ms` (by ratio, within 3x), or -1. Only a tie breaker for
// when nothing fits: an episode listed as an 11 minute segment is much more likely the 22 minute
// source than the 78 minute one.
int closest_index(const std::vector<int64_t> &durations_ms, int64_t expected_ms);

}  // namespace csweb::player::duration_match
