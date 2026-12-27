// How fast a recording plays. The button at the top right, where the live stream has
// «rewind», always shows the speed; it opens a window under itself. The rest of the player is in
// player_activity.cpp.
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "player/mpv_player.hpp"
#include "ui/choice_slider.hpp"
#include "ui/player_activity.hpp"
#include "ui/player_speed.hpp"
#include "ui/player_widgets.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <iterator>

namespace twns {

using namespace brls;
using namespace player_ui;

namespace {
constexpr double SPEEDS[] = {0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75, 2, 3, 4};
constexpr int COUNT = std::size(SPEEDS);
constexpr double QUICK[] = {1, 1.25, 1.5, 2, 3};
constexpr float WINDOW_W = 640, EDGE = 20, PAD = 24, GAP = 8;
constexpr float ROUND = 64;  // 8 mm: a finger's size

int indexOf(double speed) { return (int)(std::find(std::begin(SPEEDS), std::end(SPEEDS), speed) - std::begin(SPEEDS)); }

/// 1 → "1", 1.5 → "1,5", 0.25 → "0,25".
std::string number(double speed) {
    const int digits = speed == (int)speed ? 0 : speed * 2 == (int)(speed * 2) ? 1 : 2;
    return digits ? decimal(speed, digits) : std::to_string((int)speed);
}

}  // namespace

/// Round «−» or «+». The arrows on the slider do the same, so it never has the focus.
class SpeedWindow::StepButton : public Box {
public:
    StepButton(bool more, std::function<void()> click) : more(more) {
        setWidth(ROUND);
        setHeight(ROUND);
        setShrink(0);
        setHighlightCornerRadius(ROUND / 2 + 4);
        setHideHighlightBackground(true);
        setPointing(Pointing::POINTED);
        addGestureRecognizer(new TapGestureRecognizer(this, std::move(click)));
    }
    void setEnough(bool on) { enough = on; }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        const float cx = x + w / 2, cy = y + h / 2, arm = 13, thick = 4;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, w / 2);
        nvgFillColor(vg, a(theme::pill()));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, cx - arm, cy - thick / 2, 2 * arm, thick, thick / 2);
        if (more) nvgRoundedRect(vg, cx - thick / 2, cy - arm, thick, 2 * arm, thick / 2);
        nvgFillColor(vg, a(enough ? theme::faint() : theme::text()));
        nvgFill(vg);
    }

private:
    bool more, enough = false;
};

