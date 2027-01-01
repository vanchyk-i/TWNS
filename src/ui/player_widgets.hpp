#pragma once

#include "core/i18n.hpp"
#include "core/sysstats.hpp"
#include "player/mpv_player.hpp"
#include "ui/hint_strip.hpp"
#include "ui/icons.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <borealis.hpp>

#include <cmath>
#include <ctime>

/// The parts of the player's screen: buttons, bars and panels of player_activity.cpp.
namespace twns::player_ui {

using namespace brls;


/// The player settings panel: the focus does not leave it sideways (B or "+" closes it).
constexpr float PANEL_FADE = 48;

// Bottom info panel: plain dark background. Its soft top edge is a separate view
// (PanelFade) drawn above everything else, so it also passes over the overlay chat.
class InfoPanel : public Box {
public:
    InfoPanel() : Box(Axis::COLUMN) {}
    // Its height is known only after layout: what stands on it follows then.
    std::function<void()> onLaidOut;
    void onLayout() override {
        if (onLaidOut) onLaidOut();
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, Style style, FrameContext* ctx) override {
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 150)));
        nvgFill(vg);
        Box::draw(vg, x, y, width, height, style, ctx);
    }
};

constexpr float PANEL_ALPHA = 150 / 255.0f;

// One gradient over the width of the video, just above the info panel, except where
// the overlay chat stands on the panel.
class PanelFade : public View {
public:
    float chatFrom = 0, chatTo = 0;  // chat's x range on screen (empty: no chat on the panel)
    void draw(NVGcontext* vg, float x, float y, float width, float height, Style, FrameContext*) override {
        auto band = [&](float from, float to, float alpha) {
            if (to <= from || alpha <= 0) return;
            NVGcolor c = a(nvgRGBAf(0, 0, 0, alpha));
            NVGcolor clear = c;
            clear.a = 0;
            nvgBeginPath(vg);
            nvgRect(vg, from, y, to - from, height);
            nvgFillPaint(vg, nvgLinearGradient(vg, 0, y + height, 0, y, c, clear));
            nvgFill(vg);
        };
        if (chatTo <= chatFrom) {
            band(x, x + width, PANEL_ALPHA);
            return;
        }
        band(x, chatFrom, PANEL_ALPHA);
        band(chatTo, x + width, PANEL_ALPHA);
    }
    View* hitTest(Point) override { return nullptr; }  // touches go to what is below
};

/// The arrows stay inside; only left of its first column they go to `left`.
class FocusTrap : public Box {
public:
    FocusTrap() : Box(Axis::COLUMN) {}
    View* getNextFocus(FocusDirection direction, View*) override { return direction == FocusDirection::LEFT ? left : nullptr; }
    bool closesFocus() const override { return true; }
    View* left = nullptr;
};

/// Takes the finger over the picture; a pointer there brings the controls.
class PictureArea : public Box {
public:
    PictureArea() { setPointing(Pointing::POINTED); }
    bool onPointer(Point) override;
};

/// Invisible focus target used while the controls are hidden.
class Catcher : public Box {
public:
    Catcher() {
        setFocusable(true);
        setHideHighlight(true);
        setPositionType(PositionType::ABSOLUTE);
        setPositionTop(0);
        setPositionLeft(0);
        setWidth(1);
        setHeight(1);
    }
};

