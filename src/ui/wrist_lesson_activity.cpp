#include "ui/wrist_lesson_activity.hpp"

#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "core/wrist_lesson.hpp"
#include "ui/fetch.hpp"
#include "ui/motion_cursor.hpp"
#include "ui/sketch.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace twns {

using namespace brls;

namespace {

constexpr float W = 1280, H = 720, SIDE = 72;
constexpr float PICTURE_X = 900, PICTURE_Y = 330;  // the middle of the drawn Joy-Con
constexpr float TEXT_W = 520;
constexpr float RAISED = 40;  // degrees in the picture of the second step
constexpr float CARD_W = 400, CARD_H = 440, CARD_TOP = 172, CARD_LEFT = 226, CARD_APART = 428;
constexpr float FRONT_W = 86, FRONT_H = 230, FRONT_TOP = 26;
constexpr float BUTTON_H = 48, BUTTON_SIDE = 28, BUTTON_APART = 14;
constexpr float CARD_BUTTON_SIDE = 17, CARD_BUTTON_APART = 10;  // two of them have to fit into a card
constexpr float COUNT_FROM = 3;        // s, as in the recording of movements (ui/motion_recorder)
constexpr Time SAME_TOUCH = 300000;    // the one that pressed «Почати» ends here too
constexpr Time LOOK_AGAIN = 500000;  // for a Joy-Con that comes off the console

/// The Joy-Con to twist with a ring round it, and how much of it is done: beside the words.
class Picture : public View {
public:
    bool left = false;
    float raised = 0, part = 0;
    bool ring = true, bar = false;
    std::string press;  // how to start the movement; empty: nothing to start
    int count = 0;      // 3, 2, 1 before it

    void draw(NVGcontext* vg, float, float, float, float, Style, FrameContext*) override {
        nvgSave(vg);
        nvgGlobalAlpha(vg, getAlpha());
        nvgSave(vg);
        nvgTranslate(vg, PICTURE_X, PICTURE_Y);
        // The side away from the rail: the left one's nose is on the left, so all but its picture is mirrored.
        nvgRotate(vg, nvgDegToRad(left ? raised : -raised));
        const float way = left ? -1 : 1;
        nvgScale(vg, way, 1);
        if (ring) half(vg, -58, 58, 7, 0.35f);  // the far side, behind the body
        nvgScale(vg, way, 1);
        icons.draw(vg, left ? "joycon_side_left" : "joycon_side_right", 0, 0, BODY_W, BODY_H);
        nvgScale(vg, way, 1);
        if (ring) {
            half(vg, FRONT_FROM, FRONT_TO, 9, 1);
            head(vg, FRONT_FROM, -1);
            head(vg, FRONT_TO, 1);
        }
        nvgRestore(vg);
        if (bar) progress(vg);
        if (!press.empty()) sketch::paragraph(vg, press, PICTURE_X - PRESS_W / 2, PRESS_Y, PRESS_W, 24, theme::text(), NVG_ALIGN_CENTER);
        if (count > 0) sketch::line(vg, std::to_string(count), PICTURE_X, COUNT_Y, 64, theme::accentLight(), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgRestore(vg);
    }

private:
    static constexpr float BODY_W = 438, BODY_H = 132;
    static constexpr float PRESS_W = 480, PRESS_Y = 494, COUNT_Y = 520;
    static constexpr float RING_X = -88, RING_Y = -2, RX = 36, RY = 86;  // from the middle of the body
    static constexpr float FRONT_FROM = 74, FRONT_TO = 286;              // degrees, against the clock from the right
    sketch::Icons icons;

    static Point at(float degrees) {
        const float t = nvgDegToRad(degrees);
        return Point(RING_X + RX * std::cos(t), RING_Y - RY * std::sin(t));
    }

    static void half(NVGcontext* vg, float from, float to, float width, float strength) {
        constexpr int PARTS = 40;
        nvgBeginPath(vg);
        for (int i = 0; i <= PARTS; i++) {
            const Point p = at(from + (to - from) * i / PARTS);
            i ? nvgLineTo(vg, p.x, p.y) : nvgMoveTo(vg, p.x, p.y);
        }
        nvgStrokeColor(vg, nvgTransRGBAf(theme::accentLight(), strength));
        nvgStrokeWidth(vg, width);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStroke(vg);
    }

    /// The point at an end of the ring; `way`: 1 when it goes on against the clock.
    static void head(NVGcontext* vg, float degrees, float way) {
        constexpr float LONG = 24, WIDE = 15;
        const Point p = at(degrees);
        const float t = nvgDegToRad(degrees);
        float dx = -RX * std::sin(t) * way, dy = -RY * std::cos(t) * way;
        const float n = std::hypot(dx, dy);
        dx /= n, dy /= n;
        nvgBeginPath(vg);
        nvgMoveTo(vg, p.x + dx * LONG, p.y + dy * LONG);
        nvgLineTo(vg, p.x - dy * WIDE, p.y + dx * WIDE);
        nvgLineTo(vg, p.x + dy * WIDE, p.y - dx * WIDE);
        nvgClosePath(vg);
        sketch::fill(vg, theme::accentLight());
        nvgStrokeWidth(vg, 3);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStrokeColor(vg, theme::accentLight());
        nvgStroke(vg);
    }

    void progress(NVGcontext* vg) {
        constexpr float LONG = 400, THICK = 10, TOP = PICTURE_Y + 170;
        for (float w : {LONG, std::max(THICK, LONG * part)}) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, PICTURE_X - LONG / 2, TOP, w, THICK, THICK / 2);
            sketch::fill(vg, w == LONG && part < 1 ? theme::track() : theme::accent());
        }
    }
};

