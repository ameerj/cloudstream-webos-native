// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/player_panel.hpp"

#include "ui/theme/theme.hpp"
#include "ui/widgets/icons.hpp"
#include "ui/widgets/pill_button.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace csweb::ui {

using namespace wnk::ui;
using player::PanelChip;
using player::PanelPage;
using player::PanelRow;
using wnk::input::Action;
using wnk::input::Phase;

namespace {

constexpr float kRowPad = 18, kMarkW = 40, kChipH = 36, kChipGap = 8, kChipText = 22, kRadius = 18;
constexpr double kSlideMs = 220;

struct TabInfo {
    PlayerPanel::Tab tab;
    const char *label;
};
constexpr TabInfo kTabs[] = {{PlayerPanel::Tab::Sources, "Sources"},
                             {PlayerPanel::Tab::Tracks, "Quality & audio"},
                             {PlayerPanel::Tab::Subtitles, "Subtitles"},
                             {PlayerPanel::Tab::Speed, "Speed"}};

const char *const kHints = "Left/Right  tabs     OK  choose     Back  close";
const char *const kLoadingHints = "OK  play this source now";

struct ChipLook {
    wnk::render::Color fill, border, text;
};

// As the quality badges on the control bar (QualityBadge), plus a length that fits (green) or not (orange).
ChipLook chip_look(PanelChip::Tone tone) {
    using C = theme::Color;
    switch (tone) {
        case PanelChip::Tone::Uhd: return {C::hex(0xE5A93C2A), C::hex(0xF6C453DD), C::hex(0xFFE28AFF)};
        case PanelChip::Tone::FullHd: return {C::hex(0x1F3A6055), C::hex(0x7FB2FFEE), C::hex(0xD5E6FFFF)};
        case PanelChip::Tone::Hd: return {C::hex(0x22263266), C::hex(0xA7AEBB88), C::hex(0xE2E6EDFF)};
        case PanelChip::Tone::Muted: return {C::hex(0x00000000), C::hex(0xFFFFFF2A), theme::kTextMuted};
        case PanelChip::Tone::Fits: return {C::hex(0x1C4A3155), C::hex(0x7EE7A6DD), C::hex(0xC8F7DAFF)};
        case PanelChip::Tone::Differs: return {C::hex(0x5A381855), C::hex(0xFFC48ADD), C::hex(0xFFE2C6FF)};
        case PanelChip::Tone::DolbyVision: return {C::hex(0x9E721633), C::hex(0xE5B83CDD), C::hex(0xFFE082FF)};
        case PanelChip::Tone::Hdr: return {C::hex(0x1C4A7E44), C::hex(0x60A5FADD), C::hex(0xBFDBFEFF)};
        case PanelChip::Tone::Atmos: return {C::hex(0x1A284044), C::hex(0x6EE7B7DD), C::hex(0xD1FAE5FF)};
        default: return {C::hex(0x161921AA), C::hex(0xFFFFFF33), theme::kText};
    }
}

// The detail line's colour; on the white of a focused row, darker shades of the same.
wnk::render::Color detail_colour(PanelRow::Tone tone, bool focused) {
    using C = theme::Color;
    switch (tone) {
        case PanelRow::Tone::Good: return focused ? C::hex(0x14703EFF) : theme::kOk;
        case PanelRow::Tone::Bad: return focused ? C::hex(0xA1440CFF) : theme::kWarn;
        case PanelRow::Tone::Muted: return focused ? C::hex(0x4A505CFF) : theme::kTextMuted;
        default: return focused ? C::hex(0x2C313BFF) : theme::kTextSecondary;
    }
}

std::string ellipsized(const wnk::render::Renderer &r, const wnk::render::TextStyle &s, const std::string &text, float room) {
    if (r.measure_text(s, text) <= room + 0.5f) return text;
    const auto lines = Label::wrap(r, s, text, std::max(room, 0.0f), 1);
    return lines.empty() ? std::string() : lines.front();
}

}  // namespace