/// Big round play / pause button in the middle of the picture.
class PlayCenter : public Box {
public:
    static inline bool fetching = false;  // the stream address is being requested
    /// The reload button's own loading: 1 while the new stream is prepared
    /// (the old one plays), 2 once it opens; the round button shows no ring meanwhile.
    static inline int reloadPhase = 0;
    static inline Time reloadAt = 0;
    /// Set by the player: may take over play / pause (returns true when it did).
    static inline std::function<bool()> onToggle;
    /// Set by the player: a tap while the controls are hidden only shows them (returns true then).
    static inline std::function<bool()> onHiddenTap;
    /// Set by the player: a pointer came over the picture; true while the controls were hidden.
    static inline std::function<bool()> onPointed;
    bool onPointer(Point) override { return !onPointed || !onPointed(); }
    PlayCenter() {
        setFocusable(true);
        setWidth(96);
        setHeight(96);
        setCornerRadius(48);
        setHighlightCornerRadius(52);
        setHideHighlightBackground(true);
        registerClickAction([](View*) {
            if (onHiddenTap && onHiddenTap()) return true;
            if (!onToggle || !onToggle()) MpvPlayer::instance().togglePause();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        float cx = x + w / 2, cy = y + h / 2, s = 24;  // icon 48 px tall (6 mm)
        if ((fetching || MpvPlayer::instance().state() == MpvPlayer::State::Loading) && reloadPhase == 0) {
            // Loading: an arc running round the rim of the button.
            float t = (float)(brls::getCPUTimeUsec() % 1000000) / 1e6f;
            float start = t * 2 * NVG_PI;
            Application::requestFrame();  // keeps turning
            nvgBeginPath(vg);
            nvgArc(vg, cx, cy, w / 2 - 4, start, start + NVG_PI * 0.6f, NVG_CW);
            nvgStrokeColor(vg, a(theme::mediaAccent()));
            nvgStrokeWidth(vg, 5);
            nvgLineCap(vg, NVG_ROUND);
            nvgStroke(vg);
        }
        nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
        nvgBeginPath(vg);
        if (MpvPlayer::instance().state() == MpvPlayer::State::Paused) {
            // Play triangle (slightly right of centre so it looks balanced).
            nvgMoveTo(vg, cx - s * 0.7f, cy - s);
            nvgLineTo(vg, cx + s, cy);
            nvgLineTo(vg, cx - s * 0.7f, cy + s);
            nvgClosePath(vg);
        } else {
            nvgRect(vg, cx - s * 0.8f, cy - s, s * 0.55f, s * 2);
            nvgRect(vg, cx + s * 0.25f, cy - s, s * 0.55f, s * 2);
        }
        nvgFill(vg);
    }
};


/// A box that only holds views: touches on its empty parts go through to what lies
/// under it (the empty space between the play / skip buttons hid the video's tap area).
class PassThroughBox : public Box {
public:
    using Box::Box;
    View* hitTest(Point point) override {
        if (getAlpha() == 0.0f || getVisibility() != Visibility::VISIBLE) return nullptr;
        auto& kids = getChildren();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it)
            if (View* hit = (*it)->hitTest(point)) return hit;
        return nullptr;
    }
};

/// «Статистика відтворення»: a few lines at the top centre of the picture. Draws only;
/// touches go through it (not focusable, so it is never hit).
class StatsPanel : public View {
public:
    StatsPanel() {
        setPositionType(PositionType::ABSOLUTE);
        setWidth(WIDTH);
        setHeight(PAD * 2 + LINE);
    }
    void setLines(std::vector<std::string> text) {
        if (text == lines) return;
        lines = std::move(text);
        Application::requestFrame();
        setHeight(PAD * 2 + LINE * std::max<size_t>(1, lines.size()));
    }
    View* hitTest(Point) override { return nullptr; }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, 10);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 150)));
        nvgFill(vg);
        nvgFontSize(vg, 16);
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(theme::mediaText()));
        for (size_t i = 0; i < lines.size(); i++)
            nvgText(vg, x + 12, y + PAD + LINE * (i + 0.5f), lines[i].c_str(), nullptr);
    }
    static constexpr float WIDTH = 360, PAD = 6, LINE = 22;

private:
    std::vector<std::string> lines;
};

