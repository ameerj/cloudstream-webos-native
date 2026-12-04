// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/link_choice.hpp"

#include "player/source_duration_matcher.hpp"

#include <algorithm>

namespace csweb::player {

LinkChoice::LinkChoice(std::vector<LinkState> links, std::vector<size_t> order, ChoiceOptions options)
    : links_(std::move(links)), order_(std::move(order)), options_(options) {
    std::vector<int64_t> durations;
    for (size_t i : order_) {
        if (at(i).usable) durations.push_back(at(i).duration_ms);
    }
    reference_ms_ = duration_match::reference_ms(durations, options_.expected_ms);
}

const LinkState &LinkChoice::at(size_t index) const {
    static const LinkState none;
    return index < links_.size() ? links_[index] : none;
}

bool LinkChoice::fits(size_t index) const {
    const int64_t d = at(index).duration_ms;
    return d > 0 && reference_ms_ > 0 && duration_match::is_close(d, reference_ms_);
}

bool LinkChoice::differs(size_t index) const {
    const int64_t d = at(index).duration_ms;
    return d > 0 && reference_ms_ > 0 && !duration_match::is_close(d, reference_ms_);
}

bool LinkChoice::hiding() const {
    if (!options_.hide_wrong || reference_ms_ <= 0) return false;
    return std::any_of(order_.begin(), order_.end(), [this](size_t i) { return at(i).usable && fits(i); });
}

std::vector<size_t> LinkChoice::usable() const {
    const bool hide = hiding();
    std::vector<size_t> out;
    for (size_t i : order_) {
        if (at(i).usable && !(hide && differs(i))) out.push_back(i);
    }
    return out;
}

std::vector<size_t> LinkChoice::hidden() const {
    std::vector<size_t> out;
    if (!hiding()) return out;
    for (size_t i : order_) {
        if (at(i).usable && differs(i)) out.push_back(i);
    }
    return out;
}

std::optional<LinkChoice::Pick> LinkChoice::preferred(const std::vector<size_t> &among_all) const {
    // Last-resort links only if nothing else is left.
    std::vector<size_t> among;
    for (size_t i : among_all) {
        if (!at(i).last_resort) among.push_back(i);
    }
    if (among.empty()) among = among_all;
    if (among.empty()) return std::nullopt;
    if (!options_.check_durations) return Pick{among.front(), Why::Best};
    for (size_t i : among) {
        if (fits(i)) return Pick{i, Why::Fits};
    }
    std::vector<int64_t> durations;
    for (size_t i : among) durations.push_back(at(i).duration_ms);
    const int closest = duration_match::closest_index(durations, options_.expected_ms);
    if (closest >= 0) return Pick{among[static_cast<size_t>(closest)], Why::Nearest};
    return Pick{among.front(), Why::Best};
}

std::optional<LinkChoice::Pick> LinkChoice::start() const { return preferred(usable()); }

std::optional<LinkChoice::Pick> LinkChoice::next_after(size_t current) const {
    const auto pos = std::find(order_.begin(), order_.end(), current);
    const std::vector<size_t> candidates = usable();
    std::vector<size_t> remaining;
    for (auto it = pos == order_.end() ? order_.begin() : pos + 1; it != order_.end(); ++it) {
        if (std::find(candidates.begin(), candidates.end(), *it) != candidates.end()) remaining.push_back(*it);
    }
    return preferred(remaining);
}

std::optional<size_t> LinkChoice::replacement_for(size_t playing) const {
    if (!options_.hide_wrong || !differs(playing)) return std::nullopt;
    std::optional<size_t> last_resort;
    for (size_t i : usable()) {
        if (i == playing || !fits(i)) continue;
        if (!at(i).last_resort) return i;
        if (!last_resort) last_resort = i;
    }
    return last_resort;
}

std::vector<size_t> LinkChoice::worth_waiting_for() const {
    std::vector<size_t> out;
    if (!options_.check_durations) return out;
    const std::vector<size_t> links = usable();
    const auto first_fit = std::find_if(links.begin(), links.end(), [this](size_t i) { return fits(i); });
    // Above the first that fits a few, so a better ranked link is not passed over blindly; while
    // none fits, the best few, whose lengths may settle which length is right.
    const size_t count = first_fit != links.end() ? std::min<size_t>(static_cast<size_t>(first_fit - links.begin()), kStartProbedLinks)
                                                  : std::min(links.size(), kProbedLinks);
    for (size_t k = 0; k < count; k++) {
        if (at(links[k]).pending) out.push_back(links[k]);
    }
    return out;
}

bool LinkChoice::auto_start_ready() const {
    if (reference_ms_ <= 0) return false;
    const std::vector<size_t> links = usable();
    return std::any_of(links.begin(), links.end(), [this](size_t i) { return !at(i).last_resort && fits(i); });
}

std::optional<LinkChoice::Pick> LinkChoice::auto_start_pick() const {
    const std::vector<size_t> links = usable();
    if (reference_ms_ > 0) {
        for (size_t i : links) {
            if (!at(i).last_resort && fits(i)) return Pick{i, Why::Fits};
        }
        return std::nullopt;
    }
    // Nothing to compare lengths with (yet): while TMDB may still give a runtime, wait for it.
    if (options_.expected_pending) return std::nullopt;
    for (size_t i : links) {
        if (!at(i).last_resort && (at(i).opened || at(i).duration_ms > 0)) return Pick{i, Why::Opened};
    }
    return std::nullopt;
}

std::optional<size_t> LinkChoice::unknown_length_start() const {
    if (!options_.check_durations || auto_start_ready()) return std::nullopt;
    const std::vector<size_t> links = usable();
    if (std::any_of(links.begin(), links.end(), [this](size_t i) { return at(i).pending; })) return std::nullopt;
    for (size_t i : links) {
        if (!at(i).last_resort && at(i).timed_out && at(i).duration_ms <= 0) return i;
    }
    return std::nullopt;
}

const char *why_text(LinkChoice::Why why) {
    switch (why) {
        case LinkChoice::Why::Fits: return "its length fits";
        case LinkChoice::Why::Nearest: return "nothing fits yet, nearest to the expected runtime";
        case LinkChoice::Why::Opened: return "its video could be read, no runtime to check it against";
        default: return "best ranked";
    }
}

}  // namespace csweb::player
