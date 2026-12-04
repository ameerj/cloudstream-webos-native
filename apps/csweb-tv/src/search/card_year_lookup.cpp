// SPDX-License-Identifier: GPL-3.0-or-later
#include "search/card_year_lookup.hpp"

#include "core/sha256.hpp"
#include "search/tmdb.hpp"

#include <nlohmann/json.hpp>

#include <regex>
#include <vector>

namespace csweb::search {

namespace {

using nlohmann::json;

constexpr const char *kKitsuApi = "https://kitsu.app/api/edge/anime";
constexpr const char *kSimklApi = "https://api.simkl.com";

std::vector<std::string> split(const std::string &s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == sep) {
            out.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

// A string member (as JSONObject.optString: empty when missing; null and other types count as empty).
std::string text(const json &j, const char *key) {
    if (!j.is_object()) return {};
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

const json &member(const json &j, const char *key) {
    static const json none;
    if (!j.is_object()) return none;
    auto it = j.find(key);
    return it != j.end() ? *it : none;
}

const json &first(const json &j, const char *key) {
    static const json none;
    const json &a = member(j, key);
    return a.is_array() && !a.empty() ? a.front() : none;
}

// date.take(4).toIntOrNull(), positive.
int year_of(const std::string &date) {
    const std::string y = date.substr(0, 4);
    if (y.empty() || y.find_first_not_of("0123456789") != std::string::npos) return 0;
    return std::stoi(y);
}

}  // namespace

std::string catalog_key(const std::string &url) {
    // CardYearLookup's patterns, tried in its order.
    static const std::regex tmdb(R"re(\{"id":(\d+),"type":"(movie|tv)")re");
    static const std::regex imdb(R"re(\{"id":"(tt\d+)")re");
    static const std::regex kitsu(R"re(\{"id":"kitsu:(\d+)")re");
    static const std::regex simkl(R"re(simkl\.com/(movies|tv|anime)/(\d+))re");
    std::smatch m;
    if (std::regex_search(url, m, tmdb)) return "tmdb:" + m[2].str() + ":" + m[1].str();
    if (std::regex_search(url, m, imdb)) return "imdb:" + m[1].str();
    if (std::regex_search(url, m, kitsu)) return "kitsu:" + m[1].str();
    if (std::regex_search(url, m, simkl)) return "simkl:" + m[1].str() + ":" + m[2].str();
    return {};
}

std::string catalog_url(const std::string &key) {
    const auto p = split(key, ':');
    const std::string tmdb_key = std::string("?api_key=") + kTmdbKey;
    if (p[0] == "tmdb" && p.size() == 3) return std::string(kTmdbApi) + "/" + p[1] + "/" + p[2] + tmdb_key;
    if (p[0] == "imdb" && p.size() == 2) return std::string(kTmdbApi) + "/find/" + p[1] + tmdb_key + "&external_source=imdb_id";
    // fields[anime]=startDate: the start date only (about 0.1 KB).
    if (p[0] == "kitsu" && p.size() == 2) return std::string(kKitsuApi) + "/" + p[1] + "?fields%5Banime%5D=startDate";
    if (p[0] == "simkl" && p.size() == 3) return std::string(kSimklApi) + "/" + p[1] + "/" + p[2];
    return {};
}

std::optional<int> year_from_catalog(const std::string &key, const std::string &body) {
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object()) return std::nullopt;
    const std::string kind = key.substr(0, key.find(':'));
    std::string date;
    if (kind == "tmdb") {
        date = text(j, "release_date");
        if (date.empty()) date = text(j, "first_air_date");
    } else if (kind == "imdb") {
        date = text(first(j, "movie_results"), "release_date");
        if (date.empty()) date = text(first(j, "tv_results"), "first_air_date");
    } else if (kind == "kitsu") {
        date = text(member(member(j, "data"), "attributes"), "startDate");
    } else if (kind == "simkl") {
        const json &y = member(j, "year");
        if (y.is_number_integer()) return y.get<long long>() > 0 ? static_cast<int>(y.get<long long>()) : 0;
        date = text(j, "year");
    }
    return year_of(date);
}

std::string plugin_key(const std::string &provider, const std::string &url) {
    return "plugin:" + core::Sha256::hex(provider + "\n" + url).substr(0, 20);
}

}  // namespace csweb::search
