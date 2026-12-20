// SPDX-License-Identifier: GPL-3.0-or-later
// player/panel_page: what the player's side panel lists.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/panel_page.hpp"

using namespace csweb::player;
using csweb::runtime::Link;

namespace {
int64_t min(int m) { return m * 60'000LL; }

Link link(const std::string &name, int quality = 1080) {
    Link l;
    l.name = name;
    l.source = name;
    l.url = "https://example.com/" + name + ".m3u8";
    l.link_type = "M3U8";
    l.quality = quality;
    return l;
}

LinkProbe probed(int minutes, int w = 0, int h = 0) {
    LinkProbe p;
    p.state = LinkProbe::State::Done;
    p.duration_ms = min(minutes);
    p.width = w;
    p.height = h;
    p.container = "hls";
    return p;
}

// The input and the player's choice for links of these lengths (0: not read yet), in this order.
struct Fixture {
    SourcesInput in;
    LinkChoice choice() const {
        std::vector<LinkState> states;
        for (size_t i = 0; i < in.links.size(); i++) {
            const int64_t d = i < in.probes.size() ? in.probes[i].duration_ms : 0;
            states.push_back(LinkState{!in.failed.count(i), d, d == 0});
        }
        ChoiceOptions o;
        o.expected_ms = in.expected_ms;
        return LinkChoice(states, in.order, o);
    }
    PanelPage page() const { return sources_page(in, choice()); }
};

const PanelRow *find(const PanelPage &p, const std::string &key) {
    for (const PanelRow &r : p.rows) {
        if (r.key == key) return &r;
    }
    return nullptr;
}

std::vector<std::string> keys(const PanelPage &p) {
    std::vector<std::string> out;
    for (const PanelRow &r : p.rows) out.push_back(r.key);
    return out;
}
}  // namespace

TEST("sources of another length are listed apart, under the length expected") {
    // Bob's Burgers S1E1: Castle ranked first but 45 minutes long, two sources of 22.
    Fixture f;
    f.in.links = {link("Castle"), link("A"), link("B")};
    f.in.probes = {probed(45), probed(22), probed(22)};
    f.in.order = {0, 1, 2};
    f.in.expected_ms = min(22);
    f.in.loading = true;
    const PanelPage p = f.page();
    CHECK(keys(p) == (std::vector<std::string>{"source.1", "source.2", "different", "source.0"}));
    CHECK(p.rows[2].kind == PanelRow::Kind::Header);
    CHECK_EQ(p.rows[2].title, std::string("Different video  \xC2\xB7  expected 22m"));
    const PanelRow &castle = p.rows[3];
    CHECK_EQ(castle.detail, std::string("45m long, expected 22m"));
    CHECK(castle.tone == PanelRow::Tone::Bad && castle.mark == PanelRow::Mark::Warning && castle.dimmed);
    REQUIRE(castle.chips.size() == 2u);
    CHECK(castle.chips[1].text == "45m" && castle.chips[1].tone == PanelChip::Tone::Differs);
    CHECK(p.rows[0].chips[1].text == "22m" && p.rows[0].chips[1].tone == PanelChip::Tone::Fits);
    CHECK_EQ(p.context, std::string("Expected length 22m  \xC2\xB7  3 sources  \xC2\xB7  finding more\xE2\x80\xA6"));
}

TEST("nothing is listed apart before a source fits, and the majority is told from the listed runtime") {
    Fixture f;
    f.in.links = {link("A"), link("B")};
    f.in.probes = {probed(45), LinkProbe{}};
    f.in.order = {0, 1};
    f.in.expected_ms = min(22);
    PanelPage p = f.page();
    CHECK(keys(p) == (std::vector<std::string>{"source.0", "source.1"}));
    CHECK(p.rows[1].chips[1].text == "checking\xE2\x80\xA6" && p.rows[1].chips[1].tone == PanelChip::Tone::Muted);
    // Courage S1E1: listed as 11m, every source is 22m.
    f.in.links.push_back(link("C"));
    f.in.probes = {probed(22), probed(22), probed(22)};
    f.in.order = {0, 1, 2};
    f.in.expected_ms = min(11);
    p = f.page();
    CHECK_EQ(p.context, std::string("Expected length 22m (most sources; listed as 11m)  \xC2\xB7  3 sources"));
}

TEST("the chosen source says it is starting, then playing; failed and unplayable ones say so") {
    Fixture f;
    Link drm = link("Locked");
    drm.drm = csweb::runtime::Drm{};
    drm.drm->uuid = "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed";  // Widevine
    f.in.links = {link("A"), link("B"), drm};
    f.in.probes = {probed(22), probed(22), LinkProbe{}};
    f.in.order = {2, 0, 1};
    f.in.failed = {0};
    f.in.current = 1;
    PanelPage p = f.page();
    CHECK(keys(p) == (std::vector<std::string>{"source.0", "source.1", "source.2"}));  // the one that cannot play last
    CHECK_EQ(p.focus, std::string("source.1"));
    CHECK(find(p, "source.1")->detail == "Starting\xE2\x80\xA6" && find(p, "source.1")->busy);
    CHECK(find(p, "source.0")->detail == "Failed" && find(p, "source.0")->tone == PanelRow::Tone::Bad);
    const PanelRow *locked = find(p, "source.2");
    CHECK(locked->detail.rfind("Not supported (", 0) == 0 && locked->dimmed);
    CHECK_EQ(locked->chips.size(), size_t(1));  // its quality only: it is never probed
    f.in.started = true;
    p = f.page();
    CHECK(find(p, "source.1")->detail == "Playing now" && find(p, "source.1")->mark == PanelRow::Mark::Playing);
    CHECK(!find(p, "source.1")->busy);
}

TEST("the picture size a probe read wins over the link's stated quality") {
    Fixture f;
    Link dv = link("DV 4K", 2160);
    f.in.links = {link("A", 1080), link("B", 1080), dv};
    f.in.probes = {probed(22, 1280, 720), LinkProbe{}, LinkProbe{}};
    f.in.order = {0, 1, 2};
    const PanelPage p = f.page();
    CHECK(find(p, "source.0")->chips[0].text == "720p" && find(p, "source.0")->chips[0].tone == PanelChip::Tone::Hd);
    CHECK(find(p, "source.1")->chips[0].text == "1080p" && find(p, "source.1")->chips[0].tone == PanelChip::Tone::FullHd);
    const PanelRow *uhd = find(p, "source.2");
    CHECK(uhd->chips.front().text == "4K" && uhd->chips.back().text == "DV");
}

TEST("an empty list keeps a row to stand on; source keys go both ways") {
    Fixture f;
    f.in.loading = true;
    const PanelPage p = f.page();
    REQUIRE(p.rows.size() == 1u);
    CHECK(p.rows[0].kind == PanelRow::Kind::Info);
    CHECK_EQ(source_index(source_key(12)), size_t(12));
    CHECK_EQ(source_index("source."), SIZE_MAX);
    CHECK_EQ(source_index("source.1x"), SIZE_MAX);
    CHECK_EQ(source_index("audio.1"), SIZE_MAX);
}

namespace {
wnk::media::VideoRendition rend(int w, int h, int64_t bw, bool playing = false) {
    wnk::media::VideoRendition r;
    r.width = w;
    r.height = h;
    r.bandwidth = bw;
    r.codec = wnk::media::CodecId::H264;
    r.playing = playing;
    return r;
}

wnk::media::TrackInfo track(int index, wnk::media::TrackType type, const std::string &title, const std::string &codec) {
    wnk::media::TrackInfo t;
    t.index = index;
    t.type = type;
    t.title = title;
    t.codec_label = codec;
    return t;
}
}  // namespace

TEST("quality: Auto and the renditions largest first, the one in force checked") {
    TracksInput in;
    in.renditions = {rend(640, 360, 600000), rend(1280, 720, 1500000, true)};
    in.tracks = {track(0, wnk::media::TrackType::Video, "", "h264")};
    PanelPage p = tracks_page(in);
    CHECK(keys(p) == (std::vector<std::string>{"video", "quality.auto", "quality.1", "quality.0", "audio", "audio.none"}));
    CHECK_EQ(p.rows[0].title, std::string("Video quality  \xC2\xB7  H.264"));
    CHECK(p.rows[1].mark == PanelRow::Mark::Check && p.rows[1].detail == "720p now");
    CHECK(p.rows[2].detail.find("on screen") != std::string::npos);
    CHECK_EQ(p.focus, std::string("quality.auto"));
    in.pinned = 0;
    p = tracks_page(in);
    CHECK(find(p, "quality.auto")->mark == PanelRow::Mark::None && find(p, "quality.0")->mark == PanelRow::Mark::Check);
    CHECK_EQ(p.focus, std::string("quality.0"));
    CHECK_EQ(p.context, std::string("360p"));
}

TEST("quality: a file has its one picture; audio tracks are listed with the playing one checked") {
    TracksInput in;
    wnk::media::TrackInfo video = track(0, wnk::media::TrackType::Video, "", "h264");
    video.width = 1920;
    video.height = 1080;
    wnk::media::TrackInfo en = track(1, wnk::media::TrackType::Audio, "English", "aac");
    en.language = "eng";
    en.channels = 2;
    wnk::media::TrackInfo es = track(2, wnk::media::TrackType::Audio, "", "eac3");
    es.language = "spa";
    es.channels = 6;
    in.tracks = {video, en, es};
    in.video_track = 0;
    in.audio_track = 2;
    const PanelPage p = tracks_page(in);
    const PanelRow *only = find(p, "quality.only");
    REQUIRE(only != nullptr);
    CHECK(only->kind == PanelRow::Kind::Info && only->mark == PanelRow::Mark::Check && only->title == "1080p");
    CHECK_EQ(only->detail, std::string("1920\xC3\x97" "1080  \xC2\xB7  H264  \xC2\xB7  the only one"));
    CHECK(find(p, "audio.1")->title == "English" && find(p, "audio.1")->mark == PanelRow::Mark::None);
    CHECK_EQ(find(p, "audio.1")->detail, std::string("eng  \xC2\xB7  AAC  \xC2\xB7  Stereo"));
    CHECK(find(p, "audio.2")->title == "spa" && find(p, "audio.2")->mark == PanelRow::Mark::Check);
    CHECK_EQ(p.context, std::string("1080p  \xC2\xB7  spa"));
    CHECK_EQ(key_number("audio.2", "audio."), 2);
    CHECK_EQ(key_number("quality.auto", "quality."), -1);
}
TEST("subtitles: off, the provider's files, the video's tracks, then sync; the one shown checked") {
    SubtitlesInput in;
    in.files = {csweb::runtime::Subtitle{"English", "https://example.com/en.vtt", {}},
                csweb::runtime::Subtitle{"", "https://example.com/2.srt", {}}};
    wnk::media::TrackInfo text = track(3, wnk::media::TrackType::Subtitle, "", "subrip");
    text.language = "eng";
    text.subtitle = wnk::media::SubtitleKind::Text;
    wnk::media::TrackInfo undecodable = track(4, wnk::media::TrackType::Subtitle, "Signs", "foo");
    in.tracks = {track(0, wnk::media::TrackType::Video, "", "h264"), text, undecodable};
    PanelPage p = subtitles_page(in);
    CHECK(keys(p) == (std::vector<std::string>{"subs.off", "subs.appearance", "subs.files", "subs.file.0", "subs.file.1", "subs.tracks",
                                               "subs.track.3", "subs.more", "subs.sync"}));
    CHECK(p.rows[0].mark == PanelRow::Mark::Check && p.focus == "subs.off" && p.context == "Off");
    CHECK_EQ(find(p, "subs.file.1")->title, std::string("Subtitle 2"));
    CHECK_EQ(find(p, "subs.track.3")->title, std::string("eng"));
    CHECK(find(p, "subs.sync")->kind == PanelRow::Kind::Action);
    CHECK(find(p, "subs.appearance")->kind == PanelRow::Kind::Action);

    in.file_loading = 1;
    in.track_shown = 3;
    in.delay_us = 500000;
    p = subtitles_page(in);
    CHECK(find(p, "subs.file.1")->busy && find(p, "subs.file.1")->detail == "Loading\xE2\x80\xA6");
    CHECK(find(p, "subs.track.3")->mark == PanelRow::Mark::Check && p.focus == "subs.track.3");
    CHECK(find(p, "subs.track.3")->detail.find("OK to turn off") != std::string::npos);
    CHECK(p.rows[0].mark == PanelRow::Mark::None);
    CHECK_EQ(find(p, "subs.sync")->detail, std::string("+0.5 s (later)"));
    CHECK_EQ(p.context, std::string("Showing eng  \xC2\xB7  delay +0.5 s"));

    in.file_shown = 0;  // a file shown wins over the track the stream had on
    p = subtitles_page(in);
    CHECK(find(p, "subs.file.0")->mark == PanelRow::Mark::Check && find(p, "subs.track.3")->mark == PanelRow::Mark::None);
    CHECK_EQ(find(p, "subs.file.0")->detail, std::string("OK to turn off"));
    CHECK(find(p, "subs.track.3")->detail.find("OK to turn off") == std::string::npos);
}
TEST("subtitles: several files of one language are numbered") {
    SubtitlesInput in;
    for (const char *lang : {"English", "Arabic", "English ", "German", "\xE2\x80\x8B" "English"})
        in.files.push_back(csweb::runtime::Subtitle{lang, "https://example.com/s.vtt", {}});
    in.file_shown = 2;
    const PanelPage p = subtitles_page(in);
    CHECK_EQ(find(p, "subs.file.0")->title, std::string("English 1"));
    CHECK_EQ(find(p, "subs.file.1")->title, std::string("Arabic"));
    CHECK_EQ(find(p, "subs.file.2")->title, std::string("English 2"));  // the same name, with a space
    CHECK_EQ(find(p, "subs.file.4")->title, std::string("English 3"));  // and with a zero-width space
    CHECK_EQ(p.context, std::string("Showing English 2"));
}
TEST("speed: the choices with the one in force checked, and a refused one says why") {
    const PanelPage p = speed_page(1.25, 2.0, "a live stream plays at 1x");
    REQUIRE(find(p, "speed.1.25x") != nullptr);
    CHECK(find(p, "speed.1.25x")->mark == PanelRow::Mark::Check && p.focus == "speed.1.25x");
    CHECK(find(p, "speed.1x")->mark == PanelRow::Mark::None && find(p, "speed.1x")->chips.at(0).text == "Normal");
    CHECK(find(p, "speed.2x")->tone == PanelRow::Tone::Bad);
    CHECK_EQ(find(p, "speed.2x")->detail, std::string("Not available for this link: a live stream plays at 1x"));
    CHECK_EQ(key_speed("speed.0.5x"), 0.5);
    CHECK_EQ(key_speed("speed.3x"), 0.0);
}