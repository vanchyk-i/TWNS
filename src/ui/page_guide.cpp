#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "ui/grip_activity.hpp"
#include "ui/hint_strip.hpp"
#include "ui/icons.hpp"
#include "ui/pages.hpp"
#include "ui/button_sign.hpp"
#include "ui/sketch.hpp"
#include "ui/tutorial.hpp"

#include <algorithm>

namespace twns {

using namespace brls;

namespace {

constexpr float SIDE = 32;  // free space at the sides, as on the settings page
constexpr int LEFT = NVG_ALIGN_LEFT, CENTER = NVG_ALIGN_CENTER, RIGHT = NVG_ALIGN_RIGHT;

NVGcolor dark() { return nvgRGB(30, 30, 36); }

struct Dot {
    float x, y;
};

/// How to control TWNS, drawn: one picture per way.
class GuidePicture : public View {
public:
    int tab = 0;
    GuidePicture() { setGrow(1); }

    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgSave(vg);
        nvgGlobalAlpha(vg, getAlpha());
        if (tab == 0) joyCons(vg, x, y, w, h);
        else if (tab == 1) grip(vg, x, y, w, h);
        else if (tab == 2) controller(vg, x, y, w, h);
        else touch(vg, x, y, w, h);
        nvgRestore(vg);
    }

private:
    // The text size follows the settings, but the columns are only so wide.
    static float textSize() { return std::min(scaledFont(17), 22.0f); }

    // Purple lines from the captions to their places, with a dot at the place.
    static void callouts(NVGcontext* vg, std::initializer_list<std::pair<Dot, Dot>> list) {
        nvgBeginPath(vg);
        for (auto& [from, to] : list) {
            nvgMoveTo(vg, from.x, from.y);
            nvgLineTo(vg, to.x, to.y);
        }
        nvgStrokeColor(vg, theme::accentLight());
        nvgStrokeWidth(vg, 2);
        nvgStroke(vg);
        nvgBeginPath(vg);
        for (auto& [from, to] : list) nvgCircle(vg, to.x, to.y, 4);
        sketch::fill(vg, theme::accentLight());
    }

    /// A place in one of the pictures (joycon_left, joycon_right, console), told in the
    /// pixels of his files from the corner of the part that was cut out.
    struct Placed {
        float x, y, scale;
        Dot at(float px, float py) const { return {x + px * scale, y + py * scale}; }
    };

