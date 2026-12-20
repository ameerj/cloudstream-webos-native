// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/panel_page.hpp"

#include "player/link_priority.hpp"
#include "player/quality_choice.hpp"
#include "settings/preferences.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace csweb::player {

namespace {

const char *const kDot = "  \xC2\xB7  ";  // "  ·  "

void add(std::string &out, const std::string &part) {
    if (part.empty()) return;
    if (!out.empty()) out += kDot;
    out += part;
}

PanelChip::Tone quality_tone(const std::string &q) {
    if (q == "4K") return PanelChip::Tone::Uhd;
    if (q == "1440p" || q == "1080p") return PanelChip::Tone::FullHd;
    if (q == "720p") return PanelChip::Tone::Hd;
    return PanelChip::Tone::Plain;
}

const LinkProbe &probe_of(const SourcesInput &in, size_t i) {
    static const LinkProbe none;
    return i < in.probes.size() ? in.probes[i] : none;
}

PanelRow header(const std::string &key, const std::string &title) {
    PanelRow r;
    r.kind = PanelRow::Kind::Header;
    r.key = key;
    r.title = title;
    return r;
}

PanelRow info(const std::string &key, const std::string &title, const std::string &detail = {}) {
    PanelRow r;
    r.kind = PanelRow::Kind::Info;
    r.key = key;
    r.title = title;
    r.detail = detail;
    r.tone = PanelRow::Tone::Muted;
    return r;
}

std::string upper(std::string s) {
    for (char &c : s) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    return s;
}

// A name without what does not show: spaces at its ends, zero-width characters (U+200B-U+200F,
// U+2060, U+FEFF) anywhere.
std::string visible_name(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        const auto b = [&](size_t k) { return i + k < s.size() ? static_cast<unsigned char>(s[i + k]) : 0; };
        if (b(0) == 0xE2 && ((b(1) == 0x80 && b(2) >= 0x8B && b(2) <= 0x8F) || (b(1) == 0x81 && b(2) == 0xA0))) {
            i += 2;
            continue;
        }
        if (b(0) == 0xEF && b(1) == 0xBB && b(2) == 0xBF) {
            i += 2;
            continue;
        }
        out += s[i];
    }
    const size_t first = out.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return out.substr(first, out.find_last_not_of(" \t\r\n") - first + 1);
}

std::string channels_label(int channels) {
    switch (channels) {
        case 0: return {};
        case 1: return "Mono";
        case 2: return "Stereo";
        case 6: return "5.1";
        case 8: return "7.1";
        default: return std::to_string(channels) + " channels";
    }
}

// An audio track: its title, else its language, else its place; with the codec and channels beside.
std::string audio_title(const wnk::media::TrackInfo &t, int place) {
    if (!t.title.empty()) return t.title;
    if (!t.language.empty() && t.language != "und") return t.language;
    return "Track " + std::to_string(place);
}

std::string audio_detail(const wnk::media::TrackInfo &t) {
    std::string out;
    if (!t.title.empty() && !t.language.empty() && t.language != "und") add(out, t.language);
    add(out, upper(t.codec_label));
    add(out, channels_label(t.channels));
    return out;
}

PanelRow source_row(const SourcesInput &in, const LinkChoice &choice, size_t i, bool apart) {
    const runtime::Link &l = in.links[i];
    const LinkProbe &probe = probe_of(in, i);
    PanelRow row;
    row.key = source_key(i);
    row.title = l.name.empty() ? l.source : l.name;
    if (row.title.empty()) row.title = "Source " + std::to_string(i + 1);

    const std::string q = source_quality(l, probe);
    if (!q.empty()) row.chips.push_back({q, quality_tone(q)});
    // How long the video is: another episode, a movie or a trailer gives itself away.
    if (playable(l) && (probeable(l) || probe.duration_ms > 0)) {
        const std::string d = probe_summary(probe);
        if (probe.duration_ms > 0) {
            const auto tone = choice.fits(i) ? PanelChip::Tone::Fits : choice.differs(i) ? PanelChip::Tone::Differs
                                                                                         : PanelChip::Tone::Plain;
            row.chips.push_back({d, tone});
        } else if (!probe.finished() || d == "live") {
            row.chips.push_back({d, PanelChip::Tone::Muted});
        }
    }
    if (is_dolby_vision(l)) row.chips.push_back({"DV", PanelChip::Tone::DolbyVision});
    else if (is_hdr(l)) row.chips.push_back({"HDR", PanelChip::Tone::Hdr});
    if (is_dolby_atmos(l)) row.chips.push_back({"Atmos", PanelChip::Tone::Atmos});

    if (!playable(l)) {
        row.detail = "Not supported (" + unsupported_reason(l) + ")";
        row.tone = PanelRow::Tone::Muted;
        row.dimmed = true;
    } else if (in.failed.count(i)) {
        row.detail = "Failed";
        row.tone = PanelRow::Tone::Bad;
        row.mark = PanelRow::Mark::Warning;
    } else if (i == in.current && !in.started) {
        row.detail = "Starting\xE2\x80\xA6";
        row.busy = true;
    } else if (i == in.current) {
        row.detail = "Playing now";
        row.tone = PanelRow::Tone::Good;
        row.mark = PanelRow::Mark::Playing;
    } else if (apart) {
        row.detail = duration_label(probe.duration_ms) + " long, expected " + duration_label(choice.reference_ms());
        row.tone = PanelRow::Tone::Bad;
        row.mark = PanelRow::Mark::Warning;
    }
    row.dimmed = row.dimmed || (apart && i != in.current);
    return row;
}

}  // namespace

