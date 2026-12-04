// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player's Quality choice (the fork's Tracks tab, fde1f267): Auto or one of an adaptive link's video
// renditions, applied while the video plays on. Listed as GeneratorPlayer lists video tracks: the
// largest picture first, named by its height ("1080p"), with what else is known beside it.
#pragma once

#include "wnk/media/media.hpp"

#include <string>
#include <vector>

namespace csweb::player {

// Indices into `renditions`, the largest picture first, then the higher bandwidth (sortedVideoTracks).
std::vector<int> quality_order(const std::vector<wnk::media::VideoRendition> &renditions);
// "1080p"; a rendition without a stated height is "Quality N", N its place in quality_order from 1.
std::string quality_label(const std::vector<wnk::media::VideoRendition> &renditions, int index);
// What else is known: "1920×1080 · 5.2 Mb/s", and the frame rate above 30 ("· 60 fps").
std::string quality_detail(const wnk::media::VideoRendition &r);
// "H.264", "HEVC", "VP9", "AV1", else the manifest's codec string.
std::string video_codec_name(const wnk::media::VideoRendition &r);

}  // namespace csweb::player