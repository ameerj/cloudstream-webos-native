// SPDX-License-Identifier: GPL-3.0-or-later
// ui/widgets/sized_image_source: pictures fetched at their drawn size; ones that cannot be had are not
// asked for again in the session.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "ui/widgets/sized_image_source.hpp"

#include <vector>

using csweb::ui::SizedImageSource;
using wnk::ui::ImageSource;

namespace {
// Records loads; finish() answers them.
struct FakeSource : ImageSource {
    struct Load {
        std::string url;
        std::function<void(Loaded)> done;
    };
    std::vector<Load> loads;
    std::vector<Ticket> cancelled;
    Ticket load(const std::string &url, int, int, std::function<void(Loaded)> done) override {
        loads.push_back({url, std::move(done)});
        return loads.size();
    }
    void cancel(Ticket t) override { cancelled.push_back(t); }
    wnk::render::TextureId texture(const std::string &) override { return wnk::render::kNoTexture; }
    void finish(size_t i, const std::string &error) {
        Loaded l;
        l.ok = error.empty();
        l.error = error;
        loads[i].done(l);
    }
};
}  // namespace

TEST("loads_ask_for_the_drawn_size") {
    FakeSource inner;
    wnk::async::MainDispatcher main;
    SizedImageSource src(inner, main);
    (void)src.load("https://image.tmdb.org/t/p/original/a.jpg", 330, 330, [](ImageSource::Loaded) {});
    CHECK_EQ(inner.loads.size(), size_t(1));
    CHECK_EQ(inner.loads[0].url, std::string("https://image.tmdb.org/t/p/w342/a.jpg"));
}

TEST("a_missing_image_is_not_asked_for_again") {
    FakeSource inner;
    wnk::async::MainDispatcher main;
    SizedImageSource src(inner, main);
    int failures = 0;
    auto count = [&](ImageSource::Loaded l) { failures += l.ok ? 0 : 1; };
    (void)src.load("https://wsrv.nl/?url=gone", 330, 330, count);
    inner.finish(0, "not-found: HTTP 404");
    CHECK_EQ(failures, 1);
    (void)src.load("https://wsrv.nl/?url=gone", 330, 330, count);
    CHECK_EQ(inner.loads.size(), size_t(1));
    CHECK_EQ(failures, 1);  // answered later, never inside load()
    main.drain();
    CHECK_EQ(failures, 2);
    // A cancelled answer never comes, and is not passed on to the kit's source.
    const ImageSource::Ticket t = src.load("https://wsrv.nl/?url=gone", 330, 330, count);
    src.cancel(t);
    main.drain();
    CHECK_EQ(failures, 2);
    CHECK(inner.cancelled.empty());
}

TEST("passing_failures_are_tried_again") {
    FakeSource inner;
    wnk::async::MainDispatcher main;
    SizedImageSource src(inner, main);
    (void)src.load("https://h/a.jpg", 100, 100, [](ImageSource::Loaded) {});
    inner.finish(0, "network: timeout");
    (void)src.load("https://h/a.jpg", 100, 100, [](ImageSource::Loaded) {});
    CHECK_EQ(inner.loads.size(), size_t(2));
}

TEST("lasting_failures") {
    CHECK(SizedImageSource::lasting_failure("not-found: HTTP 404"));
    CHECK(SizedImageSource::lasting_failure("http-status: HTTP 403"));
    CHECK(SizedImageSource::lasting_failure("decode: not an image"));
    CHECK(!SizedImageSource::lasting_failure("http-status: HTTP 503"));
    CHECK(!SizedImageSource::lasting_failure("network: timeout"));
    CHECK(!SizedImageSource::lasting_failure("cancelled"));
}
