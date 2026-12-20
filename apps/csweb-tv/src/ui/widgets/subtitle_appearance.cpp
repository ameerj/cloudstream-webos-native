// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/subtitle_appearance.hpp"

#include "settings/preferences.hpp"
#include "wnk/media/subtitle_view.hpp"
#include "wnk/ui/forms.hpp"

#include <algorithm>

namespace csweb::ui {
namespace {
constexpr int kMinSize = 50, kMaxSize = 250;
struct TextColor {
    const char *name;
    uint32_t rgba;
};
constexpr TextColor kColors[] = {
    {"White", 0xFFFFFFFF}, {"Yellow", 0xFFFF00FF}, {"Cyan", 0x00FFFFFF},
    {"Green", 0x00FF00FF}, {"Pink", 0xFFB6C1FF}, {"Orange", 0xFFA500FF},
};

int size_percent(const settings::SettingsStore &st) {
    const auto saved = st.get_int(settings::kSubtitleSize, 100);
    return saved > 0 && saved <= 300 ? static_cast<int>(std::clamp<long long>(saved, kMinSize, kMaxSize)) : 100;
}

const TextColor &text_color(const settings::SettingsStore &st) {
    const auto saved = st.get_string(settings::kSubtitleColor);
    for (const auto &color : kColors) {
        if (saved == color.name) return color;
    }
    return kColors[0];
}
}  // namespace

void apply_subtitle_appearance(wnk::media::SubtitleView &view, const settings::SettingsStore &st) {
    view.set_text_scale(0.055f * size_percent(st) / 100.0f)
        .set_text_color(wnk::render::Color::hex(text_color(st).rgba));
}

wnk::ui::Slider &add_subtitle_appearance_controls(wnk::ui::Column &list, settings::SettingsStore &st,
                                                  std::function<void()> on_change, wnk::ui::Label *preview) {
    using namespace wnk::ui;
    auto refresh_preview = [preview, &st] {
        if (preview) preview->set_font_size(32.0f * size_percent(st) / 100.0f)
                            .set_color(wnk::render::Color::hex(text_color(st).rgba));
    };
    refresh_preview();
    auto changed = [refresh_preview, on_change] {
        refresh_preview();
        if (on_change) on_change();
    };

    auto &size = list.add<Slider>("Text size", kMinSize, kMaxSize, 1, size_percent(st), [&st, changed](Ui &, float v) {
        st.set(settings::kSubtitleSize, static_cast<int>(v));
        changed();
    });
    size.set_format([](float v) { return std::to_string(static_cast<int>(v)) + "%"; });
    size.name = "settings.sub_size";

    std::vector<std::string> labels;
    for (const auto &color : kColors) labels.emplace_back(color.name);
    list.add<Choice>("Text color", labels, static_cast<int>(&text_color(st) - kColors), [&st, changed](Ui &, int i) {
        st.set(settings::kSubtitleColor, kColors[i].name);
        changed();
    }).name = "settings.sub_color";
    return size;
}
}  // namespace csweb::ui
