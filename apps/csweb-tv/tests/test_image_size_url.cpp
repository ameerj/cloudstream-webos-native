// SPDX-License-Identifier: GPL-3.0-or-later
// core/image_size_url: artwork fetched at the size it is drawn, never smaller.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "core/image_size_url.hpp"

using csweb::core::sized_image_url;

TEST("tmdb_original_becomes_the_smallest_width_covering_the_view") {
    // A poster card asks for 330 x 330 (Cover: the larger side both ways).
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/original/abc.jpg", 330, 330),
             std::string("https://image.tmdb.org/t/p/w342/abc.jpg"));
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/w500//abc.jpg", 300, 169),
             std::string("https://image.tmdb.org/t/p/w300//abc.jpg"));
    CHECK_EQ(sized_image_url("http://image.tmdb.org/t/p/w780/abc.jpg", 92, 92),
             std::string("http://image.tmdb.org/t/p/w92/abc.jpg"));
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/original/abc.jpg", 1280, 1280),
             std::string("https://image.tmdb.org/t/p/w1280/abc.jpg"));
}

TEST("tmdb_is_never_enlarged_or_made_too_small") {
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/w342/abc.jpg", 330, 330),
             std::string("https://image.tmdb.org/t/p/w342/abc.jpg"));
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/w185/abc.jpg", 330, 330),
             std::string("https://image.tmdb.org/t/p/w185/abc.jpg"));
    // Wider than TMDB's largest fixed width (a full-screen backdrop): the original.
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/original/abc.jpg", 1920, 1920),
             std::string("https://image.tmdb.org/t/p/original/abc.jpg"));
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/h632/abc.jpg", 100, 100),
             std::string("https://image.tmdb.org/t/p/h632/abc.jpg"));
}

TEST("wsrv_gets_the_view_size_rounded_up") {
    CHECK_EQ(sized_image_url("https://wsrv.nl/?url=https://a.b/img", 330, 330),
             std::string("https://wsrv.nl/?url=https://a.b/img&w=360&h=360&fit=inside&we"));
    CHECK_EQ(sized_image_url("https://images.weserv.nl?url=a.b/img.jpg&q=90", 300, 169),
             std::string("https://images.weserv.nl?url=a.b/img.jpg&q=90&w=300&h=180&fit=inside&we"));
}

TEST("wsrv_left_alone") {
    for (const char *u : {"https://wsrv.nl/?url=https://a.b/img&w=100", "https://wsrv.nl/?url=https://a.b/img&fit=cover",
                          "https://wsrv.nl/?h=50&url=https://a.b/img", "https://wsrv.nl/?other=1",
                          "https://wsrv.nl.example.com/?url=https://a.b/img", "https://wsrv.nl/img.jpg"}) {
        CHECK_EQ(sized_image_url(u, 330, 330), std::string(u));
    }
    // Full-screen artwork: little to save, and an uncached resize is slow to come.
    CHECK_EQ(sized_image_url("https://wsrv.nl/?url=https://a.b/img", 1920, 1920), std::string("https://wsrv.nl/?url=https://a.b/img"));
}

TEST("unknown_sizes_and_other_hosts_are_left_alone") {
    CHECK_EQ(sized_image_url("https://image.tmdb.org/t/p/original/abc.jpg", 0, 0),
             std::string("https://image.tmdb.org/t/p/original/abc.jpg"));
    CHECK_EQ(sized_image_url("https://imgcdn.kim/poster/v/1.jpg", 330, 330), std::string("https://imgcdn.kim/poster/v/1.jpg"));
    CHECK_EQ(sized_image_url("file:///app/brand/logo.png", 330, 330), std::string("file:///app/brand/logo.png"));
}
