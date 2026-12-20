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

TEST("what is stored comes back, oldest first, without failures that may be retried") {
    CardYearCache c;
    c.put("tmdb:movie:603", 1999);
    c.put("kitsu:210", 0);
    c.failed("imdb:tt1", 1000);
    c.failed("imdb:tt2", 1000 + CardYearCache::kRetryFailedMs);
    const auto j = c.to_json(1000 + CardYearCache::kRetryFailedMs + 1);
    CHECK_EQ(j["years"].dump(), std::string(R"([["tmdb:movie:603",1999],["kitsu:210",0]])"));
    CHECK_EQ(j["failed"].dump(), std::string(R"([["imdb:tt2",601000]])"));

    CardYearCache later;
    later.merge(j);
    CHECK_EQ(*later.year("tmdb:movie:603"), 1999);
    CHECK_EQ(*later.year("kitsu:210"), 0);
    CHECK(later.failed_recently("imdb:tt2", 601001));
    CHECK(!later.failed_recently("imdb:tt1", 601001));
}

TEST("what this launch learnt wins over the store, which counts as older") {
    CardYearCache c;
    c.put("a", 2001);
    c.failed("b", 5000);
    c.merge(nlohmann::json::parse(R"({"years":[["a",1990],["b",2002],["old",1980],["bad",null],[1,2]],
                                      "failed":[["a",5000],["c",7000]]})"));
    CHECK_EQ(*c.year("a"), 2001);
    CHECK_EQ(*c.year("b"), 2002);  // an answer stored by another launch beats a failure here
    CHECK(!c.failed_recently("b", 5001));
    CHECK(!c.failed_recently("a", 5001));
    CHECK(c.failed_recently("c", 7001));
    CHECK(!c.year("bad").has_value());
    CHECK_EQ(c.to_json(0)["years"].dump(), std::string(R"([["b",2002],["old",1980],["a",2001]])"));
    c.merge(nlohmann::json::parse("[]"));  // not a cache: ignored
    CHECK_EQ(c.size(), size_t(3));
}
