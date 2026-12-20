// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screens/player_screen.hpp"

#include "core/guard.hpp"
#include "core/http_url.hpp"
#include "core/redact.hpp"
#include "player/expected_runtime.hpp"
#include "player/link_priority.hpp"
#include "player/media_factory.hpp"
#include "player/quality_choice.hpp"
#include "settings/preferences.hpp"
#include "settings/proxy_rules.hpp"
#include "ui/theme/theme.hpp"
#include "ui/widgets/art.hpp"
#include "ui/widgets/glass_dialog.hpp"
#include "ui/widgets/link_row.hpp"
#include "ui/widgets/pill_button.hpp"
#include "ui/widgets/seek_bar.hpp"
#include "ui/widgets/sheet_row.hpp"
#include "ui/widgets/subtitle_appearance.hpp"

#include "wnk/log.hpp"
#include "wnk/ui/forms.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <optional>
#include <strings.h>
#include <utility>

namespace csweb::ui {

using namespace wnk::ui;
using namespace wnk::media;
using wnk::input::Action;
using wnk::input::Phase;

namespace {

// The control bar hides this long after the last key press or the start of playback.
constexpr double kControlsHideMs = 4000;
constexpr double kUpNextMs = 8000;  // the card before the next episode starts by itself
// The panel shown as playback starts from the loading screen closes this long after the first frame.
constexpr double kCloseAfterStartMs = 1500;
constexpr const char *kCat = "csweb";

std::string clock_text(int64_t us) {
    if (us == kNoTime || us < 0) return "--:--";
    const long long s = us / 1000000;
    char buf[24];
    if (s >= 3600) {
        std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", s / 3600, (s / 60) % 60, s % 60);
    } else {
        std::snprintf(buf, sizeof buf, "%lld:%02lld", s / 60, s % 60);
    }
    return buf;
}

// Host only, for logs: a link's URL may carry tokens.
std::string host_of(const std::string &url) {
    const size_t start = url.find("://");
    if (start == std::string::npos) return "?";
    const size_t end = url.find_first_of("/?#", start + 3);
    std::string host = url.substr(start + 3, end == std::string::npos ? std::string::npos : end - start - 3);
    if (const size_t at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
    return host;
}

constexpr float kTopTextW = 1300;  // clear of the quality tags

// The kit's, in white: the accent is hard to see over a dark picture.
class WhiteSpinner : public Spinner {
 public:
    using Spinner::Spinner;

 protected:
    void draw(Ui &ui) override {
        constexpr int kDots = 10;
        const wnk::Rect f = frame();
        const float size = std::min(f.w, f.h), ring = size * 0.4f, dot = size * 0.065f;
        const float head = static_cast<float>(std::fmod(ui.now_ms() / 80.0, kDots));
        for (int i = 0; i < kDots; ++i) {
            const float angle = static_cast<float>(i) * 6.2831853f / kDots;
            float behind = head - static_cast<float>(i);
            if (behind < 0) behind += kDots;
            const float x = f.cx() + std::sin(angle) * ring, y = f.cy() - std::cos(angle) * ring;
            ui.renderer().fill_rect({x - dot, y - dot, dot * 2, dot * 2},
                                    ui.fade(theme::kText.with_alpha(std::max(0.15f, 1.0f - behind / kDots))), dot);
        }
    }
};

// What the controls are read against: the picture darkens softly at the top and the bottom.
class ControlShade : public View {
 protected:
    void draw(Ui &ui) override {
        const wnk::Rect f = frame();
        draw_fade_down(ui, {f.x, f.y, f.w, 300}, theme::kScrim.with_alpha(0.8f));
        draw_fade_down(ui, {f.x, f.y + f.h - 440, f.w, 440}, theme::kScrim.with_alpha(0.94f), true);
    }
};
}  // namespace

PlayerScreen::PlayerScreen(app::Services &s, app::PlayTarget target)
    : Screen(target.title), s_(s), target_(std::move(target)) {
    name = "player";
    resize_ = player::resize_from(s_.settings->get_int(player::kResizeMode, 0));  // DataStoreHelper.resizeMode
    // Controls, straight on the picture: the title at the top, the timeline and the buttons at the
    // bottom, each on a soft shade. Nothing is boxed in; only what has focus is filled.
    bar_ = &add<ControlShade>();
    bar_->set_width(Dim::fill()).set_height(Dim::fill());
    top_ = &bar_->add<Column>(6);
    top_->set_align(Align::Start, Align::Start);
    top_->set_padding({theme::kSafeX, 54, 0, 0});
    title_ = &top_->add<Label>(target_.title, TextRole::Title);
    title_->set_bold(true).set_font_size(theme::kTitle).set_max_lines(1).set_width(Dim::fixed(kTopTextW));
    info_ = &top_->add<Label>("");
    info_->set_color(theme::kTextSecondary).set_font_size(theme::kLabel).set_max_lines(1).set_width(Dim::fixed(kTopTextW));
    torrent_info_ = &top_->add<Label>("");
    torrent_info_->set_color(theme::kTextSecondary).set_font_size(theme::kMicro);
    torrent_info_->set_visible(false);

    bottom_ = &bar_->add<Column>(10);
    bottom_->set_align(Align::Stretch, Align::End);
    bottom_->set_padding({theme::kSafeX, 0, theme::kSafeX, 44});
    // Focusable like CloudStream's time bar: Up from the buttons, Left/Right scrub.
    progress_ = &bottom_->add<SeekBar>(
        [this](Ui &, int64_t at) {
            if (controller_) controller_->seek(at);
        },
        [this](Ui &) { show_controls(); });
    progress_->name = "player.seekbar";
    progress_->set_width(Dim::fill());

    auto &buttons = bottom_->add<wnk::ui::Row>(6);
    buttons.set_width(Dim::fill());
    // A plain icon or word starts at the margin, not its focus shape.
    buttons.set_padding({-26, 0, -30, 0});
    buttons_row_ = &buttons;
    buttons.set_focus_scope();
    auto icon = [&](const char *name, const char *label, PillButton::Style style, float size, ClickHandler go) -> PillButton & {
        auto &b = buttons.add<PillButton>("", name, style, std::move(go), size);
        b.accessible_label = label;
        b.set_align(Align::Start, Align::Center);
        return b;
    };
    constexpr float kH = 72, kToolH = 60;
    icon("replay", "Back", PillButton::Style::Ghost, kH, [this](Ui &) {
        if (controller_) controller_->seek_relative(-seek_us(false));
    });
    pause_ = &icon("pause", "Play or pause", PillButton::Style::Glass, 84, [this](Ui &) {
        if (controller_) controller_->toggle_pause();
    });
    pause_->name = "player.pause";
    pause_->set_fill(theme::kGlassFill);
    icon("refresh", "Forward", PillButton::Style::Ghost, kH, [this](Ui &) {
        if (controller_) controller_->seek_relative(seek_us(false));
    });
    next_ = &icon("skip", "Next episode", PillButton::Style::Ghost, kH, [this](Ui &ui) { play_next(ui); });
    next_->name = "player.next";
    next_->set_visible(!target_.queue.empty());
    // As CloudStream's: where it is, and how long it all is.
    time_ = &buttons.add<Label>("--:--");
    time_->set_bold(true).set_font_size(theme::kCaption).set_padding({18, 0, 0, 0}).set_align(Align::Start, Align::Center);
    duration_ = &buttons.add<Label>("");
    duration_->set_color(theme::kTextSecondary).set_font_size(theme::kCaption).set_align(Align::Start, Align::Center);
    buttons.add<View>().set_width(Dim::fill());
    auto tool = [&](const char *text, const char *icon_name, const char *id, ClickHandler go) -> PillButton & {
        auto &b = buttons.add<PillButton>(text, icon_name, PillButton::Style::Ghost, std::move(go), kToolH);
        b.name = id;
        b.set_align(Align::End, Align::Center);
        return b;
    };
    tool("Sources", "link", "player.sources", [this](Ui &ui) { open_panel(ui, PlayerPanel::Tab::Sources); });
    tool("Subtitles", "subtitles", "player.subtitles", [this](Ui &ui) { open_panel(ui, PlayerPanel::Tab::Subtitles); });
    tool("Tracks", "audio", "player.tracks", [this](Ui &ui) { open_panel(ui, PlayerPanel::Tab::Tracks); });
    speed_btn_ = &tool("", "speed", "player.speed", [this](Ui &ui) { open_panel(ui, PlayerPanel::Tab::Speed); });
    speed_btn_->accessible_label = "Speed";
    tool("Resize", "aspect", "player.resize", [this](Ui &ui) { next_resize(ui); });
    // isThereEpisodes: more than one episode in the list.
    tool("Episodes", "episodes", "player.episodes", [this](Ui &ui) { open_episodes(ui); }).set_visible(target_.episodes.size() > 1);
    bar_->set_visible(false);

    // Over the shade, which would dim them.
    subs_view_ = &add<SubtitleView>();
    subs_view_->set_width(Dim::fill()).set_height(Dim::fill());
    subs_view_->set_provider([this]() -> SubtitleView::Cues {
        const int64_t at = position_us_ == kNoTime ? kNoTime : position_us_ - sub_delay_us_;
        if (external_sub_ >= 0) return player::cues_at(external_cues_, at);
        if (!controller_) return {};
        if (sub_delay_us_ == 0 || at == kNoTime) return controller_->subtitles_now();
        const int track = controller_->subtitle_track();
        return track < 0 ? SubtitleView::Cues{} : controller_->subtitle_store().active(track, at);
    });
    apply_subtitle_appearance(*subs_view_, *s_.settings);
    subs_view_->set_text_style(s_.settings->get_bool(settings::kSubtitleBox, false) ? SubtitleView::TextStyle::Box
                                                                                      : SubtitleView::TextStyle::Outline);

    spinner_ = &add<WhiteSpinner>(96);
    spinner_->set_align(Align::Center, Align::Center);
    spinner_->set_visible(false);

    // The quality tags, top right: at the start of the video by themselves, then with the controls.
    starter_hud_ = &add<wnk::ui::Row>();
    starter_hud_->set_width(Dim::fill());
    starter_hud_->set_align(Align::Stretch, Align::Start);
    starter_hud_->set_padding({theme::kSafeX, 62, theme::kSafeX, 0});
    starter_hud_->add<View>().set_width(Dim::fill());
    starter_badge_row_ = &starter_hud_->add<wnk::ui::Row>(10);
    starter_hud_->set_visible(false);

    // While links are looked for (CloudStream's link loading screen, with Skip loading): the title
    // over its artwork, as its page has them.
    loading_view_ = &add<View>();
    loading_view_->set_width(Dim::fill()).set_height(Dim::fill());
    loading_view_->set_background(theme::kBackground);
    auto &art = loading_view_->add<HeroArt>();
    art.set_width(Dim::fill()).set_height(Dim::fill());
    art.set_poster_top(265);  // in the middle of the screen
    art.set_art({}, target_.poster_url);
    auto &loading = loading_view_->add<Column>(14);
    loading.set_width(Dim::fixed(1920 - PlayerPanel::kWidth - 40)).set_height(Dim::fill());
    loading.set_padding({theme::kSafeX, 0, 0, 0});
    loading.set_justify(Align::Center);
    loading.add<Label>(target_.title, TextRole::Title).set_font_size(theme::kDisplay).set_bold(true).set_max_lines(2);
    auto &lsub = loading.add<Label>(target_.subtitle);
    lsub.set_color(theme::kTextSecondary).set_font_size(theme::kBody).set_max_lines(1);
    lsub.set_visible(!target_.subtitle.empty());
    auto &lrow = loading.add<wnk::ui::Row>(20);
    lrow.set_padding({0, 16, 0, 0});
    loading_spinner_ = &lrow.add<WhiteSpinner>(48);
    loading_spinner_->set_align(Align::Start, Align::Center);
    loading_text_ = &lrow.add<Label>("Finding links…");
    loading_text_->set_color(theme::kTextSecondary).set_font_size(theme::kLabel).set_max_lines(3).set_align(Align::Start, Align::Center);
    auto &skip_row = loading.add<wnk::ui::Row>(0);
    skip_row.set_padding({0, 12, 0, 0});
    skip_ = &skip_row.add<PillButton>("Skip loading", "skip", PillButton::Style::Primary, [this](Ui &ui) { start_best(ui); }, theme::kPillH);
    skip_->name = "player.skip";
    skip_->set_visible(false);

    // The side panel, over everything else (the fork's SourcePanel).
    panel_ = &add<PlayerPanel>([this](Ui &ui, const std::string &key) { panel_choice(ui, key); },
                               [this](Ui &ui, PlayerPanel::Tab tab) { panel_->show(ui, tab, panel_page(tab), false); },
                               [this](Ui &ui) { close_panel(ui, true); });
}

PlayerScreen::~PlayerScreen() {
    subtitle_download_.cancel();
    probes_.cancel();
    if (s_.prober) s_.prober->discard(probes_.drop_openings(links_.size()));
    runtime_cancel_.cancel();
    save_position();
    stop_playback();
}

void PlayerScreen::on_show(Ui &ui) {
    Screen::on_show(ui);
    if (!begun_) begin();
    if (controller_) ui.set_clear_color(wnk::render::kTransparent);
}

void PlayerScreen::on_hide(Ui &ui) {
    ui.set_clear_color(std::nullopt);
    ui.set_toast_bottom(0);
    Screen::on_hide(ui);
}

bool PlayerScreen::on_back(Ui &ui) {
    if (up_next_ != nullptr) {
        hide_up_next(ui);
        return true;
    }
    // Back closes the panel, and only the panel.
    if (panel_->shown() && panel_->tabs_shown()) {
        close_panel(ui, true);
        return true;
    }
    probes_.cancel();
    if (s_.prober) s_.prober->discard(probes_.drop_openings(links_.size()));
    runtime_cancel_.cancel();
    save_position();
    stop_playback();
    return false;
}

void PlayerScreen::begin() {
    begun_ = true;
    look_up_runtime();
    links_ = std::move(target_.links);
    const int chosen = std::exchange(target_.link, -1);
    target_.links.clear();  // this one's, as the search is, not the next episode's (target_ is copied for it)
    search_ = std::exchange(target_.search, nullptr);
    if (!search_) search_ = runtime::LinkSearch::start(*s_.runtime, target_.provider, target_.data, library::now_ms());
    const bool ended = search_->done() && !links_.empty();  // on the title's page, which has told of it
    Ui *u = this->ui();
    if (u != nullptr && chosen >= 0 && static_cast<size_t>(chosen) < links_.size() && player::playable(links_[static_cast<size_t>(chosen)])) {
        started_ = true;
        play_link(*u, static_cast<size_t>(chosen));
    }
    if (!links_.empty()) links_changed();
    search_sub_ = search_->changed.subscribe([this] { search_changed(); });
    search_changed(!ended);
}

void PlayerScreen::search_changed(bool tell) {
    if (!loading_) return;
    bool more = false;
    for (; taken_ < search_->links().size(); taken_++) {
        const runtime::Link &l = search_->links()[taken_];
        if (std::any_of(links_.begin(), links_.end(), [&](const runtime::Link &o) { return o.url == l.url; })) continue;
        links_.push_back(l);
        more = true;
        WNK_LOGD(kCat, "link: %s %s %s from %s", l.name.c_str(), runtime::quality_label(l.quality).c_str(),
                 l.link_type.c_str(), host_of(l.url).c_str());
    }
    const bool new_files = subtitles_taken_ < search_->subtitles().size();
    for (; subtitles_taken_ < search_->subtitles().size(); subtitles_taken_++) subtitles_.push_back(search_->subtitles()[subtitles_taken_]);
    if (new_files && playback_start_ms_ > 0) auto_select_subtitles();
    if (more) links_changed();
    if (links_.empty() && !search_->check().empty()) loading_text_->set_text(search_->check());
    if (!search_->done()) return;
    loading_ = false;
    const std::string &error = search_->error();
    if (!search_->ok()) load_error_ = error;
    WNK_LOGI(kCat, "links loaded: %zu links, %zu subtitles%s%s", links_.size(), subtitles_.size(),
             search_->ok() ? "" : ", error: ", error.c_str());
    // GeneratorPlayer: Success or Failure both start the player (Failure with a toast).
    if (Ui *u = this->ui()) {
        if (tell && !search_->ok() && !error.empty() && error != "Cancelled") u->toast(error, 4000);
        if (!started_) start_best(*u);
    }
}

void PlayerScreen::look_up_runtime() {
    if (const int64_t ms = player::plugin_runtime_ms(target_.runtime_min); ms > 0) {
        expected_ms_ = ms;
        WNK_LOGI(kCat, "runtime: expected %s (from the plugin)", player::duration_label(ms).c_str());
        return;
    }
    if (!s_.expected_runtime || !player::tmdb_type(target_.show.type)) {
        WNK_LOGI(kCat, "runtime: none from the plugin, not looked up (%s)",
                 s_.expected_runtime ? target_.show.type.c_str() : "no network");
        return;
    }
    player::RuntimeQuery q;
    q.movie = target_.movie;
    q.ids = player::ids_in_data(target_.data);
    q.title = target_.title;
    q.year = target_.show.year;
    q.season = target_.season;
    q.episode = target_.episode;
    WNK_LOGI(kCat, "runtime: none from the plugin, asking TMDB (%s, tmdb %s, imdb %s, year %d)", q.movie ? "movie" : "episode",
             q.ids.tmdb.empty() ? "-" : q.ids.tmdb.c_str(), q.ids.imdb.empty() ? "-" : q.ids.imdb.c_str(), q.year);
    runtime_pending_ = true;
    s_.expected_runtime->look_up(q, runtime_cancel_.token(), life_.weak(), [this](int64_t ms, const std::string &how) {
        runtime_pending_ = false;
        if (ms > 0) expected_ms_ = ms;
        sources_dirty_ = true;
        const std::string what = ms > 0 ? "expected " + player::duration_label(ms) : std::string("unknown");
        WNK_LOGI(kCat, "runtime: %s from TMDB %s", what.c_str(), how.c_str());
    });
}

void PlayerScreen::links_changed() {
    bool auto_skip = false;
    const auto prefs = link_preferences(s_);
    for (const auto &l : links_) {
        if (player::playable(l) && player::link_priority(l, prefs) >= player::kAutoSkipPriority) auto_skip = true;
    }
    if (!started_ && start_wait_until_ms_ == 0) {
        loading_text_->set_text(links_.empty() ? "Finding links…" : "Finding links… " + std::to_string(links_.size()) + " found");
    }
    schedule_probes();
    update_skip();
    sources_dirty_ = true;
    if (!started_ && auto_skip) {
        if (Ui *u = this->ui()) start_best(*u);
    }
}

void PlayerScreen::update_skip() {
    // The links Skip loading may start: not failed, not of another length (GeneratorPlayer counts usableLinks).
    const size_t usable = link_choice().usable().size();
    if (usable == 0 || started_) return;
    const bool was_hidden = !skip_->visible();
    skip_->set_text("Skip loading (" + std::to_string(usable) + ")");
    skip_->set_visible(true);
    if (was_hidden) {
        // Not away from a source the viewer is looking at in the panel beside.
        Ui *u = this->ui();
        if (u && !(u->focused() != nullptr && panel_->is_ancestor_of(u->focused()))) u->focus(skip_);
    }
}

player::LinkChoice PlayerScreen::link_choice() const {
    std::vector<player::LinkState> states(links_.size());
    for (size_t i = 0; i < links_.size(); i++) {
        const player::LinkProbe &p = probes_.at(i);
        states[i].usable = player::playable(links_[i]) && !errored_.count(i);
        states[i].duration_ms = p.duration_ms;
        states[i].pending = player::probeable(links_[i]) && !p.finished();
        states[i].last_resort = player::is_last_resort(links_[i]);
        states[i].timed_out = p.timed_out;
        states[i].opened = p.state == player::LinkProbe::State::Done;
    }
    player::ChoiceOptions o;
    o.hide_wrong = settings::hide_wrong_duration_sources(*s_.settings);
    o.check_durations = o.hide_wrong || settings::auto_start_matching_source(*s_.settings);
    o.expected_ms = expected_ms_;
    o.expected_pending = runtime_pending_;
    return player::LinkChoice(std::move(states), player::sort_links(links_, link_preferences(s_)), o);
}

void PlayerScreen::start_best(Ui &ui) {
    if (started_ || start_wait_until_ms_ > 0) return;
    const player::LinkChoice choice = link_choice();
    // GeneratorPlayer.awaitTopLinkDurations: a few seconds for the lengths of better ranked links,
    // so one is not passed over (or picked) blindly.
    const auto waiting = choice.worth_waiting_for();
    if (!waiting.empty()) {
        start_wait_until_ms_ = ui.now_ms() + player::kStartWaitMs;
        WNK_LOGI(kCat, "start: waiting up to %.0f s for the lengths of %zu links", player::kStartWaitMs / 1000, waiting.size());
        loading_text_->set_text("Checking which sources play the right video…");
        return;
    }
    pick_start(ui, choice);
}

void PlayerScreen::pick_start(Ui &ui, const player::LinkChoice &choice) {
    start_wait_until_ms_ = 0;
    const auto pick = choice.start();
    if (!pick) {
        if (!loading_) no_links(links_.empty() ? "No links found" : "No playable links found");
        else loading_text_->set_text("Finding links… " + std::to_string(links_.size()) + " found");
        return;
    }
    start_pick(ui, choice, *pick);
}

void PlayerScreen::start_pick(Ui &ui, const player::LinkChoice &choice, const player::LinkChoice::Pick &pick) {
    start_wait_until_ms_ = 0;
    started_ = true;
    auto_picked_ = true;
    wrong_switches_ = 0;
    log_pick("start", choice, pick);
    play_link(ui, pick.index);
}

void PlayerScreen::log_pick(const char *what, const player::LinkChoice &choice, const player::LinkChoice::Pick &pick) const {
    auto length = [this](size_t i) {
        const std::string d = player::duration_label(probes_.at(i).duration_ms);
        return d.empty() ? std::string("unknown") : d;
    };
    std::string passed, last_resort;
    bool before_pick = true;
    for (size_t i : player::sort_links(links_, link_preferences(s_))) {
        if (i == pick.index) before_pick = false;
        if (i == pick.index || !player::playable(links_[i]) || (i == current_ && std::string(what) == "next")) continue;
        // Last-resort links rank last (source priority -10) and are left out while another is usable.
        if (player::is_last_resort(links_[i]) && !errored_.count(i)) {
            last_resort += (last_resort.empty() ? "" : ", ") + std::to_string(i) + " " + links_[i].name;
            continue;
        }
        if (!before_pick) continue;
        std::string why = errored_.count(i) ? "failed"
                          : choice.differs(i) ? "different video, " + length(i)
                                              : "length " + length(i);
        passed += (passed.empty() ? "" : ", ") + std::to_string(i) + " " + links_[i].name + " (" + why + ")";
    }
    if (player::is_last_resort(links_[pick.index])) passed += std::string(passed.empty() ? "" : ", ") + "nothing but last resorts left";
    const std::string ref = choice.reference_ms() > 0 ? player::duration_label(choice.reference_ms()) : "none";
    WNK_LOGI(kCat, "%s: link %zu %s (%s; length %s, reference %s)%s%s%s%s", what, pick.index, links_[pick.index].name.c_str(),
             player::why_text(pick.why), length(pick.index).c_str(), ref.c_str(), passed.empty() ? "" : "; passed over: ",
             passed.c_str(), last_resort.empty() ? "" : "; last resort, not picked: ", last_resort.c_str());
}

void PlayerScreen::check_sources(Ui &ui) {
    if (!sources_dirty_) return;
    sources_dirty_ = false;
    const player::LinkChoice choice = link_choice();
    if (choice.reference_ms() != logged_reference_ms_) {
        logged_reference_ms_ = choice.reference_ms();
        if (logged_reference_ms_ > 0) {
            const std::string expected = expected_ms_ > 0 ? player::duration_label(expected_ms_) : std::string("unknown");
            WNK_LOGI(kCat, "sources: lengths are compared with %s (%s; expected %s)", player::duration_label(logged_reference_ms_).c_str(),
                     logged_reference_ms_ == expected_ms_ ? "the expected runtime" : "what most sources agree on",
                     expected.c_str());
        }
    }
    const std::vector<size_t> hidden_now = choice.hidden();
    const std::set<size_t> hidden(hidden_now.begin(), hidden_now.end());
    for (size_t i : hidden) {
        if (logged_hidden_.count(i)) continue;
        WNK_LOGI(kCat, "sources: hiding link %zu %s: %s long, not %s (Different video)", i, links_[i].name.c_str(),
                 player::duration_label(probes_.at(i).duration_ms).c_str(), player::duration_label(choice.reference_ms()).c_str());
    }
    for (size_t i : logged_hidden_) {
        if (!hidden.count(i)) WNK_LOGI(kCat, "sources: link %zu %s shown again", i, links_[i].name.c_str());
    }
    logged_hidden_ = hidden;
    update_skip();

    // GeneratorPlayer.autoSkipLoadingIfVerified: a link's video could be read and has the right
    // length (or, with no length to compare with, could be read at all), so neither the remaining
    // links nor the lengths of better ranked ones are waited for (as if Skip loading had been pressed
    // on it). Also ends a wait for lengths that Skip loading or the end of loading began.
    if (!started_ && settings::auto_start_matching_source(*s_.settings)) {
        if (const auto pick = choice.auto_start_pick()) {
            if (pick->why == player::LinkChoice::Why::Fits) {
                WNK_LOGI(kCat, "auto start: link %zu is %s long as expected, not waiting for the other links (%zu found)",
                         pick->index, player::duration_label(choice.reference_ms()).c_str(), links_.size());
            } else {
                WNK_LOGI(kCat, "auto start: link %zu could be read and there is no runtime to check it against, "
                         "not waiting for the other links (%zu found)", pick->index, links_.size());
            }
            start_pick(ui, choice, *pick);
            return;
        }
    }
    // A link's length could not be read in time (a slow server) and nothing else is being measured:
    // its length is unknown, and the remaining links (minutes, for some plugins) are not waited for.
    if (!started_ && loading_ && start_wait_until_ms_ == 0 && settings::auto_start_matching_source(*s_.settings)) {
        if (const auto slow = choice.unknown_length_start()) {
            WNK_LOGI(kCat, "auto start: the length of link %zu %s could not be read in time and no other link fits; "
                     "not waiting for the other links (%zu found)", *slow, links_[*slow].name.c_str(), links_.size());
            start_best(ui);
            return;
        }
    }

    // GeneratorPlayer.switchAwayFromWrongDuration: only a link the player picked, at most twice.
    if (!auto_picked_ || !started_ || up_next_ || current_ >= links_.size() || wrong_switches_ >= player::kMaxWrongDurationSwitches) return;
    const auto replacement = choice.replacement_for(current_);
    if (!replacement) return;
    wrong_switches_++;
    const std::string name = links_[current_].name.empty() ? links_[current_].source : links_[current_].name;
    const std::string length = player::duration_label(probes_.at(current_).duration_ms);
    const std::string ref = player::duration_label(choice.reference_ms());
    WNK_LOGI(kCat, "switch: link %zu %s is %s long, not %s: switching to link %zu %s", current_, name.c_str(), length.c_str(),
             ref.c_str(), *replacement, links_[*replacement].name.c_str());
    ui.toast(name + " is " + length + " long, expected " + ref + ". Switched source.", 4000);
    // Not the same video: from where the episode resumed, not where the wrong one was.
    resumed_ = false;
    play_link(ui, *replacement);
}

bool PlayerScreen::watch_start(Ui &ui, const PlaybackSnapshot &s) {
    if (link_started_ || link_opened_ms_ == 0) return false;
    // Started: the position moved on while playing (the first frames were shown), or the viewer paused.
    if (s.state == PlayState::Playing && !s.buffering && s.position_us != kNoTime) {
        if (link_progress_from_us_ == kNoTime) link_progress_from_us_ = s.position_us;
        else if (s.position_us - link_progress_from_us_ >= 1000000) link_started_ = true;
    } else if (s.state == PlayState::Paused || s.state == PlayState::Ended) {
        link_started_ = true;
    } else if (s.state == PlayState::Seeking) {
        link_progress_from_us_ = kNoTime;  // the resume seek moves the position
    }
    if (link_started_) {
        WNK_LOGI(kCat, "player: link %zu playing %.1f s after it was opened", current_, (ui.now_ms() - link_opened_ms_) / 1000);
        return false;
    }
    // GeneratorPlayer.watchPlaybackStart: only a link the player picked, only with auto start.
    if (!auto_picked_ || !settings::auto_start_matching_source(*s_.settings)) return false;
    if (ui.now_ms() - link_opened_ms_ < player::kPlaybackStartTimeoutMs) return false;
    link_opened_ms_ = 0;
    const std::string name = current_ < links_.size() ? links_[current_].name : std::string();
    if (!link_choice().next_after(current_)) {
        WNK_LOGI(kCat, "watchdog: link %zu %s has not started in %.0f s (%s); no other link to try", current_, name.c_str(),
                 player::kPlaybackStartTimeoutMs / 1000, play_state_name(s.state));
        return false;
    }
    WNK_LOGI(kCat, "watchdog: link %zu %s has not started in %.0f s (%s): trying the next link", current_, name.c_str(),
             player::kPlaybackStartTimeoutMs / 1000, play_state_name(s.state));
    ui.toast("This source did not start; trying the next one.", 3000);
    errored_.insert(current_);
    next_mirror(ui);
    return true;
}

void PlayerScreen::no_links(const std::string &why, bool link_hints) {
    stop_playback();
    loading_view_->set_visible(true);
    loading_spinner_->set_visible(false);
    skip_->set_visible(false);
    if (!link_hints) {
        loading_text_->set_text(why + ".");
    } else {
        loading_text_->set_text(why + (load_error_.empty() ? std::string() : " (" + load_error_ + ")") + ".");
    }
    if (Ui *u = this->ui()) u->set_clear_color(std::nullopt);
}

void PlayerScreen::stop_playback() {
    torrent_cancel_.cancel();
    proxy_cancel_.cancel();
    ended_pending_ = next_pending_ = retry_pending_ = false;
    if (controller_) {
        controller_->stop();
        controller_.reset();
    }
    if (screen_on_.held()) screen_on_.release();
    if (starter_hud_) starter_hud_->set_visible(false);
    playback_start_ms_ = 0;
    detected_quality_ = {};
}

void PlayerScreen::play_link(Ui &ui, size_t index) {
    const bool first = current_ == SIZE_MAX;
    stop_playback();
    sources_dirty_ = true;
    if (index != proxy_retry_index_) {
        proxy_retry_index_ = index;
        proxy_retries_ = 0;
    }
    current_ = index;
    skip_->set_visible(false);
    playback_start_ms_ = 0;
    first_frame_ms_ = 0;
    populate_quality_badges(links_[index], nullptr);
    // The first link, from the loading screen: the panel shows it starting over the video and closes
    // once it plays (the fork's showStartingPanel).
    if (first) {
        panel_return_ = pause_;
        panel_->show(ui, PlayerPanel::Tab::Sources, panel_page(PlayerPanel::Tab::Sources), true);
        close_after_start_ = true;
    }
    if (player::is_torrent(links_[index])) {
        begin_torrent(ui, index);
        return;
    }
    start_link(ui, links_[index]);
}

void PlayerScreen::begin_torrent(Ui &ui, size_t index) {
    const runtime::Link &link = links_[index];
    WNK_LOGI(kCat, "playing link %zu: %s (torrent)", index, link.name.c_str());
    loading_view_->set_visible(true);
    loading_spinner_->set_visible(true);
    loading_text_->set_text("Starting the torrent…");
    bar_->set_visible(true);
    source_ = link_source(link);
    if (!s_.torrent) {
        errored_.insert(index);
        ui.toast("Torrents cannot be played here.", 3500);
        next_mirror(ui);
        return;
    }
    torrent_cancel_.cancel();
    torrent_cancel_ = wnk::async::CancellationSource();
    s_.torrent->resolve(
        link.url, torrent_cancel_.token(), life_.weak(),
        [this, index](const torrent::Progress &p) {
            if (current_ != index) return;
            loading_text_->set_text("Starting the torrent… " + torrent::status_text(p));
        },
        [this, index](const torrent::Resolved &r) {
            Ui *u = this->ui();
            if (current_ != index || !u) return;
            if (!r.ok) {
                WNK_LOGW(kCat, "torrent link %zu failed: %s", index, r.error.c_str());
                errored_.insert(index);
                u->toast("This torrent failed: " + r.error, 3500);
                next_mirror(*u);
                return;
            }
            // Torrent.kt: the server's stream of the chosen file, played as an ordinary video link.
            runtime::Link local = links_[index];
            local.url = r.url;
            local.link_type = "VIDEO";
            local.referer.clear();
            local.headers.clear();
            start_link(*u, local);
            torrent_hash_ = r.hash;  // after start_link, which clears it for other links
            torrent_polled_ms_ = 0;
        });
}

settings::ProxyRule PlayerScreen::proxy_rule(const runtime::Link &link) const {
    if (link.url.rfind("http://127.0.0.1", 0) == 0) return {};  // a local torrent stream
    return settings::proxy_rule_for(*s_.settings, target_.provider);
}

void PlayerScreen::start_link(Ui &ui, const runtime::Link &link) {
    const settings::ProxyRule rule = proxy_rule(link);
    if (rule.type == settings::ProxyRule::Type::Personal) {
        open_link(ui, link, rule.url, {});
        return;
    }
    if (rule.type != settings::ProxyRule::Type::Free || !s_.proxy) {
        open_link(ui, link, {}, {});
        return;
    }
    const std::string country = rule.country;
    const std::string ready = s_.proxy->current(country);
    if (!ready.empty()) {
        open_link(ui, link, ready, country);
        return;
    }
    // Settings → Network → Proxies: this provider's videos go through a free proxy; find one first.
    loading_view_->set_visible(true);
    loading_spinner_->set_visible(true);
    loading_text_->set_text("Finding a proxy…");
    bar_->set_visible(true);
    source_ = link_source(link);
    proxy_cancel_.cancel();
    proxy_cancel_ = wnk::async::CancellationSource();
    const size_t index = current_;
    s_.proxy->acquire(
        country, proxy_cancel_.token(), life_.weak(),
        [this, index](const std::string &status) {
            if (current_ == index) loading_text_->set_text(status);
        },
        [this, index, link, country](const std::string &proxy, const std::string &error) {
            Ui *u = this->ui();
            if (current_ != index || !u) return;
            if (proxy.empty()) {
                WNK_LOGW(kCat, "proxy: %s", error.c_str());
                errored_.insert(index);
                u->toast("No working proxy: " + error, 4000);
                next_mirror(*u);
                return;
            }
            open_link(*u, link, proxy, country);
        });
}

void PlayerScreen::open_link(Ui &ui, const runtime::Link &link, const std::string &proxy, const std::string &country) {
    proxy_in_use_ = proxy;
    proxy_country_ = country;
    torrent_hash_.clear();
    torrent_info_->set_visible(false);
    link_opened_ms_ = ui.now_ms();
    link_started_ = false;
    link_progress_from_us_ = kNoTime;
    WNK_LOGI(kCat, "playing link %zu: %s %s (%s)", current_, link.name.c_str(), runtime::quality_label(link.quality).c_str(),
             player::is_adaptive(link) ? "adaptive" : "ffmpeg");
    tracks_.clear();
    loading_view_->set_visible(false);
    bar_->set_visible(true);
    source_ = link_source(link);
    ui.set_clear_color(wnk::render::kTransparent);
    if (!proxy.empty()) {
        WNK_LOGI(kCat, "link %zu through %s proxy %s", current_, country.empty() ? "a personal" : country.c_str(),
                 net::proxy_label(proxy).c_str());
    }
    // The speed chosen last plays on (FullScreenPlayer applies DataStoreHelper.playBackSpeed to each video).
    PlaybackOptions options;
    options.speed = settings::playback_speed(*s_.settings);
    speed_asked_ = 0;
    speed_refusal_shown_ = 0;
    // The link's probe opened it already, or is opening it: that open is the player's (probed_source).
    std::shared_ptr<player::ProbeOpening> opening;
    if (link.audio_tracks.empty()) opening = probes_.take_opening(current_, proxy);
    if (s_.prober) s_.prober->discard(probes_.drop_openings(links_.size()));
    std::unique_ptr<MediaSource> source;
    if (opening) {
        WNK_LOGI(kCat, "link %zu: %s", current_, opening->finished() ? "opened by its probe already" : "taking over its probe's open");
        source = std::make_unique<player::ProbedSource>(std::move(opening));
    } else {
        source = player::make_source(link, link_transport(proxy), s_.device, settings::preferred_max_height(*s_.settings),
                                     {}, settings::prefer_dolby_vision(*s_.settings));
    }
    controller_ = std::make_unique<PlaybackController>(std::move(source), player::make_backend(s_.device),
                                                       s_.ctx->dispatcher(), options);
    if (!country.empty()) schedule_probes();  // a free proxy is now available for the other links
    controller_->set_state_callback(core::guarded(life_.weak(), [this](PlayState from, PlayState to, const PlaybackSnapshot &snap) {
        const std::string error = core::redact_queries(snap.error);
        WNK_LOGI(kCat, "player %s -> %s%s%s", play_state_name(from), play_state_name(to), error.empty() ? "" : ": ",
                 error.c_str());
        if (to == PlayState::Ready) {
            if (playback_start_ms_ == 0 && this->ui()) playback_start_ms_ = this->ui()->now_ms();
            video_aspect_ = snap.format.video ? display_aspect_ratio(*snap.format.video) : 0;
            place_video();
            if (current_ < links_.size()) {
                populate_quality_badges(links_[current_], &snap);
                // The player knows the real length: it stands in for a probe that could not tell.
                const TrackInfo *video = snap.info.best(TrackType::Video);
                const int w = snap.format.video ? snap.format.video->width : video ? video->width : 0;
                const int h = snap.format.video ? snap.format.video->height : video ? video->height : 0;
                const int64_t d = snap.info.duration_us != kNoTime && snap.info.duration_us > 0 ? snap.info.duration_us / 1000 : 0;
                probes_.learn(current_, d, w, h);
                sources_dirty_ = true;
            }
            // GeneratorPlayer.getPos: continue where the viewer stopped (not past 95 %). A link
            // switched to for its length starts there too, not where the wrong video was; one the
            // viewer switched to goes on from where the other was (the fork's SourcePanel).
            if (switch_at_us_ != kNoTime) {
                const int64_t at = std::exchange(switch_at_us_, kNoTime);
                resumed_ = true;
                if (snap.info.duration_us != kNoTime) {
                    WNK_LOGI(kCat, "player: going on at %lld s on the source switched to", static_cast<long long>(at / 1000000));
                    controller_->seek(at);
                }
            } else if (!resumed_) {
                resumed_ = true;
                if (episode_start_ms_ < 0) episode_start_ms_ = s_.library->get().start_position_ms(target_.provider, target_.data);
                const int64_t start = episode_start_ms_;
                if (start > 0) {
                    WNK_LOGI(kCat, "player: resuming at %lld s", static_cast<long long>(start / 1000));
                    controller_->seek(start * 1000);
                }
            }
            tracks_ = snap.info.tracks;
            if (!subtitles_off_ && external_sub_ < 0) {
                for (const TrackInfo &t : tracks_) {
                    if (t.type == TrackType::Subtitle && t.subtitle != SubtitleKind::None && t.is_default) {
                        controller_->set_subtitle_track(t.index);
                        break;
                    }
                }
            }
            auto_select_subtitles();
        } else if (to == PlayState::Ended) {
            ended_pending_ = true;
        } else if (to == PlayState::Paused) {
            save_position();
        } else if (to == PlayState::Error && player::decoder_still_held(snap.error)) {
            // Not this link's fault, and no other link can get the decoder either (issue #15).
            held_pending_ = true;
        } else if (to == PlayState::Error && !proxy_in_use_.empty() && !proxy_country_.empty() &&
                   proxy_retries_ < kMaxProxyRetries && playback_start_ms_ == 0) {
            // Through a free proxy and it never played: most likely the proxy (dead, slow, still
            // blocked). The same link again through the next one, from update().
            s_.proxy->mark_bad(proxy_country_, proxy_in_use_);
            proxy_retries_++;
            retry_pending_ = true;
            if (Ui *u = this->ui()) u->toast("Proxy failed; trying another (" + std::to_string(proxy_retries_) + ")", 2500);
        } else if (to == PlayState::Error) {
            // The next link is opened from update(): this controller must not be destroyed inside
            // its own callback.
            errored_.insert(current_);
            next_pending_ = true;
            const std::string why = error.empty() ? std::string("playback error") : error;
            const bool personal = !proxy_in_use_.empty() && proxy_country_.empty();
            if (Ui *u = this->ui()) u->toast((personal ? "This link failed through your proxy: " : "This link failed: ") + why, 3500);
        }
        show_controls();
    }));
    video_aspect_ = 0;  // the screen until this link's picture is known
    place_video();
    controller_->open(link.url);
    show_controls();
}

std::shared_ptr<wnk::net::HttpTransport> PlayerScreen::link_transport(const std::string &proxy) const {
    std::shared_ptr<wnk::net::HttpTransport> http = s_.player_http ? s_.player_http : s_.ctx->http();
    if (!proxy.empty() && http) http = std::make_shared<net::ProxiedTransport>(http, proxy);
    return http;
}

void PlayerScreen::schedule_probes() {
    if (!s_.prober) return;
    const double now = ui() ? ui()->now_ms() : 0;
    // A link whose provider goes through a free proxy waits until the player has found one.
    auto proxy_for = [this](const runtime::Link &link, bool *ready) {
        const settings::ProxyRule rule = proxy_rule(link);
        *ready = true;
        if (rule.type == settings::ProxyRule::Type::Personal) return rule.url;
        if (rule.type != settings::ProxyRule::Type::Free || !s_.proxy) return std::string();
        const std::string proxy = s_.proxy->current(rule.country);
        *ready = !proxy.empty();
        return proxy;
    };
    probes_.schedule(
        player::sort_links(links_, link_preferences(s_)), links_.size(),
        [this, proxy_for](size_t i) {
            if (i == current_ && controller_) return false;  // the player itself will report this one
            bool ready = false;
            proxy_for(links_[i], &ready);
            return ready || !player::probeable(links_[i]);
        },
        [this, proxy_for](size_t i, const wnk::async::CancellationToken &token) -> std::string {
            const runtime::Link &link = links_[i];
            if (!player::probeable(link)) return player::is_torrent(link) ? "a torrent" : "cannot play";
            bool ready = false;
            const std::string proxy = proxy_for(link, &ready);
            player::ProbeJob job{link, link_transport(proxy), s_.device, settings::preferred_max_height(*s_.settings), {}};
            if (!job.http) return "no network";
            // The source is left open for the player to take over if it plays this link (probed_source).
            runtime::Link video = link;
            video.audio_tracks.clear();
            job.opening = std::make_shared<player::ProbeOpening>(
                std::shared_ptr<MediaSource>(player::make_source(video, job.http, job.device, job.max_height,
                                                                {}, settings::prefer_dolby_vision(*s_.settings))), link.url, proxy);
            probes_.hold_opening(i, job.opening);
            const bool started = s_.prober->probe(std::move(job), token, life_.weak(), [this, i](player::LinkProbe p) {
                probe_done(i, std::move(p));
            });
            return started ? std::string() : std::string("the prober has stopped");
        },
        now);
}

void PlayerScreen::probe_done(size_t index, player::LinkProbe probe) {
    if (index >= links_.size()) return;
    WNK_LOGI(kCat, "probe: link %zu %s (%s): %s", index, links_[index].name.c_str(), host_of(links_[index].url).c_str(),
             player::probe_log_text(probe).c_str());
    probes_.finish(index, std::move(probe));
    keep_probe_openings();
    sources_dirty_ = true;
    schedule_probes();
}

void PlayerScreen::keep_probe_openings() {
    // Only the source the player would start with stays open (it reads ahead); once playing, none.
    size_t keep = links_.size();
    if (!started_) {
        if (const auto pick = link_choice().start()) keep = pick->index;
    }
    if (s_.prober) s_.prober->discard(probes_.drop_openings(keep));
}

void PlayerScreen::poll_torrent(Ui &ui) {
    // Every 2 s while the bar is up (CloudStream shows the torrent's state on its player too).
    if (torrent_hash_.empty() || !s_.torrent || torrent_polling_ || !bar_->visible()) return;
    if (torrent_polled_ms_ != 0 && ui.now_ms() - torrent_polled_ms_ < 2000) return;
    torrent_polled_ms_ = ui.now_ms();
    torrent_polling_ = true;
    const std::string hash = torrent_hash_;
    s_.torrent->status(hash, life_.weak(), [this, hash](bool ok, const torrent::Progress &p) {
        torrent_polling_ = false;
        if (hash != torrent_hash_) return;
        torrent_info_->set_text(ok ? torrent::status_text(p) + "   " : std::string());
        torrent_info_->set_visible(ok);
    });
}

void PlayerScreen::next_mirror(Ui &ui) {
    // GeneratorPlayer.getNextLink: of the links after the current one in sorted order, one that fits.
    const player::LinkChoice choice = link_choice();
    if (const auto next = choice.next_after(current_)) {
        log_pick("next", choice, *next);
        play_link(ui, next->index);
        return;
    }
    no_links("No more links to try");
}

std::string PlayerScreen::link_source(const runtime::Link &l) const {
    return l.name.empty() ? l.source : l.name;  // its quality is in the tags at the top right
}

void PlayerScreen::populate_quality_badges(const runtime::Link &link, const wnk::media::PlaybackSnapshot *snap) {
    bool has_stream_metadata = false;
    int stream_width = 0, stream_height = 0, dv_profile = -1, transfer = 0;
    bool atmos = false;
    if (snap && snap->state >= PlayState::Ready) {
        if (snap->format.video) {
            stream_width = snap->format.video->width;
            stream_height = snap->format.video->height;
            dv_profile = snap->format.video->dolby_vision_profile;
            transfer = snap->format.video->colour.transfer;
            has_stream_metadata = true;
        }
        if (stream_width <= 0 || stream_height <= 0) {
            if (const auto *vt = snap->info.best(wnk::media::TrackType::Video)) {
                stream_width = vt->width;
                stream_height = vt->height;
                has_stream_metadata = true;
            }
        }
        if (snap->format.audio) {
            atmos = snap->format.audio->atmos;
            has_stream_metadata = true;
        }
    }
    auto info = player::detect_quality_info(link, has_stream_metadata, stream_width, stream_height, dv_profile, transfer, atmos);
    if (info.resolution == detected_quality_.resolution &&
        info.dolby_vision == detected_quality_.dolby_vision &&
        info.hdr == detected_quality_.hdr &&
        info.dolby_atmos == detected_quality_.dolby_atmos &&
        starter_badge_row_ && !starter_badge_row_->children().empty()) {
        return;
    }
    detected_quality_ = info;

    auto populate = [&info](wnk::ui::Row *row, float font_size) {
        if (!row) return;
        row->clear_children();
        if (!info.resolution.empty()) {
            auto kind = info.is_4k ? QualityBadge::Kind::Quality4K
                      : info.is_1080p ? QualityBadge::Kind::Quality1080p
                      : info.is_720p ? QualityBadge::Kind::Quality720p
                      : QualityBadge::Kind::QualityGeneric;
            row->add<QualityBadge>(info.resolution, kind, font_size);
        }
        if (info.dolby_vision) {
            row->add<QualityBadge>("VISION", QualityBadge::Kind::DolbyVision, font_size);
        } else if (info.hdr) {
            row->add<QualityBadge>("HDR", QualityBadge::Kind::Hdr, font_size);
        }
        if (info.dolby_atmos) {
            row->add<QualityBadge>("ATMOS", QualityBadge::Kind::DolbyAtmos, font_size);
        }
    };

    populate(starter_badge_row_, 26.0f);

    const bool has_any = !info.resolution.empty() || info.dolby_vision || info.hdr || info.dolby_atmos;
    if (starter_hud_) starter_hud_->set_visible(has_any);
}

void PlayerScreen::show_controls() {
    controls_dismissed_ = false;
    if (Ui *u = this->ui()) last_input_ms_ = u->now_ms();
}

bool PlayerScreen::on_action(Ui &ui, const wnk::input::ActionEvent &e) {
    if (e.phase == Phase::Release || up_next_ != nullptr) return false;
    // The remote's colour keys open the panel's tabs, in their order (red: Sources, the fork's S key),
    // and close it again.
    const auto tab = e.action == Action::Red      ? std::optional<PlayerPanel::Tab>(PlayerPanel::Tab::Sources)
                     : e.action == Action::Green  ? std::optional<PlayerPanel::Tab>(PlayerPanel::Tab::Tracks)
                     : e.action == Action::Yellow ? std::optional<PlayerPanel::Tab>(PlayerPanel::Tab::Subtitles)
                     : e.action == Action::Blue   ? std::optional<PlayerPanel::Tab>(PlayerPanel::Tab::Speed)
                                                  : std::nullopt;
    if (tab && started_) {
        if (panel_->shown() && panel_->tabs_shown() && panel_->tab() == *tab) close_panel(ui, false);
        else open_panel(ui, *tab);
        return true;
    }
    // The loading screen: Right goes into the sources beside it, at the top of the list.
    if (e.action == Action::Right && panel_->shown() && !panel_->tabs_shown() &&
        !(ui.focused() != nullptr && panel_->is_ancestor_of(ui.focused())) && panel_->enter(ui)) {
        return true;
    }
    if (!controller_) return false;
    const bool panel = panel_->shown() && panel_->tabs_shown();
    const bool hidden = !controls_shown_;
    // Down on the bar's bottom row hides it at once (issue #44).
    if (!panel && !hidden && e.action == Action::Down && buttons_row_ != nullptr && ui.focused() != nullptr &&
        buttons_row_->is_ancestor_of(ui.focused())) {
        last_input_ms_ = ui.now_ms() - kControlsHideMs;
        controls_dismissed_ = true;
        return true;
    }
    // From the timeline to play/pause, not to whichever button is nearest the middle.
    if (!panel && !hidden && e.action == Action::Down && ui.focused() == progress_) {
        show_controls();
        ui.focus(pause_);
        return true;
    }
    // Up on the progress bar, the top of the controls, closes them, also while paused (the bar is
    // kept up then); the next key brings them back.
    if (!panel && !hidden && e.action == Action::Up && ui.focused() == progress_) {
        last_input_ms_ = ui.now_ms() - kControlsHideMs;
        controls_dismissed_ = true;
        return true;
    }
    if (!panel) show_controls();
    switch (e.action) {
        case Action::PlayPause:
            if (e.phase == Phase::Press) controller_->toggle_pause();
            return true;
        case Action::Play: controller_->play(); return true;
        case Action::Pause: controller_->pause(); return true;
        case Action::Rewind: controller_->seek_relative(-seek_us(hidden)); return true;
        case Action::FastForward: controller_->seek_relative(seek_us(hidden)); return true;
        default: break;
    }
    // With the panel open the other keys are its own.
    if (panel) return false;
    switch (e.action) {
        case Action::Confirm:
            // OK on the progress bar (when not scrubbing, which OK ends) pauses or resumes, as with
            // the bar hidden.
            if (!hidden && ui.focused() != progress_) return false;
            if (e.phase == Phase::Press) controller_->toggle_pause();
            return true;
        case Action::Left:
            if (!hidden) return false;
            controller_->seek_relative(-seek_us(true));
            return true;
        case Action::Right:
            if (!hidden) return false;
            controller_->seek_relative(seek_us(true));
            return true;
        case Action::Up:
        case Action::Down:
            if (!hidden) return false;
            ui.focus(pause_);
            return true;
        default: return false;
    }
}

void PlayerScreen::update(Ui &ui, float dt) {
    Screen::update(ui, dt);
    if (const auto expired = probes_.expire(ui.now_ms()); !expired.empty()) {
        for (size_t i : expired) {
            WNK_LOGI(kCat, "probe: link %zu %s: %s", i, links_[i].name.c_str(), player::probe_log_text(probes_.at(i)).c_str());
        }
        sources_dirty_ = true;
        schedule_probes();
    }
    if (held_pending_) {
        held_pending_ = false;
        next_pending_ = false;
        WNK_LOGW(kCat, "player: the TV's video decoder is still held by an earlier video");
        no_links("The TV's video decoder is still held by the previous video. Close the app and open it "
                 "again to play", false);
    }
    if (next_pending_) {
        next_pending_ = false;
        next_mirror(ui);
    }
    if (retry_pending_) {
        retry_pending_ = false;
        if (current_ < links_.size()) play_link(ui, current_);
    }
    // Let a subtitle or episode dialog return focus before replacing the panel with the countdown.
    if (ended_pending_ && !ui.top_dialog()) {
        ended_pending_ = false;
        if (duration_us_ != kNoTime) position_us_ = duration_us_;
        save_position();
        // PlayerView: the next episode starts by itself only with autoplay_next_key on (the default).
        if (!target_.queue.empty() && s_.settings->get_bool(settings::kAutoplayNext, true)) {
            show_up_next(ui);
        }
    }
    if (start_wait_until_ms_ > 0 && !started_) {
        const player::LinkChoice choice = link_choice();
        if (ui.now_ms() >= start_wait_until_ms_ || choice.worth_waiting_for().empty()) pick_start(ui, choice);
    }
    check_sources(ui);
    // While links load, the loading screen lists them beside it as they arrive (the fork's loading
    // panel); OK on one plays it. Focus stays where it is unless there is nothing else to stand on.
    if (!started_ && !links_.empty() && !panel_->shown()) {
        const View *f = ui.focused();
        panel_->show(ui, PlayerPanel::Tab::Sources, panel_page(PlayerPanel::Tab::Sources), f == nullptr || !is_ancestor_of(f), false);
    }
    // The panel follows what changed: links arriving, lengths read, the link starting.
    if (panel_->shown()) panel_->set_page(ui, panel_page(panel_->tab()));
    // Started from the loading screen: the panel closes a moment after the first frame, unless a key
    // was pressed in it meanwhile.
    if (close_after_start_) {
        if (!panel_->shown() || !panel_->tabs_shown() || panel_->tab() != PlayerPanel::Tab::Sources || panel_->touched()) {
            close_after_start_ = false;
        } else if (first_frame_ms_ > 0 && ui.now_ms() - first_frame_ms_ >= kCloseAfterStartMs) {
            close_after_start_ = false;
            close_panel(ui, false);
        }
    }
    if (!controller_) return;
    const PlaybackSnapshot s = controller_->snapshot();
    position_us_ = s.position_us;
    if (s.duration_us > 0) duration_us_ = s.duration_us;
    if (watch_start(ui, s) || !controller_) return;
    if (first_frame_ms_ == 0 && s.state == PlayState::Playing && !s.buffering && s.position_us != kNoTime) {
        first_frame_ms_ = ui.now_ms();
    }
    if (s.state == PlayState::Playing) {
        if (playback_start_ms_ == 0) playback_start_ms_ = ui.now_ms();
        if (ui.now_ms() - last_save_ms_ > 10000) {
            last_save_ms_ = ui.now_ms();
            save_position();
        }
    }
    if (current_ < links_.size() && (detected_quality_.resolution.empty() || (s.format.video && s.format.video->width > 0))) {
        // An adaptive link's badge follows the rendition on screen, not the one the decoder was loaded with.
        const VideoRendition *on_screen = nullptr;
        for (const VideoRendition &r : s.video_renditions) {
            if (r.playing && r.width > 0 && r.height > 0) on_screen = &r;
        }
        if (on_screen != nullptr && s.format.video) {
            PlaybackSnapshot shown = s;
            shown.format.video->width = on_screen->width;
            shown.format.video->height = on_screen->height;
            populate_quality_badges(links_[current_], &shown);
        } else {
            populate_quality_badges(links_[current_], &s);
        }
    }
    const bool busy = s.state == PlayState::Opening || s.state == PlayState::Seeking || s.buffering;
    if (busy || s.state == PlayState::Playing) {
        if (!screen_on_.held()) screen_on_ = s_.ctx->keep_screen_on("video playing");
    } else if (screen_on_.held()) {
        screen_on_.release();
    }
    spinner_->set_visible(busy);
    poll_torrent(ui);
    // The speed in force, on the bar when it is not 1x; a speed this link cannot play at is told once.
    const std::string speed_text = s.speed == 1.0 ? std::string() : settings::speed_label(s.speed);
    if (speed_text != speed_text_) {
        speed_text_ = speed_text;
        speed_btn_->set_icon(speed_text.empty() ? "speed" : "");
        speed_btn_->set_text(speed_text);
    }
    if (s.speed_refused != 0 && (s.speed_refused != speed_refusal_shown_ || s.speed_refused == speed_asked_)) {
        speed_refusal_shown_ = s.speed_refused;
        if (s.speed_refused == speed_asked_) speed_asked_ = 0;
        ui.toast("Speed " + settings::speed_label(s.speed_refused) + " is not available for this link: " +
                     s.speed_refused_why + ".", 4000);
    }
    if (speed_asked_ != 0 && std::abs(s.speed - speed_asked_) < 1e-6) speed_asked_ = 0;
    pause_->set_icon(s.state == PlayState::Paused ? "play" : "pause");
    const bool live = s.duration_us == kNoTime && (s.info.container == "dash" || s.info.container == "hls");
    progress_->set_times(s.position_us, s.duration_us);
    info_->set_text(info_text(live, s.speed));
    // While scrubbing the time shows the target (Media3 updates exo_position on every scrub move).
    const int64_t at = progress_->shown_position();
    time_->set_text(live ? std::string("LIVE") : clock_text(at));
    duration_->set_text(live || s.duration_us == kNoTime ? std::string() : "/  " + clock_text(s.duration_us));
    progress_->set_scrub_text(clock_text(at));
    if (live && ui.focused() == progress_) ui.focus(pause_);
    progress_->set_visible(!live);  // nothing to seek in
    // The bar stays while paused, ended or failed, over a dialog and while scrubbing. Opening and
    // seeking do not hold it (the spinner shows those): with slow sources it stayed up for 20 s.
    // The countdown restarts when playback starts or resumes, not only on a key press (issue #44).
    // It hides while the side panel is open.
    const bool playing = s.state == PlayState::Playing;
    if (playing && !was_playing_) last_input_ms_ = ui.now_ms();
    was_playing_ = playing;
    const bool keep = !controls_dismissed_ &&
                      (s.state == PlayState::Paused || s.state == PlayState::Ended || s.state == PlayState::Error ||
                       s.state == PlayState::Stopped || ui.top_dialog() != nullptr || progress_->scrubbing());
    const bool visible = !panel_->shown() && !up_next_ && (keep || ui.now_ms() - last_input_ms_ < kControlsHideMs);
    progress_->set_active(visible);
    update_controls(visible, dt);
    subs_view_->set_visible(up_next_ == nullptr);  // the card would lie over them
    subs_view_->set_bottom_margin(0.07f + 0.16f * bar_->opacity());  // they move with the controls
    // With the panel open, subtitles stay in the part of the picture left of it (they ran under it).
    subs_view_->set_text_area(panel_->shown() ? wnk::Rect{0, 0, 1920 - PlayerPanel::kWidth, 1080} : wnk::Rect{});

    if (starter_hud_ && starter_hud_->visible()) {
        if (panel_->shown()) {
            starter_hud_->set_opacity(0.0f);  // under the panel
        } else if (playback_start_ms_ > 0) {
            const double elapsed = ui.now_ms() - playback_start_ms_;
            if (elapsed < 4000) {
                starter_hud_->set_opacity(1.0f);
            } else if (elapsed < 5000) {
                const float fade = static_cast<float>(1.0 - (elapsed - 4000) / 1000.0);
                starter_hud_->set_opacity(std::clamp(fade, 0.0f, 1.0f));
            } else {
                starter_hud_->set_opacity(0.0f);
            }
        } else {
            starter_hud_->set_opacity(1.0f);
        }
        if (!panel_->shown()) starter_hud_->set_opacity(std::max(starter_hud_->opacity(), bar_->opacity()));
    }
    update_up_next(ui);
}

void PlayerScreen::update_controls(bool visible, float dt) {
    controls_shown_ = visible;
    // Toasts (the resize mode's name, a skipped intro) above the timeline while it shows, not on it.
    if (Ui *u = ui(); u != nullptr && progress_ != nullptr) {
        const float top = progress_->frame().y;
        u->set_toast_bottom(visible && top > 0 ? u->canvas().h - top + kToastAboveTimeline : 0);
    }
    controls_in_.rate = visible ? 18 : 11;
    controls_in_.target = visible ? 100 : 0;
    if (!controls_in_.settled()) controls_in_.step(dt);
    const float in = std::clamp(controls_in_.value / 100, 0.0f, 1.0f);
    bar_->set_opacity(in);
    top_->set_translation({0, (in - 1) * 24});
    bottom_->set_translation({0, (1 - in) * 32});
}

std::string PlayerScreen::info_text(bool live, double speed) const {
    std::string text;
    auto add = [&text](const std::string &s) {
        if (!s.empty()) text += (text.empty() ? "" : "  ·  ") + s;
    };
    add(target_.subtitle);
    add(source_);
    if (!live && duration_us_ != kNoTime && duration_us_ > 0 && position_us_ != kNoTime && position_us_ < duration_us_) {
        const double remaining = static_cast<double>(duration_us_ - position_us_) / 1e6;
        const std::time_t end = std::time(nullptr) + static_cast<std::time_t>(remaining / (speed > 0 ? speed : 1.0));
        char buf[24];
        std::strftime(buf, sizeof buf, "Ends at %H:%M", std::localtime(&end));
        add(buf);
    }
    return text;
}

void PlayerScreen::open_panel(Ui &ui, PlayerPanel::Tab tab) {
    close_after_start_ = false;  // only the automatically shown Sources panel should time out
    if (!panel_->shown() || !panel_->tabs_shown()) {
        View *f = ui.focused();
        panel_return_ = f != nullptr && buttons_row_->is_ancestor_of(f) ? f : pause_;
    }
    panel_->show(ui, tab, panel_page(tab), true);
}

void PlayerScreen::close_panel(Ui &ui, bool show_bar) {
    if (!panel_->shown()) return;
    ui.focus(panel_return_ != nullptr ? panel_return_ : pause_);
    panel_->hide();
    if (show_bar) show_controls();
}

player::PanelPage PlayerScreen::panel_page(PlayerPanel::Tab tab) const {
    if (tab == PlayerPanel::Tab::Speed) {
        const PlaybackSnapshot snap = controller_ ? controller_->snapshot() : PlaybackSnapshot{};
        const double now = speed_asked_ != 0 ? speed_asked_ : controller_ ? snap.speed : settings::playback_speed(*s_.settings);
        return player::speed_page(now, snap.speed_refused, snap.speed_refused_why);
    }
    if (tab == PlayerPanel::Tab::Subtitles) {
        player::SubtitlesInput in;
        in.files = subtitles_;
        in.file_shown = external_sub_;
        in.file_loading = sub_loading_;
        in.tracks = tracks_;
        in.track_shown = controller_ ? controller_->subtitle_track() : -1;
        in.delay_us = sub_delay_us_;
        return player::subtitles_page(in);
    }
    if (tab == PlayerPanel::Tab::Tracks) {
        player::TracksInput in;
        if (controller_) {
            const PlaybackSnapshot snap = controller_->snapshot();
            in.renditions = snap.video_renditions;
            in.pinned = snap.video_rendition_pinned;
            in.tracks = snap.info.tracks;
            in.video_track = snap.video_track;
            in.audio_track = snap.audio_track;
        }
        return player::tracks_page(in);
    }
    player::SourcesInput in;
    in.links = links_;
    for (size_t i = 0; i < links_.size(); i++) in.probes.push_back(probes_.at(i));
    in.order = player::sort_links(links_, link_preferences(s_));
    in.failed = errored_;
    in.current = started_ ? current_ : SIZE_MAX;
    in.started = first_frame_ms_ > 0;
    in.loading = loading_;
    in.expected_ms = expected_ms_;
    return player::sources_page(in, link_choice());
}

void PlayerScreen::panel_choice(Ui &ui, const std::string &key) {
    if (const size_t i = player::source_index(key); i < links_.size()) {
        choose_source(ui, i);
    } else if (key == "quality.auto") {
        choose_quality(ui, -1);
    } else if (const int q = player::key_number(key, "quality."); q >= 0) {
        choose_quality(ui, q);
    } else if (const int a = player::key_number(key, "audio."); a >= 0 && controller_) {
        WNK_LOGI(kCat, "player: audio track %d", a);
        controller_->set_audio_track(a);
    } else if (key == "subs.off") {
        select_embedded_subtitle(-1);
    } else if (const int f = player::key_number(key, "subs.file."); f >= 0) {
        if (external_sub_ == f) select_embedded_subtitle(-1);
        else select_external_subtitle(ui, static_cast<size_t>(f));
    } else if (const int t = player::key_number(key, "subs.track."); t >= 0) {
        if (controller_) select_embedded_subtitle(external_sub_ < 0 && controller_->subtitle_track() == t ? -1 : t);
    } else if (key == "subs.appearance") {
        open_subtitle_appearance(ui);
    } else if (key == "subs.sync") {
        open_subtitle_delay(ui);
    } else if (const double v = player::key_speed(key); v > 0) {
        apply_speed(v);
    }
}

void PlayerScreen::choose_source(Ui &ui, size_t i) {
    const runtime::Link &link = links_[i];
    if (!player::playable(link)) {
        ui.toast("This source cannot be played here: " + player::unsupported_reason(link) + ".", 3500);
        return;
    }
    // The one playing already: the panel has done its job (the fork's SourcePanel).
    if (i == current_ && started_ && !errored_.count(i)) {
        if (first_frame_ms_ > 0) close_panel(ui, false);
        return;
    }
    // Another source of the same video goes on from where this one was.
    if (link_started_ && position_us_ != kNoTime && position_us_ > 0) switch_at_us_ = position_us_;
    errored_.erase(i);
    started_ = true;
    start_wait_until_ms_ = 0;
    auto_picked_ = false;  // the viewer's choice: never switched away from
    WNK_LOGI(kCat, "sources: the viewer picked link %zu %s", i, link.name.c_str());
    play_link(ui, i);
}

void PlayerScreen::select_embedded_subtitle(int track) {
    subtitle_download_.cancel();  // a late file must not override Off or the new track
    sub_loading_ = -1;
    external_sub_ = -1;
    external_cues_.clear();
    subtitles_off_ = track < 0;
    subs_auto_done_ = true;
    if (controller_) controller_->set_subtitle_track(track);
}

void PlayerScreen::select_external_subtitle(Ui &ui, size_t index, bool by_itself) {
    if (index >= subtitles_.size() || !s_.http) return;
    if (sub_loading_ == static_cast<int>(index)) return;
    subtitle_download_.cancel();
    subtitle_download_ = wnk::async::CancellationSource();
    wnk::net::HttpRequest req;
    req.url = core::canonical_http_url(subtitles_[index].url);
    req.max_response_bytes = 8u << 20;
    req.timeout_ms = 30000;
    // CS3IPlayer.createOnlineSource(sub.headers): CloudStream's user agent unless the plugin's
    // headers name one, then those headers.
    req.headers.clear();
    bool own_agent = false;
    for (const auto &[k, v] : subtitles_[index].headers) {
        own_agent = own_agent || strcasecmp(k.c_str(), "User-Agent") == 0;
        req.headers.emplace_back(k, v);
    }
    if (!own_agent) req.headers.emplace_back("User-Agent", player::kCloudStreamUserAgent);
    if (!by_itself) ui.toast("Loading subtitles…", 1500);
    subs_auto_done_ = true;
    sub_loading_ = static_cast<int>(index);
    const bool sent = s_.http->send(req, subtitle_download_.token(), life_.weak(), [this, index](wnk::net::HttpResponse res) {
        Ui *u = this->ui();
        sub_loading_ = -1;
        if (!res.ok()) {
            if (u) u->toast("Subtitles could not be downloaded.");
            return;
        }
        std::vector<SubtitleCue> cues;
        std::string error;
        if (!player::parse_subtitle_file(res.body, &cues, &error)) {
            WNK_LOGW(kCat, "subtitle file %zu: %s", index, error.c_str());
            if (u) u->toast("This subtitle format is not supported.");
            return;
        }
        external_cues_.clear();
        for (auto &c : cues) external_cues_.push_back(std::make_shared<const SubtitleCue>(std::move(c)));
        external_sub_ = static_cast<int>(index);
        subtitles_off_ = false;
        if (controller_) controller_->set_subtitle_track(-1);
        WNK_LOGI(kCat, "subtitle file %zu: %zu cues", index, external_cues_.size());
    });
    if (!sent) {
        sub_loading_ = -1;
        ui.toast("Subtitles could not be downloaded.");
    }
}

void PlayerScreen::auto_select_subtitles() {
    // GeneratorPlayer.autoSelectFromSettings: the first subtitle (by name) in the chosen language,
    // the plugin's files first, then the stream's own tracks. Once per player; "None" turns nothing on.
    if (subs_auto_done_ || !controller_) return;
    subs_auto_done_ = true;
    const std::string tag = settings::subtitle_language(*s_.settings);
    if (tag.empty()) return;
    std::vector<size_t> order(subtitles_.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [this](size_t a, size_t b) { return subtitles_[a].lang < subtitles_[b].lang; });
    for (size_t i : order) {
        if (!settings::subtitle_matches(subtitles_[i].lang, tag)) continue;
        WNK_LOGI(kCat, "subtitles: auto-selecting file %zu (%s)", i, tag.c_str());
        if (Ui *u = this->ui()) select_external_subtitle(*u, i, /*by_itself=*/true);
        return;
    }
    for (const TrackInfo &t : tracks_) {
        if (t.type != TrackType::Subtitle || t.subtitle == SubtitleKind::None) continue;
        if (settings::subtitle_matches(t.language, tag) || settings::subtitle_matches(t.title, tag)) {
            WNK_LOGI(kCat, "subtitles: auto-selecting track %d (%s)", t.index, tag.c_str());
            controller_->set_subtitle_track(t.index);
            return;
        }
    }
    // Auto-start can beat the provider's subtitle events. Retry only if nothing matched and the
    // viewer has not made a choice (including Off).
    if (loading_) subs_auto_done_ = false;
}

void PlayerScreen::open_subtitle_appearance(Ui &ui) {
    auto d = std::make_unique<GlassDialog>("Subtitle appearance", "Use Left and Right to change text size or color.");
    d->set_scrim(false);
    d->anchor_top_right({1920.0f - PlayerPanel::kWidth - 24, 60.0f});
    auto &body = d->body();
    auto &preview = body.add<Label>("Sample subtitle");
    preview.set_bold(true).set_max_lines(1);
    auto &first = add_subtitle_appearance_controls(body, *s_.settings, [this] {
        apply_subtitle_appearance(*subs_view_, *s_.settings);
    }, &preview);
    style_form_rows(body);
    d->add_button("Done");
    ui.show_dialog(std::move(d));
    ui.focus(&first);
}

void PlayerScreen::open_subtitle_delay(Ui &ui) {
    // CloudStream's subtitle offset: positive shows each line later, negative earlier. Beside the panel,
    // over the video, which plays on with the subtitles moving as the delay changes.
    auto d = std::make_unique<GlassDialog>("Subtitle sync", "Left and Right move the subtitles by a tenth of a second: positive shows them later, negative earlier.");
    d->set_scrim(false);
    d->anchor_top_right({1920.0f - PlayerPanel::kWidth - 24, 60.0f});
    auto &slider = d->body().add<Slider>("Delay", -10.0f, 10.0f, 0.1f, static_cast<float>(sub_delay_us_) / 1e6f,
                                         [this](Ui &, float v) { sub_delay_us_ = std::llround(v * 10.0f) * 100000; });
    slider.set_format([](float v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%+.1f s", v);
        return std::string(buf);
    });
    slider.set_width(Dim::fixed(GlassDialog::kContentWidth));
    slider.name = "subs.delay";
    style_form_rows(d->body());
    Slider *sp = &slider;
    d->add_button("Reset", [this](Ui &) { sub_delay_us_ = 0; });
    d->add_button("Done");
    ui.show_dialog(std::move(d));
    ui.focus(sp);
}

int64_t PlayerScreen::seek_us(bool controls_hidden) const {
    const long long s = s_.settings->get_int(controls_hidden ? settings::kSeekOff : settings::kSeekOn, 10);
    return (s > 0 && s <= 600 ? s : 10) * 1000000LL;
}

void PlayerScreen::place_video() {
    if (!controller_) return;
    const wnk::Rect area = player::video_area(resize_, video_aspect_, {0, 0, 1920, 1080});
    controller_->set_video_area(area);
    if (video_aspect_ > 0) {
        WNK_LOGI(kCat, "player: picture %.3f:1, %s, at %.0f,%.0f %.0fx%.0f", video_aspect_, player::resize_name(resize_),
                 area.x, area.y, area.w, area.h);
    }
}

void PlayerScreen::next_resize(Ui &ui) {
    // PlayerView.nextResize: the next mode, kept for the profile, named in a toast.
    resize_ = player::next_resize(resize_);
    s_.settings->set(player::kResizeMode, static_cast<int>(resize_));
    place_video();
    ui.toast(player::resize_name(resize_), 1500);
}

void PlayerScreen::choose_quality(Ui &ui, int index) {
    if (!controller_) return;
    const std::vector<VideoRendition> list = controller_->snapshot().video_renditions;
    controller_->set_video_rendition(index);
    const std::string label = index < 0 ? std::string("Auto") : player::quality_label(list, index);
    WNK_LOGI(kCat, "player: quality %s", label.c_str());
    // A rendition switch lands at the next segment boundary of what is being read, a few seconds on.
    ui.toast(index < 0 ? "Quality: Auto" : "Quality: " + label + " from the next segment", 3000);
}

void PlayerScreen::apply_speed(double speed) {
    // Kept for the next videos, as DataStoreHelper.playBackSpeed.
    s_.settings->set(settings::kPlaybackSpeed, speed);
    speed_asked_ = speed;
    WNK_LOGI(kCat, "player: speed %s", settings::speed_label(speed).c_str());
    if (controller_) controller_->set_speed(speed);
}

void PlayerScreen::save_position() {
    // Only real progress of a known length (live streams have none).
    if (!started_ || position_us_ == kNoTime || duration_us_ == kNoTime || duration_us_ <= 0 || position_us_ < 0) return;
    if (target_.show.url.empty()) return;
    library::EpisodeRef cur{target_.data, target_.subtitle, target_.season, target_.episode};
    std::optional<library::EpisodeRef> next;
    if (!target_.queue.empty()) next = target_.queue.front();
    const int64_t pos = position_us_ / 1000, dur = duration_us_ / 1000;
    s_.library->update([&](library::Library &lib) {
        lib.set_view_pos_and_resume(target_.show, cur, next, pos, dur, library::now_ms());
    });
}

void PlayerScreen::play_next(Ui &ui) {
    if (target_.queue.empty()) return;
    // The episode after this one; with the full list known, by position in it.
    if (target_.index + 1 < target_.episodes.size()) {
        WNK_LOGI(kCat, "player: next episode");
        play_episode(ui, target_.index + 1);
        return;
    }
    save_position();
    app::PlayTarget t = target_;
    const library::EpisodeRef n = t.queue.front();
    t.queue.erase(t.queue.begin());
    t.data = n.data;
    t.subtitle = n.name;
    t.season = n.season;
    t.episode = n.episode;
    t.runtime_min = n.run_time;
    WNK_LOGI(kCat, "player: next episode");
    s_.router->replace_player(ui, t);
}

void PlayerScreen::show_up_next(Ui &ui) {
    if (up_next_ != nullptr) return;
    close_panel(ui, false);
    up_next_ = &add<Column>(24);
    up_next_->set_align(Align::End, Align::End);
    up_next_->set_padding({0, 0, theme::kSafeX, 64});
    up_next_->set_focus_scope(true, true);
    auto &card = up_next_->add<Column>(24);
    card.set_width(Dim::fixed(760));
    card.set_background(theme::kGlass, 44);
    card.set_padding(Insets::all(40));
    up_next_text_ = &card.add<Label>("");
    up_next_text_->set_color(theme::kTextSecondary);
    card.add<Label>(target_.queue.front().name).set_bold(true).set_font_size(theme::kHeadline).set_max_lines(2).set_width(Dim::fill());
    auto &row = card.add<wnk::ui::Row>(18);
    auto &now = row.add<PillButton>("Play now", "skip", PillButton::Style::Primary, [this](Ui &u) { play_next(u); }, theme::kPillH);
    now.name = "player.upnext.play";
    row.add<PillButton>("Cancel", "", PillButton::Style::Glass, [this](Ui &u) { hide_up_next(u); }, theme::kPillH).name = "player.upnext.cancel";
    up_next_at_ms_ = ui.now_ms() + kUpNextMs;
    ui.focus(&now);
}

void PlayerScreen::hide_up_next(Ui &ui) {
    if (up_next_ == nullptr) return;
    up_next_->set_visible(false);
    remove_up_next_ = true;  // not while one of its buttons is being handled
    show_controls();
    ui.focus(pause_);
}

void PlayerScreen::update_up_next(Ui &ui) {
    if (up_next_ == nullptr) return;
    if (remove_up_next_) {
        remove_up_next_ = false;
        remove_child(up_next_);
        up_next_ = nullptr;
        return;
    }
    bar_->set_opacity(0.0f);  // the card takes its place
    const double left = up_next_at_ms_ - ui.now_ms();
    if (left <= 0) {
        play_next(ui);
        return;
    }
    up_next_text_->set_text("Next episode in " + std::to_string(static_cast<int>(std::ceil(left / 1000))) + " s");
}

void PlayerScreen::play_episode(Ui &ui, size_t index) {
    // GeneratorPlayer.loadThisEpisode: the player starts over with that episode.
    if (index >= target_.episodes.size()) return;
    save_position();
    app::PlayTarget t = target_;
    const library::EpisodeRef &n = t.episodes[index];
    t.index = index;
    t.data = n.data;
    t.subtitle = n.name;
    t.season = n.season;
    t.episode = n.episode;
    t.runtime_min = n.run_time;
    t.queue.assign(t.episodes.begin() + static_cast<std::ptrdiff_t>(index) + 1, t.episodes.end());
    s_.router->replace_player(ui, t);
}

void PlayerScreen::open_episodes(Ui &ui) {
    auto d = std::make_unique<GlassDialog>("Episodes");
    Dialog *dlg = d.get();
    auto &list = d->add_list();
    View *current = nullptr;
    for (size_t i = 0; i < target_.episodes.size(); i++) {
        const auto &e = target_.episodes[i];
        const auto p = s_.library->get().view_pos(target_.provider, e.data);
        const int pct = p && p->duration_ms > 0 ? static_cast<int>(library::visual_progress(*p) * 100) : 0;
        const std::string detail = i == target_.index ? "Playing" : pct >= 95 ? "Watched" : pct > 0 ? std::to_string(pct) + " % watched" : "";
        auto &b = list.add<SheetRow>(e.name, detail, [this, dlg, i](Ui &u) {
            dlg->dismiss(u);
            if (i != target_.index) play_episode(u, i);
        });
        if (i == target_.index) b.set_icon("play");
        if (pct > 0 && pct < 95) b.set_progress(pct / 100.0f);
        b.name = "episodes." + std::to_string(i);
        if (i == target_.index) current = &b;
    }
    d->add_button("Close");
    ui.show_dialog(std::move(d));
    if (current) ui.focus(current);
}

void PlayerScreen::pause_for_background() {
    save_position();
    if (!controller_) return;
    if (!link_started_) link_opened_ms_ = 0;  // not this link's fault: no start watchdog for it
    const PlayState st = controller_->state();
    resume_on_return_ = st == PlayState::Playing || st == PlayState::Seeking;
    controller_->pause_and_release();
}

void PlayerScreen::return_from_background() {
    if (!controller_ || !resume_on_return_) return;
    resume_on_return_ = false;
    controller_->play();
}

}  // namespace csweb::ui
