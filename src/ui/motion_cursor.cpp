#include "ui/motion_cursor.hpp"

#include "core/even_motion.hpp"
#include "core/motion_pointer.hpp"
#include "core/motion_record.hpp"
#include "core/motion_trace.hpp"
#include "core/settings.hpp"
#include "core/steady_press.hpp"
#include "core/wrist_lesson.hpp"
#include "ui/keyboard/key_grid.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::motion_cursor {

namespace {

constexpr float WIDTH = 1280, HEIGHT = 720;
constexpr float RADIUS = 14;          // about 3 mm across on the console's screen
constexpr float PRESSED_RADIUS = 5;   // while ZR or A is down
constexpr float SQUEEZE_SECONDS = 0.07f;
constexpr float STICK_DEAD = 0.22f, STICK_SPEED = 1500;  // px/s at the end of its travel
constexpr float WAKE_SPEED = 12;      // °/s that bring a hidden cursor back
constexpr float NEVER = 1e9f;  // s, to hide after
constexpr float FADE_SECONDS = 0.25f;
constexpr brls::Time LOOK_AGAIN = 150000;  // what lies under a still pointer may change too

struct Cursor {
    MotionPointer pointer{WIDTH, HEIGHT};
    MotionPointer::Settings settings;
    float steady = 0.5f;  // °/s: slower movement is weakened, a trembling hand
    MotionPointer::Tuning tuning;
    int drift = 2;                 // HidGyroscopeZeroDriftMode: Tight
    bool on = false;
    float hideAfter = 8;
    float alpha = 0;
    float squeeze = 0;  // 0..1
    brls::Time moved = 0, last = 0;  // `moved`: to another place, or used in another way
    MotionPointer::Place place;
    brls::Time wentAt = 0;           // the last frame with a movement faster than a trembling

    Hand hand;
    bool follows = false;      // the pointer or the page moved: look again what is under it
    bool outlined = false;     // the focus was last chosen by the pointer
    brls::Time lookedAt = 0;
    // ZR or A: a finger that stays where it was pressed until the hand clearly moves.
    enum class Finger { Up, Down, Ignored } finger = Finger::Up;
    SteadyPress press;
    brls::Time scrolledAt = 0;

    // The axis each wrist twists round: usual or from a lesson.
    MotionPointer::Grip wrists[2] = {WristLesson::usual(false), WristLesson::usual(true)};
    bool taught[2] = {false, false}, wristsRead = false;
    WristLesson* lessons[2] = {nullptr, nullptr};  // [left]; while one goes on the pointer is away

    MotionRecord* record = nullptr;
    brls::Time recordFrom = 0;
    bool inLog = false;        // the short record of the movement goes into the log
    bool centred = false;      // since the last step of the short record in the log
    std::string settingsTold;  // to the log

