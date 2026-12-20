// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the player's side panel lists (ui/widgets/player_panel), as the CloudStream fork for Fire TV's
// SourcePanel does (SourcePanelItem; GeneratorPlayer buildSourcePanel): a line of context under the
// tabs and the rows of one tab, the current choice marked. Built from what the player knows, with no
// UI in it, so the panel only draws it and the player only says what changed.
//
// Sources: every link, best first, with its picture size (the probe's, else the link's quality), its
// length (green when it fits the reference, orange when not) and DV/HDR/Atmos, and whether it is
// starting, playing, failed or cannot play. Links of another length (player/link_choice hidden) are
// listed apart under "Different video", with the length expected in its header, still playable.
//
// Quality & audio: Auto or one of an adaptive link's video renditions, and the audio track.
// Subtitles: off, the plugin's files or the stream's tracks, and their sync.
// Speed: 0.5x to 2x, applied while the video plays on (c6ab50e1).
#pragma once

#include "player/link_choice.hpp"
#include "player/link_probe.hpp"
#include "runtime/runtime_types.hpp"

#include "wnk/media/media.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace csweb::player {

// A small label beside a row's name: a picture size, a length, DV, HDR, Atmos.
struct PanelChip {
    enum class Tone : uint8_t { Plain, Muted, Uhd, FullHd, Hd, Fits, Differs, DolbyVision, Hdr, Atmos };
    std::string text;
    Tone tone = Tone::Plain;
};

struct PanelRow {
    // Choice: OK applies it. Header: a section title, not focusable. Info: focusable, does nothing (an
    // empty list keeps a row to stand on). Action: OK opens something more (Sync).
    enum class Kind : uint8_t { Choice, Header, Info, Action };
    enum class Mark : uint8_t { None, Check, Playing, Warning };
    enum class Tone : uint8_t { Normal, Good, Bad, Muted };  // of the detail line
    Kind kind = Kind::Choice;
    std::string key;     // stable across updates: "source.3", "quality.auto", "audio.1", "speed.1.25x"
    std::string title;
    std::string detail;  // the second line ("Playing now", "45m long, expected 22m"), may be empty
    Tone tone = Tone::Normal;
    std::vector<PanelChip> chips;
    Mark mark = Mark::None;
    bool busy = false;    // something is under way (the link is starting)
    bool dimmed = false;  // listed apart (Different video, cannot play)
};

struct PanelPage {
    std::string context;         // under the tabs: "Expected length 22m · 8 sources · finding more…"
    std::vector<PanelRow> rows;
    std::string focus;           // the row to start on: the current choice ("" the first row)
};

bool operator==(const PanelChip &a, const PanelChip &b);
bool operator==(const PanelRow &a, const PanelRow &b);
bool operator==(const PanelPage &a, const PanelPage &b);
inline bool operator!=(const PanelPage &a, const PanelPage &b) { return !(a == b); }

// ---- Sources --------------------------------------------------------------------------------------

struct SourcesInput {
    std::vector<runtime::Link> links;
    std::vector<LinkProbe> probes;  // by link index (missing ones: not probed yet)
    std::vector<size_t> order;      // link indices, best first (sort_links)
    std::set<size_t> failed;
    size_t current = SIZE_MAX;      // the link chosen to play
    bool started = false;           // it has shown its first frame
    bool loading = false;           // more links may still arrive
    int64_t expected_ms = 0;        // the plugin's or TMDB's runtime, 0 unknown
};
// `choice` is the player's LinkChoice for these links (reference length, which links are hidden).
PanelPage sources_page(const SourcesInput &in, const LinkChoice &choice);
// The key of link `index`'s row, and back (SIZE_MAX for another key).
std::string source_key(size_t index);
size_t source_index(const std::string &key);
// The number after `prefix` in a row's key ("audio.2" → 2); -1 when the key is not `prefix` + digits.
int key_number(const std::string &key, const std::string &prefix);
// A link's picture size for a chip: the probed size, else the link's stated quality, else what its
// name says ("4K", "1080p"...); "" when nothing is known.
std::string source_quality(const runtime::Link &link, const LinkProbe &probe);

// ---- Quality & audio --------------------------------------------------------------------------------

struct TracksInput {
    std::vector<wnk::media::VideoRendition> renditions;  // PlaybackSnapshot::video_renditions
    int pinned = -1;                                      // video_rendition_pinned (-1: Auto)
    std::vector<wnk::media::TrackInfo> tracks;            // the media's tracks
    int video_track = -1, audio_track = -1;               // the streams playing
};
// The fork's Tracks tab (fde1f267). "Video quality": Auto ("quality.auto") and each rendition of an
// HLS/DASH link, largest first ("quality.<index>"), or the one picture a file has; "Audio": each audio
// track ("audio.<stream index>"). The ones in force are checked.
PanelPage tracks_page(const TracksInput &in);

// ---- Subtitles --------------------------------------------------------------------------------------

struct SubtitlesInput {
    std::vector<runtime::Subtitle> files;       // the plugin's subtitle files
    int file_shown = -1, file_loading = -1;     // indices into `files`
    std::vector<wnk::media::TrackInfo> tracks;  // the media's tracks (the subtitle ones are listed)
    int track_shown = -1;                       // the stream's subtitle track shown
    int64_t delay_us = 0;                       // positive: later
};
// What the Subtitles dialog offered, as the fork's Subtitles tab (d2880327) lists it: Off ("subs.off"),
// the plugin's files ("subs.file.<i>"), the stream's own tracks ("subs.track.<stream index>"), then
// Sync ("subs.sync") with the delay in force.
PanelPage subtitles_page(const SubtitlesInput &in);

// ---- Speed ------------------------------------------------------------------------------------------

// The speeds the player offers (settings::speed_choices, "speed.<label>"), `speed` checked: the one in
// force or just asked for. A speed this link refused (`refused`, PlaybackSnapshot::speed_refused) says why.
PanelPage speed_page(double speed, double refused = 0, const std::string &why = {});
// The speed of a "speed.<label>" key; 0 for another key.
double key_speed(const std::string &key);

}  // namespace csweb::player