    void joyCons(NVGcontext* vg, float x, float y, float w, float h) {
        constexpr float PX_W = 630, PX_H = 1724;
        const float size = textSize(), jh = 344, scale = jh / PX_H, jw = PX_W * scale;
        const float top = y + std::max(56.0f, (h - jh) / 2 + 6), lx = x + 290, rx = x + w - 290 - jw;
        const float leftText = x + SIDE, column = 222, rightText = x + w - SIDE - column;
        sketch::paragraph(vg, tr("guide/point"), x + SIDE, y + 4, w - SIDE * 2, size, theme::text(), CENTER);

        const Placed l{lx, top, scale}, r{rx, top, scale};
        const Dot zl = l.at(120, 116), zr = r.at(510, 116), leftRail = l.at(570, 0), rightRail = r.at(60, 0);
        const Dot bumperL = l.at(300, 14), bumperR = r.at(330, 14);
        const Dot leftStick = l.at(200, 429), arrows = l.at(112, 906), letters = r.at(512, 434), rightStick = r.at(430, 901);
        // The lines to SR and SL go in behind the Joy-Cons: the lower button of each rail. The
        // upper ones do nothing, so they have no line.
        const float mid = lx + jw + 24, room = rx - 24 - mid, rail = l.at(0, 1149).y;
        callouts(vg, {{{mid + 14, rail}, {leftRail.x, rail}}, {{mid + room - 14, rail}, {rightRail.x, rail}}});
        pictures.draw(vg, "joycon_left", lx + jw / 2, top + jh / 2, jw, jh);
        pictures.draw(vg, "joycon_right", rx + jw / 2, top + jh / 2, jw, jh);

        const float up = size * 0.65f;  // from a caption's top to the middle of its first line
        const NVGcolor color = theme::text();
        // A caption beside its place, lower if the one above is long.
        auto side = [&](float textX, float lineX, int align, std::initializer_list<std::pair<Dot, std::string>> captions) {
            float free = top - 30;
            for (auto& [place, text] : captions) {
                const float from = std::max(place.y - up - (free < top ? 24 : 0), free);  // the first one stands above its place
                callouts(vg, {{{lineX, from + up}, place}});
                free = sketch::paragraph(vg, text, textX, from, column, size, color, align) + 4;
            }
        };
        auto stick = [](const char* scroll, const char* press) { return tr("guide/stick", withButtons(scroll), withButtons(press)); };
        side(leftText, leftText + column + 8, RIGHT, {{bumperL, withButtons("[L]")}, {zl, tr("guide/trigger", withButtons("[ZL]"))}, {leftStick, stick("[left stick ud]", "[left stick press]")}, {arrows, tr("guide/left_buttons")}});
        side(rightText, rightText - 8, LEFT, {{bumperR, withButtons("[=R]")}, {zr, tr("guide/trigger", withButtons("[=ZR]"))}, {letters, tr("guide/right_buttons")}, {rightStick, stick("[=stick ud]", "[=stick press]")}});

        // Between them: what centres the pointer, the buttons on the rails, and that both do the same.
        sketch::paragraph(vg, tr("guide/centre"), mid, top + 10, room, size, color, CENTER);
        sketch::line(vg, withButtons("[=SR]"), mid + 22, rail, size, color);
        sketch::line(vg, withButtons("[=SL]"), mid + room - 22, rail, size, color, RIGHT | NVG_ALIGN_MIDDLE);
        sketch::paragraph(vg, tr("guide/same"), mid, rail + 40, room, size, theme::muted(), CENTER);
    }

    // The picture and the words of the first start (ui/grip_activity).
    void grip(NVGcontext* vg, float x, float y, float w, float h) {
        const float ph = std::min(h - 40, 390.0f), pw = ph * 1080 / 679, middle = y + h / 2 - 10;
        pictures.draw(vg, "joycon_grip", x + w - pw / 2, middle, pw, ph);  // the forearm ends at the edge of the screen
        const float column = w - pw - SIDE * 2 + 8, size = textSize() * 1.15f;
        float from = middle - ph / 2 + 10;
        for (const char* key : GRIP_WORDS)
            from = sketch::paragraph(vg, tr(key), x + SIDE, from, column, size, theme::text(), LEFT) + 10;
    }