    brls::Point point() const {
        const auto at = press.shown();
        return brls::Point(std::clamp(at.x, 0.0f, WIDTH), std::clamp(at.y, 0.0f, HEIGHT));
    }
    bool teaching() const { return lessons[false] || lessons[true]; }
    bool shown() const { return !teaching() && (record || (moved && (brls::getCPUTimeUsec() - moved) / 1e6f < hideAfter)); }
};

Cursor& cursor() {
    static Cursor c;
    return c;
}

// What the hand did since the last call; the cursor is drawn again only when it changed.
void follow(const MotionPointer::Vector& degrees, float speed, float seconds) {
    Cursor& c = cursor();
    float x = c.pointer.x(), y = c.pointer.y();
    // A hidden one stays away while the hand only trembles.
    if (c.shown() || speed > WAKE_SPEED) c.pointer.move(degrees, speed, seconds, c.settings);
    if (std::hypot(c.pointer.x() - x, c.pointer.y() - y) > 0.05f) {
        const brls::Time now = brls::getCPUTimeUsec();
        if (speed > c.steady) c.wentAt = now;
        if (c.shown() ? c.place.left(c.pointer.x(), c.pointer.y()) : speed > WAKE_SPEED) {
            c.moved = now;
            c.place.set(c.pointer.x(), c.pointer.y());
        }
        c.follows = true;
        brls::Application::requestMarqueeFrame();
    }
}

void show() {
    Cursor& c = cursor();
    c.moved = brls::getCPUTimeUsec();
    c.place.set(c.pointer.x(), c.pointer.y());
    c.follows = true;
    brls::Application::requestMarqueeFrame();
}

// Where the pointer stands for the hand of this frame; around a press it is not the same.
void stand(float speed) {
    Cursor& c = cursor();
    const brls::Point was = c.point();
    c.press.follow(brls::getCPUTimeUsec() / 1e6, {c.pointer.x(), c.pointer.y()}, speed);
    if (const auto shove = c.press.shove())
        brls::Logger::info("motion: a press at {:.1f} deg/s, the hand went {:.0f} px in the 100 ms before it, {:.0f} px after", shove->speed, shove->before, shove->after);
    const brls::Point is = c.point();
    if (std::hypot(is.x - was.x, is.y - was.y) <= 0.05f) return;
    c.follows |= c.shown();
    brls::Application::requestMarqueeFrame();
}

void fade() {
    Cursor& c = cursor();
    brls::Time now = brls::getCPUTimeUsec();
    float dt = c.last ? std::min(0.1f, (now - c.last) / 1e6f) : 0;
    c.last = now;
    bool pressed = c.finger == Cursor::Finger::Down;
    float alpha = std::clamp(c.alpha + (c.shown() ? 1 : -1) * dt / FADE_SECONDS, 0.0f, 1.0f);
    float squeeze = std::clamp(c.squeeze + (pressed ? 1 : -1) * dt / SQUEEZE_SECONDS, 0.0f, 1.0f);
    if (alpha == c.alpha && squeeze == c.squeeze) return;
    c.alpha = alpha;
    c.squeeze = squeeze;
    brls::Application::requestMarqueeFrame();
}

// --- What the buttons do ---

// A is the same finger as ZR.
bool pressing(const Hand& h) { return h.a || h.trigger; }

bool anyButton(const Hand& h) { return h.a || h.b || h.x || h.y || h.plus || h.shoulder || h.trigger || h.stickPress; }

void nameButtonsOf(bool leftHand) {
    if (brls::leftHandLeads == leftHand) return;
    brls::leftHandLeads = leftHand;
    nvgLeftButtons(leftHand);
    brls::Application::getGlobalHintsUpdateEvent()->fire();
    brls::Application::requestFrame();
}

void lead(const Hand& h) {
    if (!brls::pointerLeads) brls::Application::pointAt(nullptr);  // no outline from the last time
    brls::pointerLeads = true;
    nameButtonsOf(h.left);
}

// Something else is used now (a finger, a controller): the pointer goes away until the
// Joy-Con moves again.
void letGo() {
    Cursor& c = cursor();
    c.moved = 0;
    c.outlined = false;
    c.finger = pressing(c.hand) ? Cursor::Finger::Ignored : Cursor::Finger::Up;
    c.press.clear();
    brls::pointerLeads = false;
    nameButtonsOf(false);
}

void useTrigger(std::vector<brls::RawTouchState>* touches) {
    Cursor& c = cursor();
    using Finger = Cursor::Finger;
    if (!pressing(c.hand)) {
        if (c.finger != Finger::Up) c.follows = true;
        if (c.finger == Finger::Down) c.press.release();
        c.finger = Finger::Up;
        return;
    }
    if (c.finger == Finger::Up) {
        // Nobody sees where a hidden pointer is: the first press only shows it.
        c.finger = c.shown() ? Finger::Down : Finger::Ignored;
        // Typing goes on the move, the keys take the key under the pointer at once.
        if (c.finger == Finger::Down) c.press.press(dynamic_cast<KeyGrid*>(brls::Application::getPointed()) != nullptr);
        show();
    }
    if (c.finger == Finger::Ignored) return;
    c.moved = brls::getCPUTimeUsec();
    brls::RawTouchState touch;
    touch.pressed = true;
    touch.fingerId = brls::HAND_FINGER;
    touch.position = brls::Point(c.press.touch().x, c.press.touch().y);
    touches->push_back(touch);
}

// Along the stick's stronger axis. What does not scroll here is left to the chat.
void useStick(brls::ControllerState* state) {
    Cursor& c = cursor();
    brls::Time now = brls::getCPUTimeUsec();
    float dt = c.scrolledAt ? std::min(0.05f, (now - c.scrolledAt) / 1e6f) : 0.016f;
    float x = c.hand.stickX, y = c.hand.stickY;
    bool sideways = std::fabs(x) > std::fabs(y);
    float push = sideways ? x : y;
    if (std::fabs(push) <= STICK_DEAD) {
        c.scrolledAt = 0;
        return;
    }
    c.scrolledAt = now;
    float by = (std::fabs(push) - STICK_DEAD) / (1 - STICK_DEAD) * STICK_SPEED * dt * (push < 0 ? -1 : 1);
    brls::Point at = c.point();
    bool shown = c.shown();
    if (shown) c.moved = now;  // it chooses what scrolls, so it stays meanwhile
    if (brls::Application::scrollAt(shown ? &at : nullptr, sideways ? by : 0, sideways ? 0 : by)) c.follows = true;
    else state->axes[sideways ? brls::RIGHT_X : brls::RIGHT_Y] = push;
}

// Every frame, before the buttons and touches are handled.
void useHand(brls::ControllerState* state, std::vector<brls::RawTouchState>* touches) {
    Cursor& c = cursor();
    bool others = !touches->empty();
    for (bool pressed : state->buttons) others |= pressed;
    for (float axis : state->axes) others |= std::fabs(axis) > 0.3f;
    if (others || !c.hand.there) {
        if (brls::pointerLeads) letGo();
        return;
    }
    const Hand& h = c.hand;
    if (c.record || c.teaching()) {  // B stops it, A or ZR starts the next movement
        if (!pressing(h)) c.finger = Cursor::Finger::Up;
        state->buttons[brls::BUTTON_A] = pressing(h) && c.finger != Cursor::Finger::Ignored;
        state->buttons[brls::BUTTON_B] = h.b;
        nameButtonsOf(h.left);
        return;
    }
    if (c.follows || anyButton(h) || std::hypot(h.stickX, h.stickY) > STICK_DEAD) lead(h);
    if (!brls::pointerLeads) return;

    state->buttons[brls::BUTTON_B] = h.b;
    state->buttons[brls::BUTTON_X] = h.x;
    state->buttons[brls::BUTTON_Y] = h.y;
    state->buttons[brls::BUTTON_START] = h.plus;
    state->buttons[brls::BUTTON_RSB] = h.stickPress;
    useTrigger(touches);
    useStick(state);

    if (c.finger == Cursor::Finger::Down) return;
    brls::Time now = brls::getCPUTimeUsec();
    if (c.shown() && (c.follows || now - c.lookedAt > LOOK_AGAIN)) {
        brls::Point at = c.point();
        brls::Application::pointAt(&at);
        c.outlined = true;
        c.lookedAt = now;
    } else if (!c.shown() && c.outlined) {
        brls::Application::pointAt(nullptr);
        c.outlined = false;
    }
    c.follows = false;
}

// --- The wrists ---

const char* sideName(bool left) { return left ? "left" : "right"; }

void readWrists() {
    Cursor& c = cursor();
    c.wristsRead = true;
    const auto kept = Settings::instance().get<nlohmann::json>(key::WRIST_AXES, nlohmann::json::object());
    for (bool left : {true, false}) {
        if (!kept.is_object() || !kept.contains(sideName(left))) continue;
        try {
            const auto& w = kept.at(sideName(left));
            const MotionPointer::Grip axis{w.at("side").get<float>(), w.at("raise").get<float>()};
            if (!WristLesson::likely(axis)) continue;
            c.wrists[left] = axis;
            c.taught[left] = true;
        } catch (const std::exception& e) {
            brls::Logger::warning("motion: the {} wrist's axis is not readable: {}", sideName(left), e.what());
        }
    }
}

void keepWrists() {
    const Cursor& c = cursor();
    nlohmann::json kept = nlohmann::json::object();
    for (bool left : {true, false})
        if (c.taught[left]) kept[sideName(left)] = {{"side", c.wrists[left].side}, {"raise", c.wrists[left].raise}};
    Settings::instance().set(key::WRIST_AXES, kept);
}

std::vector<std::string> settingsLines() {
    const Cursor& c = cursor();
    std::vector<std::string> out;
    char line[160];
    std::snprintf(line, sizeof(line), "speed %.2f, vertical %.2f, steady %.1f deg/s, smooth %d, stops at the edge %s", c.settings.speed, c.settings.vertical, c.steady,
                  (int)c.settings.smooth, c.settings.edges ? "on" : "off");
    out.push_back(line);
    static const char* const BASES[] = {"horizon", "pose"};
    static const char* const DRIFTS[] = {"Loose", "Standard", "Tight"};
    static const char* const TRUSTS[] = {"weak", "usual", "strong"};
    static const char* const TWISTS[] = {"off", "weak", "usual"};
    std::snprintf(line, sizeof(line), "counted from the %s, zero drift %s, gravity %s, twist protection %s, creeping %s", BASES[(int)c.tuning.base],
                  DRIFTS[c.drift], TRUSTS[(int)c.tuning.gravity], TWISTS[(int)c.tuning.twist], c.tuning.withoutCreep ? "taken off" : "left in");
    out.push_back(line);
    for (bool left : {true, false}) {
        std::snprintf(line, sizeof(line), "%s wrist: side %.1f raise %.1f, %s", sideName(left), c.wrists[left].side, c.wrists[left].raise, c.taught[left] ? "from a lesson" : "the usual one");
        out.push_back(line);
    }
    return out;
}

// At the start and when they change, for the short record of the movement.
void tellSettings() {
    std::string now;
    for (const auto& line : settingsLines()) now += (now.empty() ? "" : "; ") + line;
    if (!cursor().inLog || now == cursor().settingsTold) return;
    cursor().settingsTold = now;
    brls::Logger::info("motion: {}", now);
}

#ifdef __SWITCH__

/// How well the readings of one Joy-Con come. The sensor's own numbers do not show
/// what the radio lost; frames without a reading do.
struct Radio {
    int updates = 0, empty = 0;  // frames
    brls::Time cameAt = 0, longest = 0;
    void frame(bool came, brls::Time now) {
        (came ? updates : empty)++;
        if (came || !cameAt) cameAt = now;
        longest = std::max(longest, now - cameAt);
    }
};
constexpr brls::Time RADIO_TOLD_EVERY = 5000000, STILL_IN_USE = 2000000, SECOND = 1000000;

// The Joy-Cons that may be off the console: a player's pair and each one on its own.
struct Sensor {
    int pad;
    u64 style, side;
    HidSixAxisSensorHandle handle;
    MotionPointer::Hand hand;
    u64 sample = 0;
    bool there = false;
    EvenMotion even;
    Radio radio;       // for the log, while the pointer is used
    Radio lastSecond;  // for the statistics
    MotionTrace::Way way;  // for the short record in the log
    int perSecond = 0;
};
constexpr int PADS = 2;
PadState pads[PADS];
std::vector<Sensor> sensors;
int active = -1;

// Another Joy-Con takes the cursor when it is clearly moved while the first one rests.
constexpr float TAKES_OVER = 25, RESTS = 8;

// Not the other button of the rail: it was pressed by accident.
constexpr u64 RIGHT_CENTRES = HidNpadButton_RightSL | HidNpadButton_R;
constexpr u64 LEFT_CENTRES = HidNpadButton_LeftSR | HidNpadButton_L;

bool isLeft(const Sensor& s) { return s.side == HidNpadAttribute_IsLeftConnected; }

// In the usual mode the console erased turns slower than ~2.8 °/s and gave them
// back the other way after the stop. The person can choose the mode.
void setDriftMode(const Sensor& s) {
    const int mode = cursor().drift;
    const Result rc = hidSetGyroscopeZeroDriftMode(s.handle, (HidGyroscopeZeroDriftMode)mode);
    if (R_FAILED(rc)) brls::Logger::warning("motion: zero drift mode {} refused for the {} Joy-Con: {:x}", mode, isLeft(s) ? "left" : "right", rc);
}

void changeDriftMode() {
    for (auto& s : sensors)
        if (s.there) setDriftMode(s);
}

void startSensors(bool start) {
    if (sensors.empty()) {
        if (!start) return;
        for (int p = 0; p < PADS; p++) {
            auto id = (HidNpadIdType)(HidNpadIdType_No1 + p);
            padInitialize(&pads[p], id);
            HidSixAxisSensorHandle pair[2], one;
            if (R_SUCCEEDED(hidGetSixAxisSensorHandles(pair, 2, id, HidNpadStyleTag_NpadJoyDual))) {
                sensors.push_back({p, HidNpadStyleTag_NpadJoyDual, HidNpadAttribute_IsLeftConnected, pair[0]});
                sensors.push_back({p, HidNpadStyleTag_NpadJoyDual, HidNpadAttribute_IsRightConnected, pair[1]});
            }
            if (R_SUCCEEDED(hidGetSixAxisSensorHandles(&one, 1, id, HidNpadStyleTag_NpadJoyLeft)))
                sensors.push_back({p, HidNpadStyleTag_NpadJoyLeft, HidNpadAttribute_IsLeftConnected, one});
            if (R_SUCCEEDED(hidGetSixAxisSensorHandles(&one, 1, id, HidNpadStyleTag_NpadJoyRight)))
                sensors.push_back({p, HidNpadStyleTag_NpadJoyRight, HidNpadAttribute_IsRightConnected, one});
        }
    }
    for (auto& s : sensors) {
        if (start) {
            hidStartSixAxisSensor(s.handle);
            setDriftMode(s);
        } else {
            hidResetGyroscopeZeroDriftMode(s.handle);
            hidStopSixAxisSensor(s.handle);
        }
        s.there = false;
        s.even.clear();
    }
    active = -1;
}

// Where the hand is now is the middle its movement counts from.
void anchorHands() {
    for (auto& s : sensors) s.hand.anchor();
}

// The pointer goes, or went a moment ago.
bool inUse(brls::Time now) {
    const Cursor& c = cursor();
    return c.moved && now - std::max(c.moved, c.wentAt) < STILL_IN_USE;
}

// One line for each Joy-Con in 5 s of the pointer's use. A silence of the radio stops the
// pointer, so the moments after its last movement count too.
void tellRadio(brls::Time now, const std::vector<bool>& came) {
    static brls::Time last = 0, used = 0, secondFrom = 0;
    Cursor& c = cursor();
    const bool secondOver = now - secondFrom >= SECOND, goes = inUse(now);
    used += goes && last ? now - last : 0;
    last = goes ? now : 0;
    for (size_t i = 0; i < sensors.size(); i++) {
        auto& s = sensors[i];
        if (!s.there) continue;
        s.lastSecond.frame(came[i], now);
        if (secondOver) {
            s.perSecond = (int)std::lround(s.lastSecond.updates * 1e6 / (now - secondFrom));
            s.lastSecond = {};
        }
        if (goes) s.radio.frame(came[i], now);
        else s.radio.cameAt = 0;
    }
    if (secondOver) secondFrom = now;
    if (used < RADIO_TOLD_EVERY) return;
    for (size_t i = 0; i < sensors.size(); i++) {
        auto& s = sensors[i];
        if (s.there)
            brls::Logger::info("motion: {} Joy-Con{}: {:.0f} updates a second, {} frames without data, longest silence {} ms, trembling limit {:.1f} deg/s",
                               isLeft(s) ? "left" : "right", (int)i == active ? " (points)" : "", s.radio.updates * 1e6 / used, s.radio.empty, s.radio.longest / 1000, c.steady);
        s.radio = {};
    }
    used = 0;
}

// What the reports on the pointer lacked, a line a second while it is used.
void tellMovement(brls::Time now) {
    static MotionTrace trace;
    Cursor& c = cursor();
    if (!c.inLog || !trace.due(now / 1e6)) return;
    MotionTrace::Step step;
    step.x = c.pointer.x(), step.y = c.pointer.y();
    step.centred = std::exchange(c.centred, false);
    if (active >= 0) {
        const auto& s = sensors[active];
        step.left = isLeft(s);
        step.way = s.way;
        step.poses = s.hand.poses;
        step.poseUp = s.hand.poseUp;
        step.onTable = s.hand.onTable();
    }
    for (auto& s : sensors) s.way = {};
    const std::string text = trace.add(step, active >= 0 && inUse(now));
    if (!text.empty()) brls::Logger::info("motion: way {}", text);
}

struct Reading {
    MotionPointer::Vector degrees;
    float seconds = 0;
    int count = 0;
};

// All the readings since the last call (the sensor gives about 200 a second).
Reading read(Sensor& s) {
    constexpr size_t MOST = 16;
    HidSixAxisSensorState states[MOST];
    Reading out;
    Cursor& c = cursor();
    s.hand.grip = c.wrists[isLeft(s)];
    s.hand.tuning = c.tuning;
    size_t n = hidGetSixAxisSensorStates(s.handle, states, MOST);
    for (size_t i = n; i-- > 0;) {  // the newest comes first
        const auto& r = states[i];
        if (r.sampling_number <= s.sample) continue;
        bool first = s.sample == 0;
        const u64 missed = first ? 0 : r.sampling_number - s.sample - 1;  // a long frame: more than the console keeps
        s.sample = r.sampling_number;
        if (first) continue;
        const MotionPointer::Vector pull{r.acceleration.x, r.acceleration.y, r.acceleration.z};
        const MotionPointer::Vector turns{r.angular_velocity.x, r.angular_velocity.y, r.angular_velocity.z};
        if (c.record) c.record->add({isLeft(s), r.sampling_number, r.delta_time / 1e9f, pull, turns, r.direction.direction, r.attributes});
        float dt = std::clamp(r.delta_time / 1e9f, 0.001f, 0.05f);
        s.way.add(pull, turns, dt);
        auto turned = MotionPointer::turn(s.hand, pull, turns, dt, c.steady);
        if (auto* lesson = c.lessons[isLeft(s)]) lesson->turned(turns, s.hand.up, dt);
        out.count++;
        s.even.add(turned.x, turned.y, dt, std::min<u64>(missed, 1000) * dt);
    }
    // Not what came in this frame, but the way for the time of this frame.
    const auto way = s.even.next(brls::getCPUTimeUsec() / 1e6);
    out.degrees = {way.x, way.y, 0};
    out.seconds = way.seconds;
    return out;
}

// The buttons of one Joy-Con; the left one's stand where the right one's are when it is
// turned round: arrows for A B X Y, «−» for «+».
Hand buttonsOf(const Sensor& s) {
    u64 down = padGetButtons(&pads[s.pad]);
    HidAnalogStickState stick = padGetStickPos(&pads[s.pad], isLeft(s) ? 0 : 1);
    Hand h;
    h.there = true;
    h.left = isLeft(s);
    auto is = [&](u64 right, u64 left) { return (down & (h.left ? left : right)) != 0; };
    h.a = is(HidNpadButton_A, HidNpadButton_Right);
    h.b = is(HidNpadButton_B, HidNpadButton_Down);
    h.x = is(HidNpadButton_X, HidNpadButton_Up);
    h.y = is(HidNpadButton_Y, HidNpadButton_Left);
    h.plus = is(HidNpadButton_Plus, HidNpadButton_Minus);
    h.shoulder = is(HidNpadButton_R, HidNpadButton_L);
    h.trigger = is(HidNpadButton_ZR, HidNpadButton_ZL);
    h.stickPress = is(HidNpadButton_StickR, HidNpadButton_StickL);
    h.stickX = stick.x / (float)0x7FFF;
    h.stickY = -stick.y / (float)0x7FFF;
    return h;
}

void readSensors() {
    Cursor& c = cursor();
    for (auto& p : pads) padUpdate(&p);
    const brls::Time now = brls::getCPUTimeUsec();
    int fastest = -1;
    std::vector<Reading> readings(sensors.size());
    std::vector<bool> came(sensors.size());
    for (size_t i = 0; i < sensors.size(); i++) {
        auto& s = sensors[i];
        bool there = (padGetStyleSet(&pads[s.pad]) & s.style) && (padGetAttributes(&pads[s.pad]) & s.side);
        if (there != s.there) {
            s.there = there;
            s.hand = {};
            s.sample = 0;
            s.even.clear();
            s.radio = s.lastSecond = {};
            s.perSecond = 0;
            if (there) setDriftMode(s);  // one that has just come may have the usual mode
            brls::Logger::info("motion: Joy-Con {} of player {} {} (style {:x})", s.side == HidNpadAttribute_IsLeftConnected ? "left" : "right",
                               s.pad + 1, there ? "off the console" : "gone", (unsigned)s.style);
            if (!there && active == (int)i) active = -1;
        }
        if (!there) continue;
        if (!c.shown()) s.hand.anchor();  // it comes back where it was, from the pose of that moment
        readings[i] = read(s);
        came[i] = readings[i].count > 0;
        if (fastest < 0 || s.hand.speed > sensors[fastest].hand.speed) fastest = (int)i;
    }
    // Only while a Joy-Con is seen here are its buttons kept from the usual way.
    brls::joyConsPoint = fastest >= 0;
    if (fastest < 0) {
        c.moved = 0;
        c.hand = {};
        tellMovement(now);  // what still waits
        return;
    }
    // The one moved last points; a button pressed on the other one counts as moving it.
    int next = active;
    if (active < 0 || (sensors[fastest].hand.speed > TAKES_OVER && sensors[active].hand.speed < RESTS)) next = fastest;
    if (active >= 0 && !anyButton(buttonsOf(sensors[active])))
        for (size_t i = 0; i < sensors.size(); i++)
            if (sensors[i].there && (int)i != active && anyButton(buttonsOf(sensors[i]))) next = (int)i;
    if (next != active) {
        active = next;
        sensors[active].hand.anchor();
        c.pointer.takeOver();
    }
    c.hand = buttonsOf(sensors[active]);
    if (c.teaching()) return;
    // Both buttons on the rail and the upper one on the shoulder.
    for (auto& s : sensors)
        if (s.there && (padGetButtonsDown(&pads[s.pad]) & (isLeft(s) ? LEFT_CENTRES : RIGHT_CENTRES))) {
            recentre();
            return;
        }
    if (readings[active].seconds > 0) follow(readings[active].degrees, sensors[active].hand.speed, readings[active].seconds);
    tellRadio(now, came);
    tellMovement(now);
    if (!c.record) return;
    for (size_t i = 0; i < sensors.size(); i++)
        if (sensors[i].there) c.record->frame(recordSeconds(), isLeft(sensors[i]), (int)i == active, readings[i].count, sensors[i].hand, c.pointer.x(), c.pointer.y());
}

bool sensorThere(bool left) {
    return std::any_of(sensors.begin(), sensors.end(), [left](const Sensor& s) { return s.there && isLeft(s) == left; });
}

std::string describeSensors() {
    std::string out;
    for (auto& s : sensors) {
        if (!s.there) continue;
        HidGyroscopeZeroDriftMode mode{};
        bool still = false;
        const Result modeRead = hidGetGyroscopeZeroDriftMode(s.handle, &mode), stillRead = hidIsSixAxisSensorAtRest(s.handle, &still);
        out += std::string("# ") + (isLeft(s) ? "left" : "right") + ", style " + std::to_string((unsigned)s.style) + ", zero drift mode " +
               (R_SUCCEEDED(modeRead) ? std::to_string((int)mode) : "?") + ", the system says at rest: " + (R_SUCCEEDED(stillRead) ? (still ? "yes" : "no") : "?") + "\n";
    }
    return out;
}

int activePerSecond() { return active >= 0 ? sensors[active].perSecond : -1; }
float activeSpeed() { return active >= 0 ? sensors[active].hand.speed : 0; }

#else

// On a computer nothing is off the console, but the recording can be looked at.
void startSensors(bool) {}
void changeDriftMode() {}
void anchorHands() {}
int activePerSecond() { return -1; }
float activeSpeed() { return 0; }
void readSensors() {
    Cursor& c = cursor();
    if (c.record) c.record->frame(recordSeconds(), false, true, 0, {}, c.pointer.x(), c.pointer.y());
    // TWNS_DEMO: a right wrist that twists, to see the lesson go on; its nose rises for the second step.
    static const bool demo = std::getenv("TWNS_DEMO") != nullptr;
    auto* lesson = c.lessons[false];
    if (!demo || !lesson) return;
    const float t = recordSeconds(), nose = lesson->step() == 0 ? 0 : 0.7f;
    for (int i = 0; i < 3; i++) lesson->turned({-0.05f * std::cos(4 * t), 0.5f * std::cos(4 * t), -0.04f * std::cos(4 * t)}, {0, std::sin(nose), std::cos(nose)}, 1 / 180.0f);
}
bool sensorThere(bool) { return true; }
std::string describeSensors() { return ""; }

#endif

}  // namespace

