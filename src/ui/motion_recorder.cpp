#include "ui/motion_recorder.hpp"

#include "core/app_place.hpp"
#include "core/github.hpp"
#include "core/i18n.hpp"
#include "core/log.hpp"
#include "core/motion_record.hpp"
#include "ui/fetch.hpp"
#include "ui/motion_cursor.hpp"
#include "ui/sketch.hpp"
#include "ui/theme.hpp"
#include "ui/updates.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <vector>

namespace twns {

using namespace brls;

namespace {

constexpr float W = 1280, H = 720;
constexpr float SIDE = 48, TEXT_X = 560;       // the instructions stand right of the picture
constexpr float PICTURE_X = 56, PICTURE_Y = 150, PICTURE_W = 420, PICTURE_H = 430;
constexpr float TARGET_X = 640, TARGET_Y = 360, TARGET_R = 34;  // the pointer starts in it

enum class Arrow { None, Down, Up, Left, Right, Both, Sideways, Twist, Clockwise, Counterclockwise };

/// A part of a step: what the person does now.
struct Part {
    const char* key;  // motion_record/<key>
    float seconds;
    Arrow arrow = Arrow::None;
    int pose = -1;  // degrees of the nose above the table, drawn from the side
    /// motion_record/<ready>: what to do first. The person reads it as long as needed and starts
    /// the part; without it the part follows the last one at once.
    const char* ready = nullptr;
};

struct Step {
    const char* key;  // motion_record/<key>, its lines <key>_1, <key>_2, <key>_3
    bool inHand;
    std::vector<Part> parts;
};

std::vector<Part> thrice(Part go) {
    std::vector<Part> out;
    go.ready = "as_always";
    for (int i = 0; i < 3; i++) out.insert(out.end(), {go, {"stop", 3}});
    return out;
}

const std::vector<Step>& steps() {
    static const std::vector<Step> all = {
        {"table", false, {{"do_not_touch", 10, Arrow::None, -1, "lay_both"}}},
        {"hold", true, {{"hold_still", 10, Arrow::None, -1, "as_always"}}},
        {"slow", true, thrice({"slowly_down", 2, Arrow::Down})},
        {"fast", true, thrice({"fast_down", 1, Arrow::Down})},
        {"aside", true, thrice({"fast_left", 1, Arrow::Left})},
        // A sum of small turns did not come back to where a circle began.
        {"circles", true, {{"circles_right", 8, Arrow::Clockwise, -1, "as_always"}, {"stop", 3},
                           {"circles_left", 8, Arrow::Counterclockwise, -1, "as_always"}, {"stop", 3}}},
        {"poses", true, {{"twist", 4, Arrow::Twist, 0, "pose_level"}, {"nose", 4, Arrow::Sideways, 0, "pose_level"},
                         {"twist", 4, Arrow::Twist, 45, "pose_slanted"}, {"nose", 4, Arrow::Sideways, 45, "pose_slanted"},
                         {"twist", 4, Arrow::Twist, 90, "pose_upright"}, {"nose", 4, Arrow::Sideways, 90, "pose_upright"}}},
        {"push", false, {{"do_not_touch", 4, Arrow::None, -1, "lay_one"}, {"push_now", 5, Arrow::Both, -1, "take_hold"}, {"hands_off", 5}}},
    };
    return all;
}

/// Before a part the person reads, then a countdown gives the hand time to calm down.
enum class Phase { Read, Count, Move };
constexpr float COUNT_FROM = 3;

constexpr int FIRST_WITH_HAND = 1;  // the first step is for both: not repeated for the other hand

/// Everything drawn: the two Joy-Cons with what to do with each, and the words of a part.
class Picture : public View {
public:
    bool leftHand = false;
    int step = 0;
    const Part* part = nullptr;  // nullptr: the instructions are shown beside it
    const Part* next = nullptr;
    Phase phase = Phase::Read;
    bool first = false;         // no part of the step is done yet
    float left = 0;             // s of the part or the countdown
    float done = 0;             // 0..1 of the step