/// «Twitch запізнюється на 8 с» in the picture's lower right corner: the wait is
/// Twitch's, not the console's.
class LateNotice : public View {
public:
    LateNotice() {
        setPositionType(PositionType::ABSOLUTE);
        setHeight(HEIGHT);
        setWidth(0);
        setVisibility(Visibility::GONE);
    }
    View* hitTest(Point) override { return nullptr; }
    void setSeconds(int seconds) {
        if (seconds == shown) return;
        shown = seconds;
        text = tr("player/twitch_late", std::to_string(seconds));
        NVGcontext* vg = Application::getNVGContext();
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, TEXT);
        setWidth(std::ceil(PAD + 2 * DISC + GAP + nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, nullptr) + PAD));
        Application::requestFrame();
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        NVGcolor plate = theme::strip();
        plate.a = hint_strip::plateAlpha();
        const float middle = y + h / 2, cx = x + PAD + DISC;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, 10);
        nvgFillColor(vg, a(plate));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, cx, middle, DISC);
        nvgFillColor(vg, a(theme::caution()));
        nvgFill(vg);
        // The exclamation mark: a stroke and a dot.
        nvgBeginPath(vg);
        nvgRoundedRect(vg, cx - 1.25f, middle - 6.5f, 2.5f, 8, 1.25f);
        nvgCircle(vg, cx, middle + 5, 1.6f);
        nvgFillColor(vg, a(theme::strip()));
        nvgFill(vg);
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, TEXT);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(theme::mediaText()));
        nvgText(vg, x + PAD + 2 * DISC + GAP, middle, text.c_str(), nullptr);
    }
    static constexpr float HEIGHT = 41, EDGE = 14;  // EDGE: to the picture's edge and the panel

private:
    static constexpr float TEXT = 21, PAD = 12, GAP = 10, DISC = 11;
    std::string text;
    int shown = -1;
};

/// That a finger rewinds, for a few seconds after a recording has opened.
class SwipeTip : public View {
public:
    SwipeTip() : text(tr("player/swipe_tip")) {
        setPositionType(PositionType::ABSOLUTE);
        setHeight(LateNotice::HEIGHT);
        setVisibility(Visibility::GONE);
        NVGcontext* vg = Application::getNVGContext();
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, TEXT);
        setWidth(std::ceil(PAD + ARROW + GAP + nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, nullptr) + PAD));
    }
    View* hitTest(Point) override { return nullptr; }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        NVGcolor plate = theme::strip();
        plate.a = std::max(hint_strip::plateAlpha(), READABLE);  // over a white picture too
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, 10);
        nvgFillColor(vg, a(plate));
        nvgFill(vg);
        const float left = x + PAD, right = left + ARROW, middle = y + h / 2;
        nvgBeginPath(vg);
        nvgMoveTo(vg, left + HEAD, middle - HEAD);
        nvgLineTo(vg, left, middle);
        nvgLineTo(vg, left + HEAD, middle + HEAD);
        nvgMoveTo(vg, right - HEAD, middle - HEAD);
        nvgLineTo(vg, right, middle);
        nvgLineTo(vg, right - HEAD, middle + HEAD);
        nvgMoveTo(vg, left, middle);
        nvgLineTo(vg, right, middle);
        nvgStrokeWidth(vg, 2.4f);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStrokeColor(vg, a(theme::mediaText()));
        nvgStroke(vg);
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, TEXT);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(theme::mediaText()));
        nvgText(vg, right + GAP, middle, text.c_str(), nullptr);
    }

private:
    static constexpr float TEXT = 21, PAD = 14, GAP = 12, ARROW = 30, HEAD = 6, READABLE = 0.7f;
    std::string text;
};

/// Small speedometer (latency) drawn in the text colour.
class GaugeIcon : public View {
public:
    explicit GaugeIcon(float size) {
        setWidth(size);
        setHeight(size);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        float cx = x + w / 2, cy = y + h * 0.58f, r = w * 0.42f;
        nvgStrokeColor(vg, a(theme::mediaText()));
        nvgStrokeWidth(vg, 2);
        nvgLineCap(vg, NVG_ROUND);
        nvgBeginPath(vg);
        nvgArc(vg, cx, cy, r, NVG_PI * 0.85f, NVG_PI * 2.15f, NVG_CW);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx, cy);
        nvgLineTo(vg, cx + r * 0.62f, cy - r * 0.55f);
        nvgStroke(vg);
    }
};

