// SPDX-License-Identifier: GPL-3.0-or-later
//
// How long the episode or movie being played should be, to check its sources against
// (player/source_duration_matcher), found as the CloudStream fork for Fire TV finds it
// (ExpectedRuntimeLookup): the plugin's own runtime first (Episode.runTime, a movie's
// LoadResponse.duration, in minutes), else TMDB's: the movie's runtime or the episode's, by its TMDB
// id, or by an IMDb id through TMDB's /find. The ids come from the plugin's link data, which the
// runtime passes as it is (CineStream's is JSON with tmdbId and imdbId); without either, TMDB's first
// search result for the title (and year) is used. One to three small requests per episode with the
// app's TMDB key (search/tmdb.hpp), kept for the session; a lookup that was cancelled is not kept, and
// neither is one that failed on the network.
#pragma once

#include "wnk/async/async.hpp"
#include "wnk/net/http.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace csweb::player {

// A plugin's runtime in ms (minutes; over 600 taken as seconds, as the fork does: no episode is ten
// hours long); 0 when there is none.
int64_t plugin_runtime_ms(long long value);

// TMDB and IMDb ids in a plugin's link data: a JSON object's tmdbId / tmdb_id / tmdb and imdbId /
// imdb_id / imdb, else a themoviedb.org/movie|tv/<id> URL or an IMDb id ("tt" and 7 to 10 digits)
// anywhere in it.
struct MediaIds {
    std::string tmdb, imdb;
};
MediaIds ids_in_data(const std::string &data);

// Whether TMDB can know a runtime for a CloudStream TvType ("Live", "NSFW" and the like: no).
bool tmdb_type(const std::string &tv_type);

struct RuntimeQuery {
    bool movie = false;
    MediaIds ids;
    std::string title;
    int year = 0, season = 0, episode = 0;
    // The session cache's key; "" when nothing can be looked up (no id or title, an episode without a number).
    std::string cache_key() const;
};

// TMDB's API for it (CloudStream's public key).
std::string tmdb_runtime_url(const RuntimeQuery &q, const std::string &tmdb_id);
std::string tmdb_find_url(const std::string &imdb_id);
std::string tmdb_search_url(const RuntimeQuery &q);
int parse_tmdb_runtime(const std::string &body);  // "runtime" in minutes, 0 when none
// The id of /find's first movie or TV show result. An episode's own IMDb id finds the episode itself:
// its runtime (minutes) then goes to `episode_runtime`.
std::string parse_tmdb_find(const std::string &body, bool movie, int *episode_runtime);
std::string parse_tmdb_search(const std::string &body);  // the first result's id

// The TMDB lookup, with its session cache. Lives as long as the app (app::Services::expected_runtime).
class ExpectedRuntimeLookup {
 public:
    // `ms` is 0 when TMDB does not know it; `how` says what was asked, for the log.
    using Done = std::function<void(int64_t ms, const std::string &how)>;

    explicit ExpectedRuntimeLookup(wnk::net::HttpClient &http) : http_(http) {}

    // `done` runs on the main thread (at once when cached), unless `token` is cancelled or `owner` died.
    void look_up(const RuntimeQuery &q, wnk::async::CancellationToken token, wnk::async::Lifetime::Weak owner, Done done);

 private:
    struct Job;
    void get(const std::shared_ptr<Job> &job, const std::string &url, std::function<void(const wnk::net::HttpResponse &)> next);
    void find(const std::shared_ptr<Job> &job);
    void search(const std::shared_ptr<Job> &job);
    void fetch_runtime(const std::shared_ptr<Job> &job, const std::string &tmdb_id, const std::string &how);
    void finish(const std::shared_ptr<Job> &job, int64_t ms, const std::string &how, bool keep);

    struct Known {
        int64_t ms = 0;
        std::string how;
    };
    wnk::net::HttpClient &http_;
    std::map<std::string, Known> cache_;
    wnk::async::Lifetime life_;
};

}  // namespace csweb::player
