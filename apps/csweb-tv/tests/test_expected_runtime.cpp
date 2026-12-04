// SPDX-License-Identifier: GPL-3.0-or-later
// player/expected_runtime: runtimes from the plugin or TMDB, and the ids found in link data.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/expected_runtime.hpp"

#include <chrono>
#include <mutex>
#include <thread>

using namespace csweb::player;

namespace {

// TMDB answers by the start of the request path; everything else is a 404.
struct FakeTmdb : wnk::net::HttpTransport {
    std::mutex mu;
    std::vector<std::pair<std::string, std::string>> answers;  // path prefix, JSON body
    std::vector<std::string> asked;
    wnk::net::HttpResponse perform(const wnk::net::HttpRequest &req, const wnk::async::CancellationToken &) override {
        std::lock_guard<std::mutex> lock(mu);
        const std::string path = req.url.substr(std::string("https://api.themoviedb.org/3").size());
        asked.push_back(path.substr(0, path.find("api_key=")));
        wnk::net::HttpResponse r;
        r.status = 404;
        for (const auto &[prefix, body] : answers) {
            if (path.rfind(prefix, 0) == 0) {
                r.status = 200;
                r.body = body;
            }
        }
        return r;
    }
    std::string describe() const override { return "tmdb"; }
    size_t count() {
        std::lock_guard<std::mutex> lock(mu);
        return asked.size();
    }
};

struct Rig {
    std::shared_ptr<FakeTmdb> tmdb = std::make_shared<FakeTmdb>();
    wnk::async::WorkerPool pool{1};
    wnk::async::MainDispatcher main;
    wnk::net::HttpClient http{tmdb, pool, main};
    ExpectedRuntimeLookup lookup{http};
    wnk::async::Lifetime life;
    ~Rig() { pool.shutdown(std::chrono::seconds(2)); }

