// SPDX-License-Identifier: GPL-3.0-or-later
// player/quality_choice: the Quality list's order and labels.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/quality_choice.hpp"

using namespace csweb::player;
using wnk::media::CodecId;
using wnk::media::VideoRendition;

namespace {
VideoRendition rend(int w, int h, int64_t bw, double fps = 0) {
    VideoRendition r;
    r.width = w;
    r.height = h;
    r.bandwidth = bw;
    r.frame_rate = fps;
    r.codec = CodecId::H264;
    return r;
}
}  // namespace

TEST("largest_picture_first_then_bandwidth") {
    // As a manifest lists them: bandwidth ascending, two rungs of the same height.
    const std::vector<VideoRendition> v = {rend(640, 360, 800000), rend(1280, 720, 2000000), rend(1280, 720, 3000000),
                                           rend(1920, 1080, 5200000, 60)};
    CHECK(quality_order(v) == (std::vector<int>{3, 2, 1, 0}));
    CHECK_EQ(quality_label(v, 3), std::string("1080p"));
    CHECK_EQ(quality_label(v, 7), std::string());
    CHECK_EQ(quality_detail(v[3]), std::string("1920×1080 · 5.2 Mb/s · 60 fps"));
    CHECK_EQ(quality_detail(v[0]), std::string("640×360 · 800 kb/s"));
    CHECK_EQ(video_codec_name(v[0]), std::string("H.264"));
}

TEST("renditions_without_a_size_are_numbered_in_list_order") {
    const std::vector<VideoRendition> v = {rend(0, 0, 500000), rend(0, 0, 2500000)};
    CHECK_EQ(quality_label(v, 1), std::string("Quality 1"));  // the higher bandwidth first
    CHECK_EQ(quality_label(v, 0), std::string("Quality 2"));
    CHECK_EQ(quality_detail(v[0]), std::string("500 kb/s"));
}