    void draw(NVGcontext* vg, float, float, float, float, Style, FrameContext*) override {
        nvgSave(vg);
        nvgGlobalAlpha(vg, getAlpha());
        joyCons(vg);
        if (part) words(vg);
        nvgRestore(vg);
    }

private:
    static constexpr int MIDDLE = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE;

    void joyCons(NVGcontext* vg) {
        const Step& s = steps()[step];
        const bool together = std::string(s.key) == "table";
        for (bool isLeft : {true, false}) {
            const float middle = PICTURE_X + PICTURE_W * (isLeft ? 0.25f : 0.75f);
            const bool main = together || isLeft == leftHand, held = main && s.inHand;
            const float w = 84, h = 256, bottom = PICTURE_Y + 330;
            // The one in the hand is lifted above the table.
            const float x = middle - w / 2, y = bottom - h - (held ? 44 : 0);
            sketch::line(vg, tr(isLeft ? "motion_record/left" : "motion_record/right"), middle, PICTURE_Y - 18, 22, main ? theme::text() : theme::muted(), MIDDLE);
            nvgSave(vg);
            if (!main) nvgGlobalAlpha(vg, getAlpha() * 0.4f);
            sketch::joyCon(vg, x, y, w, h, isLeft);
            nvgBeginPath(vg);
            nvgCircle(vg, middle, y + (isLeft ? 70 : 156), 20);
            const float cross = y + (isLeft ? 156 : 70);
            for (auto [dx, dy] : {std::pair{0, -22}, {22, 0}, {0, 22}, {-22, 0}}) nvgCircle(vg, middle + dx, cross + dy, 10);
            sketch::fill(vg, nvgRGB(30, 30, 36));
            nvgRestore(vg);
            nvgBeginPath(vg);
            nvgRoundedRect(vg, middle - 88, bottom + 8, 176, 4, 2);
            sketch::fill(vg, theme::track());
            const bool seen = motion_cursor::sees(isLeft);
            const char* what = !seen ? "motion_record/not_seen" : held ? "motion_record/in_hand" : main ? "motion_record/on_table" : "motion_record/leave_alone";
            sketch::paragraph(vg, tr(what), middle - 100, bottom + 26, 200, 19, seen ? (main ? theme::text() : theme::muted()) : nvgRGB(255, 120, 110),
                              NVG_ALIGN_CENTER);
        }
    }

    void words(NVGcontext* vg) {
        const float x = TEXT_X, w = W - SIDE - TEXT_X, middle = x + w / 2;
        // What to do before it, then the movement itself, large; both stay where they are
        // while the part goes on.
        if (phase == Phase::Read) {
            const std::string ready = tr(std::string("motion_record/") + part->ready, side());
            sketch::paragraph(vg, first ? ready : tr("motion_record/good", ready), x, 112, w, 24, theme::text(), NVG_ALIGN_CENTER);
        } else if (phase == Phase::Count) {
            sketch::line(vg, tr("motion_record/ready"), middle, 128, 24, theme::muted(), MIDDLE);
        }
        sketch::line(vg, tr(std::string("motion_record/") + part->key, side()), middle, 206, 44, theme::text(), MIDDLE);
        if (next) sketch::line(vg, tr("motion_record/next", tr(std::string("motion_record/") + next->key, side())), middle, 256, 22, theme::muted(), MIDDLE);
        if (steps()[step].inHand && part->pose < 0) {
            nvgBeginPath(vg);
            nvgCircle(vg, TARGET_X, TARGET_Y, TARGET_R);
            nvgStrokeColor(vg, theme::accentLight());
            nvgStrokeWidth(vg, 3);
            nvgStroke(vg);
        }
        if (part->pose >= 0) {
            sketch::joyConFromSide(vg, middle, 372, part->pose, leftHand, part->arrow == Arrow::Twist);
            if (part->arrow == Arrow::Sideways) arrow(vg, middle, 372);
        }
        else arrow(vg, middle, 372);
        if (phase == Phase::Read) sketch::paragraph(vg, tr("motion_record/press"), x, 494, w, 24, theme::text(), NVG_ALIGN_CENTER);
        else sketch::line(vg, std::to_string((int)std::ceil(left)), middle, 520, 64, phase == Phase::Count ? theme::accentLight() : theme::text(), MIDDLE);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, 590, w, 6, 3);
        sketch::fill(vg, theme::track());
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, 590, std::max(6.0f, w * done), 6, 3);
        sketch::fill(vg, theme::accent());
    }