/// The circular arrow of the «back» button: open on the left with an L-shaped head at the
/// top (mirrored: «forward»). r: its radius; the head scales with it.
/// Round «back 10 s» / «forward 20 s» button beside play / pause (recordings): a circular
/// arrow (48 px, 6 mm) open on the left (back) or right (forward) with an L-shaped head at
/// the top and the seconds inside.
class SkipButton : public Box {
public:
    bool onPointer(Point) override { return !PlayCenter::onPointed || !PlayCenter::onPointed(); }
    SkipButton(int seconds, std::function<void()> click) : seconds(seconds) {
        setFocusable(true);
        setWidth(84);
        setHeight(84);
        setCornerRadius(42);
        setHighlightCornerRadius(46);
        setHideHighlightBackground(true);
        registerClickAction([click](View*) {
            if (PlayCenter::onHiddenTap && PlayCenter::onHiddenTap()) return true;
            click();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        const float stroke = 4, r = 24 - stroke / 2;
        float cx = x + w / 2, cy = y + h / 2;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, w / 2);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        // Drawn as «back»; «forward» is the same picture mirrored left-right.
        icons::reload(vg, cx, cy, r, stroke, a(nvgRGB(255, 255, 255)), seconds > 0);
        nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
        nvgFontSize(vg, 22);
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgText(vg, cx, cy + 1, std::to_string(std::abs(seconds)).c_str(), nullptr);
    }

private:
    int seconds;
};

inline bool PictureArea::onPointer(Point) {
    if (PlayCenter::onPointed) PlayCenter::onPointed();
    return false;  // nothing to outline
}

/// Seek bar for recordings: the bar with a knob, the time on the left and the rest on
/// the right. A finger drags the knob (the video jumps on release); focused, left /
/// right jump 10 s.

// A bar and time drawn from the playing position. Video frames alone no
// longer draw the interface again, so it asks for a frame when the next second or the
// next pixel of the bar shows.
inline void nextProgressFrame(double pos, double dur, float barW) {
    auto& p = MpvPlayer::instance();
    if (p.state() != MpvPlayer::State::Playing || dur <= 0) return;
    double toSecond = std::ceil(pos + 0.001) - pos;
    double toPixel = barW > 0 ? dur / barW : toSecond;
    double wait = std::clamp(std::min(toSecond, toPixel), 0.016, 1.0);
    Application::requestFrameAt(getCPUTimeUsec() + (Time)(wait * 1e6));
}

// A round button with the «back» button's circular arrow, which turns
// while the stream opens again (the round button in the middle stays as it is).
class ReloadButton : public Box {
public:
    ReloadButton() {
        setFocusable(true);
        setWidth(64);
        setHeight(64);
        setHighlightCornerRadius(36);
        setHideHighlightBackground(true);
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        float cx = x + w / 2, cy = y + h / 2;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, w / 2);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        float turn = 0;
        int& phase = PlayCenter::reloadPhase;
        if (phase) {
            Time since = getCPUTimeUsec() - PlayCenter::reloadAt;
            bool playing = MpvPlayer::instance().state() == MpvPlayer::State::Playing;
            if ((phase == 2 && playing) || since > 20000000) {
                phase = 0;
            } else {
                turn = -(float)(since % 1000000) / 1e6f * 2 * NVG_PI;  // the way the arrow points
                Application::requestFrame();  // a time-based animation asks for its frames
            }
        }
        nvgSave(vg);
        nvgTranslate(vg, cx, cy);
        nvgRotate(vg, turn);
        // As wide as the settings gear (34 px across with its line).
        icons::reload(vg, 0, 0, 15, 4, a(nvgRGB(255, 255, 255)));
        nvgRestore(vg);
    }
};