void draw(NVGcontext* vg) {
    Cursor& c = cursor();
    if (!c.on || c.alpha <= 0) return;
    const brls::Point at = c.point();
    const float x = at.x, y = at.y;
    nvgBeginPath(vg);
    float radius = RADIUS + (PRESSED_RADIUS - RADIUS) * c.squeeze;
    nvgCircle(vg, x, y, radius);
    nvgFillColor(vg, nvgRGBAf(0.85f, 0.85f, 0.87f, 0.3f * c.alpha));
    nvgFill(vg);
    nvgStrokeWidth(vg, 1.5f);
    nvgStrokeColor(vg, nvgRGBAf(1, 1, 1, 0.5f * c.alpha));
    nvgStroke(vg);
    // A thin dark line outside it, for white pictures.
    nvgBeginPath(vg);
    nvgCircle(vg, x, y, radius + 1.25f);
    nvgStrokeWidth(vg, 1);
    nvgStrokeColor(vg, nvgRGBAf(0, 0, 0, 0.3f * c.alpha));
    nvgStroke(vg);
}

bool present(float seconds) {
    Cursor& c = cursor();
    if (!c.on || !brls::pointerLeads || !c.shown()) return false;
    return c.hideAfter < NEVER || (brls::getCPUTimeUsec() - c.moved) / 1e6f < seconds;
}