    std::string side() const { return tr(leftHand ? "motion_record/left_one" : "motion_record/right_one"); }

    void arrow(NVGcontext* vg, float cx, float cy) {
        const Arrow a = part->arrow;
        if (a == Arrow::None) return;
        if (a == Arrow::Clockwise || a == Arrow::Counterclockwise) return ring(vg, cx, cy, a == Arrow::Clockwise ? 1 : -1);
        const float dx = a == Arrow::Left ? -1 : a == Arrow::Right || a == Arrow::Sideways ? 1 : 0, dy = a == Arrow::Up || a == Arrow::Both ? -1 : a == Arrow::Down ? 1 : 0;
        constexpr float LONG = 58, HEAD = 26;
        nvgBeginPath(vg);
        auto half = [&](float ux, float uy) {
            const float tx = cx + ux * LONG, ty = cy + uy * LONG;
            nvgMoveTo(vg, cx - ux * LONG, cy - uy * LONG);
            nvgLineTo(vg, tx, ty);
            nvgMoveTo(vg, tx - ux * HEAD - uy * HEAD, ty - uy * HEAD + ux * HEAD);
            nvgLineTo(vg, tx, ty);
            nvgLineTo(vg, tx - ux * HEAD + uy * HEAD, ty - uy * HEAD - ux * HEAD);
        };
        half(dx, dy);
        if (a == Arrow::Both || a == Arrow::Sideways) half(-dx, -dy);
        sketch::arrowLine(vg, 9);
    }

    /// A circle with a gap at the top and a point at its end; `way`: 1 clockwise, -1 the other.
    static void ring(NVGcontext* vg, float cx, float cy, float way) {
        constexpr float R = 54, GAP = 0.6f, HEAD = 24;  // GAP: rad, from the top to both ends
        const float up = -NVG_PI / 2, to = up - way * GAP;
        nvgBeginPath(vg);
        nvgArc(vg, cx, cy, R, up + way * GAP, to, way > 0 ? NVG_CW : NVG_CCW);
        const float x = cx + std::cos(to) * R, y = cy + std::sin(to) * R, along = to + way * NVG_PI / 2;
        for (float side : {-1.0f, 1.0f}) {
            nvgMoveTo(vg, x - std::cos(along + side * 0.7f) * HEAD, y - std::sin(along + side * 0.7f) * HEAD);
            nvgLineTo(vg, x, y);
        }
        sketch::arrowLine(vg, 9);
    }
};