bool operator==(const PanelChip &a, const PanelChip &b) { return a.text == b.text && a.tone == b.tone; }

bool operator==(const PanelRow &a, const PanelRow &b) {
    return a.kind == b.kind && a.key == b.key && a.title == b.title && a.detail == b.detail && a.tone == b.tone &&
           a.chips == b.chips && a.mark == b.mark && a.busy == b.busy && a.dimmed == b.dimmed;
}

bool operator==(const PanelPage &a, const PanelPage &b) {
    return a.context == b.context && a.rows == b.rows && a.focus == b.focus;
}

std::string source_key(size_t index) { return "source." + std::to_string(index); }

int key_number(const std::string &key, const std::string &prefix) {
    if (key.rfind(prefix, 0) != 0 || key.size() == prefix.size() || key.size() - prefix.size() > 9) return -1;
    const std::string n = key.substr(prefix.size());
    if (!std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; })) return -1;
    return std::stoi(n);
}

size_t source_index(const std::string &key) {
    const int n = key_number(key, "source.");
    return n < 0 ? SIZE_MAX : static_cast<size_t>(n);
}

std::string source_quality(const runtime::Link &link, const LinkProbe &probe) {
    const std::string probed = resolution_label(probe.width, probe.height);
    return probed.empty() ? detect_quality_info(link).resolution : probed;
}

PanelPage sources_page(const SourcesInput &in, const LinkChoice &choice) {
    PanelPage page;
    // Links of another length stay reachable, after the others (the fork's "Different video"): those
    // the choice hides, and any that failed while being of another length.
    const bool hiding = choice.hiding();
    auto apart = [&](size_t i) { return hiding && choice.differs(i) && playable(in.links[i]); };
    std::vector<size_t> order = in.order;
    for (size_t i = 0; i < in.links.size(); i++) {
        if (std::find(order.begin(), order.end(), i) == order.end()) order.push_back(i);
    }
    std::vector<size_t> different, unplayable;
    for (size_t i : order) {
        if (i >= in.links.size()) continue;
        if (apart(i)) {
            different.push_back(i);
            continue;
        }
        // Sources that cannot play here come last: they are listed so the viewer knows why.
        if (!playable(in.links[i])) {
            unplayable.push_back(i);
            continue;
        }
        page.rows.push_back(source_row(in, choice, i, false));
    }
    for (size_t i : unplayable) page.rows.push_back(source_row(in, choice, i, false));
    if (!different.empty()) {
        std::string title = "Different video";
        add(title, "expected " + duration_label(choice.reference_ms()));
        page.rows.push_back(header("different", title));
        for (size_t i : different) page.rows.push_back(source_row(in, choice, i, true));
    }
    if (page.rows.empty()) {
        page.rows.push_back(info("source.none", in.loading ? "Looking for sources\xE2\x80\xA6" : "No sources found"));
    }

    const int64_t ref = choice.reference_ms();
    std::string runtime;
    if (ref > 0) {
        runtime = "Expected length " + duration_label(ref);
        if (in.expected_ms > 0 && ref != in.expected_ms) runtime += " (most sources; listed as " + duration_label(in.expected_ms) + ")";
    } else if (in.expected_ms > 0) {
        runtime = "Expected length " + duration_label(in.expected_ms);
    }
    add(page.context, runtime);
    if (!in.links.empty()) add(page.context, std::to_string(in.links.size()) + (in.links.size() == 1 ? " source" : " sources"));
    if (in.loading) add(page.context, "finding more\xE2\x80\xA6");
    page.focus = in.current < in.links.size() ? source_key(in.current) : std::string();
    return page;
}

