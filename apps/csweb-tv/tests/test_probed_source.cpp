// SPDX-License-Identifier: GPL-3.0-or-later
// player/probed_source: the player takes over the source a link's probe opened (or is opening).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/probed_source.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using namespace csweb::player;
using namespace wnk::media;

namespace {

// Counts opens; an open can be held until released or interrupted.
struct FakeSource : MediaSource {
    std::atomic<int> opens{0}, speed_sets{0};
    std::atomic<bool> hold{false}, interrupted{false}, open_result{true};
    double speed = 1.0;
    MediaInfo media;
    bool open(const std::string &uri, std::string *error) override {
        opens++;
        while (hold && !interrupted) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (interrupted) {
            if (error) *error = "interrupted";
            return false;
        }
        media.uri = uri;
        return open_result;
    }
    const MediaInfo &info() const override { return media; }
    bool select(int, int, const BackendCaps &, StreamFormat *, std::string *) override { return true; }
    Read read(Packet *, std::string *) override { return Read::EndOfStream; }
    bool seek(int64_t, std::string *) override { return true; }
    void interrupt() override { interrupted = true; }
    void reset_interrupt() override { interrupted = false; }
    bool set_speed(double s, std::string *) override {
        speed_sets++;
        speed = s;
        return true;
    }
};

const std::string kUri = "https://web.wootly.example/video.mp4";

// What probe_link does with an opening, on its own thread.
std::thread probe(const std::shared_ptr<ProbeOpening> &o) {
    o->begin();
    return std::thread([o] { o->finish(o->source()->open(o->uri(), nullptr)); });
}

}  // namespace

TEST("the player's first open of a probed link is the probe's: the link is not opened again") {
    auto fake = std::make_shared<FakeSource>();
    auto opening = std::make_shared<ProbeOpening>(fake, kUri, "");
    probe(opening).join();
    REQUIRE(opening->adopt());
    CHECK(!opening->adopt());  // once
    ProbedSource s(opening);
    // What the controller does before each open: 1x, automatic quality, no interruption.
    CHECK(s.set_speed(1.0, nullptr));
    CHECK(s.set_video_rendition(-1, nullptr));
    s.reset_interrupt();
    std::string error;
    CHECK(s.open(kUri, &error));
    CHECK(s.took_over());
    CHECK_EQ(fake->opens.load(), 1);
    CHECK_EQ(fake->speed_sets.load(), 0);  // nothing to change on the open source
    CHECK_EQ(s.info().uri, kUri);
    // A later open (a re-open after an error) is the source's own.
    CHECK(s.open(kUri, &error));
    CHECK_EQ(fake->opens.load(), 2);
}

TEST("taken while the probe is still opening, the player waits for that open") {
    auto fake = std::make_shared<FakeSource>();
    fake->hold = true;
    auto opening = std::make_shared<ProbeOpening>(fake, kUri, "");
    std::thread worker = probe(opening);
    REQUIRE(opening->adopt());
    ProbedSource s(opening);
    CHECK(s.set_speed(1.5, nullptr));  // kept until the probe's open ended: no call into the source meanwhile
    std::thread release([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        CHECK_EQ(fake->speed_sets.load(), 0);
        fake->hold = false;
    });
    CHECK(s.open(kUri, nullptr));
    release.join();
    worker.join();
    CHECK(s.took_over());
    CHECK_EQ(fake->opens.load(), 1);
    CHECK_EQ(fake->speed, 1.5);
}

TEST("when the probe's open failed the player opens the link itself; stopped while waiting it stops") {
    auto fake = std::make_shared<FakeSource>();
    fake->hold = true;
    auto opening = std::make_shared<ProbeOpening>(fake, kUri, "");
    std::thread worker = probe(opening);
    REQUIRE(opening->adopt());
    fake->open_result = false;
    fake->hold = false;
    worker.join();
    fake->open_result = true;
    ProbedSource s(opening);
    CHECK(s.open(kUri, nullptr));
    CHECK(!s.took_over());
    CHECK_EQ(fake->opens.load(), 2);

    auto slow = std::make_shared<FakeSource>();
    slow->hold = true;
    auto pending = std::make_shared<ProbeOpening>(slow, kUri, "");
    std::thread slow_worker = probe(pending);
    REQUIRE(pending->adopt());
    ProbedSource stopped(pending);
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        stopped.interrupt();  // the viewer left: the probe's open is interrupted, not waited for
    });
    std::string error;
    CHECK(!stopped.open(kUri, &error));
    CHECK_EQ(error, std::string("interrupted"));
    stopper.join();
    slow_worker.join();
    CHECK(pending->finished());
}

TEST("an open that has not begun or that failed cannot be taken") {
    auto fake = std::make_shared<FakeSource>();
    auto queued = std::make_shared<ProbeOpening>(fake, kUri, "");
    CHECK(!queued->adopt());  // still queued behind other probes: the player opens the link itself
    queued->begin();
    queued->finish(false);
    CHECK(!queued->adopt());
}