/// The lines of an instruction, each wrapped. A Label whose text changes from step to step
/// sometimes keeps the room of several lines and runs in one.
class Lines : public View {
public:
    void set(const std::vector<std::string>& texts) {
        lines.clear();
        NVGcontext* vg = Application::getNVGContext();
        sketch::font(vg, size(), theme::text(), NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
        nvgTextLineHeight(vg, 1.3f);  // as sketch::paragraph draws them
        float y = 0;
        for (auto& text : texts) {
            if (text.empty()) continue;
            float bounds[4];
            nvgTextBoxBounds(vg, 0, 0, W - SIDE - TEXT_X, text.c_str(), nullptr, bounds);
            lines.push_back({text, y});
            y += bounds[3] - bounds[1] + 16;
        }
        nvgTextLineHeight(vg, 1);
        setHeight(std::max(1.0f, y));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float, Style, FrameContext*) override {
        for (auto& [text, down] : lines) sketch::paragraph(vg, text, x, y + down, w, size(), a(theme::text()), NVG_ALIGN_LEFT);
    }

private:
    static float size() { return std::min(scaledFont(21), 25.0f); }
    std::vector<std::pair<std::string, float>> lines;
};

class RecorderView : public Box {
public:
    RecorderView() : Box(Axis::COLUMN) {
        setWidth(W);
        setHeight(H);
        setBackgroundColor(theme::background());
        // It has the focus while a step runs and takes a tap anywhere: neither outlines the
        // whole screen nor lights it up.
        setHideHighlight(true);
        setHideClickAnimation(true);
        setPointing(Pointing::NOT_POINTED);
        picture = new Picture();
        picture->setPositionType(PositionType::ABSOLUTE);
        picture->setWidth(W);
        picture->setHeight(H);
        addView(picture);

        auto* head = hbox();
        head->setAlignItems(AlignItems::CENTER);
        head->setPadding(14, SIDE - 20, 0, SIDE);
        head->addView(makeLabel(tr("motion_record/title"), 30, theme::text()));
        place = makeLabel(" ", 20, theme::muted());
        place->setMarginLeft(24);
        place->setGrow(1);
        head->addView(place);
        cross = new CloseCross([this]() { leave(); });
        head->addView(cross);
        addView(head);

        page = vbox();
        page->setPositionType(PositionType::ABSOLUTE);
        page->setPositionLeft(TEXT_X);
        page->setPositionTop(132);
        page->setWidth(W - SIDE - TEXT_X);
        title = makeLabel(" ", 30, theme::text(), false);
        title->setMarginBottom(20);
        title->setShrink(0);  // a squeezed label runs instead of wrapping
        page->addView(title);
        lines = new Lines();
        page->addView(lines);
        auto* buttons = hbox();
        buttons->setMarginTop(14);
        go = new PillButton(tr("motion_record/start"), true);
        go->onClick([this]() { pressed(); });
        buttons->addView(go);
        again = new PillButton(tr("motion_record/again"));
        again->setMarginLeft(14);
        again->onClick([this]() { pressedAgain(); });
        buttons->addView(again);
        page->addView(buttons);
        addView(page);

        registerAction(tr("motion_record/close"), BUTTON_B, [this](View*) {
            leave();
            return true;
        }, false, false, SOUND_BACK);
        // The person starts each movement, with a button or anywhere on the screen.
        registerAction("", BUTTON_A, [this](View*) {
            // The pointer presses nothing while a step runs, but the cross has to work.
            if (motion_cursor::over(cross)) leave();
            else ready();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this, [this]() { ready(); }));
        show(0);
    }

    ~RecorderView() override {
        motion_cursor::record(nullptr);
        *alive = false;
    }

    View* getDefaultFocus() override { return running ? (View*)this : go; }

    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        if (running) follow();
        Box::draw(vg, x, y, w, h, style, ctx);
        // The next frame: the countdown, or a Joy-Con that comes off the console.
        if (running && phase != Phase::Read) Application::requestFrame();
        else Application::requestFrameAt(getCPUTimeUsec() + 500000);
    }

private:
    enum class Stage { Steps, Saving, Done };

    Picture* picture;
    View* cross;
    Box* page;
    Label* place;
    Label* title;
    Lines* lines;
    PillButton* go;
    PillButton* again;

    MotionRecord record;
    AliveToken alive = makeAlive();
    Stage stage = Stage::Steps;
    int step = 0;
    bool leftHand = false;
    bool running = false, closing = false;
    int partNow = -1;
    Phase phase = Phase::Read;
    Time since = 0;  // the phase
    std::shared_ptr<std::string> unsaved;  // a finished record until it is on the card
    std::vector<std::string> saved;  // files of this visit

    int firstStep() const { return leftHand ? FIRST_WITH_HAND : 0; }