bool moving() {
    constexpr brls::Time JUST_US = 100000;
    Cursor& c = cursor();
    return c.on && brls::pointerLeads && brls::getCPUTimeUsec() - std::max({c.moved, c.wentAt, c.scrolledAt}) < JUST_US;
}

void applySettings() {
    Cursor& c = cursor();
    auto& s = Settings::instance();
    c.settings.speed = s.get<int>(key::MOTION_SPEED, 100) / 100.0f;
    c.settings.vertical = s.get<int>(key::MOTION_VERTICAL, 100) / 100.0f;
    c.settings.smooth = (MotionPointer::Settings::Smooth)std::clamp(s.get<int>(key::MOTION_SMOOTH, 1), 0, 2);
    c.press.on = s.get<bool>(key::MOTION_STEADY_PRESS, true);
    c.settings.edges = s.get<bool>(key::MOTION_EDGES, true);
    if (!c.wristsRead) readWrists();
    c.steady = s.get<int>(key::MOTION_TREMOR, 5) / 10.0f;
    const auto base = s.get<int>(key::MOTION_BASE, 0) == 1 ? MotionPointer::Base::Pose : MotionPointer::Base::Horizon;
    const bool otherBase = base != c.tuning.base;
    c.tuning = {base, (MotionPointer::Trust)std::clamp(s.get<int>(key::MOTION_GRAVITY, 1), 0, 2),
                (MotionPointer::Twist)std::clamp(s.get<int>(key::MOTION_TWIST, 2), 0, 2), s.get<bool>(key::MOTION_CREEP, true)};
    if (otherBase) anchorHands();  // what one base remembers says nothing to the other
    const int drift = std::clamp(s.get<int>(key::MOTION_DRIFT, 2), 0, 2);
    const bool otherDrift = drift != c.drift;
    c.drift = drift;
    int hide = s.get<int>(key::MOTION_HIDE, 8);
    c.hideAfter = hide > 0 ? (float)hide : NEVER;
    bool on = s.get<bool>(key::MOTION_CURSOR, true);
    c.inLog = s.get<bool>(key::MOTION_LOG, false);
    if (on) tellSettings();
    if (on && c.on && otherDrift) changeDriftMode();
    if (on == c.on) return;
    c.on = on;
    c.alpha = 0;
    c.moved = 0;
    startSensors(on);
    if (!on) {
        c.hand = {};
        if (brls::pointerLeads) letGo();
        brls::joyConsPoint = false;
    }
    if (on) brls::handInput = useHand;
    else brls::handInput = nullptr;
    brls::Application::requestFrame();
}

