// SPDX-License-Identifier: GPL-3.0-or-later
// The same saved text appearance in Settings and in the playing video's subtitle panel.
#pragma once

#include <functional>

namespace wnk::ui {
class Slider;
class Column;
class Label;
}
namespace wnk::media { class SubtitleView; }
namespace csweb::settings { class SettingsStore; }

namespace csweb::ui {
void apply_subtitle_appearance(wnk::media::SubtitleView &view, const settings::SettingsStore &settings);
wnk::ui::Slider &add_subtitle_appearance_controls(wnk::ui::Column &list, settings::SettingsStore &settings,
                                                  std::function<void()> on_change = {}, wnk::ui::Label *preview = nullptr);
}  // namespace csweb::ui
