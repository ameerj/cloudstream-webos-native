// SPDX-License-Identifier: GPL-3.0-or-later
//
// The image source every image widget of the app loads through (Ui::set_image_source): the kit's own,
// with each remote picture asked for at the size it is drawn (core::sized_image_url). Plugins link
// full-size artwork, and the kit's source downloads a URL as it is before decoding it to the view's
// size.
#pragma once

#include "wnk/ui/ui.hpp"

namespace csweb::ui {

class SizedImageSource : public wnk::ui::ImageSource {
 public:
    explicit SizedImageSource(wnk::ui::ImageSource &inner) : inner_(inner) {}

    Ticket load(const std::string &url, int max_w, int max_h, std::function<void(Loaded)> done) override;
    void cancel(Ticket ticket) override { inner_.cancel(ticket); }
    wnk::render::TextureId texture(const std::string &key) override { return inner_.texture(key); }
    wnk::render::TextureId texture(const std::string &key, size_t frame) override { return inner_.texture(key, frame); }

 private:
    wnk::ui::ImageSource &inner_;
};

}  // namespace csweb::ui
