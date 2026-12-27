#include "ui/theme.hpp"

#include <cstdlib>

namespace twns::theme {

void apply() {
    auto& dark = brls::Theme::getDarkTheme();
    dark.addColor("brls/clear", background());
    dark.addColor("brls/background", background());
    dark.addColor("brls/text", text());
    dark.addColor("brls/text_disabled", faint());
    dark.addColor("brls/backdrop", nvgRGBA(0, 0, 0, 190));
    dark.addColor("brls/click_pulse", nvgRGBA(255, 255, 255, 30));
    dark.addColor("brls/accent", accentLight());
    dark.addColor("brls/highlight/background", nvgRGBA(255, 255, 255, 18));
    dark.addColor("brls/highlight/color1", focus());
    dark.addColor("brls/highlight/color2", nvgRGB(220, 205, 255));
    dark.addColor("brls/sidebar/background", surface());
    dark.addColor("brls/sidebar/active_item", accentLight());
    dark.addColor("brls/button/primary_enabled_background", accent());
    dark.addColor("brls/button/primary_enabled_text", onAccent());
    dark.addColor("brls/button/default_enabled_background", pill());
    dark.addColor("brls/button/highlight_enabled_text", text());
    dark.addColor("brls/list/listItem_value_color", accentLight());
    dark.addColor("brls/slider/line_filled", accent());
    dark.addColor("brls/spinner/bar_color", nvgRGBA(255, 255, 255, 90));

    auto style = brls::getStyle();
    style.addMetric("brls/highlight/stroke_width", 3.0f);
    style.addMetric("brls/highlight/corner_radius", 9.0f);
    style.addMetric("brls/highlight/shadow_opacity", 0.0f);
    // At most: as the player's settings panel; a short note is as wide as its text.
    style.addMetric("brls/notification/width", 420.0f);
}

NVGcolor bright(int percent) {
    auto between = [percent](int from, NVGcolor dark, int to, NVGcolor light) {
        return nvgLerpRGBA(dark, light, (percent - from) / (float)(to - from));  // it clamps
    };
    if (percent < FAINT_PERCENT) return between(0, nvgRGB(0, 0, 0), FAINT_PERCENT, faint());
    if (percent <= TEXT_PERCENT) return between(FAINT_PERCENT, faint(), TEXT_PERCENT, text());
    return between(TEXT_PERCENT, text(), 100, nvgRGB(255, 255, 255));
}

NVGcolor colorFor(const std::string& seed) {
    static const NVGcolor palette[] = {
        nvgRGB(255, 127, 80), nvgRGB(30, 144, 255), nvgRGB(154, 205, 50), nvgRGB(218, 165, 32),
        nvgRGB(255, 105, 180), nvgRGB(0, 206, 209), nvgRGB(186, 85, 211), nvgRGB(46, 139, 87),
        nvgRGB(233, 150, 122), nvgRGB(95, 158, 160),
    };
    unsigned h = 5381;
    for (unsigned char c : seed) h = h * 33 + c;
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}

NVGcolor parseHex(const std::string& hex, NVGcolor fallback) {
    if (hex.size() != 7 || hex[0] != '#') return fallback;
    unsigned v = std::strtoul(hex.c_str() + 1, nullptr, 16);
    NVGcolor c = nvgRGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
    // Make very dark colours readable on the dark background.
    float lum = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
    if (lum < 0.35f) {
        c.r = c.r * 0.5f + 0.5f;
        c.g = c.g * 0.5f + 0.5f;
        c.b = c.b * 0.5f + 0.5f;
    }
    return c;
}

}  // namespace twns::theme