    void show(int number) {
        step = number;
        const Step& s = steps()[step];
        const std::string key = std::string("motion_record/") + s.key;
        const std::string hand = tr(leftHand ? "motion_record/left_one" : "motion_record/right_one");
        const std::string other = tr(leftHand ? "motion_record/right_one" : "motion_record/left_one");
        page->setVisibility(Visibility::VISIBLE);
        picture->leftHand = leftHand;
        picture->step = step;
        picture->part = nullptr;
        updateActionHint(BUTTON_B, tr("motion_record/close"));
        setActionAvailable(BUTTON_A, false);
        place->setText(tr("motion_record/step", std::to_string(step - firstStep() + 1), std::to_string((int)steps().size() - firstStep())));
        title->setText(tr(key));
        std::vector<std::string> texts;
        for (int i = 1; i <= 3; i++) texts.push_back(std::to_string(i) + ". " + tr(key + "_" + std::to_string(i), hand, other));
        lines->set(texts);
        go->setText(tr("motion_record/start"));
        again->setText(tr("motion_record/again"));
        showAgain(step > firstStep());
        Application::giveFocus(go);
        Application::requestFrame();
    }

    void showAgain(bool on) {
        if (!on && Application::getCurrentFocus() == again) Application::giveFocus(go);
        again->setVisibility(on ? Visibility::VISIBLE : Visibility::GONE);
    }

    void pressed() {
        if (stage == Stage::Done) {
            if (unsaved) save();
            else if (github::hasToken() && !saved.empty()) send();
            else leave();
        } else if (stage == Stage::Steps && !running) start();
    }

    void pressedAgain() {
        if (running || stage == Stage::Saving) return;
        if (stage == Stage::Steps) return show(step - 1);
        // The other hand.
        stage = Stage::Steps;
        leftHand = !leftHand;
        show(FIRST_WITH_HAND);
    }

    void start() {
        if (!motion_cursor::sees(leftHand)) {
            toast(tr("motion_record/take_off", tr(leftHand ? "motion_record/left_one" : "motion_record/right_one")));
            return;
        }
        if (record.empty()) {
            const std::time_t now = std::time(nullptr);
            char date[32];
            std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
            record.begin(std::string("# TWNS " TWNS_VERSION " motion, started ") + date + ", hand " + (leftHand ? "left" : "right") + "\n" + motion_cursor::describe());
        }
        running = true;
        setActionAvailable(BUTTON_A, true);
        page->setVisibility(Visibility::INVISIBLE);
        Application::giveFocus(this);
        motion_cursor::record(&record);
        partNow = 0;
        begin(steps()[step].parts[0].ready ? Phase::Read : Phase::Move);
    }

    void begin(Phase next) {
        const Step& s = steps()[step];
        const Part& p = s.parts[partNow];
        phase = next;
        since = getCPUTimeUsec();
        record.mark(motion_cursor::recordSeconds(), std::string(s.key) + "/" +
                    (phase == Phase::Read ? "read" : phase == Phase::Count ? "count" : p.key));
        record.pause(phase == Phase::Read);
        picture->part = &p;
        picture->next = partNow + 1 < (int)s.parts.size() && !s.parts[partNow + 1].ready ? &s.parts[partNow + 1] : nullptr;
        picture->phase = phase;
        picture->first = partNow == 0;
    }

    void ready() {
        constexpr Time SAME_TOUCH = 300000;  // the one that pressed «Почати» ends here too
        if (running && phase == Phase::Read && getCPUTimeUsec() - since > SAME_TOUCH) begin(Phase::Count);
    }

    // Once a frame: whether the countdown or the part is over.
    void follow() {
        const Step& s = steps()[step];
        const float lasts = phase == Phase::Count ? COUNT_FROM : s.parts[partNow].seconds;
        float now = (getCPUTimeUsec() - since) / 1e6f;
        if (phase != Phase::Read && now >= lasts) {
            now = 0;
            if (phase == Phase::Count) {
                motion_cursor::recentre();  // every movement starts from the middle, not from an edge
                begin(Phase::Move);
            }
            else if (partNow + 1 == (int)s.parts.size()) return finishStep();
            else begin(s.parts[++partNow].ready ? Phase::Read : Phase::Move);
        }
        float whole = 0, before = 0;
        for (int i = 0; i < (int)s.parts.size(); i++) {
            whole += s.parts[i].seconds;
            if (i < partNow) before += s.parts[i].seconds;
        }
        picture->left = (phase == Phase::Count ? COUNT_FROM : s.parts[partNow].seconds) - now;
        picture->done = (before + (phase == Phase::Move ? now : 0)) / whole;
    }

