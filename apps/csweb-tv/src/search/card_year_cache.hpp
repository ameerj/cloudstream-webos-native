// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the poster cards' year lookups know (search::CardYears): the year per catalog key, 0 when the
// catalog has none (CardYearLookup.NO_YEAR, so it is not asked again), and when a lookup last failed
// (offline, a server error), which is not repeated for kRetryFailedMs (the fork's RETRY_FAILED_MS).
// At most kMaxYears years: the oldest go first. Stored as JSON (to_json/merge) so later launches ask
// nothing they asked before.
#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>

namespace csweb::search {

class CardYearCache {
 public:
    static constexpr size_t kMaxYears = 5000;
    static constexpr int64_t kRetryFailedMs = 10 * 60 * 1000;

    std::optional<int> year(const std::string &key) const;  // nullopt: not known
    void put(const std::string &key, int year);             // forgets a failure of this key
    void failed(const std::string &key, int64_t now_ms);
    bool failed_recently(const std::string &key, int64_t now_ms) const;
    size_t size() const { return years_.size(); }

    // {"years":[[key,year],...] oldest first, "failed":[[key,ms],...]}; failures that may be retried
    // at `now_ms` are left out.
    nlohmann::json to_json(int64_t now_ms) const;
    // Adds what a stored cache knows, as older than what this one learnt (which wins).
    void merge(const nlohmann::json &stored);

 private:
    void trim();
    std::unordered_map<std::string, int> years_;
    std::deque<std::string> order_;  // the keys of years_, oldest first
    std::unordered_map<std::string, int64_t> failed_;  // wall-clock ms of the last failure
};

}  // namespace csweb::search
