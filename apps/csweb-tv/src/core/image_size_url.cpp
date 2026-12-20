// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/image_size_url.hpp"

#include <algorithm>
#include <cstring>

namespace csweb::core {

namespace {
// Widths TMDB serves for every image type (posters, backdrops, stills, profiles, logos).
constexpr int kTmdbWidths[] = {92, 154, 185, 300, 342, 500, 780, 1280};
constexpr int kWsrvStep = 60;
constexpr int kWsrvMax = 1280;

bool at(const std::string &s, size_t pos, const char *text) { return s.compare(pos, std::strlen(text), text) == 0; }

std::string tmdb(const std::string &url, size_t host, int max_w) {
    const size_t size_at = host + std::strlen("image.tmdb.org/t/p/");
    const size_t slash = url.find('/', size_at);
    if (slash == std::string::npos) return url;
    const std::string size = url.substr(size_at, slash - size_at);
    int current = 0;
    if (size == "original") {
        current = 1 << 30;
    } else if (size.size() > 1 && size.size() < 6 && size[0] == 'w' &&
               std::all_of(size.begin() + 1, size.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        current = std::stoi(size.substr(1));
    } else {
        return url;  // h632 and the like
    }
    for (int w : kTmdbWidths) {
        if (w < max_w) continue;
        return w < current ? url.substr(0, size_at) + "w" + std::to_string(w) + url.substr(slash) : url;
    }
    return url;  // wider than TMDB's largest fixed width: the original
}

std::string wsrv(const std::string &url, size_t query, int max_w, int max_h) {
    if (query < url.size() && url[query] == '/') ++query;
    if (query >= url.size() || url[query] != '?') return url;
    bool has_url = false;
    for (size_t p = query + 1; p <= url.size();) {
        size_t amp = url.find('&', p);
        if (amp == std::string::npos) amp = url.size();
        const std::string name = url.substr(p, std::min(url.find('=', p), amp) - p);
        if (name == "url") has_url = true;
        for (const char *sized : {"w", "h", "fit", "dpr", "precrop", "cx", "cy", "cw", "ch", "trim"}) {
            if (name == sized) return url;  // the plugin chose a size or crop
        }
        p = amp + 1;
    }
    if (!has_url || std::max(max_w, max_h) > kWsrvMax) return url;
    const int w = (max_w + kWsrvStep - 1) / kWsrvStep * kWsrvStep;
    const int h = (max_h + kWsrvStep - 1) / kWsrvStep * kWsrvStep;
    return url + "&w=" + std::to_string(w) + "&h=" + std::to_string(h) + "&fit=inside&we";
}
}  // namespace

std::string sized_image_url(const std::string &url, int max_w, int max_h) {
    if (max_w <= 0 || max_h <= 0) return url;
    size_t host = 0;
    if (at(url, 0, "https://")) host = 8;
    else if (at(url, 0, "http://")) host = 7;
    else return url;
    if (at(url, host, "image.tmdb.org/t/p/")) return tmdb(url, host, max_w);
    if (at(url, host, "wsrv.nl")) return wsrv(url, host + std::strlen("wsrv.nl"), max_w, max_h);
    if (at(url, host, "images.weserv.nl")) return wsrv(url, host + std::strlen("images.weserv.nl"), max_w, max_h);
    return url;
}

}  // namespace csweb::core
