// SPDX-License-Identifier: GPL-3.0-or-later
// player/link_choice: which link plays, from ranks, failures and lengths (the CloudStream fork's rules).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/link_choice.hpp"

using namespace csweb::player;

namespace {
int64_t min(int m) { return m * 60'000LL; }

LinkState known(int minutes) { return LinkState{true, min(minutes), false}; }
LinkState unknown(bool pending = false) { return LinkState{true, 0, pending}; }
LinkState failed(int minutes = 0) { return LinkState{false, min(minutes), false}; }
LinkState castle(int minutes = 0) { return LinkState{true, min(minutes), false, true}; }

ChoiceOptions expecting(int minutes, bool hide = true) {
    ChoiceOptions o;
    o.hide_wrong = hide;
    o.expected_ms = min(minutes);
    return o;
}
}  // namespace

TEST("a link of another length is hidden once one fits, and the one that fits is picked") {
    // Bob's Burgers S1E1: Castle (first, 45m) and two 22 minute sources, TMDB says 22m.
    LinkChoice c({known(45), known(22), known(22)}, {0, 1, 2}, expecting(22));
    CHECK_EQ(c.reference_ms(), min(22));
    CHECK(c.hiding());
    CHECK(c.hidden() == std::vector<size_t>{0});
    CHECK(c.usable() == (std::vector<size_t>{1, 2}));
    REQUIRE(c.start().has_value());
    CHECK_EQ(c.start()->index, size_t(1));
    CHECK(c.start()->why == LinkChoice::Why::Fits);
}

TEST("nothing is hidden before a link fits") {
    LinkChoice c({known(45), unknown(true)}, {0, 1}, expecting(22));
    CHECK(!c.hiding());
    CHECK(c.hidden().empty());
    CHECK(c.usable() == (std::vector<size_t>{0, 1}));
}

TEST("the sources' majority overrules a runtime none of them has") {
    // Courage S1E1: TMDB lists 11m, the sources are 22m, Castle 78m.
    LinkChoice c({known(78), known(22), known(22)}, {0, 1, 2}, expecting(11));
    CHECK_EQ(c.reference_ms(), min(22));
    CHECK(c.hidden() == std::vector<size_t>{0});
    CHECK_EQ(c.start()->index, size_t(1));
    // Without the majority yet, the source nearest the runtime is picked over the best ranked.
    LinkChoice early({known(78), known(22), unknown(true)}, {0, 1, 2}, expecting(11));
    CHECK(!early.hiding());
    CHECK_EQ(early.start()->index, size_t(1));
    CHECK(early.start()->why == LinkChoice::Why::Nearest);
    // Nothing within 3x of the runtime: the best ranked.
    LinkChoice far({known(78), unknown(true)}, {0, 1}, expecting(11));
    CHECK_EQ(far.start()->index, size_t(0));
    CHECK(far.start()->why == LinkChoice::Why::Best);
}

TEST("failed links are not picked, and the next link skips hidden ones") {
    LinkChoice c({known(45), failed(22), unknown(), known(22)}, {0, 1, 2, 3}, expecting(22));
    CHECK_EQ(c.start()->index, size_t(3));
    // Link 1 failed: of the links ranked after it, the one that fits.
    CHECK_EQ(c.next_after(1)->index, size_t(3));
    CHECK(!c.next_after(3).has_value());
    LinkChoice none({failed(), failed()}, {0, 1}, expecting(22));
    CHECK(!none.start().has_value());
}

TEST("lengths decide nothing when both length settings are off") {
    ChoiceOptions off = expecting(22, false);
    off.check_durations = false;
    LinkChoice c({known(45), known(22), known(22)}, {0, 1, 2}, off);
    CHECK(!c.hiding());
    CHECK_EQ(c.start()->index, size_t(0));
    CHECK(c.worth_waiting_for().empty());
    CHECK(!c.replacement_for(0).has_value());
}

TEST("a picked link of another length is replaced by one that fits") {
    LinkChoice c({known(45), unknown(), known(22)}, {0, 1, 2}, expecting(22));
    CHECK_EQ(c.replacement_for(0).value_or(99), size_t(2));
    CHECK(!c.replacement_for(2).has_value());  // fits
    CHECK(!c.replacement_for(1).has_value());  // length unknown
    LinkChoice shown({known(45), known(22)}, {0, 1}, expecting(22, false));
    CHECK(!shown.replacement_for(0).has_value());  // hiding is off
}

TEST("playback may start early once a usable link is known to fit") {
    CHECK(LinkChoice({unknown(true), known(22)}, {0, 1}, expecting(22)).auto_start_ready());
    CHECK(!LinkChoice({unknown(true), failed(22)}, {0, 1}, expecting(22)).auto_start_ready());
    CHECK(!LinkChoice({known(45), known(22)}, {0, 1}, ChoiceOptions{}).auto_start_ready());  // no majority, no runtime
    CHECK(LinkChoice({known(45), known(22), known(21)}, {0, 1, 2}, ChoiceOptions{}).auto_start_ready());
}

TEST("auto start takes the first seemingly valid link without waiting for better ranked ones") {
    // A runtime to check against: the best ranked link that fits, though a better ranked one is still
    // being measured; never a last resort.
    auto fit = LinkChoice({unknown(true), known(45), known(22), known(23)}, {0, 1, 2, 3}, expecting(22)).auto_start_pick();
    CHECK_EQ(fit.value().index, size_t(2));
    CHECK(fit->why == LinkChoice::Why::Fits);
    CHECK(!LinkChoice({castle(22), unknown(true)}, {0, 1}, expecting(22)).auto_start_pick());
    CHECK(!LinkChoice({known(45), unknown(true)}, {0, 1}, expecting(22)).auto_start_pick());
    // No runtime from the plugin or TMDB and no majority: the first link whose video could be read.
    LinkState live = unknown();
    live.opened = true;  // read, without a length
    auto open = LinkChoice({unknown(true), failed(22), known(45)}, {0, 1, 2}, ChoiceOptions{}).auto_start_pick();
    CHECK_EQ(open.value().index, size_t(2));
    CHECK(open->why == LinkChoice::Why::Opened);
    CHECK_EQ(LinkChoice({unknown(true), live}, {0, 1}, ChoiceOptions{}).auto_start_pick().value().index, size_t(1));
    // Not before TMDB has answered, not a link whose probe failed, not a last resort.
    ChoiceOptions asking;
    asking.expected_pending = true;
    CHECK(!LinkChoice({known(45)}, {0}, asking).auto_start_pick());
    CHECK(!LinkChoice({unknown(), unknown(true)}, {0, 1}, ChoiceOptions{}).auto_start_pick());
    CHECK(!LinkChoice({castle(45), unknown(true)}, {0, 1}, ChoiceOptions{}).auto_start_pick());
    // Once the sources agree on a length, that decides as a runtime would.
    CHECK_EQ(LinkChoice({known(45), known(22), known(21)}, {0, 1, 2}, ChoiceOptions{}).auto_start_pick().value().index,
             size_t(1));
}

TEST("the first pick waits for the lengths of the links ranked above the first that fits") {
    LinkChoice c({unknown(true), unknown(false), unknown(true), known(22), unknown(true)}, {0, 1, 2, 3, 4}, expecting(22));
    CHECK(c.worth_waiting_for() == (std::vector<size_t>{0, 2}));
    // None fits yet: the best six.
    std::vector<LinkState> eight(8, unknown(true));
    LinkChoice none(eight, {7, 6, 5, 4, 3, 2, 1, 0}, expecting(22));
    CHECK(none.worth_waiting_for() == (std::vector<size_t>{7, 6, 5, 4, 3, 2}));
}

TEST("last-resort links are picked only when nothing else is left") {
    // Skip loading pressed with Castle and Wootly found, no length known yet (the failing TV run).
    LinkChoice skip({castle(), unknown(true)}, {0, 1}, expecting(22));
    CHECK_EQ(skip.start()->index, size_t(1));
    // Even when Castle fits and is ranked first, another link is preferred.
    LinkChoice fits({castle(22), unknown(), known(22)}, {0, 1, 2}, expecting(22));
    CHECK_EQ(fits.start()->index, size_t(2));
    LinkChoice none_fit({castle(22), unknown()}, {0, 1}, expecting(22));
    CHECK_EQ(none_fit.start()->index, size_t(1));
    CHECK(none_fit.start()->why == LinkChoice::Why::Best);
    // Only Castle left.
    LinkChoice alone({castle(45), failed()}, {1, 0}, expecting(22));
    CHECK_EQ(alone.start()->index, size_t(0));
    CHECK_EQ(alone.next_after(1)->index, size_t(0));
    LinkChoice next({unknown(), castle(), unknown()}, {0, 1, 2}, expecting(22));
    CHECK_EQ(next.next_after(0)->index, size_t(2));
}

TEST("a last-resort link never starts playback early") {
    CHECK(!LinkChoice({castle(22), unknown(true)}, {0, 1}, expecting(22)).auto_start_ready());
    CHECK(LinkChoice({castle(22), known(21)}, {0, 1}, expecting(22)).auto_start_ready());
    // Switching away from a wrong link prefers a fitting link that is not a last resort.
    LinkChoice c({known(45), castle(22), known(22)}, {0, 1, 2}, expecting(22));
    CHECK_EQ(c.replacement_for(0).value_or(99), size_t(2));
}

TEST("a link whose length could not be read in time lets playback start without the other links") {
    LinkState slow = unknown();
    slow.timed_out = true;
    // Bob's Burgers S1E1 on the LG B6: Castle (45m, a last resort) and Wootly, whose probe timed out;
    // the plugin went on loading links for two more minutes.
    LinkChoice c({castle(45), slow}, {0, 1}, expecting(22));
    CHECK_EQ(c.unknown_length_start().value_or(99), size_t(1));
    CHECK_EQ(c.start()->index, size_t(1));
    // Not while another length is still being read, nor when a link fits (auto start proper), nor for a
    // probe that failed at once (a broken link: the remaining links are worth waiting for).
    CHECK(!LinkChoice({castle(45), slow, unknown(true)}, {0, 1, 2}, expecting(22)).unknown_length_start());
    CHECK(!LinkChoice({slow, known(22)}, {0, 1}, expecting(22)).unknown_length_start());
    CHECK(!LinkChoice({castle(45), unknown()}, {0, 1}, expecting(22)).unknown_length_start());
    LinkState slow_castle = castle();
    slow_castle.timed_out = true;
    CHECK(!LinkChoice({slow_castle}, {0}, expecting(22)).unknown_length_start());
    ChoiceOptions off = expecting(22, false);
    off.check_durations = false;
    CHECK(!LinkChoice({slow}, {0}, off).unknown_length_start());
}