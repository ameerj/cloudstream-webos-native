// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/probed_source.hpp"

#include <utility>

namespace csweb::player {

using namespace wnk::media;

ProbeOpening::ProbeOpening(std::shared_ptr<MediaSource> source, std::string uri, std::string proxy)
    : source_(std::move(source)), uri_(std::move(uri)), proxy_(std::move(proxy)) {}

void ProbeOpening::begin() {
    std::lock_guard<std::mutex> lock(mutex_);
    begun_ = true;
}

bool ProbeOpening::begun() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return begun_;
}

void ProbeOpening::finish(bool opened) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        begun_ = done_ = true;
        opened_ = opened;
    }
    cv_.notify_all();
}

bool ProbeOpening::finished() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return done_;
}

bool ProbeOpening::opened() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return opened_;
}

bool ProbeOpening::adopt() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (adopted_ || !begun_ || (done_ && !opened_)) return false;
    adopted_ = true;
    return true;
}

bool ProbeOpening::adopted() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adopted_;
}

bool ProbeOpening::wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return done_ || interrupted_; });
    return done_ && !interrupted_;
}

void ProbeOpening::interrupt_wait() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        interrupted_ = true;
    }
    cv_.notify_all();
}

void ProbeOpening::reset_wait() {
    std::lock_guard<std::mutex> lock(mutex_);
    interrupted_ = false;
}

ProbedSource::ProbedSource(std::shared_ptr<ProbeOpening> opening) : opening_(std::move(opening)) {}

bool ProbedSource::open(const std::string &uri, std::string *error) {
    open_called_ = true;
    if (std::exchange(first_open_, false)) {
        // The source is never opened twice at once: the probe's open ends first, whatever is asked.
        if (!opening_->wait()) {
            if (error != nullptr) *error = "interrupted";  // the player stopped it, maybe while the probe was opening
            return false;
        }
        if (opening_->opened() && uri == opening_->uri()) {
            took_over_ = true;
            if (speed_ != 1.0) source().set_speed(speed_, nullptr);
            if (rendition_ >= 0) source().set_video_rendition(rendition_, nullptr);
            return true;
        }
        source().reset_interrupt();  // the probe's own interruption, if it was cancelled before being taken
        source().set_speed(speed_, nullptr);
        source().set_video_rendition(rendition_, nullptr);
    }
    return source().open(uri, error);
}

void ProbedSource::interrupt() {
    // The controller interrupts its source whenever it is told to open, so that a blocked open or read
    // of what played before returns: before this source's first open that would only stop the probe's
    // open it is about to take over.
    if (!open_called_ && !opening_->finished()) return;
    opening_->interrupt_wait();
    source().interrupt();
}

void ProbedSource::reset_interrupt() {
    opening_->reset_wait();
    // Not into a probe still opening: its open would no longer stop for the interruption it got.
    if (opening_->finished()) source().reset_interrupt();
}

bool ProbedSource::set_speed(double speed, std::string *why) {
    if (!first_open_) return source().set_speed(speed, why);
    speed_ = speed;
    if (why != nullptr) why->clear();
    return true;
}

bool ProbedSource::set_video_rendition(int index, std::string *why) {
    if (!first_open_) return source().set_video_rendition(index, why);
    rendition_ = index;
    if (why != nullptr) why->clear();
    return true;
}

}  // namespace csweb::player
