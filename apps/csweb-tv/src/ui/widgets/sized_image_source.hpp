// SPDX-License-Identifier: GPL-3.0-or-later
//
// The image source every image widget of the app loads through (Ui::set_image_source): the kit's own,
// with each remote picture asked for at the size it is drawn (core::sized_image_url), and pictures that
// cannot be had remembered for the session. Plugins link full-size artwork, and the kit's source
// downloads a URL as it is before decoding it to the view's size; and links that are gone (wsrv.nl
// answers 404 when the original is) were asked for again every time a card showed them.
#pragma once

#include "wnk/async/async.hpp"
#include "wnk/ui/ui.hpp"

#include <map>
#include <set>
#include <string>

namespace csweb::ui {

class SizedImageSource : public wnk::ui::ImageSource {
 public:
    SizedImageSource(wnk::ui::ImageSource &inner, wnk::async::MainDispatcher &main) : inner_(inner), main_(main) {}

    Ticket load(const std::string &url, int max_w, int max_h, std::function<void(Loaded)> done) override;
    void cancel(Ticket ticket) override;
    wnk::render::TextureId texture(const std::string &key) override { return inner_.texture(key); }
    wnk::render::TextureId texture(const std::string &key, size_t frame) override { return inner_.texture(key, frame); }

    // Whether a failed load (Loaded::error, "<kind>: <detail>") will fail again in this session: the
    // image is missing (404/410, another 4xx), is no image or too large. A network error or a server
    // error (5xx) may pass.
    static bool lasting_failure(const std::string &error);

 private:
    wnk::ui::ImageSource &inner_;
    wnk::async::MainDispatcher &main_;
    std::map<std::string, std::string> failed_;  // fetched URL -> its error
    std::set<Ticket> own_;                       // remembered failures not yet answered
    Ticket next_own_ = Ticket(1) << 62;          // apart from the inner source's tickets
    wnk::async::Lifetime life_;
};

}  // namespace csweb::ui