class SpeedWindow::QuickButton : public Box {
public:
    QuickButton(double speed, std::function<void()> click) : speed(speed) {
        setFocusable(true);
        setHeight(ROUND);
        setGrow(1);
        setWidth(0);  // all of them equally wide
        setCornerRadius(ROUND / 2);
        setHighlightCornerRadius(ROUND / 2 + 4);
        setHideHighlightBackground(true);
        setJustifyContent(JustifyContent::CENTER);
        setAlignItems(AlignItems::CENTER);
        addView(makeLabel(number(speed), 22, theme::text()));
        registerClickAction([click = std::move(click)](View*) {
            click();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    const double speed;
};

SpeedWindow::SpeedWindow(double speed, int opacity, std::function<void(double)> chosen, std::function<void()> close) : chosen(std::move(chosen)), at(indexOf(speed)) {
    setPositionType(PositionType::ABSOLUTE);
    setPositionTop(0);
    setPositionLeft(0);
    setWidth(1280);
    setHeight(720);
    setHideClickAnimation(true);
    setPointing(Pointing::NOT_POINTED);
    addGestureRecognizer(new TapGestureRecognizer(this, close));
    registerAction(tr("common/back"), BUTTON_B, [close](View*) {
        close();
        return true;
    });

    window = vbox();
    window->setPositionType(PositionType::ABSOLUTE);
    window->setPositionTop(TOP);
    window->setPadding(PAD - 6, PAD, PAD, PAD);
    window->setCornerRadius(20);
    window->setBackgroundColor(nvgRGBAf(0.06f, 0.06f, 0.08f, std::clamp(opacity, 0, 100) / 100.0f));  // as the chat over the video
    window->setFocusByPlace(true);
    window->setPointing(Pointing::NOT_POINTED);
    window->setHideClickAnimation(true);
    window->addGestureRecognizer(new TapGestureRecognizer(window, []() {}));  // between the buttons: nothing
    addView(window);

    value = makeLabel("", 36, theme::text());
    value->setHorizontalAlign(HorizontalAlign::CENTER);
    window->addView(value);

    auto* row = hbox();
    row->setAlignItems(AlignItems::CENTER);
    row->setMarginTop(18);
    less = new StepButton(false, [this]() { slider->set(at - 1); });
    more = new StepButton(true, [this]() { slider->set(at + 1); });
    slider = new ChoiceSlider(COUNT, at, [this](int index) { choose(index); });
    slider->onVideo = true;
    slider->setGrow(1);
    slider->setMargins(0, 14, 0, 14);
    row->addView(less);
    row->addView(slider);
    row->addView(more);
    window->addView(row);

    auto* line = hbox();
    line->setMarginTop(28);
    for (double speed : QUICK) {
        auto* button = new QuickButton(speed, [this, speed]() { slider->set(indexOf(speed)); });
        if (!quick.empty()) button->setMarginLeft(GAP);
        quick.push_back(button);
        line->addView(button);
    }
    window->addView(line);
    show();
}

void SpeedWindow::place(float left, float right) {
    const float width = std::min(WINDOW_W, right - left - 2 * EDGE);
    window->setWidth(width);
    window->setPositionLeft(right - EDGE - width);
}

float SpeedWindow::bottom() const { return TOP + window->getHeight(); }

View* SpeedWindow::firstFocus() const {
    for (auto* b : quick)
        if (indexOf(b->speed) == at) return b;
    return slider;
}

void SpeedWindow::choose(int index) {
    at = index;
    show();
    chosen(SPEEDS[index]);
}

void SpeedWindow::show() {
    value->setText(tr("player/speed", number(SPEEDS[at])));
    less->setEnough(at == 0);
    more->setEnough(at == COUNT - 1);
    for (auto* b : quick) b->setBackgroundColor(indexOf(b->speed) == at ? theme::accent() : theme::pill());
    Application::requestFrame();
}

bool PlayerActivity::isRecording() const { return !request.live || rewinding; }

// The video that was just opened plays at 1; so does a live stream, but for catching up.
void PlayerActivity::keepRecordingSpeed() {
    auto& p = MpvPlayer::instance();
    if (isRecording() && !p.playsLive()) p.setSpeed(recordingSpeed);
}

void PlayerActivity::setRecordingSpeed(double speed) {
    if (speed != recordingSpeed) brls::Logger::info("player: a recording at speed {:.2f}", speed);
    recordingSpeed = speed;
    speedButton->setText(tr("player/speed", number(speed)));
    keepRecordingSpeed();
}

void PlayerActivity::showSpeedButton(bool show) {
    if (!show) closeSpeed();
    const bool hadFocus = Application::getCurrentFocus() == speedButton;
    speedButton->setVisibility(show ? Visibility::VISIBLE : Visibility::GONE);
    speedButton->setFocusable(show);  // hidden views must not take the focus
    if (hadFocus && !show) Application::giveFocus(playButton);
}

void PlayerActivity::openSpeed() {
    if (speedWindow || settingsList || keyboard) return;
    std::weak_ptr<bool> weak = alive;
    // After this press: the window goes away with the view that was pressed.
    auto close = [this, weak]() {
        brls::sync([this, weak]() {
            if (weak.lock()) closeSpeed();
        });
    };
    speedWindow = new SpeedWindow(recordingSpeed, Settings::instance().get<int>(key::CHAT_OPACITY, 40), [this](double speed) { setRecordingSpeed(speed); }, close);
    placeSpeed();
    root->addView(speedWindow);
    updateOverlayExtras();
    speedButton->setPressed(true);
    // A tap on the button gives it the focus after this handler.
    brls::sync([this, weak]() {
        if (weak.lock() && speedWindow) Application::giveFocus(speedWindow->firstFocus());
    });
}

void PlayerActivity::placeSpeed() {
    if (speedWindow) speedWindow->place(video->getMarginLeft(), 1280 - video->getMarginRight());
}

void PlayerActivity::closeSpeed() {
    if (!speedWindow) return;
    SpeedWindow* closing = speedWindow;
    speedWindow = nullptr;
    speedButton->setPressed(false);
    View* inside = Application::getCurrentFocus();
    while (inside && inside != closing) inside = inside->getParent();
    if (inside) Application::giveFocus(speedButton);
    root->removeView(closing);
    updateOverlayExtras();
    bumpOverlayTimer();
}

}  // namespace twns
