// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player takes over the media source a link's length probe opened, instead of opening the link a
// second time. On a slow server the two opens took as long each (web.wootly.ch on the LG B6: the probe
// 19 s, then the player's own open 14.5 s more), and the player starts a link mostly right after its
// probe: auto start fires when the probe finds the right length, or when it runs out of time.
//
// ProbeOpening is shared by the probe's worker, which opens its source, and the player, which may take
// it while that open is still going (and waits for it) or once it has ended (the source is open, the
// file's header read and the start of the video buffered). Once taken, the probe's cancellation (its
// timeout, the player closing) no longer interrupts it. ProbedSource is the MediaSource the player's
// controller gets: its first open() of the probed URI is that open; everything else goes to the source.
#pragma once

#include "wnk/media/media.hpp"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>

namespace csweb::player {

class ProbeOpening {
 public:
    // `proxy`: the proxy the source goes through ("" none), so the player takes it only on the same.
    ProbeOpening(std::shared_ptr<wnk::media::MediaSource> source, std::string uri, std::string proxy);

    const std::shared_ptr<wnk::media::MediaSource> &source() const { return source_; }
    const std::string &uri() const { return uri_; }
    const std::string &proxy() const { return proxy_; }

    // The probe's worker: its open began, and ended.
    void begin();
    bool begun() const;
    void finish(bool opened);
    bool finished() const;
    bool opened() const;
    // The player takes it. False when it was taken before, its open has not begun or it failed.
    bool adopt();
    bool adopted() const;
    // Blocks until the probe's open ended (true), or interrupt_wait() was called (false, also when it
    // ended meanwhile: the player is stopping).
    bool wait();
    void interrupt_wait();
    void reset_wait();

 private:
    const std::shared_ptr<wnk::media::MediaSource> source_;
    const std::string uri_, proxy_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool begun_ = false, done_ = false, opened_ = false, adopted_ = false, interrupted_ = false;
};

class ProbedSource final : public wnk::media::MediaSource {
 public:
    explicit ProbedSource(std::shared_ptr<ProbeOpening> opening);

    // The probed URI, the first time: the probe's open (waited for while it runs). If that failed, or
    // for another URI or a later open, the source opens it again itself.
    bool open(const std::string &uri, std::string *error) override;
    const wnk::media::MediaInfo &info() const override { return source().info(); }
    bool select(int video_track, int audio_track, const wnk::media::BackendCaps &caps, wnk::media::StreamFormat *out,
                std::string *error) override {
        return source().select(video_track, audio_track, caps, out, error);
    }
    Read read(wnk::media::Packet *out, std::string *error) override { return source().read(out, error); }
    bool seek(int64_t pts_us, std::string *error) override { return source().seek(pts_us, error); }
    void hint_position(int64_t pts_us) override { source().hint_position(pts_us); }
    void interrupt() override;
    void reset_interrupt() override;
    // Before the first open, while the probe's worker may still be opening the source, these are kept
    // and applied once it has opened (the controller sets 1x and automatic quality before every open).
    bool set_speed(double speed, std::string *why) override;
    std::vector<wnk::media::VideoRendition> video_renditions(int64_t position_us) const override {
        return source().video_renditions(position_us);
    }
    bool set_video_rendition(int index, std::string *why) override;

    // The first open was the probe's (true), or the source opened the link again (false).
    bool took_over() const { return took_over_; }

 private:
    wnk::media::MediaSource &source() const { return *opening_->source(); }

    std::shared_ptr<ProbeOpening> opening_;
    std::atomic<bool> open_called_{false};  // interrupt() comes from other threads
    bool first_open_ = true;
    bool took_over_ = false;
    double speed_ = 1.0;
    int rendition_ = -1;
};

}  // namespace csweb::player
