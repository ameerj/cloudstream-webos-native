// SPDX-License-Identifier: GPL-3.0-or-later
// player/source_duration_matcher: the CloudStream fork's SourceDurationMatcherTest.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/source_duration_matcher.hpp"

using namespace csweb::player::duration_match;

namespace {
int64_t min(int m) { return m * 60'000LL; }
}  // namespace

TEST("closeness allows small differences only") {
    CHECK(is_close(min(21), min(22)));
    CHECK(is_close(min(26), min(22)));  // 5 minute minimum tolerance
    CHECK(!is_close(min(45), min(22)));
    CHECK(is_close(min(130), min(110)));  // 25 % for long movies
    CHECK(!is_close(min(78), min(22)));
}

TEST("the majority of sources is the reference without a runtime") {
    CHECK_EQ(reference_ms({min(78), min(22), min(22)}, 0), min(22));
    CHECK_EQ(reference_ms({min(45), min(21), min(21), min(21), min(22)}, 0), min(21));
}

TEST("no reference without a clear majority") {
    CHECK_EQ(reference_ms({min(78), min(22)}, 0), int64_t(0));
    CHECK_EQ(reference_ms({min(78), min(78), min(22), min(22)}, 0), int64_t(0));
    CHECK_EQ(reference_ms({min(22)}, 0), int64_t(0));
    CHECK_EQ(reference_ms({}, 0), int64_t(0));
}

TEST("the runtime from the plugin wins when a source matches it") {
    CHECK_EQ(reference_ms({min(78), min(78), min(22)}, min(22)), min(22));
    CHECK_EQ(reference_ms({}, min(22)), min(22));
}

TEST("sources overrule a runtime none of them matches") {
    CHECK_EQ(reference_ms({min(22), min(22), min(22)}, min(11)), min(22));
}

TEST("closest to the runtime breaks ties when nothing fits") {
    // Castle's 78 minute movie vs a 22 minute source for an episode listed as 11 minutes
    CHECK_EQ(closest_index({min(78), min(22), 0}, min(11)), 1);
    CHECK_EQ(closest_index({min(78), 0}, min(11)), -1);
    CHECK_EQ(closest_index({min(22)}, 0), -1);
}
