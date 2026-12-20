// SPDX-License-Identifier: GPL-3.0-or-later
// player/link_probe: a link's length read from its playlists, and the per-player probe scheduling.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/link_probe.hpp"

#include <algorithm>

using namespace csweb::player;
using csweb::runtime::Link;

namespace {

const char *kMaster =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\n360.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS=\"avc1.4d401f,mp4a.40.2\"\n720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1920x1080,CODECS=\"avc1.640028,mp4a.40.2\"\n1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=12000000,RESOLUTION=3840x2160,CODECS=\"avc1.640033,mp4a.40.2\"\n2160.m3u8\n";
const char *kMedia =
    "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:10\n#EXT-X-MEDIA-SEQUENCE:0\n"
    "#EXTINF:600.0,\ns0.ts\n#EXTINF:600.0,\ns1.ts\n#EXTINF:120.5,\ns2.ts\n#EXT-X-ENDLIST\n";

// Serves the master playlist and one media playlist for every variant; remembers what was asked.
struct PlaylistHttp : wnk::net::HttpTransport {
    std::vector<std::string> urls;
    wnk::net::Headers headers;
    wnk::net::HttpResponse perform(const wnk::net::HttpRequest &req, const wnk::async::CancellationToken &) override {
        urls.push_back(req.url);
        headers = req.headers;
        wnk::net::HttpResponse r;
        r.status = 200;
        r.effective_url = req.url;
        r.body = req.url.find("master") != std::string::npos ? kMaster : kMedia;
        return r;
    }
    std::string describe() const override { return "playlists"; }
};

Link hls_link() {
    Link l;
    l.name = "Castle Auto";
    l.source = "Castle";
    l.url = "https://cdn.example/hls/master.m3u8";
    l.link_type = "M3U8";
    l.referer = "https://site.example/";
    return l;
}

}  // namespace

TEST("lengths read like CloudStream's source list shows them") {
    CHECK_EQ(duration_label(0), std::string());
    CHECK_EQ(duration_label(45'000), std::string("45s"));
    CHECK_EQ(duration_label(1'321'000), std::string("22m"));
    CHECK_EQ(duration_label(2'704'900), std::string("45m"));
    CHECK_EQ(duration_label(4'702'100), std::string("1h 18m"));
    CHECK_EQ(duration_label(7'200'000), std::string("2h"));
    CHECK_EQ(resolution_label(1280, 720), std::string("720p"));
    CHECK_EQ(resolution_label(0, 0), std::string());
}

TEST("an HLS link's length comes from its playlists, asked with the link's referer") {
    auto http = std::make_shared<PlaylistHttp>();
    ProbeJob job{hls_link(), http, {}, 2160};
    const LinkProbe p = probe_link(job, {});
    REQUIRE(p.state == LinkProbe::State::Done);
    CHECK_EQ(p.duration_ms, int64_t(1'320'500));
    CHECK_EQ(p.container, std::string("hls"));
    // Not a UHD panel: the tallest rendition the player may pick is 1080p.
    CHECK_EQ(p.height, 1080);
    CHECK(std::none_of(http->urls.begin(), http->urls.end(), [](const std::string &u) { return u.find(".ts") != std::string::npos; }));
    CHECK(std::any_of(http->headers.begin(), http->headers.end(),
                      [](const auto &h) { return h.first == "referer" && h.second == "https://site.example/"; }));
}

TEST("a cancelled probe asks nothing") {
    auto http = std::make_shared<PlaylistHttp>();
    wnk::async::CancellationSource cancel;
    cancel.cancel();
    const LinkProbe p = probe_link(ProbeJob{hls_link(), http, {}, 2160}, cancel.token());
    CHECK(p.state == LinkProbe::State::Failed);
    CHECK_EQ(p.error, std::string("cancelled"));
    CHECK(http->urls.empty());
}

TEST("probes run best links first, a few at a time, and give up after the timeout") {
    LinkProbes probes(2, 1000);
    std::vector<size_t> started;
    std::vector<wnk::async::CancellationToken> tokens;
    auto start = [&](size_t i, const wnk::async::CancellationToken &t) {
        if (i == 4) return std::string("a torrent");
        started.push_back(i);
        tokens.push_back(t);
        return std::string();
    };
    const std::vector<size_t> order{3, 4, 1, 0, 2};
    probes.schedule(order, 5, {}, start, 0);
    REQUIRE(started.size() == 2);
    CHECK_EQ(started[0], size_t(3));
    CHECK_EQ(started[1], size_t(1));
    CHECK(probes.at(4).state == LinkProbe::State::Skipped);
    CHECK_EQ(probes.running(), size_t(2));

    LinkProbe done;
    done.state = LinkProbe::State::Done;
    done.duration_ms = 1'320'000;
    probes.finish(3, done);
    probes.schedule(order, 5, [](size_t i) { return i != 0; }, start, 500);
    REQUIRE(started.size() == 3);
    CHECK_EQ(started[2], size_t(2));  // link 0 is not wanted yet
    CHECK(probes.at(0).state == LinkProbe::State::Waiting);

    const auto expired = probes.expire(1200);
    REQUIRE(expired.size() == 1);
    CHECK_EQ(expired[0], size_t(1));
    CHECK(tokens[1].cancelled());
    CHECK(probes.at(1).state == LinkProbe::State::Failed);
    CHECK(probes.at(1).timed_out);
    CHECK(!tokens[2].cancelled());
    probes.cancel();
    CHECK(tokens[2].cancelled());
}

TEST("the player's own length stands in for a probe that could not tell") {
    LinkProbes probes;
    LinkProbe failed;
    failed.state = LinkProbe::State::Failed;
    failed.error = "timed out";
    probes.finish(0, failed);
    probes.learn(0, 2'704'900, 1280, 720);
    CHECK(probes.at(0).state == LinkProbe::State::Done);
    CHECK(probes.at(0).from_player);
    CHECK_EQ(probes.at(0).duration_ms, int64_t(2'704'900));

    // A probed length is kept.
    LinkProbe probed;
    probed.state = LinkProbe::State::Done;
    probed.duration_ms = 1'320'000;
    probes.finish(1, probed);
    probes.learn(1, 1'330'000, 1920, 1080);
    CHECK_EQ(probes.at(1).duration_ms, int64_t(1'320'000));
    CHECK_EQ(probes.at(1).height, 1080);
}
