// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player's side panel (the CloudStream fork for Fire TV's SourcePanel, aebbe482 and after): a glass
// sheet on the right of the video, which plays on full screen behind it, never paused or dimmed. Tabs
// across its top (Sources, Quality & audio, Subtitles, Speed), a line of context, and the rows of the
// tab shown (player/panel_page), the current choice marked.
//
// Keys: Left/Right switch tabs (on a tab header or in the list), Up/Down move in the list and onto the
// tabs, OK applies a row at once and the panel stays open to show the result, Back closes the panel
// (only the panel). Focus stays inside it while it is open.
//
// The player feeds it: show() opens a tab with its page, set_page() replaces the page while it is shown
// (rows update in place as links arrive and lengths are read; focus stays on the same row), and the
// handlers say what the viewer chose. Without tabs (the loading screen) it shows Sources only, takes no
// focus or Back of its own, and Left leaves it.
#pragma once

#include "player/panel_page.hpp"
#include "ui/widgets/glass.hpp"

#include "wnk/ui/widgets.hpp"

#include <functional>
#include <string>
#include <vector>

namespace csweb::ui {

class PillButton;

class PlayerPanel : public wnk::ui::View {
 public:
    enum class Tab : uint8_t { Sources, Tracks, Subtitles, Speed };
    static constexpr float kWidth = 820;  // from the right edge of the screen, margins included

    using ChoiceHandler = std::function<void(wnk::ui::Ui &, const std::string &key)>;
    using TabHandler = std::function<void(wnk::ui::Ui &, Tab)>;
    using CloseHandler = std::function<void(wnk::ui::Ui &)>;
    PlayerPanel(ChoiceHandler on_choice, TabHandler on_tab, CloseHandler on_close);

    // Opens (or switches to) `tab` showing `page`; with `take_focus` the page's focus row (its current
    // choice) gets the focus. `tabs` false: the loading screen's Sources list.
    void show(wnk::ui::Ui &ui, Tab tab, const player::PanelPage &page, bool take_focus, bool tabs = true);
    // The page of the tab shown changed (links arrived, a length was read, a choice applied).
    void set_page(wnk::ui::Ui &ui, const player::PanelPage &page);
    void hide();
    // Focus into the list: its current choice, else its first row. False when it has no row.
    bool enter(wnk::ui::Ui &ui);
    bool shown() const { return visible(); }
    bool tabs_shown() const { return tabs_; }
    Tab tab() const { return tab_; }
    // A key reached the panel since show() opened it.
    bool touched() const { return touched_; }

 protected:
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void update(wnk::ui::Ui &ui, float dt) override;
    void draw(wnk::ui::Ui &ui) override;

 private:
    class RowView;
    void rebuild(wnk::ui::Ui &ui, const player::PanelPage &page);
    void select_tab(wnk::ui::Ui &ui, Tab tab, bool focus_header);
    RowView *row(const std::string &key) const;
    wnk::ui::View *focus_row(const std::string &key) const;  // that row, else the first focusable one
    bool in_list(const wnk::ui::View *v) const;
    PillButton *tab_button(Tab tab) const;

    ChoiceHandler on_choice_;
    TabHandler on_tab_;
    CloseHandler on_close_;
    Tab tab_ = Tab::Sources;
    bool tabs_ = true;
    bool touched_ = false;
    player::PanelPage page_;
    std::vector<RowView *> rows_;
    wnk::ui::Column *sheet_ = nullptr;
    wnk::ui::Row *tab_row_ = nullptr;
    std::vector<PillButton *> tab_buttons_;
    wnk::ui::Label *context_ = nullptr;
    wnk::ui::ScrollView *scroll_ = nullptr;
    wnk::ui::Column *list_ = nullptr;
    wnk::ui::Label *hints_ = nullptr;
    wnk::ui::Tween slide_;
    glass::Surface surface_;
};

}  // namespace csweb::ui
