// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/subtitle_appearance.hpp"

#include "settings/preferences.hpp"
#include "wnk/media/subtitle_view.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/ui.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <utility>

namespace csweb::ui {
namespace {
constexpr int kMinSize = 50, kMaxSize = 250;
struct TextColor {
    const char *name;
    uint32_t rgba;
};
constexpr TextColor kColors[] = {
    {"Grayscale", 0xFFFFFFFF}, {"Yellow", 0xFFFF00FF}, {"Cyan", 0x00FFFFFF},
    {"Green", 0x00FF00FF}, {"Pink", 0xFFB6C1FF}, {"Orange", 0xFFA500FF},
};

int size_percent(const settings::SettingsStore &st) {
    const auto saved = st.get_int(settings::kSubtitleSize, 100);
    return saved > 0 && saved <= 300 ? static_cast<int>(std::clamp<long long>(saved, kMinSize, kMaxSize)) : 100;
}

int color_index(const settings::SettingsStore &st) {
    const auto saved = st.get_string(settings::kSubtitleColor);
    for (size_t i = 1; i < std::size(kColors); ++i) {
        if (saved == kColors[i].name) return static_cast<int>(i);
    }
    return 0;  // the old White preset is grayscale at its default level, 255
}

int gray_level(const settings::SettingsStore &st) {
    return static_cast<int>(std::clamp<long long>(st.get_int(settings::kSubtitleGray, 255), 0, 255));
}

wnk::render::Color gray_color(int level) {
    const float c = level / 255.0f;
    return {c, c, c, 1};
}

wnk::render::Color text_color(const settings::SettingsStore &st) {
    const int i = color_index(st);
    return i == 0 ? gray_color(gray_level(st)) : wnk::render::Color::hex(kColors[i].rgba);
}

class GrayPicker : public wnk::ui::Slider {
 public:
    explicit GrayPicker(int level, Handler changed)
        : Slider("Gray shade", 0, 255, 1, level, std::move(changed)) {}

 protected:
    void draw_value(wnk::ui::Ui &ui, const wnk::Rect &area) override {
        auto &r = ui.renderer();
        const int level = static_cast<int>(value());
        char hex[8];
        std::snprintf(hex, sizeof hex, "#%06X", 0x010101u * static_cast<unsigned>(level));
        const wnk::render::TextStyle style{ui.theme().regular, ui.theme().text_size, ui.fade(ui.theme().text)};
        const float text_x = area.right() - r.measure_text(style, hex);
        r.draw_text(style, {text_x, area.cy() - r.line_height(style) / 2 + r.ascent(style)}, hex);
        const float width = text_x - area.x - 24;
        if (width < 24) return;
        constexpr int bands = 32;
        for (int i = 0; i < bands; ++i) {
            const float x = area.x + width * i / bands;
            r.fill_rect({x, area.cy() - 8, width / bands + 0.5f, 16}, ui.fade(gray_color(i * 255 / (bands - 1))));
        }
        const float x = area.x + (width - 6) * level / 255.0f;
        r.fill_rect({x, area.cy() - 15, 6, 30}, ui.fade(wnk::render::kWhite));
        r.stroke_rect({x, area.cy() - 15, 6, 30}, ui.fade(wnk::render::kBlack), 1);
    }
};
}  // namespace

void apply_subtitle_appearance(wnk::media::SubtitleView &view, const settings::SettingsStore &st) {
    view.set_text_scale(0.055f * size_percent(st) / 100.0f)
        .set_text_color(text_color(st));
}

wnk::ui::Slider &add_subtitle_appearance_controls(wnk::ui::Column &list, settings::SettingsStore &st,
                                                  std::function<void()> on_change, wnk::ui::Label *preview) {
    using namespace wnk::ui;
    auto refresh_preview = [preview, &st] {
        if (preview) preview->set_font_size(32.0f * size_percent(st) / 100.0f)
                            .set_color(text_color(st));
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
    const int selected = color_index(st);
    auto &palette = list.add<Choice>("Text color", labels, selected);
    palette.name = "settings.sub_color";
    auto &shade = list.add<GrayPicker>(gray_level(st), [&st, changed](Ui &, float v) {
        st.set(settings::kSubtitleGray, static_cast<int>(v));
        changed();
    });
    shade.name = "settings.sub_gray";
    shade.set_visible(selected == 0);
    palette.set_on_change([&st, &shade, changed](Ui &, int i) {
        st.set(settings::kSubtitleColor, kColors[i].name);
        shade.set_visible(i == 0);
        changed();
    });
    return size;
}
}  // namespace csweb::ui
