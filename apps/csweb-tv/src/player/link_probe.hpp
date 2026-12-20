// SPDX-License-Identifier: GPL-3.0-or-later
//
// How long each link's video is and how tall its picture, found before it plays, as the CloudStream
// fork's LinkDurationProber does: some sources play something else than what was chosen (another
// episode, a whole movie, a trailer), which their length gives away long before anyone watches it.
//
// A link is opened the way the player would open it (player/media_factory make_source: the same
// transport, headers, referer and proxy) and left open for the player to take over (player/probed_source):
// for HLS and DASH that reads the playlists only (the duration and the renditions), for a file its
// header. Probes run on their own few workers (LinkProber), best links first and a few at a time
// (LinkProbes, one per player), count as timed out after a while (and are given up a while later) and
// are cancelled when the player closes. Results are kept per link (LinkProbe), for the Sources list
// and for choosing which link plays (player/link_choice).
#pragma once

#include "runtime/runtime_types.hpp"
#include "player/probed_source.hpp"

#include "wnk/async/async.hpp"
#include "wnk/media/device_caps.hpp"
#include "wnk/net/http.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace csweb::player {

struct LinkProbe {
    enum class State : uint8_t { Waiting, Probing, Done, Failed, Skipped };
    State state = State::Waiting;
    int64_t duration_ms = 0;    // > 0 when known (0: unknown, or live)
    int width = 0, height = 0;  // the picture (HLS/DASH: the tallest rendition the player may pick); 0 unknown
    std::string container;      // the demuxer's name for it ("hls", "dash", "mov,mp4,m4a,3gp,3g2,mj2"...)
    std::string error;          // Failed or Skipped: why (no URL queries)
    bool timed_out = false;     // Failed: it did not finish in time (a slow server)
    bool from_player = false;   // learned from the player while it played the link, not probed
    double took_ms = 0;         // how long the probe took

    bool finished() const { return state == State::Done || state == State::Failed || state == State::Skipped; }
};

// "1h 18m", "22m", "45s"; "" for 0.
std::string duration_label(int64_t ms);
// "4K", "1440p", "1080p", "720p", "480p" (the badge names, detect_quality_info); "" when unknown.
std::string resolution_label(int width, int height);
// What a source row shows about its probe: "22m", "live", "checking…", "length unknown".
std::string probe_summary(const LinkProbe &p);
// For the log: "2704.9 s, 1280x720 (hls) in 412 ms", "failed: why", "skipped: why".
std::string probe_log_text(const LinkProbe &p);

// Links that are probed: playable ones except torrents and magnets (their stream exists only once the
// torrent server has started them).
bool probeable(const runtime::Link &link);

struct ProbeJob {
    runtime::Link link;
    std::shared_ptr<wnk::net::HttpTransport> http;  // the player's, through the link's proxy if it has one
    wnk::media::DeviceMediaCaps device;
    int max_height = 2160;  // the preferred quality (settings::preferred_max_height)
    // When set, the probe opens this (a source made for the link, without its separate audio) and
    // leaves it open, for the player to take over (player/probed_source).
    std::shared_ptr<ProbeOpening> opening;
};

// Opens the job's link as the player would, reads its length and picture size and closes it (or,
// with `opening`, leaves it open). Blocking: call it on a worker. Cancelling `token` interrupts it,
// unless the player has taken the opening over.
LinkProbe probe_link(const ProbeJob &job, const wnk::async::CancellationToken &token);

// The workers probes run on, shared by every player: a few of their own, so slow servers do not hold
// up the app's pool. Lives as long as the app (app::Services::prober).
class LinkProber {
 public:
    static constexpr size_t kThreads = 3;
    LinkProber(wnk::async::MainDispatcher &main, size_t threads = kThreads);
    ~LinkProber();
    LinkProber(const LinkProber &) = delete;
    LinkProber &operator=(const LinkProber &) = delete;

