// SPDX-License-Identifier: GPL-3.0-or-later
#include "search/card_year_cache.hpp"

namespace csweb::search {

std::optional<int> CardYearCache::year(const std::string &key) const {
    auto it = years_.find(key);
    if (it == years_.end()) return std::nullopt;
    return it->second;
}

void CardYearCache::put(const std::string &key, int year) {
    failed_.erase(key);
    auto [it, added] = years_.emplace(key, year > 0 ? year : 0);
    if (!added) {
        it->second = year > 0 ? year : 0;
        return;
    }
    order_.push_back(key);
    while (years_.size() > kMaxYears) {
        years_.erase(order_.front());
        order_.pop_front();
    }
}

void CardYearCache::failed(const std::string &key, int64_t now_ms) { failed_[key] = now_ms; }

bool CardYearCache::failed_recently(const std::string &key, int64_t now_ms) const {
    auto it = failed_.find(key);
    return it != failed_.end() && now_ms - it->second < kRetryFailedMs && now_ms >= it->second;
}

}  // namespace csweb::search
