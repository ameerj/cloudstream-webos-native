// SPDX-License-Identifier: GPL-3.0-or-later
//
// Fills in the release year of poster cards whose plugin gave none, as the Fire TV fork of CloudStream
// does (ui/search/CardYearLookup.kt): the catalog id in the card's url (search/card_year_lookup.hpp) is
// looked up in that catalog, one small request per title.
//   - At most kMaxParallel lookups at once, the most recently shown card first: of the cards waiting,
//     the newest one on screen, else the newest.
//   - What a lookup learns is kept (CardYearCache) in the store (DB8 on the TV, blob "card-years",
//     read at start, written whenever the lookups go idle): a title is looked up once, also across
//     launches; a failed lookup is not repeated for a while.
//   - Main thread only. Requests go through the app's HttpClient; answers are guarded by this object's
//     Lifetime. Cards hold a Watch and are told their year through a callback.
#pragma once

#include "search/card_year_cache.hpp"

#include "wnk/async/async.hpp"
#include "wnk/net/http.hpp"
#include "wnk/storage/kv.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>

namespace csweb::search {

class CardYears {
 public:
    static constexpr size_t kMaxParallel = 3;
    using OnYear = std::function<void(int year)>;
    using Shown = std::function<bool()>;  // whether the card is on screen now

    struct Deps {
        wnk::net::HttpClient *http = nullptr;            // null: no catalog lookups
        wnk::storage::KeyValueStore *kv = nullptr;        // null: nothing kept across launches
        wnk::async::WorkerPool *pool = nullptr;           // store reads and writes
        wnk::async::MainDispatcher *main = nullptr;
    };

    // A card's interest in its year. Dropping it (the card went away) stops the updates.
    class Watch {
     public:
        Watch() = default;
        Watch(Watch &&o) noexcept;
        Watch &operator=(Watch &&o) noexcept;
        Watch(const Watch &) = delete;
        Watch &operator=(const Watch &) = delete;
        ~Watch();

     private:
        friend class CardYears;
        Watch(CardYears *owner, uint64_t id);
        void reset();
        CardYears *owner_ = nullptr;
        wnk::async::Lifetime::Weak alive_;
        uint64_t id_ = 0;
    };

    explicit CardYears(Deps deps);
    ~CardYears();
    CardYears(const CardYears &) = delete;
    CardYears &operator=(const CardYears &) = delete;

    // Calls `on_year` with the year of the card showing `url` from `provider` once it is known (at once
    // when it already is); nothing when it stays unknown. An empty Watch when there is nothing to ask.
    [[nodiscard]] Watch watch(const std::string &provider, const std::string &url, OnYear on_year, Shown shown);

 private:
    struct Waiter {
        std::string key;
        OnYear on_year;
        Shown shown;
    };
    const std::string &key_for(const std::string &provider, const std::string &url);
    void unwatch(uint64_t id);
    bool any_shown(const std::string &key) const;
    void request(const std::string &key);
    void pump();
    bool look_up(const std::string &key);
    void finish(const std::string &key, std::optional<int> year);
    void deliver(const std::string &key);
    void load();
    void loaded(const std::string &stored);
    void save();

    Deps deps_;
    CardYearCache cache_;
    bool loaded_ = false;  // the stored cache was read (lookups wait for it)
    bool dirty_ = false;   // learnt something not written yet
    std::unordered_map<std::string, std::string> keys_;  // provider + url -> key ("" for none)
    std::unordered_map<uint64_t, Waiter> waiters_;
    std::unordered_multimap<std::string, uint64_t> by_key_;
    uint64_t next_id_ = 1;
    std::deque<std::string> pending_;  // newest last
    std::set<std::string> running_;
    int looked_up_ = 0, failed_ = 0;   // this session, for the log
    // Writes run on the pool and may overlap: only the newest snapshot is stored (as SettingsStore).
    struct Writer {
        std::mutex mu;
        uint64_t written = 0;
    };
    std::shared_ptr<Writer> writer_ = std::make_shared<Writer>();
    uint64_t seq_ = 0;
    wnk::async::CancellationSource cancel_;
    wnk::async::Lifetime life_;  // destroyed first: late answers find the object gone
};

}  // namespace csweb::search
