// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/link_probe.hpp"

#include "core/redact.hpp"
#include "player/link_priority.hpp"
#include "player/media_factory.hpp"

#include "wnk/media/adaptive_source.hpp"
#include "wnk/media/media.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace csweb::player {

using namespace wnk::media;

std::string duration_label(int64_t ms) {
    if (ms <= 0) return {};
    const int64_t s = (ms + 500) / 1000;
    if (s < 60) return std::to_string(s) + "s";
    const int64_t m = (s + 30) / 60;
    if (m < 60) return std::to_string(m) + "m";
    return std::to_string(m / 60) + "h" + (m % 60 ? " " + std::to_string(m % 60) + "m" : std::string());
}

std::string resolution_label(int width, int height) {
    if (width <= 0 && height <= 0) return {};
    return detect_quality_info(runtime::Link{}, true, width, height).resolution;
}

std::string probe_summary(const LinkProbe &p) {
    if (p.duration_ms > 0) return duration_label(p.duration_ms);
    switch (p.state) {
        case LinkProbe::State::Waiting:
        case LinkProbe::State::Probing: return "checking\xE2\x80\xA6";
        case LinkProbe::State::Done: return p.container == "hls" || p.container == "dash" ? "live" : "length unknown";
        default: return "length unknown";
    }
}

std::string probe_log_text(const LinkProbe &p) {
    char took[32];
    std::snprintf(took, sizeof took, " in %.0f ms", p.took_ms);
    if (p.state == LinkProbe::State::Failed) return "failed" + std::string(took) + ": " + p.error;
    if (p.state == LinkProbe::State::Skipped) return "skipped: " + p.error;
    if (!p.finished()) return "not done";
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.1f s, %dx%d", static_cast<double>(p.duration_ms) / 1000.0, p.width, p.height);
    return (p.duration_ms > 0 ? std::string(buf) : "no length, " + std::to_string(p.width) + "x" + std::to_string(p.height)) +
           " (" + p.container + ")" + (p.from_player ? " from the player" : std::string(took));
}

bool probeable(const runtime::Link &link) { return playable(link) && !is_torrent(link); }

LinkProbe probe_link(const ProbeJob &job, const wnk::async::CancellationToken &token) {
    const auto started = std::chrono::steady_clock::now();
    LinkProbe p;
    runtime::Link link = job.link;
    link.audio_tracks.clear();  // the length is the video's: separate audio streams are not opened
    std::shared_ptr<MediaSource> source =
        job.opening ? job.opening->source() : std::shared_ptr<MediaSource>(make_source(link, job.http, job.device, job.max_height));
    // The token may be cancelled on another thread while open() returns: the source stays alive for it.
    // Once the player has taken the open over, it is the player's to interrupt.
    std::weak_ptr<MediaSource> weak = source;
    std::weak_ptr<ProbeOpening> opening = job.opening;
    const uint64_t on_cancel = token.on_cancel([weak, opening] {
        if (auto o = opening.lock(); o && o->adopted()) return;
        if (auto s = weak.lock()) s->interrupt();
    });
    std::string error;
    if (job.opening) job.opening->begin();
    const bool ok = !token.cancelled() && source->open(link.url, &error);
    token.remove_callback(on_cancel);
    p.took_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (!ok) {
        if (job.opening) job.opening->finish(false);
        p.state = LinkProbe::State::Failed;
        p.error = token.cancelled() ? std::string("cancelled") : core::redact_queries(error.empty() ? "cannot open" : error);
        return p;
    }
    const MediaInfo &info = source->info();
    p.state = LinkProbe::State::Done;
    p.container = info.container;
    if (info.duration_us != kNoTime && info.duration_us > 0) p.duration_ms = (info.duration_us + 500) / 1000;
    if (const TrackInfo *v = info.best(TrackType::Video)) {
        p.width = v->width;
        p.height = v->height;
    }
    if (const auto *adaptive = dynamic_cast<const AdaptiveSource *>(source.get())) {
        // The rendition it starts with depends on the assumed bandwidth: the tallest it may switch to says more.
        const int cap = adaptive_max_height(job.device, job.max_height);
        for (const Rendition &r : adaptive->presentation().renditions) {
            if (r.type == TrackType::Video && r.height > p.height && r.height <= cap) {
                p.width = r.width;
                p.height = r.height;
            }
        }
    }
    // Last: the player may be waiting to use the source, and the probe must not read it after that.
    if (job.opening) job.opening->finish(true);
    return p;
}

LinkProber::LinkProber(wnk::async::MainDispatcher &main, size_t threads) : main_(main), pool_(threads) {}

LinkProber::~LinkProber() {
    // Running probes are interrupted through their tokens; shutdown runs under the app's exit watchdog.
    pool_.shutdown(std::chrono::milliseconds(1000));
}

bool LinkProber::probe(ProbeJob job, wnk::async::CancellationToken token, wnk::async::Lifetime::Weak owner,
                       std::function<void(LinkProbe)> done) {
    return wnk::async::run_then_post<LinkProbe>(
        pool_, main_, owner, token,
        [job = std::move(job)](const wnk::async::CancellationToken &t) { return probe_link(job, t); }, std::move(done));
}

void LinkProber::discard(std::vector<std::shared_ptr<ProbeOpening>> openings) {
    if (openings.empty()) return;
    for (const auto &o : openings) o->source()->interrupt();  // stops reading ahead now
    auto held = std::make_shared<std::vector<std::shared_ptr<ProbeOpening>>>(std::move(openings));
    pool_.submit([held](const wnk::async::CancellationToken &) { held->clear(); });
}