void teach(WristLesson* right, WristLesson* left) {
    Cursor& c = cursor();
    c.lessons[false] = right;
    c.lessons[true] = left;
    c.moved = 0;
    c.press.clear();
    c.finger = pressing(c.hand) ? Cursor::Finger::Ignored : Cursor::Finger::Up;  // the press that started it
    if (c.outlined) brls::Application::pointAt(nullptr);
    c.outlined = false;
    // The pointer is away, so A and B of the Joy-Con go to the outlined button.
    if (c.teaching() && brls::pointerLeads) {
        brls::pointerLeads = false;
        brls::Application::leadByButtons();
    }
}

bool taught(bool left) { return cursor().taught[left]; }

void setWrist(bool left, const MotionPointer::Grip& axis) {
    Cursor& c = cursor();
    brls::Logger::info("motion: the {} wrist's axis from a lesson: side {:.1f}, raise {:.1f} deg (before: {:.1f}, {:.1f})", sideName(left), axis.side, axis.raise, c.wrists[left].side,
                       c.wrists[left].raise);
    c.wrists[left] = axis;
    c.taught[left] = true;
    keepWrists();
    tellSettings();
}

void forgetWrist(bool left) {
    Cursor& c = cursor();
    c.wrists[left] = WristLesson::usual(left);
    c.taught[left] = false;
    keepWrists();
    tellSettings();
}