/// The speed of a recording, in a round button as its neighbours.
class SpeedButton : public Box {
public:
    explicit SpeedButton(std::function<void()> click) {
        setFocusable(true);
        setWidth(64);
        setHeight(64);
        setHighlightCornerRadius(36);
        setHideHighlightBackground(true);
        registerClickAction([click](View*) {
            click();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void setText(const std::string& speed) {
        text = speed;
        Application::requestFrame();
    }
    /// Its window is open.
    void setPressed(bool on) {
        pressed = on;
        Application::requestFrame();
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(pressed ? theme::mediaText() : nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        nvgFontFaceId(vg, Application::getDefaultFont());
        // «0,25×» is wider than «1×»: every one keeps clear of the circle, its lines thinner in proportion.
        float size = 24;
        nvgFontSize(vg, size);
        if (const float wide = nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, nullptr) + 2 * GROWN * size; wide > ROOM) nvgFontSize(vg, size *= ROOM / wide);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(pressed ? theme::background() : theme::mediaText()));
        // As thick as the lines of the icons beside it. The grown letters have their
        // insides as well, so one text is enough.
        nvgFontDilate(vg, GROWN * size * Application::windowScale);
        nvgText(vg, x + w / 2, y + h / 2 + 1, text.c_str(), nullptr);
        nvgFontDilate(vg, 0);
    }

private:
    static constexpr float ROOM = 50;
    static constexpr float GROWN = 0.034f;  // to each side, in sizes of the font: 3.7 px of line at 24
    std::string text;
    bool pressed = false;
};

// Three bars, bright while the statistics are shown.
class StatsButton : public Box {
public:
    explicit StatsButton(std::function<bool()> on) : on(std::move(on)) {
        setFocusable(true);
        setWidth(64);
        setHeight(64);
        setHighlightCornerRadius(36);
        setHideHighlightBackground(true);
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        float cx = x + w / 2, cy = y + h / 2;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, w / 2);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        constexpr float WIDTH = 7, STEP = 12, BOTTOM = 14;
        nvgBeginPath(vg);
        for (int i = -1; i <= 1; i++) {
            float tall = 19 + 8 * i;
            nvgRoundedRect(vg, cx + i * STEP - WIDTH / 2, cy + BOTTOM - tall, WIDTH, tall, 2);
        }
        nvgFillColor(vg, a(on() ? theme::mediaAccent() : nvgRGB(255, 255, 255)));
        nvgFill(vg);
    }

private:
    std::function<bool()> on;
};

/// A finger on the seek bar, from the touch to the release, as one gesture. Two (a tap and a
/// drag) did not agree: when the bar slid away from under the finger the tap failed, and the
/// knob stayed where the finger had been. Whatever breaks the gesture off, holds() is false then.
class SeekTouch : public GestureRecognizer {
public:
    SeekTouch(std::function<void(float)> moved, std::function<void()> released)
        : moved(std::move(moved)), released(std::move(released)) {}

    bool holds() const {
        return state == GestureState::UNSURE || state == GestureState::START || state == GestureState::STAY;
    }

    GestureState recognitionLoop(TouchState touch, MouseState mouse, View*, Sound*) override {
        if (touch.phase == TouchPhase::NONE) {  // a mouse
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
            touch.fingerId = 0;
        }
        if (touch.phase == TouchPhase::START) {
            if (holds() && touch.fingerId != fingerId) return state;  // a second finger
            if (MpvPlayer::instance().duration() <= 0) return state = GestureState::FAILED;  // no place to go to yet
            fingerId = touch.fingerId;
            startX = touch.position.x;
            state = GestureState::UNSURE;
            moved(touch.position.x);
            return state;
        }
        if (!holds() || touch.fingerId != fingerId) return state == GestureState::END ? GestureState::FAILED : state;
        if (touch.phase == TouchPhase::END) {
            state = GestureState::END;
            released();
            return state;
        }
        constexpr float SLIP = 6;  // a finger that stands still trembles by as much
        if (state == GestureState::START) state = GestureState::STAY;
        if (state == GestureState::UNSURE && std::fabs(touch.position.x - startX) > SLIP) state = GestureState::START;
        if (state != GestureState::UNSURE) moved(touch.position.x);
        return state;
    }

private:
    std::function<void(float)> moved;
    std::function<void()> released;
    int fingerId = 0;
    float startX = 0;
};

class SeekBar : public Box {
public:
    std::function<void(double)> onSeek;
    bool remainingOnRight = false;  // "−0:27:35" (stream recording) instead of the length

    SeekBar() {
        setFocusable(true);
        setHeight(40);
        setGrow(1);
        setHighlightCornerRadius(8);
        setHideHighlightBackground(true);
        for (auto button : {BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT}) {
            double step = button == BUTTON_NAV_LEFT ? -10 : 10;
            registerAction("", button, [this, step](View*) {
                auto& p = MpvPlayer::instance();
                if (onSeek && p.duration() > 0) onSeek(std::clamp(p.position() + step, 0.0, p.duration()));
                return true;
            }, true, true);
        }
        finger = new SeekTouch([this](float px) { fingerAt = at(px); }, [this]() { if (onSeek) onSeek(fingerAt); });
        addGestureRecognizer(finger);
    }