    // Probes on a worker; `done` runs on the main thread unless `token` was cancelled or `owner` died.
    // False if the prober is shutting down (then `done` never runs).
    bool probe(ProbeJob job, wnk::async::CancellationToken token, wnk::async::Lifetime::Weak owner,
               std::function<void(LinkProbe)> done);
    // Closes sources probes left open that nobody took over: interrupted at once, destroyed on a worker
    // (closing a network stream joins its download thread).
    void discard(std::vector<std::shared_ptr<ProbeOpening>> openings);

 private:
    wnk::async::MainDispatcher &main_;
    wnk::async::WorkerPool pool_;
};

// One player's probes, one per link (by the link's index in the player's list): the best links are
// probed first, at most kMaxRunning at a time. A probe running longer than kTimeoutMs is marked Failed
// ("timed out": its length counts as unknown) but goes on for up to kOvertimeMs more, so the player can
// still take its open over and a late length is still shown; then it is cancelled. Main thread only.
class LinkProbes {
 public:
    static constexpr size_t kMaxRunning = 3;
    static constexpr double kTimeoutMs = 20000;
    static constexpr double kOvertimeMs = 25000;
    // Starts probing link `index`, cancelled through `token`; returns "" when it started, else why not
    // (the link is then Skipped with that reason).
    using Start = std::function<std::string(size_t index, const wnk::async::CancellationToken &token)>;

    explicit LinkProbes(size_t max_running = kMaxRunning, double timeout_ms = kTimeoutMs, double overtime_ms = kOvertimeMs);
    ~LinkProbes();
    LinkProbes(const LinkProbes &) = delete;
    LinkProbes &operator=(const LinkProbes &) = delete;

    size_t size() const { return slots_.size(); }
    // The probe of link `index` (Waiting for a link not seen yet).
    const LinkProbe &at(size_t index) const;
    size_t running() const;

    // Starts the next probes: links of `order` (best first; indices below `link_count`) still Waiting,
    // for which `wanted` says yes, while fewer than kMaxRunning run.
    void schedule(const std::vector<size_t> &order, size_t link_count, const std::function<bool(size_t)> &wanted,
                  const Start &start, double now_ms);
    // The probe of link `index` ended (Done or Failed), also after it timed out.
    void finish(size_t index, LinkProbe result);
    // The player found the length and picture of link `index` while playing it: they replace what a
    // probe could not tell (a probe's own length is kept).
    void learn(size_t index, int64_t duration_ms, int width, int height);
    // Probes running longer than the timeout are marked Failed and timed out; returns their indices.
    // Those past the overtime too are cancelled, unless the player took their open over.
    std::vector<size_t> expire(double now_ms);
    // Every probe is cancelled (the player closes).
    void cancel();

    // The source link `index`'s probe opens and leaves open (player/probed_source), set when it starts.
    void hold_opening(size_t index, std::shared_ptr<ProbeOpening> opening);
    // The player plays link `index` through `proxy`: the probe's open, while it is going on or once it
    // has opened, unless it went through another proxy or has not begun (queued behind other probes).
    std::shared_ptr<ProbeOpening> take_opening(size_t index, const std::string &proxy);
    // The openings of ended probes, but that of link `keep`, for LinkProber::discard.
    std::vector<std::shared_ptr<ProbeOpening>> drop_openings(size_t keep);

 private:
    struct Slot {
        LinkProbe probe;
        double started_ms = 0;
        std::unique_ptr<wnk::async::CancellationSource> cancel;
        std::shared_ptr<ProbeOpening> opening;
        bool overtime = false;  // timed out, still running
        bool taken = false;     // the player took its open over
    };
    Slot &slot(size_t index);
    size_t max_running_;
    double timeout_ms_, overtime_ms_;
    std::vector<Slot> slots_;
    wnk::async::CancellationSource all_;
};

}  // namespace csweb::player
