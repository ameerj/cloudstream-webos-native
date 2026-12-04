// SPDX-License-Identifier: GPL-3.0-or-later
// search/card_year_lookup against the Fire TV fork's CardYearLookupTest.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "search/card_year_lookup.hpp"

using namespace csweb::search;

TEST("card urls map to their catalog") {
    CHECK_EQ(catalog_key(R"({"id":843906,"type":"movie","aniId":null,"malId":null})"), std::string("tmdb:movie:843906"));
    CHECK_EQ(catalog_key(R"({"id":32726,"type":"tv"})"), std::string("tmdb:tv:32726"));
    CHECK_EQ(catalog_key(R"({"id":"tt1561755","type":"series"})"), std::string("imdb:tt1561755"));
    // Anime cards are typed "series" or "movie", not "anime"
    CHECK_EQ(catalog_key(R"({"id":"kitsu:210","type":"series"})"), std::string("kitsu:210"));
    CHECK_EQ(catalog_key("https://simkl.com/tv/2464781/spider-noir"), std::string("simkl:tv:2464781"));
    CHECK_EQ(catalog_key("https://simkl.com/movies/53536/the-matrix"), std::string("simkl:movies:53536"));
}

TEST("urls without a catalog id have no key (their plugin is asked instead)") {
    CHECK(catalog_key("https://net52.cc/82662593").empty());
    CHECK(catalog_key("https://net52.cc/post?id=82662593&ott=nf").empty());
    CHECK(catalog_key(R"({"id":"abc","type":"movie"})").empty());
    CHECK(catalog_key(R"({"id":12,"type":"anime"})").empty());
    CHECK(catalog_key("").empty());
}

TEST("a card asking its plugin is keyed by provider and url") {
    const std::string url = "https://net52.cc/post?id=82662593&ott=nf";
    const std::string k = plugin_key("NetMirror", url);
    CHECK(is_plugin_key(k));
    CHECK_EQ(k, plugin_key("NetMirror", url));
    CHECK(k != plugin_key("NetMirror", url + "0"));
    CHECK(k != plugin_key("Other", url));
    CHECK(k.size() < 30);  // thousands are stored
    CHECK(!is_plugin_key("tmdb:movie:603"));
    CHECK(catalog_url(k).empty());
}

TEST("each catalog is asked for its one entry") {
    CHECK_EQ(catalog_url("tmdb:movie:603"),
             std::string("https://api.themoviedb.org/3/movie/603?api_key=e6333b32409e02a4a6eba6fb7ff866bb"));
    CHECK_EQ(catalog_url("imdb:tt0133093"), std::string("https://api.themoviedb.org/3/find/tt0133093"
                                                        "?api_key=e6333b32409e02a4a6eba6fb7ff866bb&external_source=imdb_id"));
    CHECK_EQ(catalog_url("kitsu:210"), std::string("https://kitsu.app/api/edge/anime/210?fields%5Banime%5D=startDate"));
    CHECK_EQ(catalog_url("simkl:tv:2464781"), std::string("https://api.simkl.com/tv/2464781"));
    CHECK(catalog_url("plugin:abc").empty());
    CHECK(catalog_url("tmdb:603").empty());
}

TEST("the year is read from each catalog's answer") {
    CHECK_EQ(*year_from_catalog("tmdb:movie:1", R"({"release_date":"2021-05-01"})"), 2021);
    CHECK_EQ(*year_from_catalog("tmdb:tv:1", R"({"first_air_date":"2011-01-09"})"), 2011);
    CHECK_EQ(*year_from_catalog("imdb:tt1", R"({"movie_results":[],"tv_results":[{"first_air_date":"2011-01-09"}]})"), 2011);
    CHECK_EQ(*year_from_catalog("imdb:tt2", R"({"movie_results":[{"release_date":"1980-06-27"}]})"), 1980);
    CHECK_EQ(*year_from_catalog("kitsu:210", R"({"data":{"attributes":{"startDate":"1996-01-08"}}})"), 1996);
    CHECK_EQ(*year_from_catalog("simkl:tv:1", R"({"title":"x","year":2026})"), 2026);
}

TEST("missing or empty dates mean no year") {
    CHECK_EQ(*year_from_catalog("imdb:tt3", R"({"movie_results":[],"tv_results":[]})"), 0);
    CHECK_EQ(*year_from_catalog("tmdb:movie:2", R"({"release_date":""})"), 0);
    CHECK_EQ(*year_from_catalog("tmdb:movie:3", R"({"release_date":null,"first_air_date":null})"), 0);
    CHECK_EQ(*year_from_catalog("kitsu:1", R"({"data":{"attributes":{"startDate":null}}})"), 0);
    CHECK_EQ(*year_from_catalog("simkl:tv:2", R"({"title":"x","year":null})"), 0);
}

TEST("an answer that is not a JSON object is a failed lookup") {
    CHECK(!year_from_catalog("tmdb:movie:1", "").has_value());
    CHECK(!year_from_catalog("tmdb:movie:1", "<html>Too many requests</html>").has_value());
    CHECK(!year_from_catalog("kitsu:1", "[]").has_value());
}