// One row of the list: a mark (check, playing, warning, or a spinner while it starts), the name with
// its chips on the right, and a detail line under it. Drawn white with dark text when focused, as the
// app's pills are.
class PlayerPanel::RowView : public View {
 public:
    RowView(PlayerPanel &panel, PanelRow row) : panel_(panel) {
        set_focus_ring(false);
        radius_ = kRadius;
        set(std::move(row), true);
    }

    void set(PanelRow row, bool first = false) {
        if (!first && row == row_) return;
        const bool resized = first || row.kind != row_.kind || row.detail.empty() != row_.detail.empty();
        row_ = std::move(row);
        set_focusable(row_.kind != PanelRow::Kind::Header);
        accessible_label = row_.title + (row_.detail.empty() ? "" : ", " + row_.detail);
        const std::string icon = row_.mark == PanelRow::Mark::Check     ? "check"
                                 : row_.mark == PanelRow::Mark::Playing ? "play"
                                 : row_.kind == PanelRow::Kind::Action  ? "chevron-right"  // opens something more
                                                                        : "";
        if (icon != icon_) {
            icon_ = icon;
            if (light_) remove_child(light_);
            if (dark_) remove_child(dark_);
            light_ = dark_ = nullptr;
            if (!icon_.empty()) {
                light_ = &add<IconView>(icon_url(icon_));
                dark_ = &add<IconView>(icon_url(icon_, true));
                dark_->set_visible(false);
            }
            resized_icon_ = true;
        }
        if (resized || resized_icon_) invalidate();
        resized_icon_ = false;
    }
    const PanelRow &model() const { return row_; }

 protected:
    wnk::Size measure_content(Ui &, wnk::Size available) override {
        if (row_.kind == PanelRow::Kind::Header) return {available.w, row_.title.empty() ? 18.0f : 58.0f};
        return {available.w, row_.detail.empty() ? 68.0f : 92.0f};
    }

    void layout_content(Ui &ui, const wnk::Rect &c) override {
        const float size = 28;
        const wnk::Rect r{c.x + kRowPad + (kMarkW - size) * 0.5f, title_centre(ui, c) - size * 0.5f, size, size};
        if (light_) light_->layout(ui, r);
        if (dark_) dark_->layout(ui, r);
    }

    bool on_action(Ui &ui, const wnk::input::ActionEvent &e) override {
        if (e.action != Action::Confirm) return false;
        if (e.phase == Phase::Press && (row_.kind == PanelRow::Kind::Choice || row_.kind == PanelRow::Kind::Action) &&
            panel_.on_choice_) {
            panel_.touched_ = true;
            panel_.on_choice_(ui, row_.key);
        }
        return true;  // also on a row that does nothing: OK must not reach the player (play/pause)
    }

    void update(Ui &ui, float) override {
        const bool dark = ui.is_focused(this);
        if (light_ && light_->visible() == dark) {
            light_->set_visible(!dark);
            dark_->set_visible(dark);
        }
    }

