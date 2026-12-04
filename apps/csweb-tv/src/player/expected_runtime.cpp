// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/expected_runtime.hpp"

#include "core/http_url.hpp"
#include "search/tmdb.hpp"

#include "wnk/log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <regex>

namespace csweb::player {

namespace {
constexpr const char *kCat = "csweb";

bool all_digits(const std::string &s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool imdb_like(const std::string &s) {
    static const std::regex re("tt[0-9]{7,10}");
    return std::regex_match(s, re);
}

// A JSON id as text: strings as they are, whole numbers in decimal.
std::string id_text(const nlohmann::json &v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_unsigned()) return std::to_string(v.get<unsigned long long>());
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    return {};
}

// "tmdb_id" and "tmdbId" alike.
std::string key_form(const std::string &key) {
    std::string out;
    for (unsigned char c : key) {
        if (c != '_' && c != '-') out += static_cast<char>(std::tolower(c));
    }
    return out;
}

std::string with_key(const std::string &path) {
    return std::string(search::kTmdbApi) + path + (path.find('?') == std::string::npos ? "?" : "&") + "api_key=" + search::kTmdbKey;
}

std::string episode_text(const RuntimeQuery &q) {
    return q.movie ? std::string() : " S" + std::to_string(std::max(q.season, 1)) + "E" + std::to_string(q.episode);
}
}  // namespace

int64_t plugin_runtime_ms(long long value) {
    if (value <= 0) return 0;
    return value > 600 ? value * 1000 : value * 60'000;
}

MediaIds ids_in_data(const std::string &data) {
    MediaIds ids;
    const auto j = nlohmann::json::parse(data, nullptr, false);
    if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            const std::string k = key_form(it.key());
            const std::string v = id_text(it.value());
            if (ids.tmdb.empty() && (k == "tmdbid" || k == "tmdb") && all_digits(v) && v != "0") ids.tmdb = v;
            if (ids.imdb.empty() && (k == "imdbid" || k == "imdb") && imdb_like(v)) ids.imdb = v;
        }
    }
    std::smatch m;
    if (ids.tmdb.empty()) {
        static const std::regex url("themoviedb\\.org/(movie|tv)/([0-9]+)");
        if (std::regex_search(data, m, url)) ids.tmdb = m[2];
    }
    if (ids.imdb.empty()) {
        static const std::regex imdb("(^|[^A-Za-z0-9])(tt[0-9]{7,10})($|[^0-9])");
        if (std::regex_search(data, m, imdb)) ids.imdb = m[2];
    }
    return ids;
}

bool tmdb_type(const std::string &tv_type) {
    static const char *const kTypes[] = {"Movie", "AnimeMovie", "TvSeries", "Cartoon", "Anime", "OVA",
                                         "Documentary", "AsianDrama", "Torrent"};
    return tv_type.empty() || std::any_of(std::begin(kTypes), std::end(kTypes), [&](const char *t) { return tv_type == t; });
}

std::string RuntimeQuery::cache_key() const {
    if (!movie && episode <= 0) return {};
    std::string by;
    if (!ids.tmdb.empty()) by = "tmdb:" + ids.tmdb;
    else if (!ids.imdb.empty()) by = "imdb:" + ids.imdb;
    else if (!title.empty()) by = "title:" + title + "|" + std::to_string(year);
    else return {};
    return (movie ? "movie|" : "tv|") + by + episode_text(*this);
}

std::string tmdb_runtime_url(const RuntimeQuery &q, const std::string &tmdb_id) {
    if (q.movie) return with_key("/movie/" + tmdb_id);
    return with_key("/tv/" + tmdb_id + "/season/" + std::to_string(std::max(q.season, 1)) + "/episode/" +
                    std::to_string(q.episode));
}

std::string tmdb_find_url(const std::string &imdb_id) {
    return with_key("/find/" + core::encode_query_component(imdb_id) + "?external_source=imdb_id");
}

std::string tmdb_search_url(const RuntimeQuery &q) {
    std::string path = std::string(q.movie ? "/search/movie" : "/search/tv") + "?query=" + core::encode_query_component(q.title);
    if (q.year > 0) path += (q.movie ? "&year=" : "&first_air_date_year=") + std::to_string(q.year);
    return with_key(path);
}

int parse_tmdb_runtime(const std::string &body) {
    const auto j = nlohmann::json::parse(body, nullptr, false);
    if (!j.is_object()) return 0;
    const auto it = j.find("runtime");
    return it != j.end() && it->is_number() ? std::max(0, it->get<int>()) : 0;
}

std::string parse_tmdb_find(const std::string &body, bool movie, int *episode_runtime) {
    if (episode_runtime) *episode_runtime = 0;
    const auto j = nlohmann::json::parse(body, nullptr, false);
    if (!j.is_object()) return {};
    auto first = [&j](const char *list) -> const nlohmann::json * {
        const auto it = j.find(list);
        if (it == j.end() || !it->is_array() || it->empty() || !(*it)[0].is_object()) return nullptr;
        return &(*it)[0];
    };
    if (const nlohmann::json *r = first(movie ? "movie_results" : "tv_results")) {
        const auto id = r->find("id");
        if (id != r->end()) return id_text(*id);
    }
    if (!movie && episode_runtime) {
        if (const nlohmann::json *e = first("tv_episode_results")) {
            const auto rt = e->find("runtime");
            if (rt != e->end() && rt->is_number()) *episode_runtime = std::max(0, rt->get<int>());
        }
    }
    return {};
}