    void controller(NVGcontext* vg, float x, float y, float w, float h) {
        constexpr float PX_W = 2064, PX_H = 884;
        const float size = textSize(), cw = 520, scale = cw / PX_W, ch = PX_H * scale;
        const float left = x + (w - cw) / 2, top = y + std::max(20.0f, (h - ch) / 2 - 30);
        pictures.draw(vg, "console", left + cw / 2, top + ch / 2, cw, ch);
        const Placed c{left, top, scale};
        const Dot leftStick = c.at(107, 231), arrows = c.at(58, 471), letters = c.at(2000, 235), rightStick = c.at(1905, 469);

        const float column = 214, leftText = x + SIDE, rightText = x + w - SIDE - column - 4, up = size * 0.65f;
        const NVGcolor color = theme::text();
        callouts(vg, {{{leftText + column + 8, leftStick.y}, leftStick}, {{leftText + column + 8, arrows.y}, arrows},
                      {{rightText - 10, letters.y}, letters}, {{rightText - 10, rightStick.y + 60}, rightStick}});
        sketch::paragraph(vg, tr("guide/select_stick"), leftText, leftStick.y - up, column, size, color, RIGHT);
        sketch::paragraph(vg, tr("guide/select_arrows"), leftText, arrows.y - up, column, size, color, RIGHT);
        // The five buttons, a line each, the third beside its callout.
        const std::pair<const char*, const char*> buttons[] = {{"A", "common/choose"}, {"B", "guide/b"}, {"Y", "guide/y"}, {"X", "guide/x"}, {joycon::PLUS, "guide/plus"}};
        const float step = std::max(34.0f, size * 1.7f), first = letters.y - 2 * step + 6;
        nvgBeginPath(vg);
        for (int i = 0; i < 5; i++) nvgCircle(vg, rightText + 11, first + i * step, 11);
        sketch::fill(vg, theme::text());
        std::vector<button_sign::Sign> signs;
        for (int i = 0; i < 5; i++) signs.push_back({buttons[i].first, rightText + 11, first + i * step, button_sign::heightIn(11)});
        button_sign::draw(vg, signs, dark());
        for (int i = 0; i < 5; i++) sketch::line(vg, tr(buttons[i].second), rightText + 32, first + i * step, size, color);
        sketch::paragraph(vg, tr("guide/right_stick"), rightText, rightStick.y + 60 - up, column, size, color, LEFT);
        sketch::paragraph(vg, tr("guide/strip"), x + SIDE, top + ch + 56, w - SIDE * 2, size, theme::muted(), CENTER);
    }

    static void finger(NVGcontext* vg, float cx, float cy) {
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, 24);
        nvgStrokeColor(vg, theme::muted());
        nvgStrokeWidth(vg, 2);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, 13);
        sketch::fill(vg, theme::text());
    }

    static void arrow(NVGcontext* vg, Dot from, Dot to) {
        float dx = to.x - from.x, dy = to.y - from.y, length = std::sqrt(dx * dx + dy * dy);
        dx /= length, dy /= length;
        nvgBeginPath(vg);
        nvgMoveTo(vg, from.x, from.y);
        nvgLineTo(vg, to.x, to.y);
        nvgMoveTo(vg, to.x - 12 * dx - 9 * dy, to.y - 12 * dy + 9 * dx);
        nvgLineTo(vg, to.x, to.y);
        nvgLineTo(vg, to.x - 12 * dx + 9 * dy, to.y - 12 * dy - 9 * dx);
        nvgStrokeColor(vg, theme::accentLight());
        nvgStrokeWidth(vg, 4);
        nvgStroke(vg);
    }

    void touch(NVGcontext* vg, float x, float y, float w, float h) {
        const float gap = 16, pw = (w - SIDE * 2 - gap * 3) / 4, ph = 250, top = y + std::max(10.0f, (h - ph - 130) / 2);
        const float size = textSize();
        auto left = [&](int i) { return x + SIDE + i * (pw + gap); };
        nvgBeginPath(vg);
        for (int i = 0; i < 4; i++) nvgRoundedRect(vg, left(i), top, pw, ph, 12);
        sketch::fill(vg, theme::surface());
        // What is touched: a card, a message, the chat over the video, a list.
        const float in = 26, iw = pw - in * 2, a0 = left(0) + in, b0 = left(1) + in, c0 = left(2) + in, d0 = left(3) + in;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, a0, top + 50, iw, 104, 8);
        nvgRoundedRect(vg, a0, top + 168, iw * 0.8f, 12, 5);
        nvgRoundedRect(vg, a0, top + 190, iw * 0.55f, 12, 5);
        nvgRoundedRect(vg, b0, top + 34, iw, 40, 8);
        nvgRoundedRect(vg, c0, top + 40, iw, 170, 8);
        for (int i = 0; i < 4; i++) nvgRoundedRect(vg, d0, top + 28 + i * 52, iw, 38, 8);
        sketch::fill(vg, theme::pill());
        nvgBeginPath(vg);
        nvgRoundedRect(vg, b0 + 12, top + 94, iw - 24, 124, 8);
        nvgRoundedRect(vg, c0 + 10, top + 50, iw * 0.36f, 150, 6);
        nvgRoundedRect(vg, c0 + iw - 10 - iw * 0.36f, top + 50, iw * 0.36f, 150, 6);
        sketch::fill(vg, nvgRGB(74, 74, 84));
        const char* menu[] = {"player/menu_reply", "player/menu_copy", "player/menu_mention"};
        for (int i = 0; i < 3; i++) sketch::line(vg, tr(menu[i]), b0 + iw / 2, top + 120 + i * 36, 17, theme::mediaText(), CENTER | NVG_ALIGN_MIDDLE);
        finger(vg, a0 + iw / 2, top + 102);
        finger(vg, b0 + iw - 30, top + 54);
        nvgBeginPath(vg);
        nvgArc(vg, b0 + iw - 30, top + 54, 30, -NVG_PI / 2, NVG_PI, NVG_CW);
        nvgStrokeColor(vg, theme::accentLight());
        nvgStrokeWidth(vg, 4);
        nvgStroke(vg);
        arrow(vg, {c0 + iw * 0.3f, top + 125}, {c0 + iw * 0.72f, top + 125});
        finger(vg, c0 + iw * 0.36f - 6, top + 70);
        arrow(vg, {d0 + iw - 40, top + 190}, {d0 + iw - 40, top + 50});
        finger(vg, d0 + iw - 40, top + 200);
        const char* names[] = {"tap", "hold", "drag", "swipe"};
        for (int i = 0; i < 4; i++) {
            std::string key = std::string("guide/") + names[i];
            sketch::line(vg, tr(key), left(i) + pw / 2, top + ph + 30, size * 1.15f, theme::text(), CENTER | NVG_ALIGN_MIDDLE);
            sketch::paragraph(vg, tr(key + "_text"), left(i), top + ph + 50, pw, size, theme::muted(), CENTER);
        }
    }

    sketch::Icons pictures;
};

