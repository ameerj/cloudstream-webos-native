// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/quality_choice.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace csweb::player {

using wnk::media::CodecId;
using wnk::media::VideoRendition;

std::vector<int> quality_order(const std::vector<VideoRendition> &renditions) {
    std::vector<int> order(renditions.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const VideoRendition &x = renditions[static_cast<size_t>(a)], &y = renditions[static_cast<size_t>(b)];
        if (x.height != y.height) return x.height > y.height;
        return x.bandwidth > y.bandwidth;
    });
    return order;
}

std::string quality_label(const std::vector<VideoRendition> &renditions, int index) {
    if (index < 0 || static_cast<size_t>(index) >= renditions.size()) return {};
    const VideoRendition &r = renditions[static_cast<size_t>(index)];
    if (r.height > 0) return std::to_string(r.height) + "p";
    const std::vector<int> order = quality_order(renditions);
    const auto at = std::find(order.begin(), order.end(), index);
    return "Quality " + std::to_string(at - order.begin() + 1);
}

std::string quality_detail(const VideoRendition &r) {
    std::string out;
    auto add = [&out](const std::string &part) { out += (out.empty() ? "" : " · ") + part; };
    if (r.width > 0 && r.height > 0) add(std::to_string(r.width) + "×" + std::to_string(r.height));
    if (r.bandwidth > 0) {
        char buf[32];
        if (r.bandwidth >= 1000000) {
            std::snprintf(buf, sizeof buf, "%.1f Mb/s", static_cast<double>(r.bandwidth) / 1e6);
        } else {
            std::snprintf(buf, sizeof buf, "%lld kb/s", static_cast<long long>(r.bandwidth / 1000));
        }
        add(buf);
    }
    if (r.frame_rate > 30.5) add(std::to_string(static_cast<int>(std::lround(r.frame_rate))) + " fps");
    return out;
}

std::string video_codec_name(const VideoRendition &r) {
    switch (r.codec) {
        case CodecId::H264: return "H.264";
        case CodecId::Hevc: return "HEVC";
        case CodecId::Vp9: return "VP9";
        case CodecId::Av1: return "AV1";
        default: return r.codec_label;
    }
}

}  // namespace csweb::player