PillButton* roundButton(const std::string& text, bool primary, std::function<void()> pressed, float side = BUTTON_SIDE) {
    auto* button = new PillButton(text, primary);
    button->setHeight(BUTTON_H);
    button->setPadding(0, side, 0, side);
    button->setCornerRadius(BUTTON_H / 2);
    button->setHighlightCornerRadius(BUTTON_H / 2 + 2);
    button->onClick(std::move(pressed));
    return button;
}

/// One Joy-Con on the first screen: is it taught, teach it, delete the lesson.
class HandCard : public Box {
public:
    HandCard(bool left, std::function<void(bool)> teach, std::function<void(bool)> forget) : Box(Axis::COLUMN), left(left) {
        setPositionType(PositionType::ABSOLUTE);
        setPositionTop(CARD_TOP);
        setPositionLeft(CARD_LEFT + (left ? 0 : CARD_APART));
        setWidth(CARD_W);
        setHeight(CARD_H);
        setCornerRadius(12);
        setBackgroundColor(theme::surface());
        setAlignItems(AlignItems::CENTER);
        auto* front = new Image();
        front->setImageFromRes(left ? "icons/joycon_front_left.png" : "icons/joycon_front_right.png");
        front->setWidth(FRONT_W);
        front->setHeight(FRONT_H);
        front->setMarginTop(FRONT_TOP);
        front->setMarginBottom(6);
        addView(front);
        addView(makeLabel(tr(left ? "lesson/left" : "lesson/right"), 26, theme::text()));
        status = makeLabel(" ", 22, theme::muted());
        status->setMarginTop(14);
        addView(status);
        auto* buttons = hbox();
        buttons->setMarginTop(18);
        main = roundButton(" ", true, [left, teach]() { teach(left); }, CARD_BUTTON_SIDE);
        buttons->addView(main);
        remove = roundButton(tr("lesson/delete"), false, [left, forget]() { forget(left); }, CARD_BUTTON_SIDE);
        remove->setTextColor(theme::danger());
        remove->setMarginLeft(CARD_BUTTON_APART);
        buttons->addView(remove);
        addView(buttons);
        refresh();
    }

    void refresh() {
        const bool taught = motion_cursor::taught(left);
        status->setText(tr(taught ? "lesson/taught" : "lesson/not_taught"));
        status->setTextColor(taught ? theme::accentLight() : theme::muted());
        main->setText(tr(taught ? "lesson/teach_again" : "lesson/teach"));
        remove->setVisibility(taught ? Visibility::VISIBLE : Visibility::GONE);
    }