    void draw(Ui &ui) override {
        auto &r = ui.renderer();
        const wnk::Rect f = frame();
        if (row_.kind == PanelRow::Kind::Header) {
            if (row_.title.empty()) return;
            const wnk::render::TextStyle s{ui.theme().bold, theme::kCaption, ui.fade(theme::kTextMuted)};
            const std::string t = ellipsized(r, s, row_.title, f.w - kRowPad * 2);
            r.draw_text(s, {f.x + kRowPad, f.y + f.h - 14 - r.line_height(s) + r.ascent(s)}, t);
            return;
        }
        const bool focused = ui.is_focused(this);
        if (focused) r.fill_rect(f, ui.fade(theme::kFocusFill), kRadius);
        const float dim = row_.dimmed && !focused ? 0.6f : 1.0f;
        auto fade = [&](wnk::render::Color c) { return ui.fade(c.with_alpha(c.a * dim)); };

        const wnk::render::TextStyle ts{ui.theme().bold, theme::kBody, fade(focused ? theme::kOnFocus : theme::kText)};
        const wnk::render::TextStyle ds{ui.theme().regular, theme::kCaption, fade(detail_colour(row_.tone, focused))};
        const float th = r.line_height(ts);
        const float cy = title_centre(ui, f);
        const float left = f.x + kRowPad + kMarkW + 12, right = f.x + f.w - kRowPad;

        // The mark.
        const float mx = f.x + kRowPad + kMarkW * 0.5f;
        if (row_.busy) {
            draw_spinner(ui, mx, cy, focused ? theme::Color::hex(0x2F6FD0FF) : theme::kAccent);
        } else if (row_.mark == PanelRow::Mark::Warning) {
            const float d = 28;
            r.fill_rect({mx - d * 0.5f, cy - d * 0.5f, d, d}, fade(focused ? theme::Color::hex(0xC25A14FF) : theme::kWarn), d * 0.5f);
            const wnk::render::TextStyle bs{ui.theme().bold, 22, fade(theme::kOnFocus)};
            r.draw_text(bs, {mx - r.measure_text(bs, "!") * 0.5f, cy - r.line_height(bs) * 0.5f + r.ascent(bs)}, "!");
        }

        // Chips, right-aligned on the name's line.
        const wnk::render::TextStyle cs{ui.theme().bold, kChipText, theme::kText};
        float chips_w = 0;
        for (const PanelChip &c : row_.chips) chips_w += r.measure_text(cs, c.text) + 24 + kChipGap;
        float x = right - std::max(0.0f, chips_w - kChipGap);
        for (const PanelChip &c : row_.chips) {
            const ChipLook look = chip_look(c.tone);
            const float w = r.measure_text(cs, c.text) + 24;
            const wnk::Rect cr{x, cy - kChipH * 0.5f, w, kChipH};
            if (focused) r.fill_rect(cr, fade(theme::Color::hex(0x161921FF)), 8);
            r.fill_rect(cr, fade(look.fill), 8);
            r.stroke_rect(cr, fade(look.border), 1.5f, 8);
            const wnk::render::TextStyle ct{cs.font, cs.size, fade(look.text)};
            r.draw_text(ct, {x + 12, cy - r.line_height(ct) * 0.5f + r.ascent(ct)}, c.text);
            x += w + kChipGap;
        }

        // The name, then the detail line under it.
        const float title_room = right - left - (chips_w > 0 ? chips_w + 6 : 0);
        r.draw_text(ts, {left, cy - th * 0.5f + r.ascent(ts)}, ellipsized(r, ts, row_.title, title_room));
        if (!row_.detail.empty()) {
            r.draw_text(ds, {left, cy + th * 0.5f + 4 + r.ascent(ds)}, ellipsized(r, ds, row_.detail, right - left));
        }
    }

 private:
    // The vertical centre of the name's line: the middle of the row, or above the detail line.
    float title_centre(Ui &ui, const wnk::Rect &f) const {
        if (row_.detail.empty()) return f.y + f.h * 0.5f;
        auto &r = ui.renderer();
        const float th = r.line_height({ui.theme().bold, theme::kBody, theme::kText});
        const float dh = r.line_height({ui.theme().regular, theme::kCaption, theme::kText});
        return f.y + (f.h - th - 4 - dh) * 0.5f + th * 0.5f;
    }

    // The kit Spinner's dots, small enough for the mark.
    void draw_spinner(Ui &ui, float cx, float cy, wnk::render::Color colour) const {
        const float ring = 11, dot = 3;
        const int kDots = 8;
        const float head = std::fmod(static_cast<float>(ui.now_ms()) / 90.0f, static_cast<float>(kDots));
        for (int i = 0; i < kDots; ++i) {
            const float angle = static_cast<float>(i) * 6.2831853f / kDots - 1.5707963f;
            float behind = head - static_cast<float>(i);
            if (behind < 0) behind += kDots;
            const float a = std::max(0.15f, 1.0f - behind / kDots);
            const float x = cx + std::cos(angle) * ring, y = cy + std::sin(angle) * ring;
            ui.renderer().fill_rect({x - dot, y - dot, dot * 2, dot * 2}, ui.fade(colour.with_alpha(a)), dot);
        }
    }

