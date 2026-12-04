// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/source_duration_matcher.hpp"

#include <algorithm>
#include <cstdlib>

namespace csweb::player::duration_match {

namespace {
constexpr int64_t kMinToleranceMs = 5 * 60'000;
constexpr double kMaxClosestRatio = 3.0;

// The length a strict majority of `known` agree on (the middle of the largest cluster), else 0.
int64_t consensus_ms(const std::vector<int64_t> &known) {
    std::vector<int64_t> cluster;
    for (int64_t candidate : known) {
        std::vector<int64_t> near;
        for (int64_t d : known) {
            if (is_close(d, candidate)) near.push_back(d);
        }
        if (near.size() > cluster.size()) cluster = std::move(near);  // the first of equal size
    }
    if (cluster.size() < 2 || cluster.size() * 2 <= known.size()) return 0;
    std::sort(cluster.begin(), cluster.end());
    return cluster[cluster.size() / 2];
}
}  // namespace

bool is_close(int64_t duration_ms, int64_t reference_ms) {
    return std::llabs(duration_ms - reference_ms) <= std::max(kMinToleranceMs, reference_ms / 4);
}

int64_t reference_ms(const std::vector<int64_t> &durations_ms, int64_t expected_ms) {
    std::vector<int64_t> known;
    for (int64_t d : durations_ms) {
        if (d > 0) known.push_back(d);
    }
    const int64_t consensus = consensus_ms(known);
    if (expected_ms > 0 &&
        (consensus == 0 || std::any_of(known.begin(), known.end(), [expected_ms](int64_t d) { return is_close(d, expected_ms); }))) {
        return expected_ms;
    }
    return consensus;
}

int closest_index(const std::vector<int64_t> &durations_ms, int64_t expected_ms) {
    if (expected_ms <= 0) return -1;
    int best = -1;
    double best_ratio = 0;
    for (size_t i = 0; i < durations_ms.size(); i++) {
        const int64_t d = durations_ms[i];
        if (d <= 0) continue;
        const double ratio = static_cast<double>(std::max(d, expected_ms)) / static_cast<double>(std::min(d, expected_ms));
        if (best < 0 || ratio < best_ratio) {
            best = static_cast<int>(i);
            best_ratio = ratio;
        }
    }
    return best >= 0 && best_ratio <= kMaxClosestRatio ? best : -1;
}

}  // namespace csweb::player::duration_match
