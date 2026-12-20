// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which link the player starts with, moves on to and switches to, from what is known about each
// link: its rank (player/link_priority), whether it failed, and its length (player/link_probe)
// against the reference length (player/source_duration_matcher). The rules are the CloudStream fork
// for Fire TV's (GeneratorPlayer usableLinks, preferMatchingDuration, getNextLink,
// awaitTopLinkDurations, switchAwayFromWrongDuration):
//   - once some usable link is known to fit the reference, links of another length are hidden (the
//     Sources list shows them under "Different video"): they are not picked, not tried as the next
//     link and not counted; nothing is hidden before one fits, so a wrong runtime never hides all;
//   - the pick is the best ranked link known to fit, else the one nearest the expected runtime
//     (within 3x), else the best ranked; last-resort links (a negative source priority: Castle) only
//     when no other is left, and they never start playback early;
//   - before the first pick the player waits briefly for the lengths of the links ranked above the
//     first that fits (or of the best few when none fits yet);
//   - a link the player picked itself that turns out to have another length is switched for one that
//     fits (at most twice per episode); links the viewer picked are left alone;
//   - with auto start, playback starts as soon as a usable link is known to fit, without waiting for
//     the remaining links (or for Skip loading) or for the lengths of better ranked ones; when there is
//     no length to compare with (no runtime from the plugin or TMDB and no majority among the
//     sources), as soon as a usable link's video could be read; a link the player picked that does not
//     start playing within 20 s is given up for the next;
//   - a link whose length could not be read in time counts as of unknown length: when nothing fits
//     and no length is still being read, auto start does not wait for the remaining links either.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace csweb::player {

inline constexpr size_t kStartProbedLinks = 3;   // waited for above the first link that fits
inline constexpr size_t kProbedLinks = 6;        // waited for while none fits yet
inline constexpr double kStartWaitMs = 4000;     // the longest the first pick waits for lengths
inline constexpr int kMaxWrongDurationSwitches = 2;
// A link the player picked itself that has not started playing by then is given up for the next.
inline constexpr double kPlaybackStartTimeoutMs = 20000;

// What is known about one link.
struct LinkState {
    bool usable = false;       // playable and not failed (CloudStream's shouldUseLink)
    int64_t duration_ms = 0;   // its length when known, else 0
    bool pending = false;      // its length is still being read
    bool last_resort = false;  // a negative source priority (Castle): picked only when nothing else is left
    bool timed_out = false;    // its length could not be read in time (a slow server, not a broken link)
    bool opened = false;       // its video could be read (the probe finished; its length may be unknown: live)
};

struct ChoiceOptions {
    bool hide_wrong = true;       // Settings: hide sources whose length does not match
    bool check_durations = true;  // lengths decide the pick (either length setting is on)
    int64_t expected_ms = 0;      // the plugin's or TMDB's runtime, 0 unknown
    bool expected_pending = false;  // TMDB has not answered yet: the runtime may still become known
};

class LinkChoice {
 public:
    enum class Why { Fits, Nearest, Best, Opened };
    struct Pick {
        size_t index;
        Why why;
    };

    // `links` by index; `order` their indices, best first.
    LinkChoice(std::vector<LinkState> links, std::vector<size_t> order, ChoiceOptions options);

    // The length links are compared against (SourceDurationMatcher.referenceMs over the usable
    // links); 0 while there is none.
    int64_t reference_ms() const { return reference_ms_; }
    bool fits(size_t index) const;     // its length is known and close to the reference
    bool differs(size_t index) const;  // its length is known and not close to the reference
    // Some usable link fits and hiding is on: usable links of another length are hidden.
    bool hiding() const;
    std::vector<size_t> usable() const;  // best first, hidden ones left out
    std::vector<size_t> hidden() const;  // usable links hidden for their length, best first

    // The link to start with; none when no link is usable.
    std::optional<Pick> start() const;
    // The link to try after `current` (getNextLink): the usable links ranked after it.
    std::optional<Pick> next_after(size_t current) const;
    // `playing` turned out to have another length than the reference: the first usable link that fits.
    std::optional<size_t> replacement_for(size_t playing) const;
    // Links whose lengths are worth waiting for before the first pick.
    std::vector<size_t> worth_waiting_for() const;
    // A usable link is known to fit: playback may start without waiting for the remaining links
    // (GeneratorPlayer.autoSkipLoadingIfVerified).
    bool auto_start_ready() const;
    // With auto start, the link to start right away, without waiting for the remaining links or for
    // the lengths of better ranked ones: the best ranked usable link (not a last resort) known to fit;
    // or, when there is no length to compare with and TMDB has answered, the best ranked one whose
    // video could be read (the first seemingly valid source). None otherwise.
    std::optional<Pick> auto_start_pick() const;
    // No usable link fits and none is still being measured, but the length of a usable link that is
    // not a last resort could not be read in time (its probe timed out: a slow server, which the
    // player can still play): its length counts as unknown and playback may start without waiting
    // for the remaining links, which can take minutes. That link, best ranked first; none otherwise.
    std::optional<size_t> unknown_length_start() const;

 private:
    std::optional<Pick> preferred(const std::vector<size_t> &among) const;
    const LinkState &at(size_t index) const;

    std::vector<LinkState> links_;
    std::vector<size_t> order_;
    ChoiceOptions options_;
    int64_t reference_ms_ = 0;
};

// For the log: "fits", "nearest to the expected runtime", "best ranked".
const char *why_text(LinkChoice::Why why);

}  // namespace csweb::player
