// SPDX-License-Identifier: GPL-3.0-or-later
// search/card_year_cache: what the cards' year lookups remember.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "search/card_year_cache.hpp"

using namespace csweb::search;

TEST("a failed lookup is not repeated for ten minutes") {
    CardYearCache c;
    c.failed("tmdb:movie:1", 1000000);
    CHECK(c.failed_recently("tmdb:movie:1", 1000000 + 9 * 60 * 1000));
    CHECK(!c.failed_recently("tmdb:movie:1", 1000000 + 10 * 60 * 1000));
    CHECK(!c.failed_recently("tmdb:movie:2", 1000000));
    // A clock set back (the TV's time arrived after the failure) does not hold the lookup back.
    CHECK(!c.failed_recently("tmdb:movie:1", 1000));
}

TEST("an answer forgets the failure; no year is an answer too") {
    CardYearCache c;
    c.failed("kitsu:1", 5000);
    c.put("kitsu:1", 0);
    CHECK(!c.failed_recently("kitsu:1", 5001));
    CHECK_EQ(*c.year("kitsu:1"), 0);
    CHECK(!c.year("kitsu:2").has_value());
}

TEST("beyond the cap the oldest years go first") {
    CardYearCache c;
    for (size_t i = 0; i < CardYearCache::kMaxYears; i++) c.put("k" + std::to_string(i), 2000);
    c.put("k0", 1999);  // known already: updated, not added
    CHECK_EQ(c.size(), CardYearCache::kMaxYears);
    c.put("new", 2024);
    CHECK_EQ(c.size(), CardYearCache::kMaxYears);
    CHECK(!c.year("k0").has_value());
    CHECK_EQ(*c.year("k1"), 2000);
    CHECK_EQ(*c.year("new"), 2024);
}