    PlayerPanel &panel_;
    PanelRow row_;
    std::string icon_;
    IconView *light_ = nullptr;
    IconView *dark_ = nullptr;
    bool resized_icon_ = false;
};

PlayerPanel::PlayerPanel(ChoiceHandler on_choice, TabHandler on_tab, CloseHandler on_close)
    : on_choice_(std::move(on_choice)), on_tab_(std::move(on_tab)), on_close_(std::move(on_close)) {
    name = "player.panel";
    set_width(Dim::fixed(kWidth));
    set_height(Dim::fill());
    set_align(Align::End, Align::Stretch);
    set_padding({0, 40, 44, 40});
    set_visible(false);
    set_focus_scope(true, false);

    sheet_ = &add<Column>(14);
    sheet_->set_width(Dim::fill()).set_height(Dim::fill());
    sheet_->set_padding({26, 26, 26, 22});
    tab_row_ = &sheet_->add<wnk::ui::Row>(8);
    for (const TabInfo &t : kTabs) {
        const PlayerPanel::Tab tab = t.tab;
        auto &b = tab_row_->add<PillButton>(t.label, "", PillButton::Style::Ghost, [this, tab](Ui &ui) { select_tab(ui, tab, true); }, 56);
        b.name = std::string("panel.tab.") + t.label;
        tab_buttons_.push_back(&b);
    }
    context_ = &sheet_->add<Label>("", TextRole::Small);
    context_->set_color(theme::kTextSecondary).set_max_lines(2);
    context_->set_padding({kRowPad, 0, kRowPad, 0});
    scroll_ = &sheet_->add<ScrollView>();
    scroll_->set_height(Dim::fill());
    scroll_->margin = 100;
    list_ = &scroll_->add<Column>(4);
    hints_ = &sheet_->add<Label>(kHints, TextRole::Small);
    hints_->set_muted(true);
    hints_->set_padding({kRowPad, 0, kRowPad, 0});
}

void PlayerPanel::show(Ui &ui, Tab tab, const PanelPage &page, bool take_focus, bool tabs) {
    const bool opening = !visible() || tabs != tabs_;
    if (!visible()) {
        set_visible(true);
        slide_.start(1, 0, ui.now_ms(), kSlideMs);
    }
    if (opening) touched_ = false;
    tab_ = tab;
    tabs_ = tabs;
    tab_row_->set_visible(tabs);
    for (size_t i = 0; i < tab_buttons_.size(); i++) tab_buttons_[i]->set_selected(kTabs[i].tab == tab);
    hints_->set_text(tabs ? kHints : kLoadingHints);
    // Over the video focus stays in the panel; on the loading screen Left goes back to Skip loading.
    set_focus_scope(tabs, false);
    rebuild(ui, page);
    if (take_focus) {
        if (View *v = focus_row(page.focus)) ui.focus(v);
    }
}

void PlayerPanel::set_page(Ui &ui, const PanelPage &page) {
    if (!visible() || page == page_) return;
    bool same = rows_.size() == page.rows.size();
    for (size_t i = 0; same && i < rows_.size(); i++) {
        same = rows_[i]->model().key == page.rows[i].key && rows_[i]->model().kind == page.rows[i].kind;
    }
    if (same) {
        for (size_t i = 0; i < rows_.size(); i++) rows_[i]->set(page.rows[i]);
        context_->set_text(page.context);
        context_->set_visible(!page.context.empty());
        page_ = page;
        return;
    }
    // Rows came or went: the list is made again, focus kept on the row it was on.
    const View *focused = ui.focused();
    const bool was_in_list = in_list(focused);
    std::string key;
    for (RowView *r : rows_) {
        if (r == focused) key = r->model().key;
    }
    rebuild(ui, page);
    if (was_in_list) {
        if (View *v = focus_row(!key.empty() && row(key) ? key : page.focus)) ui.focus(v);
    }
}

void PlayerPanel::hide() {
    set_visible(false);
    rows_.clear();
    list_->clear_children();
    page_ = {};
}

