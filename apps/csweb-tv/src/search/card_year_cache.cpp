// SPDX-License-Identifier: GPL-3.0-or-later
#include "search/card_year_cache.hpp"

#include <algorithm>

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
    trim();
}

void CardYearCache::trim() {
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

nlohmann::json CardYearCache::to_json(int64_t now_ms) const {
    nlohmann::json years = nlohmann::json::array(), failed = nlohmann::json::array();
    for (const std::string &k : order_) years.push_back({k, years_.at(k)});
    for (const auto &[k, at] : failed_) {
        if (failed_recently(k, now_ms)) failed.push_back({k, at});
    }
    return {{"years", std::move(years)}, {"failed", std::move(failed)}};
}

void CardYearCache::merge(const nlohmann::json &stored) {
    if (!stored.is_object()) return;
    auto list = [&stored](const char *name) {
        auto it = stored.find(name);
        return it != stored.end() && it->is_array() ? *it : nlohmann::json::array();
    };
    std::deque<std::string> older;
    for (const auto &e : list("years")) {
        if (!e.is_array() || e.size() != 2 || !e[0].is_string() || !e[1].is_number_integer()) continue;
        const std::string key = e[0].get<std::string>();
        if (!years_.emplace(key, std::max(0, e[1].get<int>())).second) continue;
        failed_.erase(key);
        older.push_back(key);
    }
    order_.insert(order_.begin(), older.begin(), older.end());
    trim();
    for (const auto &e : list("failed")) {
        if (!e.is_array() || e.size() != 2 || !e[0].is_string() || !e[1].is_number_integer()) continue;
        const std::string key = e[0].get<std::string>();
        if (years_.count(key) == 0) failed_.emplace(key, e[1].get<int64_t>());
    }
}

}  // namespace csweb::search