    View* button() const { return main; }

private:
    bool left;
    Label* status;
    PillButton *main, *remove;
};

class LessonView : public Box {
public:
    explicit LessonView(std::function<void()> leave) : Box(Axis::COLUMN), leave(std::move(leave)) {
        setWidth(W);
        setHeight(H);
        setBackgroundColor(theme::background());
        // It has the focus during a step and takes a tap anywhere, as the recording's screen.
        setHideHighlight(true);
        setHideClickAnimation(true);
        setPointing(Pointing::NOT_POINTED);
        choice = whole();
        addChoice();
        addView(choice);
        lesson = whole();
        addLesson();
        addView(lesson);
        registerAction(tr("common/back"), BUTTON_B, [this](View*) {
            back();
            return true;
        }, false, false, SOUND_BACK);
        registerAction("", BUTTON_A, [this](View*) {
            ready();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this, [this]() { ready(); }));
        choose(motion_cursor::taught(false) && !motion_cursor::taught(true));
    }

    ~LessonView() override {
        motion_cursor::teach(nullptr, nullptr);
        *alive = false;
    }

    View* getDefaultFocus() override { return firstFocus(); }

    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        if (inStep()) {
            follow();
            // The bar goes with the hand, the countdown with the time.
            if (stage == Stage::Read) Application::requestFrameAt(getCPUTimeUsec() + LOOK_AGAIN);
            else Application::requestFrame();
        } else if (stage == Stage::Ready) {
            // Only a change is put off: every such task asks for a new frame.
            const std::string words = motion_cursor::sees(left) ? "" : tr("lesson/take_off");
            if (words != hintShown)
                later([this, words]() {
                    if (stage == Stage::Ready) say(words);
                });
            Application::requestFrameAt(getCPUTimeUsec() + LOOK_AGAIN);
        }
        Box::draw(vg, x, y, w, h, style, ctx);
    }