    /// A finger holds the knob: nothing may hide the bar meanwhile.
    bool held() const { return finger->holds(); }

    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        auto& p = MpvPlayer::instance();
        double dur = p.duration(), pos = held() ? fingerAt : p.position();
        trackX = x + 8;
        trackW = w - 16;
        nextProgressFrame(pos, dur, trackW);
        float ty = y + 12, t = dur > 0 ? (float)std::clamp(pos / dur, 0.0, 1.0) : 0;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, trackX, ty - 3, trackW, 6, 3);
        nvgFillColor(vg, a(nvgRGBA(255, 255, 255, 64)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, trackX, ty - 3, trackW * t, 6, 3);
        nvgFillColor(vg, a(theme::mediaAccent()));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, trackX + trackW * t, ty, (isFocused() && Application::getInputType() != InputType::TOUCH) || held() ? 11 : 8);
        nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
        nvgFill(vg);
        nvgFontSize(vg, scaledFont(16));
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFillColor(vg, a(theme::mediaText()));
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
        nvgText(vg, trackX, y + h, twitch::formatSeconds(pos).c_str(), nullptr);
        std::string right = remainingOnRight ? "−" + twitch::formatSeconds(dur - pos) : twitch::formatSeconds(dur);
        nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BOTTOM);
        nvgText(vg, trackX + trackW, y + h, right.c_str(), nullptr);
    }

private:
    SeekTouch* finger;  // owned by the view
    double fingerAt = 0;
    float trackX = 0, trackW = 1;
    double at(float px) const {
        double dur = MpvPlayer::instance().duration();
        return dur * std::clamp((px - trackX) / trackW, 0.0f, 1.0f);
    }
};

constexpr float MINI_PROGRESS_H = 34;
constexpr float MINI_LINE_H = 3;  // the progress line itself; the chat stands right on it

/// With the panels hidden during a recording: a thin progress line along the very
/// bottom and the time above it, in the middle of what the bottom chat leaves free.
class MiniProgress : public View {
public:
    MiniProgress() {
        setPositionType(PositionType::ABSOLUTE);
        setPositionLeft(0);
        setPositionRight(0);
        setPositionBottom(0);
        setHeight(MINI_PROGRESS_H);
        setFocusable(false);
    }
    View* hitTest(Point) override { return nullptr; }
    View* bottomChat = nullptr;  // the chat when it stands on the line (set by the player)
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        auto& p = MpvPlayer::instance();
        double dur = p.duration(), pos = p.position();
        if (dur <= 0) return;
        nextProgressFrame(pos, dur, w);
        float t = (float)std::clamp(pos / dur, 0.0, 1.0);
        nvgBeginPath(vg);
        nvgRect(vg, x, y + h - MINI_LINE_H, w, MINI_LINE_H);
        nvgFillColor(vg, a(nvgRGBA(255, 255, 255, 50)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRect(vg, x, y + h - MINI_LINE_H, w * t, MINI_LINE_H);
        nvgFillColor(vg, a(theme::mediaAccent()));
        nvgFill(vg);
        // In the middle of the screen (digits 2.5 mm high); a bottom chat that comes
        // closer than 5 mm pushes it aside, keeping that 5 mm.
        std::string text = twitch::formatSeconds(pos) + " / " + twitch::formatSeconds(dur);
        nvgFontSize(vg, 28);
        nvgFontFaceId(vg, Application::getDefaultFont());
        float bounds[4];
        float tw = nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, bounds);
        constexpr float GAP = 40;
        float left = x + (w - tw) / 2;
        if (bottomChat && bottomChat->getVisibility() == Visibility::VISIBLE) {
            float c0 = bottomChat->getX(), c1 = c0 + bottomChat->getWidth();
            if (c0 <= x + 1) left = std::max(left, c1 + GAP);          // chat on the left
            else left = std::min(left, c0 - GAP - tw);                 // chat on the right
        }
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
        nvgFillColor(vg, a(nvgRGBA(255, 255, 255, 200)));
        nvgText(vg, left, y + h - MINI_LINE_H - 4, text.c_str(), nullptr);
    }
};

}  // namespace twns::player_ui