bool PlayerPanel::enter(Ui &ui) {
    View *v = visible() ? focus_row(page_.focus) : nullptr;
    if (v != nullptr) ui.focus(v);
    return v != nullptr;
}

void PlayerPanel::rebuild(Ui &, const PanelPage &page) {
    list_->clear_children();
    rows_.clear();
    for (const PanelRow &r : page.rows) {
        auto &v = list_->add<RowView>(*this, r);
        v.name = "panel." + r.key;
        rows_.push_back(&v);
    }
    context_->set_text(page.context);
    context_->set_visible(!page.context.empty());
    page_ = page;
}

PlayerPanel::RowView *PlayerPanel::row(const std::string &key) const {
    for (RowView *r : rows_) {
        if (r->model().key == key) return r;
    }
    return nullptr;
}

View *PlayerPanel::focus_row(const std::string &key) const {
    if (RowView *r = row(key); r != nullptr && r->model().kind != PanelRow::Kind::Header) return r;
    for (RowView *r : rows_) {
        if (r->model().kind != PanelRow::Kind::Header) return r;
    }
    return nullptr;
}

bool PlayerPanel::in_list(const View *v) const { return v != nullptr && list_->is_ancestor_of(v); }

PillButton *PlayerPanel::tab_button(Tab tab) const {
    for (size_t i = 0; i < tab_buttons_.size(); i++) {
        if (kTabs[i].tab == tab) return tab_buttons_[i];
    }
    return nullptr;
}

void PlayerPanel::select_tab(Ui &ui, Tab tab, bool focus_header) {
    if (on_tab_) on_tab_(ui, tab);  // the player shows the tab's page
    if (focus_header) {
        if (PillButton *b = tab_button(tab)) ui.focus(b);
    } else if (View *v = focus_row(page_.focus)) {
        ui.focus(v);
    }
}

bool PlayerPanel::on_action(Ui &ui, const wnk::input::ActionEvent &e) {
    if (!visible()) return false;
    if (e.phase != Phase::Release) touched_ = true;
    if (!tabs_) return false;  // the loading screen: the screen's keys (Back leaves the player)
    const View *focused = ui.focused();
    const bool on_tabs = focused != nullptr && tab_row_->is_ancestor_of(focused);
    switch (e.action) {
        case Action::Back:
            if (e.phase == Phase::Press && on_close_) on_close_(ui);
            return true;
        case Action::Left:
        case Action::Right: {
            if (e.phase == Phase::Release) return true;
            size_t at = 0;
            for (size_t i = 0; i < std::size(kTabs); i++) {
                if (kTabs[i].tab == tab_) at = i;
            }
            const bool left = e.action == Action::Left;
            if ((left && at == 0) || (!left && at + 1 >= std::size(kTabs))) return true;
            select_tab(ui, kTabs[left ? at - 1 : at + 1].tab, on_tabs);
            return true;
        }
        case Action::Up:
            if (e.phase != Phase::Release && !on_tabs && focused == focus_row({})) {
                // Leave the Off row ready to activate even if Up is still repeating.
                if (tab_ != Tab::Subtitles) {
                    if (PillButton *b = tab_button(tab_)) ui.focus(b);
                }
                return true;
            }
            return on_tabs;
        case Action::Down:
            if (e.phase != Phase::Release && on_tabs) {
                if (View *v = focus_row(page_.focus)) ui.focus(v);
                return true;
            }
            return false;
        default: return false;
    }
}

void PlayerPanel::update(Ui &ui, float dt) {
    View::update(ui, dt);
    if (slide_.duration_ms > 0) {
        const float v = slide_.value(ui.now_ms());
        set_translation({v * 60.0f, 0});
        set_opacity(1.0f - v);
        if (slide_.done(ui.now_ms())) slide_ = {};
    }
}

void PlayerPanel::draw(Ui &ui) {
    // The dialogs' glass, a little denser: the video behind moves and may be bright.
    glass::Style style = glass::dialog_style();
    style.ground_alpha = 0.95f;
    surface_.draw(ui, sheet_->frame(), 28, style);
}

}  // namespace csweb::ui