private:
    /// Every step: the person reads and takes the pose, a countdown, the twisting.
    enum class Stage { Choose, Ready, Read, Count, Turning, Learned, Failed };
    bool inStep() const { return stage == Stage::Read || stage == Stage::Count || stage == Stage::Turning; }

    std::function<void()> leave;
    AliveToken alive = makeAlive();
    Box *choice, *lesson, *buttons;
    CloseCross* cross;  // during a step instead of the buttons
    Time since = 0;     // the stage
    HandCard* cards[2];  // [left]
    Picture* picture;
    Label *place, *title, *text, *hint;
    PillButton *main, *close;
    WristLesson measured;
    Stage stage = Stage::Choose;
    bool left = false;  // the hand that learns
    int stepShown = -1;
    std::string hintShown;
    bool leaving = false, finishing = false;

    static Box* whole() {
        auto* page = new Box(Axis::COLUMN);
        page->setPositionType(PositionType::ABSOLUTE);
        page->setPositionTop(0);
        page->setPositionLeft(0);
        page->setWidth(W);
        page->setHeight(H);
        return page;
    }

    void addChoice() {
        auto* name = makeLabel(tr("lesson/title"), 34, theme::text());
        auto* about = makeLabel(tr("lesson/choose"), 22, theme::muted());
        name->setPositionTop(48);
        about->setPositionTop(108);
        for (Label* l : {name, about}) {
            l->setPositionType(PositionType::ABSOLUTE);
            l->setPositionLeft(SIDE);
            choice->addView(l);
        }
        for (bool hand : {true, false}) {
            cards[hand] = new HandCard(hand, [this](bool hand) { later([this, hand]() { prepare(hand); }); }, [this](bool hand) { askToForget(hand); });
            choice->addView(cards[hand]);
        }
        choice->addView(corner());
    }

    CloseCross* corner() {
        auto* out = new CloseCross([this]() { back(); });
        out->setPositionType(PositionType::ABSOLUTE);
        out->setPositionTop(34);
        out->setPositionRight(SIDE - 20);
        return out;
    }

    void addLesson() {
        picture = new Picture();
        picture->setPositionType(PositionType::ABSOLUTE);
        picture->setWidth(W);
        picture->setHeight(H);
        lesson->addView(picture);
        auto* words = vbox();
        words->setPositionType(PositionType::ABSOLUTE);
        words->setPositionLeft(SIDE);
        words->setPositionTop(0);
        words->setWidth(TEXT_W);
        words->setHeight(H);
        words->setJustifyContent(JustifyContent::CENTER);
        words->setAlignItems(AlignItems::FLEX_START);
        place = makeLabel(" ", 20, theme::muted());
        place->setMarginBottom(10);
        title = makeLabel(" ", 34, theme::text(), false);
        title->setMarginBottom(20);
        text = makeLabel(" ", 22, theme::text(), false);
        text->setLineHeight(1.35f);
        text->setMarginBottom(20);
        // As high as its longest text: the words above it stay where they are.
        hint = makeLabel(" ", 22, theme::accentLight(), false);
        hint->setLineHeight(1.35f);
        hint->setHeight(64);
        for (Label* l : {place, title, text, hint}) {
            l->setWidth(TEXT_W);
            l->setShrink(0);
            words->addView(l);
        }
        buttons = hbox();
        buttons->setMarginTop(14);
        main = roundButton(" ", true, [this]() { later([this]() { pressed(); }); });
        buttons->addView(main);
        close = roundButton(tr("lesson/cancel"), false, [this]() { stage == Stage::Learned ? end() : back(); });
        buttons->addView(close);
        words->addView(buttons);
        lesson->addView(words);
        cross = corner();
        lesson->addView(cross);
    }

    View* firstFocus() {
        if (stage == Stage::Choose) return cards[left]->button();
        if (inStep()) return this;
        return main->getVisibility() == Visibility::VISIBLE ? main : close;
    }

    // Not from inside a press or the drawing: labels, the focus and the strip of hints change.
    void later(std::function<void()> work) {
        brls::sync([this, work = std::move(work), token = std::weak_ptr<bool>(alive)]() {
            if (!token.expired() && !leaving) work();
        });
    }

    void show(Stage next) {
        stage = next;
        since = getCPUTimeUsec();
        const bool choosing = stage == Stage::Choose;
        setActionAvailable(BUTTON_A, inStep());
        buttons->setVisibility(inStep() ? Visibility::INVISIBLE : Visibility::VISIBLE);
        cross->setVisibility(inStep() ? Visibility::VISIBLE : Visibility::GONE);
        picture->bar = stage == Stage::Turning;
        picture->count = stage == Stage::Count ? (int)COUNT_FROM : 0;
        if (stage != Stage::Read) picture->press.clear();
        choice->setVisibility(choosing ? Visibility::VISIBLE : Visibility::GONE);
        lesson->setVisibility(choosing ? Visibility::GONE : Visibility::VISIBLE);
        Application::giveFocus(firstFocus());
        Application::requestFrame();
    }

    void setButtons(const std::string& first, const std::string& second) {
        main->setVisibility(first.empty() ? Visibility::GONE : Visibility::VISIBLE);
        if (!first.empty()) main->setText(first);
        close->setMarginLeft(first.empty() ? 0 : BUTTON_APART);
        close->setText(second);
    }

    std::string hand() const { return tr(left ? "lesson/left" : "lesson/right"); }

    void choose(bool hand) {
        motion_cursor::teach(nullptr, nullptr);
        left = hand;
        for (auto* card : cards) card->refresh();
        show(Stage::Choose);
    }

    void askToForget(bool hand) {
        auto* alert = new Alert(tr("lesson/delete_title"), tr(hand ? "lesson/delete_left" : "lesson/delete_right"), 560);
        alert->addAction(tr("lesson/delete"), [this, hand, token = std::weak_ptr<bool>(alive)]() {
            if (token.expired()) return;
            motion_cursor::forgetWrist(hand);
            choose(hand);
        }, true);
        alert->focusCancel();
        alert->open();
    }

    // Nothing is measured before «Почати».
    void prepare(bool hand) {
        left = hand;
        place->setText(this->hand());
        title->setText(tr("lesson/ready"));
        text->setText(tr(left ? "lesson/ready_left" : "lesson/ready_right"));
        say("");
        picture->left = left;
        picture->raised = 0;
        picture->ring = true;
        setButtons(tr("lesson/start"), tr("lesson/cancel"));
        show(Stage::Ready);
    }

    void start() {
        finishing = false;
        measured = {};
        motion_cursor::teach(left ? nullptr : &measured, left ? &measured : nullptr);
        picture->ring = true;
        showStep();
    }

    /// A step is read about first; A, ZR or a tap anywhere starts its countdown.
    void showStep() {
        const int step = stepShown = measured.step();
        say("");
        place->setText(tr("lesson/step", hand(), std::to_string(step + 1), std::to_string(WristLesson::STEPS)));
        title->setText(tr(step == 0 ? "lesson/level" : "lesson/raised"));
        text->setText(tr(step == 0 ? "lesson/level_text" : "lesson/raised_text"));
        picture->part = 0;
        picture->raised = step == 0 ? 0 : RAISED;
        picture->press = buttonsOf(left, tr("lesson/press"));
        show(Stage::Read);
    }

    void ready() {
        if (stage != Stage::Read || leaving || getCPUTimeUsec() - since < SAME_TOUCH || !motion_cursor::sees(left)) return;
        later([this]() {
            if (stage == Stage::Read) show(Stage::Count);
        });
    }

    void say(const std::string& words) {
        if (words == hintShown) return;
        hintShown = words;
        hint->setText(words.empty() ? " " : words);
    }

    // Once a frame. Labels change outside the drawing.
    void follow() {
        if (leaving) return;
        if (stage == Stage::Count) {
            const float left = COUNT_FROM - (getCPUTimeUsec() - since) / 1e6f;
            picture->count = std::max(1, (int)std::ceil(left));
            if (left > 0) return;
            later([this]() {
                if (stage != Stage::Count) return;
                measured.begin();
                show(Stage::Turning);
            });
            return;
        }
        if (stage == Stage::Turning) picture->part = measured.step() == stepShown ? measured.part() : 1;
        const char* words = !motion_cursor::sees(left)                      ? "lesson/take_off"
                            : measured.hint() == WristLesson::Hint::Twist ? "lesson/hint_twist"
                            : measured.hint() == WristLesson::Hint::Raise ? "lesson/hint_raise"
                            : measured.hint() == WristLesson::Hint::Lower ? "lesson/hint_lower"
                                                                           : "";
        const std::string now = *words ? tr(words) : "";
        if (now == hintShown && measured.step() == stepShown) return;
        later([this, now]() {
            if (stage != Stage::Turning && stage != Stage::Read) return;
            say(now);
            if (measured.done()) finish();
            else if (measured.step() != stepShown) showStep();
        });
    }

    void finish() {
        if (finishing) return;
        finishing = true;
        motion_cursor::teach(nullptr, nullptr);
        const auto axis = measured.axis();
        if (axis) motion_cursor::setWrist(left, *axis);
        say("");
        place->setText(hand());
        title->setText(tr(axis ? "lesson/done" : "lesson/failed"));
        text->setText(tr(!axis ? "lesson/failed_text" : left ? "lesson/done_left" : "lesson/done_right"));
        picture->part = 1;
        picture->ring = !axis;
        const bool other = axis && !motion_cursor::taught(!left);  // offered only once
        setButtons(!axis ? tr("lesson/again") : other ? tr(left ? "lesson/teach_right" : "lesson/teach_left") : "", tr(axis ? "lesson/finish" : "lesson/cancel"));
        show(axis ? Stage::Learned : Stage::Failed);
    }

    void pressed() {
        if (stage == Stage::Learned) prepare(!left);
        else if (stage == Stage::Ready || stage == Stage::Failed) start();
    }

    /// From a lesson to the choice of a Joy-Con, from there out.
    void back() {
        if (stage == Stage::Choose) return end();
        later([this]() {
            if (stage != Stage::Choose) choose(left);
        });
    }

    void end() {
        if (leaving) return;  // a second press before the next screen
        leaving = true;
        motion_cursor::teach(nullptr, nullptr);
        brls::sync(leave);
    }
};

}  // namespace

View* WristLessonActivity::createContentView() { return new LessonView(leave); }

}  // namespace twns