PanelPage tracks_page(const TracksInput &in) {
    using wnk::media::TrackInfo;
    using wnk::media::TrackType;
    PanelPage page;
    const std::vector<wnk::media::VideoRendition> &v = in.renditions;
    std::string on_screen;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i].playing) on_screen = quality_label(v, static_cast<int>(i));
    }
    std::string video_header = "Video quality";
    if (!v.empty()) add(video_header, video_codec_name(v.front()));
    page.rows.push_back(header("video", video_header));
    std::string video_now;
    if (v.size() >= 2) {
        PanelRow automatic;
        automatic.key = "quality.auto";
        automatic.title = "Auto";
        automatic.detail = in.pinned < 0 && !on_screen.empty() ? on_screen + " now" : "Follows the connection";
        automatic.mark = in.pinned < 0 ? PanelRow::Mark::Check : PanelRow::Mark::None;
        page.rows.push_back(automatic);
        for (const int i : quality_order(v)) {
            PanelRow r;
            r.key = "quality." + std::to_string(i);
            r.title = quality_label(v, i);
            r.detail = quality_detail(v[static_cast<size_t>(i)]);
            if (v[static_cast<size_t>(i)].playing) r.detail += r.detail.empty() ? "on screen" : " \xC2\xB7 on screen";
            r.mark = in.pinned == i ? PanelRow::Mark::Check : PanelRow::Mark::None;
            page.rows.push_back(r);
        }
        page.focus = in.pinned < 0 ? "quality.auto" : "quality." + std::to_string(in.pinned);
        video_now = in.pinned < 0 ? "Auto" + (on_screen.empty() ? std::string() : " (" + on_screen + ")") : quality_label(v, in.pinned);
    } else {
        // A file, or a stream of one quality: nothing to choose, what it is is shown.
        const TrackInfo *video = nullptr;
        for (const TrackInfo &t : in.tracks) {
            if (t.type == TrackType::Video && (video == nullptr || t.index == in.video_track)) video = &t;
        }
        PanelRow r;
        if (v.size() == 1) {
            r = info("quality.only", quality_label(v, 0), quality_detail(v.front()));
        } else if (video != nullptr) {
            std::string detail;
            if (video->width > 0 && video->height > 0) add(detail, std::to_string(video->width) + "\xC3\x97" + std::to_string(video->height));
            add(detail, upper(video->codec_label));
            const std::string label = resolution_label(video->width, video->height);
            r = info("quality.only", label.empty() ? "Video" : label, detail);
        } else {
            r = info("quality.only", in.tracks.empty() ? "Not known yet" : "No video");
        }
        r.mark = in.tracks.empty() && v.empty() ? PanelRow::Mark::None : PanelRow::Mark::Check;
        if (r.mark == PanelRow::Mark::Check) {
            r.tone = PanelRow::Tone::Normal;
            add(r.detail, "the only one");
        }
        page.rows.push_back(r);
        page.focus = r.key;
        video_now = r.mark == PanelRow::Mark::Check ? r.title : std::string();
    }

    page.rows.push_back(header("audio", "Audio"));
    std::string audio_now;
    int place = 0, count = 0;
    for (const TrackInfo &t : in.tracks) count += t.type == TrackType::Audio ? 1 : 0;
    for (const TrackInfo &t : in.tracks) {
        if (t.type != TrackType::Audio) continue;
        PanelRow r;
        r.key = "audio." + std::to_string(t.index);
        r.title = audio_title(t, ++place);
        r.detail = audio_detail(t);
        const bool on = t.index == in.audio_track || count == 1;
        r.mark = on ? PanelRow::Mark::Check : PanelRow::Mark::None;
        if (on) audio_now = r.title;
        page.rows.push_back(r);
    }
    if (count == 0) page.rows.push_back(info("audio.none", in.tracks.empty() ? "Not known yet" : "No audio tracks to choose from"));
    add(page.context, video_now);
    add(page.context, audio_now);
    return page;
}