    /// The sensors go on as always.
    void endStep(const char* how) {
        running = false;
        record.pause(false);
        record.mark(motion_cursor::recordSeconds(), how);
        motion_cursor::record(nullptr);
    }

    void finishStep() {
        endStep("end");
        // Not from inside the drawing: labels change.
        brls::sync([this, token = std::weak_ptr<bool>(alive)]() {
            if (token.expired()) return;
            if (step + 1 < (int)steps().size()) show(step + 1);
            else save();
        });
    }

    void stopStep() {
        endStep("stopped");
        show(step);
    }

    void save() {
        stage = Stage::Saving;
        picture->part = nullptr;
        updateActionHint(BUTTON_B, tr("motion_record/close"));
        place->setText(" ");
        title->setText(tr("motion_record/saving"));
        lines->set({});
        page->setVisibility(Visibility::INVISIBLE);
        const std::string path = MotionRecord::newPath(std::time(nullptr), leftHand);
        if (!unsaved) unsaved = std::make_shared<std::string>(record.take());
        fetch<std::string>(alive, [path, text = unsaved]() { return MotionRecord::save(path, *text); },
                           [this, path](const std::string& result, const std::string& error) { showDone(path, result.empty() ? error : result); });
    }

    void showDone(const std::string& path, const std::string& error) {
        stage = Stage::Done;
        const bool failed = !error.empty();
        if (failed) Logger::error("motion record: not saved: {}", error);
        else saved.push_back(path), unsaved = nullptr;
        page->setVisibility(Visibility::VISIBLE);
        const bool sends = github::hasToken() && !saved.empty();
        title->setText(tr(failed ? "motion_record/not_saved" : "motion_record/done"));
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (failed) lines->set({error});
        else lines->set({tr("motion_record/file", name), sends ? tr("motion_record/how_send") : tr("motion_record/how_take", place::FOLDER),
                         tr("motion_record/other_hand", tr(leftHand ? "motion_record/right_one" : "motion_record/left_one"))});
        go->setText(tr(failed ? "motion_record/try_again" : sends ? "report/send" : "motion_record/close"));
        again->setText(tr("motion_record/record_other", tr(leftHand ? "motion_record/right_one" : "motion_record/left_one")));
        showAgain(!failed);
        Application::giveFocus(go);
        Application::requestFrame();
    }

    void send() {
        std::vector<std::string> paths = saved;
        if (log::writing()) paths.push_back(log::path());
        updates::runWithProgress(tr("report/sending"), [paths](const github::Progress& p) { return github::sendReport(paths, p); },
                                 [this, token = std::weak_ptr<bool>(alive)](const std::string& error) {
                                     if (error == github::CANCELLED) return;
                                     auto* done = new Alert(tr(error.empty() ? "report/sent" : "report/failed"), error);
                                     done->setCancelText(tr("report/close"));
                                     done->open();
                                     if (token.expired() || !error.empty()) return;
                                     saved.clear();
                                     lines->set({tr("motion_record/sent")});
                                     go->setText(tr("motion_record/close"));
                                 });
    }

    // What is recorded but not finished would be lost: asked first.
    void leave() {
        if (closing || stage == Stage::Saving) return;
        if (running) stopStep();
        auto close = [this]() {
            if (closing) return;
            closing = true;
            brls::sync([]() { Application::popActivity(); });
        };
        if (record.empty() && !unsaved) return close();
        auto* alert = new Alert(tr("motion_record/stop_title"), tr("motion_record/stop_text"));
        alert->addAction(tr("motion_record/stop_yes"), close, true);
        alert->open();
    }
};

}  // namespace

View* MotionRecorderActivity::createContentView() { return new RecorderView(); }

}  // namespace twns
