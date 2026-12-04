// SPDX-License-Identifier: GPL-3.0-or-later
//
// A poster card (the kit's Card: artwork, title, optional subtitle) with the title's release year in
// a small badge at the top left of the artwork, as the user's CloudStream fork shows it
// (SearchResultBuilder's text_year). Every card of a title (Home rows, Continue watching, Search,
// Library, More like this) is one, so the year is in the same place everywhere. No badge while the
// year is unknown.
#pragma once

#include "wnk/ui/widgets.hpp"

#include <string>

namespace csweb::ui {

class PosterCard : public wnk::ui::Card {
 public:
    PosterCard(std::string title, std::string image_url, int year, std::string subtitle = {});
    void set_year(int year);  // 0 or less: no badge
    int year() const { return year_; }
    std::string accessible_text() const override;

 protected:
    void draw_over(wnk::ui::Ui &ui) override;

 private:
    int year_ = 0;
};

}  // namespace csweb::ui