PanelPage subtitles_page(const SubtitlesInput &in) {
    using wnk::media::SubtitleKind;
    using wnk::media::TrackInfo;
    using wnk::media::TrackType;
    PanelPage page;
    std::string showing;
    PanelRow off;
    off.key = "subs.off";
    off.title = "Off";
    const bool none = in.file_shown < 0 && in.track_shown < 0;
    off.mark = none ? PanelRow::Mark::Check : PanelRow::Mark::None;
    page.rows.push_back(off);
    page.focus = off.key;

    PanelRow appearance;
    appearance.kind = PanelRow::Kind::Action;
    appearance.key = "subs.appearance";
    appearance.title = "Appearance";
    appearance.detail = "Text size and color";
    page.rows.push_back(appearance);

    if (!in.files.empty()) page.rows.push_back(header("subs.files", "From the provider"));
    // Several files of one language (CineStream gives four English ones) are told apart by number;
    // names that differ only in invisible characters (spaces, zero-width) are the same language.
    std::map<std::string, int> of_lang, nth;
    for (const auto &f : in.files) of_lang[visible_name(f.lang)]++;
    for (size_t i = 0; i < in.files.size(); i++) {
        PanelRow r;
        r.key = "subs.file." + std::to_string(i);
        const std::string lang = visible_name(in.files[i].lang);
        r.title = lang.empty() ? "Subtitle " + std::to_string(i + 1)
                  : of_lang[lang] > 1 ? lang + " " + std::to_string(++nth[lang])
                                      : lang;
        if (static_cast<int>(i) == in.file_loading) {
            r.detail = "Loading\xE2\x80\xA6";
            r.busy = true;
        }
        if (static_cast<int>(i) == in.file_shown) {
            r.mark = PanelRow::Mark::Check;
            add(r.detail, "OK to turn off");
            page.focus = r.key;
            showing = r.title;
        }
        page.rows.push_back(r);
    }

    bool any_track = false;
    for (const TrackInfo &t : in.tracks) {
        if (t.type != TrackType::Subtitle || t.subtitle == SubtitleKind::None) continue;
        if (!any_track) page.rows.push_back(header("subs.tracks", "In the video"));
        any_track = true;
        PanelRow r;
        r.key = "subs.track." + std::to_string(t.index);
        r.title = !t.title.empty() ? t.title : !t.language.empty() ? t.language : "Track " + std::to_string(t.index);
        if (!t.title.empty() && !t.language.empty()) add(r.detail, t.language);
        add(r.detail, upper(t.codec_label));
        if (in.file_shown < 0 && t.index == in.track_shown) {
            r.mark = PanelRow::Mark::Check;
            add(r.detail, "OK to turn off");
            page.focus = r.key;
            showing = r.title;
        }
        page.rows.push_back(r);
    }
    if (in.files.empty() && !any_track) page.rows.push_back(info("subs.none", "No subtitles for this video"));

    // CloudStream's subtitle offset: positive shows each line later, negative earlier.
    char delay[32];
    std::snprintf(delay, sizeof delay, "%+.1f s", static_cast<double>(in.delay_us) / 1e6);
    page.rows.push_back(header("subs.more", ""));
    PanelRow sync;
    sync.kind = PanelRow::Kind::Action;
    sync.key = "subs.sync";
    sync.title = "Sync";
    sync.detail = in.delay_us == 0 ? std::string("In time with the video")
                                   : std::string(delay) + (in.delay_us > 0 ? " (later)" : " (earlier)");
    page.rows.push_back(sync);

    page.context = showing.empty() ? std::string("Off") : "Showing " + showing;
    if (in.delay_us != 0) add(page.context, std::string("delay ") + delay);
    return page;
}

PanelPage speed_page(double speed, double refused, const std::string &why) {
    PanelPage page;
    for (const double v : settings::speed_choices()) {
        PanelRow r;
        r.key = "speed." + settings::speed_label(v);
        r.title = settings::speed_label(v);
        if (v == 1.0) r.chips.push_back({"Normal", PanelChip::Tone::Muted});
        if (refused != 0 && std::abs(v - refused) < 1e-6) {
            r.detail = "Not available for this link" + (why.empty() ? std::string() : ": " + why);
            r.tone = PanelRow::Tone::Bad;
        }
        if (std::abs(v - speed) < 1e-6) {
            r.mark = PanelRow::Mark::Check;
            page.focus = r.key;
        }
        page.rows.push_back(r);
    }
    page.context = settings::speed_label(speed) + "  \xC2\xB7  kept for the next videos";
    return page;
}

double key_speed(const std::string &key) {
    for (const double v : settings::speed_choices()) {
        if (key == "speed." + settings::speed_label(v)) return v;
    }
    return 0;
}

}  // namespace csweb::player
