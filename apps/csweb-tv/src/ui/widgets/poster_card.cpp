// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/poster_card.hpp"

#include "ui/theme/theme.hpp"

namespace csweb::ui {

using namespace wnk::ui;

namespace {
constexpr float kInset = 10;              // from the artwork's top-left corner
constexpr float kPadX = 9, kPadY = 3;
constexpr float kBadgeRadius = 8;
}  // namespace

PosterCard::PosterCard(std::string title, std::string image_url, int year, std::string subtitle)
    : Card(std::move(title), std::move(image_url), std::move(subtitle)), year_(year > 0 ? year : 0) {}

void PosterCard::set_year(int year) { year_ = year > 0 ? year : 0; }

void PosterCard::look_up_year(search::CardYears *years, const std::string &provider, const std::string &url) {
    if (years == nullptr || year_ > 0) return;
    watch_ = years->watch(provider, url, [this](int year) { set_year(year); }, [this] { return on_screen(); });
}

bool PosterCard::on_screen() const {
    Ui *u = ui();
    if (u == nullptr) return false;
    const wnk::Size canvas = u->canvas();
    wnk::Rect seen = screen_rect().intersect({0, 0, canvas.w, canvas.h});
    for (const View *v = this; v != nullptr && !seen.empty(); v = v->parent()) {
        if (!v->visible()) return false;
        if (v != this && v->clips_children()) seen = seen.intersect(v->screen_rect());
    }
    return !seen.empty();
}

std::string PosterCard::accessible_text() const {
    std::string t = Card::accessible_text();
    if (accessible_label.empty() && year_ > 0) t += ", " + std::to_string(year_);
    return t;
}

void PosterCard::draw_over(Ui &ui) {
    Card::draw_over(ui);
    if (year_ <= 0) return;
    auto &r = ui.renderer();
    const std::string text = std::to_string(year_);
    const wnk::render::TextStyle s{ui.theme().bold, theme::kMicro, ui.fade(theme::kText)};
    const wnk::Rect art = image().frame();
    const wnk::Rect b{art.x + kInset, art.y + kInset, r.measure_text(s, text) + kPadX * 2, r.line_height(s) + kPadY * 2};
    if (b.w + kInset > art.w || b.h + kInset > art.h) return;  // artwork too small to carry it
    r.fill_rect(b, ui.fade(theme::kBadge), kBadgeRadius);
    r.stroke_rect(b, ui.fade(theme::kGlassBorder), 1.5f, kBadgeRadius);
    r.draw_text(s, {b.x + kPadX, b.y + kPadY + r.ascent(s)}, text);
}

}  // namespace csweb::ui