bool over(brls::View* view) {
    Cursor& c = cursor();
    return c.on && c.hand.there && c.shown() && view->getFrame().pointInside(c.point());
}

void recentre() {
    anchorHands();
    Cursor& c = cursor();
    c.pointer.recentre();
    c.centred = true;
    c.press.moveTo({c.pointer.x(), c.pointer.y()});
    stand(0);
    show();
}

float recordSeconds() { return (brls::getCPUTimeUsec() - cursor().recordFrom) / 1e6f; }

void record(MotionRecord* record) {
    Cursor& c = cursor();
    if (record && !c.recordFrom) c.recordFrom = brls::getCPUTimeUsec();
    c.record = record;
    c.press.clear();
    c.finger = pressing(c.hand) ? Cursor::Finger::Ignored : Cursor::Finger::Up;  // the press that started it
    if (!record) return;
    recentre();
}

int updatesPerSecond() { return cursor().on ? activePerSecond() : -1; }

bool sees(bool left) { return cursor().on && sensorThere(left); }

std::string describe() {
    std::string out;
    for (const auto& line : settingsLines()) out += "# " + line + "\n";
    return out + describeSensors();
}

void update() {
    if (!cursor().on) return;
    readSensors();
    stand(activeSpeed());
    fade();
}

#ifndef __SWITCH__
void pretend(const Hand& hand, float x, float y) {
    Cursor& c = cursor();
    if (hand.there) {
        float across = WIDTH / 40;
        c.pointer.recentre();
        c.pointer.move({(x - WIDTH / 2) / across, (y - HEIGHT / 2) / across}, 0, 10, {});
        show();
    }
    c.hand = hand;
}
#endif

}  // namespace twns::motion_cursor