LinkProbes::LinkProbes(size_t max_running, double timeout_ms, double overtime_ms)
    : max_running_(max_running), timeout_ms_(timeout_ms), overtime_ms_(overtime_ms) {}

LinkProbes::~LinkProbes() { cancel(); }

const LinkProbe &LinkProbes::at(size_t index) const {
    static const LinkProbe none;
    return index < slots_.size() ? slots_[index].probe : none;
}

LinkProbes::Slot &LinkProbes::slot(size_t index) {
    if (index >= slots_.size()) slots_.resize(index + 1);
    return slots_[index];
}

size_t LinkProbes::running() const {
    return static_cast<size_t>(std::count_if(slots_.begin(), slots_.end(),
                                             [](const Slot &s) { return s.probe.state == LinkProbe::State::Probing; }));
}

void LinkProbes::schedule(const std::vector<size_t> &order, size_t link_count, const std::function<bool(size_t)> &wanted,
                          const Start &start, double now_ms) {
    if (link_count > slots_.size()) slots_.resize(link_count);
    size_t busy = running();
    for (size_t index : order) {
        if (busy >= max_running_ || all_.cancelled()) return;
        if (index >= link_count || slots_[index].probe.state != LinkProbe::State::Waiting) continue;
        if (wanted && !wanted(index)) continue;
        Slot &s = slots_[index];
        s.cancel = std::make_unique<wnk::async::CancellationSource>(all_.child());
        s.started_ms = now_ms;
        s.probe.state = LinkProbe::State::Probing;
        const std::string why_not = start(index, s.cancel->token());
        // `start` may have finished the probe already; only a refusal is recorded here.
        Slot &after = slots_[index];
        if (!why_not.empty()) {
            after.probe.state = LinkProbe::State::Skipped;
            after.probe.error = why_not;
            after.cancel.reset();
            continue;
        }
        if (after.probe.state == LinkProbe::State::Probing) ++busy;
    }
}

void LinkProbes::finish(size_t index, LinkProbe result) {
    Slot &s = slot(index);
    if (s.probe.from_player) {
        // The player's own figures came first: they stand where the probe found nothing.
        if (result.duration_ms <= 0 && s.probe.duration_ms > 0) {
            result.duration_ms = s.probe.duration_ms;
            result.from_player = true;
        }
        if (result.height <= 0 && s.probe.height > 0) {
            result.width = s.probe.width;
            result.height = s.probe.height;
        }
        if (result.state == LinkProbe::State::Failed && result.from_player) {
            result.state = LinkProbe::State::Done;
            result.error.clear();
        }
    }
    // A probe that timed out and failed later stays "timed out" (its server is slow, not broken).
    if (s.overtime && result.state == LinkProbe::State::Failed) result.timed_out = true;
    s.probe = std::move(result);
    s.cancel.reset();
    s.overtime = false;
}

void LinkProbes::learn(size_t index, int64_t duration_ms, int width, int height) {
    LinkProbe &p = slot(index).probe;
    bool changed = false;
    if (p.duration_ms <= 0 && duration_ms > 0) {
        p.duration_ms = duration_ms;
        changed = true;
    }
    if (p.height <= 0 && height > 0) {
        p.width = width;
        p.height = height;
        changed = true;
    }
    if (!changed) return;
    p.from_player = true;
    // A probe still running finishes on its own (finish keeps these); one that failed or never ran is replaced.
    if (p.state != LinkProbe::State::Probing) {
        p.state = LinkProbe::State::Done;
        p.error.clear();
        p.timed_out = false;
    }
}

std::vector<size_t> LinkProbes::expire(double now_ms) {
    std::vector<size_t> out;
    for (size_t i = 0; i < slots_.size(); i++) {
        Slot &s = slots_[i];
        if (s.overtime && now_ms - s.started_ms >= timeout_ms_ + overtime_ms_) {
            // Given up for good, unless the player is waiting for this open.
            if (s.cancel && !s.taken) s.cancel->cancel();
            s.cancel.reset();
            s.overtime = false;
        }
        if (s.probe.state != LinkProbe::State::Probing || now_ms - s.started_ms < timeout_ms_) continue;
        s.probe.took_ms = now_ms - s.started_ms;
        if (s.probe.from_player) {
            s.probe.state = LinkProbe::State::Done;
        } else {
            s.probe.state = LinkProbe::State::Failed;
            s.probe.error = "timed out";
            s.probe.timed_out = true;
        }
        // Its length counts as unknown from now on, but it goes on: the player may take its open over.
        s.overtime = overtime_ms_ > 0;
        if (!s.overtime) {
            if (s.cancel && !s.taken) s.cancel->cancel();
            s.cancel.reset();
        }
        out.push_back(i);
    }
    return out;
}

void LinkProbes::cancel() { all_.cancel(); }

void LinkProbes::hold_opening(size_t index, std::shared_ptr<ProbeOpening> opening) { slot(index).opening = std::move(opening); }

std::shared_ptr<ProbeOpening> LinkProbes::take_opening(size_t index, const std::string &proxy) {
    if (index >= slots_.size()) return nullptr;
    Slot &s = slots_[index];
    if (!s.opening || s.opening->proxy() != proxy || !s.opening->adopt()) return nullptr;
    s.taken = true;
    return std::exchange(s.opening, nullptr);
}

std::vector<std::shared_ptr<ProbeOpening>> LinkProbes::drop_openings(size_t keep) {
    std::vector<std::shared_ptr<ProbeOpening>> out;
    for (size_t i = 0; i < slots_.size(); i++) {
        Slot &s = slots_[i];
        if (i != keep && s.opening && s.opening->finished()) out.push_back(std::exchange(s.opening, nullptr));
    }
    return out;
}

}  // namespace csweb::player
