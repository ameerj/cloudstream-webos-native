// SPDX-License-Identifier: GPL-3.0-or-later
#include "search/card_years.hpp"

#include "core/guard.hpp"
#include "runtime/runtime_types.hpp"
#include "search/card_year_lookup.hpp"

#include "wnk/log.hpp"
#include "wnk/storage/blob.hpp"

#include <algorithm>
#include <chrono>

namespace csweb::search {

namespace {
constexpr const char *kCat = "csweb";
constexpr size_t kMaxKeys = 2000;  // remembered card urls (CardYearLookup's keysByUrl)
constexpr const char *kBlob = "card-years";
constexpr size_t kMaxBytes = 1u << 20;  // 5000 years are about 150 KB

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

CardYears::CardYears(Deps deps) : deps_(deps) { load(); }

CardYears::~CardYears() {
    save();  // what was learnt since the lookups were last idle
    cancel_.cancel();
}

void CardYears::load() {
    if (deps_.kv == nullptr || deps_.pool == nullptr || deps_.main == nullptr) {
        loaded_ = true;
        return;
    }
    auto *kv = deps_.kv;
    auto w = writer_;
    const bool queued = wnk::async::run_then_post<std::string>(
        *deps_.pool, *deps_.main, life_.weak(), {},
        [kv, w](const wnk::async::CancellationToken &) {
            std::lock_guard<std::mutex> lock(w->mu);
            std::string data;
            wnk::storage::BlobStore(*kv, kMaxBytes).get(kBlob, &data);
            return data;
        },
        [this](std::string data) { loaded(data); });
    if (!queued) loaded_ = true;
}

void CardYears::loaded(const std::string &stored) {
    const size_t learnt = cache_.size();
    if (!stored.empty()) cache_.merge(nlohmann::json::parse(stored, nullptr, false));
    loaded_ = true;
    WNK_LOGI(kCat, "years: %zu stored", cache_.size() - learnt);
    // Cards shown while the store was read: those it knows get their year now, the others are asked.
    std::set<std::string> keys;
    for (const auto &kv : by_key_) keys.insert(kv.first);
    for (const std::string &k : keys) deliver(k);
    pump();
}

void CardYears::save() {
    if (!dirty_ || deps_.kv == nullptr || deps_.pool == nullptr) return;
    dirty_ = false;
    auto *kv = deps_.kv;
    const std::string data = cache_.to_json(wall_ms()).dump();
    const uint64_t seq = ++seq_;
    auto w = writer_;
    deps_.pool->submit([kv, data, seq, w](const wnk::async::CancellationToken &) {
        std::lock_guard<std::mutex> lock(w->mu);
        if (seq <= w->written) return;
        w->written = seq;
        if (wnk::storage::BlobStore(*kv, kMaxBytes).put(kBlob, data) != wnk::storage::Status::Ok) {
            WNK_LOGW(kCat, "years: not saved (%zu bytes)", data.size());
        }
    });
}

const std::string &CardYears::key_for(const std::string &provider, const std::string &url) {
    // The url patterns run once per card url, not every time a card is created.
    const std::string id = provider + "\n" + url;
    auto it = keys_.find(id);
    if (it != keys_.end()) return it->second;
    if (keys_.size() >= kMaxKeys) keys_.clear();
    std::string key = catalog_key(url);
    // No catalog id: the card's own plugin knows its year.
    if (key.empty() && deps_.runtime != nullptr && !provider.empty() && !url.empty()) key = plugin_key(provider, url);
    return keys_.emplace(id, std::move(key)).first->second;
}

CardYears::Watch CardYears::watch(const std::string &provider, const std::string &url, OnYear on_year, Shown shown) {
    const std::string key = key_for(provider, url);
    if (key.empty() || !on_year) return {};
    const uint64_t id = next_id_++;
    Waiter &w = waiters_[id];
    w = Waiter{key, provider, url, std::move(on_year), std::move(shown)};
    by_key_.emplace(key, id);
    if (const auto year = cache_.year(key)) {
        if (*year > 0) w.on_year(*year);
    } else {
        request(key);
    }
    return Watch(this, id);
}

void CardYears::remember(const std::string &provider, const std::string &url, int year) {
    const std::string key = key_for(provider, url);
    if (key.empty()) return;
    const auto known = cache_.year(key);
    if (known && (*known > 0 || year <= 0)) return;
    if (year <= 0 && !is_plugin_key(key)) return;
    cache_.put(key, year);
    dirty_ = true;
    deliver(key);
    if (running() == 0 && pending_.empty()) save();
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

bool CardYears::any_shown(const std::string &key) const { return shown_waiter(key) != nullptr; }

const CardYears::Waiter *CardYears::shown_waiter(const std::string &key) const {
    auto range = by_key_.equal_range(key);
    for (auto k = range.first; k != range.second; ++k) {
        auto w = waiters_.find(k->second);
        if (w != waiters_.end() && (!w->second.shown || w->second.shown())) return &w->second;
    }
    return nullptr;
}

void CardYears::request(const std::string &key) {
    if (cache_.failed_recently(key, wall_ms())) return;
    if (is_plugin_key(key)) {
        if (plugin_running_.count(key) != 0) return;
        auto it = std::find(plugin_pending_.begin(), plugin_pending_.end(), key);
        if (it != plugin_pending_.end()) plugin_pending_.erase(it);
        plugin_pending_.push_back(key);  // started by pump() once the runtime is idle
        pump();
        return;
    }
    if (deps_.http == nullptr || running_.count(key) != 0) return;
    auto it = std::find(pending_.begin(), pending_.end(), key);
    if (it != pending_.end()) pending_.erase(it);
    pending_.push_back(key);  // shown again: the newest
    pump();
}

void CardYears::pump() {
    if (!loaded_) return;  // the store may know them
    while (running() < kMaxParallel && !pending_.empty()) {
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
        if (cache_.failed_recently(key, wall_ms())) continue;  // a failure the store remembered
        if (!look_up(key)) {
            cache_.failed(key, wall_ms());
            ++failed_;
        }
    }
    pump_plugins();
    if (running() == 0 && pending_.empty() && dirty_) {
        WNK_LOGI(kCat, "years: lookups idle, %zu known (%d looked up, %d failed)", cache_.size(), looked_up_, failed_);
        save();
    }
}

bool CardYears::runtime_idle() const {
    return deps_.runtime != nullptr && deps_.runtime->state() == runtime::RuntimeClient::State::Ready &&
           deps_.runtime->open_requests() <= plugin_running_.size();
}

void CardYears::pump_plugins() {
    // After the catalog lookups (they take the free slots first), and only while the runtime has
    // nothing else to do.
    if (plugin_pending_.empty() || !pending_.empty() || !runtime_idle()) return;
    for (auto it = plugin_pending_.end(); it != plugin_pending_.begin() && running() < kMaxParallel;) {
        --it;  // newest first
        const std::string key = *it;
        if (!waited_for(key) || cache_.year(key) || cache_.failed_recently(key, wall_ms())) {
            it = plugin_pending_.erase(it);  // no card left (asked again when one is created), or known
            if (cache_.year(key)) deliver(key);
            continue;
        }
        const Waiter *card = shown_waiter(key);
        if (card == nullptr) continue;  // not on screen: waits
        if (deps_.has_provider && !deps_.has_provider(card->provider)) continue;  // its plugin is not loaded (yet)
        const Waiter target = *card;
        it = plugin_pending_.erase(it);
        if (!look_up_plugin(key, target)) break;
    }
}

bool CardYears::look_up_plugin(const std::string &key, const Waiter &card) {
    auto year = std::make_shared<int>(-1);  // from the details event; -1 until one comes
    const auto start = std::chrono::steady_clock::now();
    // limit 0: no episodes, only the details; a slow site does not hold a runtime worker long.
    const auto id = deps_.runtime->request(
        {{"op", "details"}, {"provider", card.provider}, {"url", card.url}, {"limit", 0}, {"timeout", 20}},
        [year](const nlohmann::json &e) {
            if (e.value("event", "") == "details") *year = std::max(0, runtime::parse_details(e).year);
        },
        core::guarded(life_.weak(), [this, key, year, start, provider = card.provider](bool, const std::string &error) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            WNK_LOGD(kCat, "years: %s's details -> %s (%lld ms)", provider.c_str(),
                     *year >= 0 ? std::to_string(*year).c_str() : error.c_str(), static_cast<long long>(ms));
            finish_plugin(key, *year, error);
        }));
    if (id == 0) return false;
    plugin_running_[key] = PluginLookup{id, false};
    return true;
}

void CardYears::finish_plugin(const std::string &key, int year, const std::string &) {
    auto it = plugin_running_.find(key);
    const bool cancelled = it != plugin_running_.end() && it->second.cancelled;
    if (it != plugin_running_.end()) plugin_running_.erase(it);
    if (year >= 0) {
        // The details came (a request that ended early, or was cancelled after them, still told the year).
        dirty_ = true;
        cache_.put(key, year);
        ++looked_up_;
        deliver(key);
    } else if (cancelled) {
        if (waited_for(key)) plugin_pending_.push_front(key);  // asked again later, after newer cards
    } else {
        dirty_ = true;
        cache_.failed(key, wall_ms());
        ++failed_;
    }
    pump();
}

void CardYears::tick() {
    if (!plugin_running_.empty()) {
        // Another request (the viewer's, a screen's) is waiting or running: make room for it.
        const bool others = deps_.runtime->open_requests() > plugin_running_.size();
        for (auto &[key, lookup] : plugin_running_) {
            if (lookup.cancelled || (!others && any_shown(key))) continue;
            lookup.cancelled = true;
            deps_.runtime->cancel(lookup.id);
        }
    }
    if (!plugin_pending_.empty()) pump();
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
    const bool sent = deps_.http->send(req, cancel_.token(), life_.weak(), [this, key, start](wnk::net::HttpResponse res) {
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
    dirty_ = true;
    if (year) {
        cache_.put(key, *year);
        ++looked_up_;
        deliver(key);
    } else {
        cache_.failed(key, wall_ms());
        ++failed_;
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
