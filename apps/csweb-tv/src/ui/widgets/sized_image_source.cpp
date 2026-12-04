// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/sized_image_source.hpp"

#include "core/image_size_url.hpp"

namespace csweb::ui {

SizedImageSource::Ticket SizedImageSource::load(const std::string &url, int max_w, int max_h, std::function<void(Loaded)> done) {
    return inner_.load(core::sized_image_url(url, max_w, max_h), max_w, max_h, std::move(done));
}

}  // namespace csweb::ui