std::string parse_tmdb_search(const std::string &body) {
    const auto j = nlohmann::json::parse(body, nullptr, false);
    if (!j.is_object()) return {};
    const auto results = j.find("results");
    if (results == j.end() || !results->is_array() || results->empty() || !(*results)[0].is_object()) return {};
    const auto id = (*results)[0].find("id");
    return id != (*results)[0].end() ? id_text(*id) : std::string();
}

struct ExpectedRuntimeLookup::Job {
    RuntimeQuery q;
    std::string key;
    wnk::async::CancellationToken token;
    wnk::async::Lifetime::Weak owner;
    Done done;
};

void ExpectedRuntimeLookup::look_up(const RuntimeQuery &q, wnk::async::CancellationToken token,
                                    wnk::async::Lifetime::Weak owner, Done done) {
    auto job = std::make_shared<Job>(Job{q, q.cache_key(), std::move(token), std::move(owner), std::move(done)});
    if (job->key.empty()) {
        finish(job, 0, "nothing to look it up by", false);
        return;
    }
    if (const auto it = cache_.find(job->key); it != cache_.end()) {
        finish(job, it->second.ms, it->second.how + " (this session)", false);
        return;
    }
    if (!q.ids.tmdb.empty()) {
        fetch_runtime(job, q.ids.tmdb, (q.movie ? "movie " : "tv ") + q.ids.tmdb + episode_text(q) + " (TMDB id from the link data)");
    } else if (!q.ids.imdb.empty()) {
        find(job);
    } else {
        search(job);
    }
}

void ExpectedRuntimeLookup::get(const std::shared_ptr<Job> &job, const std::string &url,
                                std::function<void(const wnk::net::HttpResponse &)> next) {
    wnk::net::HttpRequest req;
    req.url = url;
    // A cancelled job gets no answer and is not kept: it is looked up again next time.
    const bool sent = http_.send(req, job->token, life_.weak(), [next = std::move(next)](wnk::net::HttpResponse r) { next(r); });
    if (!sent) finish(job, 0, "TMDB could not be asked", false);
}

void ExpectedRuntimeLookup::find(const std::shared_ptr<Job> &job) {
    get(job, tmdb_find_url(job->q.ids.imdb), [this, job](const wnk::net::HttpResponse &r) {
        const std::string what = "IMDb " + job->q.ids.imdb;
        if (!r.ok()) {
            finish(job, 0, what + ": TMDB find failed (" + (r.error == wnk::net::NetError::None ? std::to_string(r.status) : wnk::net::error_name(r.error)) + ")",
                   r.error == wnk::net::NetError::None && r.status == 404);
            return;
        }
        int episode_minutes = 0;
        const std::string id = parse_tmdb_find(r.body, job->q.movie, &episode_minutes);
        if (episode_minutes > 0) {
            finish(job, episode_minutes * 60'000LL, "the episode " + what + " on TMDB", true);
        } else if (!id.empty()) {
            fetch_runtime(job, id, (job->q.movie ? "movie " : "tv ") + id + episode_text(job->q) + " (TMDB id of " + what + ")");
        } else if (!job->q.title.empty()) {
            search(job);
        } else {
            finish(job, 0, what + ": not on TMDB", true);
        }
    });
}

void ExpectedRuntimeLookup::search(const std::shared_ptr<Job> &job) {
    const std::string what = "\"" + job->q.title + "\"" + (job->q.year > 0 ? " (" + std::to_string(job->q.year) + ")" : std::string());
    if (job->q.title.empty()) {
        finish(job, 0, "no id or title", true);
        return;
    }
    get(job, tmdb_search_url(job->q), [this, job, what](const wnk::net::HttpResponse &r) {
        if (!r.ok()) {
            finish(job, 0, "TMDB search for " + what + " failed", false);
            return;
        }
        const std::string id = parse_tmdb_search(r.body);
        if (id.empty()) {
            finish(job, 0, "TMDB found nothing for " + what, true);
            return;
        }
        fetch_runtime(job, id, (job->q.movie ? "movie " : "tv ") + id + episode_text(job->q) + " (TMDB search for " + what + ")");
    });
}

void ExpectedRuntimeLookup::fetch_runtime(const std::shared_ptr<Job> &job, const std::string &tmdb_id, const std::string &how) {
    get(job, tmdb_runtime_url(job->q, tmdb_id), [this, job, how](const wnk::net::HttpResponse &r) {
        if (!r.ok()) {
            const bool missing = r.error == wnk::net::NetError::None && r.status == 404;
            finish(job, 0, how + (missing ? ": not on TMDB" : ": TMDB failed"), missing);
            return;
        }
        const int minutes = parse_tmdb_runtime(r.body);
        finish(job, minutes * 60'000LL, minutes > 0 ? how : how + ": no runtime on TMDB", true);
    });
}

void ExpectedRuntimeLookup::finish(const std::shared_ptr<Job> &job, int64_t ms, const std::string &how, bool keep) {
    if (keep) {
        cache_[job->key] = Known{ms, how};
        WNK_LOGD(kCat, "runtime: kept %lld ms for %s", static_cast<long long>(ms), how.c_str());
    }
    if (job->owner.alive() && !job->token.cancelled() && job->done) job->done(ms, how);
}

}  // namespace csweb::player
