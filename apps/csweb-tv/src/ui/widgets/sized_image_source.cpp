// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/sized_image_source.hpp"

#include "core/image_size_url.hpp"

namespace csweb::ui {

namespace {
constexpr size_t kMaxRemembered = 1000;

bool starts_with(const std::string &s, const char *prefix) { return s.rfind(prefix, 0) == 0; }
}  // namespace

bool SizedImageSource::lasting_failure(const std::string &error) {
    if (starts_with(error, "http-status")) return error.find("HTTP 4") != std::string::npos;
    return starts_with(error, "not-found") || starts_with(error, "decode") || starts_with(error, "too-large") ||
           starts_with(error, "unsupported");
}

SizedImageSource::Ticket SizedImageSource::load(const std::string &url, int max_w, int max_h, std::function<void(Loaded)> done) {
    std::string fetched = core::sized_image_url(url, max_w, max_h);
    if (auto it = failed_.find(fetched); it != failed_.end()) {
        // Answered later, as the image service answers (never inside load()).
        const Ticket t = next_own_++;
        own_.insert(t);
        main_.post([this, alive = life_.weak(), t, error = it->second, done = std::move(done)] {
            if (!alive.alive() || own_.erase(t) == 0) return;
            Loaded l;
            l.error = error;
            done(std::move(l));
        });
        return t;
    }
    return inner_.load(fetched, max_w, max_h, [this, alive = life_.weak(), fetched, done = std::move(done)](Loaded l) {
        if (!l.ok && alive.alive() && lasting_failure(l.error)) {
            if (failed_.size() >= kMaxRemembered) failed_.clear();
            failed_[fetched] = l.error;
        }
        done(std::move(l));
    });
}

void SizedImageSource::cancel(Ticket ticket) {
    if (own_.erase(ticket) == 0) inner_.cancel(ticket);
}

}  // namespace csweb::ui