    // Looks `q` up and runs the main thread until the answer (or 2 s); false if none came.
    bool run(const RuntimeQuery &q, int64_t *ms, std::string *how, wnk::async::CancellationSource *cancel = nullptr) {
        bool done = false;
        lookup.look_up(q, cancel ? cancel->token() : wnk::async::CancellationToken{}, life.weak(),
                       [&](int64_t m, const std::string &h) {
                           done = true;
                           *ms = m;
                           *how = h;
                       });
        if (cancel) cancel->cancel();
        const auto until = std::chrono::steady_clock::now() + (cancel ? std::chrono::milliseconds(300) : std::chrono::milliseconds(2000));
        while (!done && std::chrono::steady_clock::now() < until) {
            main.drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        main.drain();
        return done;
    }
};

RuntimeQuery episode(MediaIds ids, std::string title = "Courage the Cowardly Dog", int year = 1999) {
    RuntimeQuery q;
    q.ids = std::move(ids);
    q.title = std::move(title);
    q.year = year;
    q.season = 1;
    q.episode = 1;
    return q;
}

}  // namespace

TEST("a plugin's runtime is in minutes, or seconds when over ten hours' worth") {
    CHECK_EQ(plugin_runtime_ms(22), int64_t(1'320'000));
    CHECK_EQ(plugin_runtime_ms(1320), int64_t(1'320'000));
    CHECK_EQ(plugin_runtime_ms(0), int64_t(0));
}

TEST("ids come from the link data: JSON fields, TMDB URLs, IMDb ids") {
    // CineStream's AllLoadLinksData
    MediaIds ids = ids_in_data(R"({"title":"Bob's Burgers","imdbId":"tt1561755","tmdbId":32726,"year":2011,"season":1,"episode":1})");
    CHECK_EQ(ids.tmdb, std::string("32726"));
    CHECK_EQ(ids.imdb, std::string("tt1561755"));
    ids = ids_in_data(R"({"tmdb_id":"2559","imdb_id":null})");
    CHECK_EQ(ids.tmdb, std::string("2559"));
    CHECK(ids.imdb.empty());
    ids = ids_in_data("tt0220880:1:1");  // Stremio-style episode data
    CHECK_EQ(ids.imdb, std::string("tt0220880"));
    ids = ids_in_data("https://www.themoviedb.org/tv/2559-courage-the-cowardly-dog");
    CHECK_EQ(ids.tmdb, std::string("2559"));
    ids = ids_in_data(R"({"tmdbId":0,"url":"https://h.example/watch/att12345678"})");
    CHECK(ids.tmdb.empty());
    CHECK(ids.imdb.empty());
}

TEST("TMDB requests and answers") {
    RuntimeQuery q = episode({});
    CHECK_EQ(tmdb_runtime_url(q, "2559"),
             std::string("https://api.themoviedb.org/3/tv/2559/season/1/episode/1?api_key=e6333b32409e02a4a6eba6fb7ff866bb"));
    CHECK_EQ(tmdb_search_url(q), std::string("https://api.themoviedb.org/3/search/tv?query=Courage%20the%20Cowardly%20Dog"
                                             "&first_air_date_year=1999&api_key=e6333b32409e02a4a6eba6fb7ff866bb"));
    CHECK_EQ(tmdb_find_url("tt0220880"),
             std::string("https://api.themoviedb.org/3/find/tt0220880?external_source=imdb_id&api_key=e6333b32409e02a4a6eba6fb7ff866bb"));
    CHECK_EQ(parse_tmdb_runtime(R"({"runtime":22})"), 22);
    CHECK_EQ(parse_tmdb_runtime(R"({"runtime":null})"), 0);
    int episode_minutes = -1;
    CHECK_EQ(parse_tmdb_find(R"({"movie_results":[],"tv_results":[{"id":2559}]})", false, &episode_minutes), std::string("2559"));
    CHECK_EQ(episode_minutes, 0);
    CHECK_EQ(parse_tmdb_find(R"({"tv_results":[],"tv_episode_results":[{"id":1,"runtime":11}]})", false, &episode_minutes),
             std::string());
    CHECK_EQ(episode_minutes, 11);
    CHECK_EQ(parse_tmdb_search(R"({"results":[{"id":603},{"id":604}]})"), std::string("603"));
    CHECK(episode({}, "").cache_key().empty());
    RuntimeQuery no_number = episode({});
    no_number.episode = 0;
    CHECK(no_number.cache_key().empty());
}

TEST("an IMDb id goes through TMDB's find, and the answer is kept for the session") {
    Rig rig;
    rig.tmdb->answers = {{"/find/tt0220880", R"({"tv_results":[{"id":2559}]})"},
                         {"/tv/2559/season/1/episode/1", R"({"runtime":11})"}};
    int64_t ms = 0;
    std::string how;
    REQUIRE(rig.run(episode({"", "tt0220880"}), &ms, &how));
    CHECK_EQ(ms, int64_t(660'000));
    CHECK(how.find("tv 2559 S1E1") != std::string::npos);
    CHECK_EQ(rig.tmdb->count(), size_t(2));
    REQUIRE(rig.run(episode({"", "tt0220880"}), &ms, &how));
    CHECK_EQ(ms, int64_t(660'000));
    CHECK_EQ(rig.tmdb->count(), size_t(2));
}

TEST("without ids the title is searched; not found is kept too") {
    Rig rig;
    rig.tmdb->answers = {{"/search/tv?query=Courage", R"({"results":[{"id":2559}]})"}};
    int64_t ms = -1;
    std::string how;
    REQUIRE(rig.run(episode({}), &ms, &how));
    CHECK_EQ(ms, int64_t(0));  // the episode is a 404
    CHECK_EQ(rig.tmdb->count(), size_t(2));
    REQUIRE(rig.run(episode({}), &ms, &how));
    CHECK_EQ(rig.tmdb->count(), size_t(2));
}

TEST("a cancelled lookup is not kept as not found") {
    Rig rig;
    rig.tmdb->answers = {{"/tv/32726/season/1/episode/1", R"({"runtime":22})"}};
    int64_t ms = 0;
    std::string how;
    wnk::async::CancellationSource cancel;
    CHECK(!rig.run(episode({"32726", ""}, "Bob's Burgers", 2011), &ms, &how, &cancel));
    REQUIRE(rig.run(episode({"32726", ""}, "Bob's Burgers", 2011), &ms, &how));
    CHECK_EQ(ms, int64_t(1'320'000));
}
