// SPDX-License-Identifier: GPL-3.0-or-later
//
// A poster card (the kit's Card: artwork, title, optional subtitle) with the title's release year in
// a small badge at the top left of the artwork, as the user's CloudStream fork shows it
// (SearchResultBuilder's text_year). Every card of a title (Home rows, Continue watching, Search,
// Library, More like this) is one, so the year is in the same place everywhere. No badge while the
// year is unknown.
#pragma once

#include "search/card_years.hpp"

#include "wnk/ui/widgets.hpp"

#include <string>

namespace csweb::ui {

class PosterCard : public wnk::ui::Card {
 public:
    PosterCard(std::string title, std::string image_url, int year, std::string subtitle = {});
    void set_year(int year);  // 0 or less: no badge
    int year() const { return year_; }
    // Without a year of its own the card asks `years` for it (the catalog its url names) and shows it
    // once known. `years` may be null (no lookups).
    void look_up_year(search::CardYears *years, const std::string &provider, const std::string &url);
    // In a visible screen and inside the screen and its scrolling parents' viewports.
    bool on_screen() const;
    std::string accessible_text() const override;

 protected:
    void draw_over(wnk::ui::Ui &ui) override;

 private:
    int year_ = 0;
    search::CardYears::Watch watch_;
};

}  // namespace csweb::ui
