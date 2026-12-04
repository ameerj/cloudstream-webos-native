// SPDX-License-Identifier: GPL-3.0-or-later
#include "search/card_years.hpp"

#include "search/card_year_lookup.hpp"

#include "wnk/log.hpp"

#include <algorithm>
#include <chrono>

namespace csweb::search {

namespace {
constexpr const char *kCat = "csweb";
constexpr size_t kMaxKeys = 2000;  // remembered card urls (CardYearLookup's keysByUrl)

int64_t wall_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
}  // namespace

// ---- Watch -----------------------------------------------------------------------------------------

CardYears::Watch::Watch(CardYears *owner, uint64_t id) : owner_(owner), alive_(owner->life_.weak()), id_(id) {}

CardYears::Watch::Watch(Watch &&o) noexcept : owner_(o.owner_), alive_(o.alive_), id_(o.id_) {
    o.owner_ = nullptr;
    o.id_ = 0;
}

CardYears::Watch &CardYears::Watch::operator=(Watch &&o) noexcept {
    if (this != &o) {
        reset();
        owner_ = o.owner_;
        alive_ = o.alive_;
        id_ = o.id_;
        o.owner_ = nullptr;
        o.id_ = 0;
    }
    return *this;
}

CardYears::Watch::~Watch() { reset(); }

void CardYears::Watch::reset() {
    // Cards may outlive the service at shutdown (views the Ui destroys last).
    if (owner_ != nullptr && alive_.alive()) owner_->unwatch(id_);
    owner_ = nullptr;
    id_ = 0;
}

// ---- CardYears -------------------------------------------------------------------------------------

CardYears::CardYears(wnk::net::HttpClient *http) : http_(http) {}

CardYears::~CardYears() { cancel_.cancel(); }

const std::string &CardYears::key_for(const std::string &provider, const std::string &url) {
    // The url patterns run once per card url, not every time a card is created.
    const std::string id = provider + "\n" + url;
    auto it = keys_.find(id);
    if (it != keys_.end()) return it->second;
    if (keys_.size() >= kMaxKeys) keys_.clear();
    return keys_.emplace(id, catalog_key(url)).first->second;
}

CardYears::Watch CardYears::watch(const std::string &provider, const std::string &url, OnYear on_year, Shown shown) {
    const std::string key = key_for(provider, url);
    if (key.empty() || !on_year) return {};
    const uint64_t id = next_id_++;
    Waiter &w = waiters_[id];
    w = Waiter{key, std::move(on_year), std::move(shown)};
    by_key_.emplace(key, id);
    if (const auto year = cache_.year(key)) {
        if (*year > 0) w.on_year(*year);
    } else {
        request(key);
    }
    return Watch(this, id);
}

void CardYears::unwatch(uint64_t id) {
    auto it = waiters_.find(id);
    if (it == waiters_.end()) return;
    auto range = by_key_.equal_range(it->second.key);
    for (auto k = range.first; k != range.second; ++k) {
        if (k->second == id) {
            by_key_.erase(k);
            break;
        }
    }
    waiters_.erase(it);
}

bool CardYears::any_shown(const std::string &key) const {
    auto range = by_key_.equal_range(key);
    for (auto k = range.first; k != range.second; ++k) {
        auto w = waiters_.find(k->second);
        if (w != waiters_.end() && (!w->second.shown || w->second.shown())) return true;
    }
    return false;
}

void CardYears::request(const std::string &key) {
    if (http_ == nullptr || running_.count(key) != 0 || cache_.failed_recently(key, wall_ms())) return;
    auto it = std::find(pending_.begin(), pending_.end(), key);
    if (it != pending_.end()) pending_.erase(it);
    pending_.push_back(key);  // shown again: the newest
    pump();
}

void CardYears::pump() {
    while (running_.size() < kMaxParallel && !pending_.empty()) {
        // The newest key a card on screen waits for, else the newest (its card was shown last).
        auto pick = std::prev(pending_.end());
        for (auto it = pending_.rbegin(); it != pending_.rend(); ++it) {
            if (any_shown(*it)) {
                pick = std::prev(it.base());
                break;
            }
        }
        const std::string key = *pick;
        pending_.erase(pick);
        if (cache_.year(key)) {
            deliver(key);
            continue;
        }
        if (!look_up(key)) {
            cache_.failed(key, wall_ms());
            ++failed_;
        }
    }
}

bool CardYears::look_up(const std::string &key) {
    wnk::net::HttpRequest req;
    req.url = catalog_url(key);
    if (req.url.empty()) return false;
    req.timeout_ms = 15000;
    req.max_response_bytes = 1u << 20;
    const auto start = std::chrono::steady_clock::now();
    running_.insert(key);
    // The url carries the TMDB key: only the catalog key is logged.
    const bool sent = http_->send(req, cancel_.token(), life_.weak(), [this, key, start](wnk::net::HttpResponse res) {
        std::optional<int> year;
        if (res.ok()) year = year_from_catalog(key, res.body);
        else if (res.error == wnk::net::NetError::None && res.status == 404) year = 0;  // not in the catalog
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        WNK_LOGD(kCat, "years: %s -> %s (HTTP %ld, %zu bytes, %lld ms)", key.c_str(),
                 year ? std::to_string(*year).c_str() : "failed", res.status, res.body.size(), static_cast<long long>(ms));
        finish(key, year);
    });
    if (!sent) running_.erase(key);
    return sent;
}

void CardYears::finish(const std::string &key, std::optional<int> year) {
    running_.erase(key);
    if (year) {
        cache_.put(key, *year);
        ++looked_up_;
        deliver(key);
    } else {
        cache_.failed(key, wall_ms());
        ++failed_;
    }
    if (running_.empty() && pending_.empty()) {
        WNK_LOGI(kCat, "years: lookups idle, %zu known (%d looked up, %d failed)", cache_.size(), looked_up_, failed_);
    }
    pump();
}

void CardYears::deliver(const std::string &key) {
    const auto year = cache_.year(key);
    if (!year || *year <= 0) return;
    auto range = by_key_.equal_range(key);
    for (auto k = range.first; k != range.second; ++k) {
        auto w = waiters_.find(k->second);
        if (w != waiters_.end()) w->second.on_year(*year);
    }
}

}  // namespace csweb::search