class GuidePage : public Page {
public:
    GuidePage() {
        removeView(scroll);  // it fits
        setFocusByPlace(true);
        auto* header = hbox();
        header->setAlignItems(AlignItems::CENTER);
        header->setHeight(80);  // as the settings' header
        header->setShrink(0);
        header->setPadding(0, 90, 0, SIDE);  // the cross of the main screen is on the right
        auto* title = makeLabel(tr("nav/guide"), 30, theme::text());
        title->setShrink(0);
        header->addView(title);
        auto* tabsBox = hbox();
        tabsBox->setGrow(1);
        tabsBox->setJustifyContent(JustifyContent::CENTER);
        const char* names[] = {"guide/joycon", "guide/grip", "guide/controller", "guide/touch"};
        for (int i = 0; i < 4; i++) {
            tabs[i] = new PillButton(tr(names[i]), i == 0);
            if (i) tabs[i]->setMarginLeft(12);
            tabs[i]->onClick([this, i]() { show(i); });
            tabsBox->addView(tabs[i]);
        }
        header->addView(tabsBox);
        addView(header);
        picture = new GuidePicture();
        addView(picture);
        auto* again = new PillButton(tr("guide/tutorial"));
        again->setAlignSelf(AlignSelf::CENTER);
        again->setMarginBottom(14 + (hint_strip::on() ? hint_strip::HEIGHT : 0));  // this page does not scroll
        again->setShrink(0);
        again->onClick([]() { Application::pushActivity(new TutorialActivity()); });
        addView(again);
    }
    bool reloads() const override { return false; }
    bool pressedY() override { return true; }  // nothing to load again

private:
    void show(int tab) {
        picture->tab = tab;
        for (int i = 0; i < 4; i++) tabs[i]->setPrimary(i == tab);
        Application::requestFrame();
    }
    GuidePicture* picture;
    PillButton* tabs[4];
};

}  // namespace

Page* createGuidePage() { return new GuidePage(); }

}  // namespace twns
