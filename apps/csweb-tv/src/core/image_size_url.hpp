// SPDX-License-Identifier: GPL-3.0-or-later
//
// Plugins link full-size artwork: CineStream's TMDB images are often /t/p/original/ (1-2 MB, ~3000 px)
// and its wsrv.nl URLs carry no size, so the source's size is served. The image service decodes every
// picture to fit the view it is drawn in, but downloaded (and cached) the whole file first. For the two
// hosts that resize on the server, sized_image_url() asks for the size the view is drawn at instead, as
// the user's Fire TV fork of CloudStream does (ImageSizeInterceptor): the picture on screen is the same,
// the download a fraction.
#pragma once

#include <string>

namespace csweb::core {

// The URL to fetch for an image that is decoded to fit inside max_w x max_h (both > 0; the image
// service's ImageRequest). Never smaller than that: the decoded picture is what the full image gives.
//   image.tmdb.org/t/p/original|wNNN/...: the smallest TMDB width (w92 ... w1280) of at least max_w,
//     if smaller than the one asked for (a width of max_w or more gives every aspect ratio its full
//     max_w x max_h fit).
//   wsrv.nl and images.weserv.nl with a url= and no size of their own: &w=&h= of max_w x max_h rounded
//     up to 60 px (views of similar sizes share one download), fit=inside (the service's own fit) and
//     we (never enlarged); not above 1280 px, where there is little to save and the resize itself
//     makes the server slow to answer.
// Anything else is returned unchanged.
std::string sized_image_url(const std::string &url, int max_w, int max_h);

}  // namespace csweb::core
