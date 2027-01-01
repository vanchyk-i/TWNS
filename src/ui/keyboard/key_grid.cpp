#include "ui/keyboard/key_grid.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/haptics.hpp"
#include "ui/icons.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace twns {

using namespace brls;
using keys::Key;
using keys::Kind;
using keys::Page;

namespace {

constexpr float CORNER = 8;
constexpr float LETTER_SIZE = 34, SPECIAL_SIZE = 25, CORNER_SIZE = 18;
constexpr float SLACK = 6;           // a touch this far outside the keys still counts
constexpr Time FLASH = 160000;       // a typed key stays lit this long
constexpr Time DOUBLE_PRESS = 600000;  // Shift twice: Caps Lock
constexpr float ROW_PAD = 8;         // around the extra symbols
constexpr float SIGN_SIZE = LETTER_SIZE * 1.6f;  // in the bubble over a key
constexpr float BUBBLE_GAP = 4;      // from the bubble, as high as a letter's key, to the key
constexpr float GROWN = 1.2f;        // a key pressed with a button or the pointer

// The last language is kept while the app runs; the interface's own first.
Page lettersPage = Page::Ukrainian;
Page firstLetters() {
    static bool asked = false;
    if (!asked && english()) lettersPage = Page::English;
    asked = true;
    return lettersPage;
}

Time holdTime() { return (Time)std::clamp(Settings::instance().get<int>(key::KEY_HOLD, 5), 2, 15) * 100000; }

// A press a little slow is not a hold, whatever the letters are set to.
Time submitHoldTime() { return std::max(holdTime(), (Time)500000); }

// How many cells a key held for `held` has erased by now.
int erasesDue(Time held) {
    constexpr double SLOW_FOR = 1.5;  // seconds at the slow rate
    auto& st = Settings::instance();
    Time wait = (Time)std::clamp(st.get<int>(key::ERASE_DELAY, 5), 3, 10) * 100000;
    if (held < wait) return 1;
    int slow = std::clamp(st.get<int>(key::ERASE_RATE, 10), 5, 20), fast = std::clamp(st.get<int>(key::ERASE_FAST_RATE, 25), 10, 40);
    double t = (held - wait) / 1e6;
    return 2 + (int)(std::min(t, SLOW_FOR) * slow) + (int)(std::max(0.0, t - SLOW_FOR) * fast);
}

bool buttonHeld(ControllerButton button) { return Application::getControllerState().buttons[button]; }

NVGcolor lighter(NVGcolor c) { return nvgLerpRGBA(c, theme::focus(), 0.22f); }

void text(NVGcontext* vg, const std::string& s, float x, float y, float size, NVGcolor color, int align) {
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, size);
    nvgFillColor(vg, color);
    nvgTextAlign(vg, align);
    nvgText(vg, x, y, s.c_str(), nullptr);
}

}  // namespace

/// Hands every finger (and the mouse) on the keys to the grid.
class GridTouch : public GestureRecognizer {
public:
    explicit GridTouch(KeyGrid* grid) : grid(grid) {}
    GestureState recognitionLoop(TouchState touch, MouseState mouse, View*, Sound* sound) override {
        int finger = touch.fingerId;
        if (touch.phase == TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
            finger = KeyGrid::MOUSE;
        }
        if (!enabled || touch.phase == TouchPhase::NONE) return GestureState::FAILED;
        if (state == GestureState::INTERRUPTED && touch.phase != TouchPhase::START) {
            grid->dropTouches();
            return state;
        }
        const bool atOnce = finger == HAND_FINGER;
        if (touch.phase == TouchPhase::START) *sound = atOnce ? SOUND_CLICK : SOUND_FOCUS_CHANGE;
        if (touch.phase == TouchPhase::END && !atOnce) *sound = SOUND_CLICK;
        grid->touch(finger, touch.phase, touch.position);
        return state = touch.phase == TouchPhase::END ? GestureState::END : GestureState::UNSURE;
    }

private:
    KeyGrid* grid;
};

KeyGrid::KeyGrid(Actions actions, SubmitIcon icon, bool withEmotes)
    : actions(std::move(actions)), submitIcon(icon), withEmotes(withEmotes), page(firstLetters()) {
    setFocusable(true);
    setHideHighlight(true);
    setWidth(keys::WIDTH);
    setHeight(keys::HEIGHT);
    rebuild();
    addGestureRecognizer(new GridTouch(this));
    registerAction("", BUTTON_A, [this](View*) {
        if (row.open) {
            typeSymbol(row.symbols[row.selected], row.replaces);
            closeSymbolRow();
            return true;
        }
        haptics::pulse();
        Press press;
        press.from = press.over = focus;
        press.since = getCPUTimeUsec();
        press.done = true;
        press.capital = capitals();
        press.typed = face(at(focus));
        presses[BUTTON_A_PRESS] = press;
        if (at(focus).kind == Kind::Erase) startErasing([this, place = focus]() { return buttonHeld(BUTTON_A) && isFocused() && focus == place; });
        else if (at(focus).kind == Kind::Submit) holdSubmit(BUTTON_A);
        else run(focus, press.capital);
        return true;
    }, true, false, SOUND_CLICK);
    for (auto [button, rows, columns] : {std::tuple(BUTTON_NAV_UP, -1, 0), {BUTTON_NAV_DOWN, 1, 0}, {BUTTON_NAV_LEFT, 0, -1}, {BUTTON_NAV_RIGHT, 0, 1}})
        registerAction("", button, [this, rows = rows, columns = columns](View*) {
            move(rows, columns);
            return true;
        }, true, true, SOUND_FOCUS_CHANGE);
}

void KeyGrid::rebuild() {
    presses.clear();
    flashedSign.clear();
    row.open = false;
    all = keys::rows(page, withEmotes);
    focus.row = std::min(focus.row, (int)all.size() - 1);
    focus.column = std::min(focus.column, (int)all[focus.row].size() - 1);
    Application::requestFrame();
}

void KeyGrid::showEmotes(bool on) {
    if (on == emotesShown()) return;
    page = on ? Page::Emotes : lettersPage;
    focus = on ? Place{0, 0} : Place{2, 4};
    rebuild();
}

void KeyGrid::onFocusGained() {
    View::onFocusGained();
    // On the keys a diagonal push of the stick steps diagonally. The right stick is for
    // the chat beside, never for the keys.
    rightStickBefore = brls::rightStickNavigation;
    brls::axialStickNavigation = false;
    brls::rightStickNavigation = false;
}

void KeyGrid::onFocusLost() {
    View::onFocusLost();
    brls::axialStickNavigation = true;
    brls::rightStickNavigation = rightStickBefore;
    presses.erase(BUTTON_A_PRESS);
    closeSymbolRow();
}

// --- Touch ---

View* KeyGrid::hitTest(Point point) { return getVisibility() == Visibility::VISIBLE && placeAt(point) ? this : nullptr; }

bool KeyGrid::onPointer(Point point) {
    Place place = placeAt(point);
    if (place && !(place == focus)) setFocus(place);
    return (bool)place;
}

// The key under a point; between keys the nearest one.
KeyGrid::Place KeyGrid::placeAt(Point point) {
    float px = point.x - getX(), py = point.y - getY();
    if (px < -SLACK || px > keys::WIDTH + SLACK || py < all.front().front().y - SLACK || py > keys::HEIGHT + SLACK) return {};
    Place best;
    float nearestSoFar = 1e9f;
    for (int r = 0; r < (int)all.size(); r++)
        for (int c = 0; c < (int)all[r].size(); c++) {
            const Key& k = all[r][c];
            float dx = std::max({k.x - px, px - k.x - k.w, 0.0f}), dy = std::max({k.y - py, py - k.y - k.h, 0.0f});
            if (float d = dx * dx + dy * dy; d < nearestSoFar) {
                nearestSoFar = d;
                best = {r, c};
            }
        }
    // The emotes page: around its three keys lie the tabs and the emotes.
    if (emotesShown() && nearestSoFar > SLACK * SLACK) return {};
    return best;
}

void KeyGrid::dropTouches() {
    for (auto it = presses.begin(); it != presses.end();) it = it->first == BUTTON_A_PRESS ? std::next(it) : presses.erase(it);
    closeSymbolRow();
    Application::requestFrame();
}

void KeyGrid::touch(int finger, TouchPhase phase, Point point) {
    Application::requestFrame();
    Place place = placeAt(point);
    if (phase == TouchPhase::START) {
        if (!place) return;
        // Fast typing with two fingers: a key still down types when the next one is
        // touched. Not the keys that may close the keyboard: those wait to be let go.
        std::vector<int> down;
        for (auto& [id, other] : presses)
            if (id != finger && !other.done && other.over) down.push_back(id);
        for (int id : down) {
            auto it = presses.find(id);  // typing one may have changed the page and dropped them
            if (it == presses.end()) continue;
            Kind kind = at(it->second.over).kind;
            if (kind != Kind::Submit && kind != Kind::Emotes) release(it->second);
        }
        if (!(place = placeAt(point))) return;
        closeSymbolRow();
        setFocus(place);
        Application::giveFocus(this);
        Press press;
        press.from = press.over = place;
        press.since = getCPUTimeUsec();
        press.capital = capitals();
        if (at(place).kind == Kind::Erase) {
            press.done = true;
            haptics::pulse();
            startErasing([this, finger]() { return presses.count(finger) > 0; });
        }
        // The Joy-Con's pointer types at the press, like A: the hand is already on
        // its way to the next key. The keys that may close the keyboard wait to be let go.
        const Kind kind = at(place).kind;
        const bool typesNow = finger == HAND_FINGER && kind != Kind::Erase && kind != Kind::Submit && kind != Kind::Emotes;
        press.done |= typesNow;
        if (typesNow) press.typed = face(at(place));
        presses[finger] = press;
        if (typesNow) {
            haptics::pulse();
            run(place, press.capital);  // last: it may rebuild the keys and drop every press
        }
        return;
    }
    auto it = presses.find(finger);
    if (it == presses.end()) return;
    Press& press = it->second;
    if (!(place == press.from)) press.moved = true;
    if (!press.done && finger != HAND_FINGER) press.over = place;
    if (press.ownsRow) selectAt(point.x - getX());
    if (phase != TouchPhase::END) return;
    if (press.ownsRow && row.open) {
        typeSymbol(row.symbols[row.selected], row.replaces);
        closeSymbolRow();
    } else if (!press.done && press.over) {
        release(press);
    }
    presses.erase(finger);  // a page change may have dropped it already
}

// Types the key a finger is on.
void KeyGrid::release(Press& press) {
    press.done = true;
    Place place = press.over;
    if (!place) return;
    haptics::pulse();
    if (at(place).kind == Kind::Erase) {
        flash(place, true);
        if (actions.erase) actions.erase();
        return;
    }
    // Runs last: it may rebuild the keys and drop every press.
    run(place, capitals(), true);
}

void KeyGrid::frame(FrameContext* ctx) {
    Time now = getCPUTimeUsec();
    if (!buttonHeld(BUTTON_A)) presses.erase(BUTTON_A_PRESS);
    for (auto& [id, press] : presses) {
        const bool button = id == BUTTON_A_PRESS, typedAtPress = button || id == HAND_FINGER;
        if (press.moved || press.ownsRow || (press.done && !typedAtPress) || now - press.since < holdTime()) continue;
        if (at(press.from).kind == Kind::Submit && (button || now - press.since < submitHoldTime())) continue;
        if (button && (row.open || !(focus == press.from))) continue;
        hold(press);
        break;  // `hold` may have changed the presses
    }
    eraseStep();
    submitStep();
    if (!presses.empty() || eraseHeld) Application::requestFrame();
    if (now < flashUntil) Application::requestFrameAt(flashUntil + 1000);
    View::frame(ctx);
}

// Held long enough: the only extra symbol is typed at once, several open a row.
void KeyGrid::hold(Press& press) {
    bool replaces = press.done;  // A and the pointer have typed the letter already
    std::vector<std::string> symbols = at(press.from).variants;
    press.moved = true;  // once
    if (at(press.from).kind == Kind::Submit && actions.submitHeld) {
        press.done = true;
        haptics::pulse();
        flash(press.from);
        return actions.submitHeld();
    }
    if (symbols.empty() || at(press.from).kind != Kind::Text) return;
    for (auto& s : symbols)
        if (press.capital) s = keys::upper(s);
    press.done = true;
    haptics::pulse();
    flash(press.from);
    if (symbols.size() == 1) typeSymbol(press.typed = symbols[0], replaces);
    else openRow(press, std::move(symbols), replaces);
}

// --- What keys do ---

void KeyGrid::flash(Place place, bool touched) {
    flashed = place;
    flashedSign = face(at(place));
    flashedByTouch = touched;
    flashUntil = getCPUTimeUsec() + FLASH;
    Application::requestFrame();
}

void KeyGrid::run(Place place, bool capital, bool touched) {
    const Key& k = at(place);
    flash(place, touched);
    auto show = [this](Page next) {
        page = next;
        rebuild();
    };
    switch (k.kind) {
        case Kind::Text:
            actions.type(capital ? keys::upper(k.text) : k.text);
            shifted = false;
            break;
        case Kind::Space: actions.type(" "); break;
        case Kind::Shift: pressShift(); break;
        case Kind::Symbols: show(Page::Symbols); break;
        case Kind::Letters:
            if (emotesShown()) actions.emotes(false);
            else show(lettersPage);
            break;
        case Kind::Language:
            // From the symbols first back to the letters.
            if (page != Page::Symbols) lettersPage = page == Page::Ukrainian ? Page::English : Page::Ukrainian;
            show(lettersPage);
            break;
        case Kind::Emotes: actions.emotes(true); break;
        case Kind::Submit: actions.submit(); break;
        case Kind::Erase: break;  // startErasing()
    }
}

void KeyGrid::pressShift() {
    Time now = getCPUTimeUsec();
    if (capsLock) capsLock = shifted = false;
    else if (shifted && now - shiftAt < DOUBLE_PRESS) capsLock = true;
    else shifted = !shifted;
    shiftAt = now;
}

void KeyGrid::typeSymbol(const std::string& symbol, bool replace) {
    if (replace) actions.erase();
    actions.type(symbol);
    shifted = false;
}

void KeyGrid::openRow(Press& press, std::vector<std::string> symbols, bool replaces) {
    const Key& k = at(press.from);
    press.ownsRow = true;
    row.key = press.from;
    row.open = true;
    row.replaces = replaces;
    float w = symbols.size() * keys::STEP - keys::GAP + ROW_PAD * 2, h = keys::KEY_HEIGHT + ROW_PAD * 2;
    const float middle = k.x + k.w / 2;
    row.frame = Rect(std::clamp(middle - keys::KEY_HEIGHT / 2 - ROW_PAD, 0.0f, keys::WIDTH - w), k.y - h - 2, w, h);
    // The first symbol, the one typed when the finger does not move, stands over the key, also
    // where the edge of the keyboard has pushed the row aside.
    row.selected = std::clamp(cellAt(middle), 0, (int)symbols.size() - 1);
    std::rotate(symbols.begin(), symbols.begin() + 1, symbols.begin() + row.selected + 1);
    row.symbols = std::move(symbols);
    row.fingerAt = -1;
    row.fingerMoved = false;
}

bool KeyGrid::closeSymbolRow() {
    bool was = row.open;
    row.open = false;
    if (was) Application::requestFrame();
    return was;
}

int KeyGrid::cellAt(float x) const { return (int)std::floor((x - row.frame.getMinX() - ROW_PAD) / keys::STEP); }

// A finger that stays where it opened the row keeps the first symbol, whichever cell it is under.
void KeyGrid::selectAt(float x) {
    constexpr float STILL = 12;
    if (!row.open) return;
    if (row.fingerAt < 0) row.fingerAt = x;
    if (std::fabs(x - row.fingerAt) < STILL && !row.fingerMoved) return;
    row.fingerMoved = true;
    row.selected = std::clamp(cellAt(x), 0, (int)row.symbols.size() - 1);
}

void KeyGrid::startErasing(std::function<bool()> held) {
    eraseHeld = std::move(held);
    eraseSince = getCPUTimeUsec();
    erased = 1;
    actions.erase();
    Application::requestFrame();
}

void KeyGrid::holdErase(ControllerButton button) {
    haptics::pulse();
    startErasing([button]() { return buttonHeld(button); });
}

void KeyGrid::eraseStep() {
    if (!eraseHeld) return;
    if (!eraseHeld()) {
        eraseHeld = nullptr;
        return;
    }
    for (int due = erasesDue(getCPUTimeUsec() - eraseSince); erased < due; erased++) actions.erase();
}

void KeyGrid::holdSubmit(ControllerButton button) {
    if (!actions.submitHeld || !buttonHeld(button)) return actions.submit();
    submitButton = button;
    submitSince = getCPUTimeUsec();
    Application::requestFrame();
}

void KeyGrid::submitStep() {
    if (submitButton == _BUTTON_MAX) return;
    const bool onKey = submitButton != BUTTON_A || (isFocused() && at(focus).kind == Kind::Submit), down = buttonHeld(submitButton);
    if (onKey && down && getCPUTimeUsec() - submitSince < submitHoldTime()) return Application::requestFrame();
    submitButton = _BUTTON_MAX;
    // Moved on with A still down: a quick press, not a hold.
    if (!down || !onKey) return actions.submit();
    haptics::pulse();
    actions.submitHeld();
}

// --- Focus ---

int KeyGrid::nearest(int r, float x) const {
    int best = 0;
    for (int c = 1; c < (int)all[r].size(); c++) {
        auto distance = [&](int i) { return std::fabs(all[r][i].x + all[r][i].w / 2 - x); };
        if (distance(c) < distance(best)) best = c;
    }
    return best;
}

void KeyGrid::setFocus(Place place) {
    focus = place;
    Application::requestFrame();
}

void KeyGrid::enter(bool fromAbove, float x) {
    int r = fromAbove ? 0 : (int)all.size() - 1;
    setFocus({r, nearest(r, x - getX())});
    Application::giveFocus(this);
}

void KeyGrid::enterBeside(bool fromLeft) {
    setFocus({0, fromLeft ? 0 : (int)all[0].size() - 1});
    Application::giveFocus(this);
}

// Every edge leads round to the other side.
void KeyGrid::move(int rows, int columns) {
    if (row.open) {
        int count = (int)row.symbols.size();
        if (rows) closeSymbolRow();
        else row.selected = (row.selected + columns + count) % count;
        Application::requestFrame();
        return;
    }
    Place next = focus;
    if (columns) {
        int count = (int)all[focus.row].size();
        next.column = focus.column + columns;
        if ((next.column < 0 || next.column >= count) && emotesShown() && actions.aside(columns)) return;
        next.column = (next.column + count) % count;
    } else {
        int count = (int)all.size();
        float x = at(focus).x + at(focus).w / 2;
        next.row = focus.row + rows;
        if (next.row < 0 || next.row >= count) {
            if (actions.leave && actions.leave(rows > 0, getX() + x)) return;
            next.row = (next.row + count) % count;
        }
        next.column = nearest(next.row, x);
    }
    setFocus(next);
}

// --- Drawing ---

void KeyGrid::drawIcon(NVGcontext* vg, const Key& k, float cx, float cy, NVGcolor color) {
    constexpr float LINE = 2.6f;
    constexpr int MIDDLE = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE;
    switch (k.kind) {
        case Kind::Shift: icons::shift(vg, cx, cy, 14, LINE, color, shifted || capsLock, capsLock); break;
        case Kind::Erase:
            icons::backspace(vg, cx, cy, 17, LINE, color);
            break;
        case Kind::Space:
            nvgBeginPath(vg);
            nvgMoveTo(vg, cx - 13, cy - 3);
            nvgLineTo(vg, cx - 13, cy + 5);
            nvgLineTo(vg, cx + 13, cy + 5);
            nvgLineTo(vg, cx + 13, cy - 3);
            nvgStrokeColor(vg, color);
            nvgStrokeWidth(vg, LINE);
            nvgStroke(vg);
            break;
        case Kind::Symbols: text(vg, "#+=", cx, cy, SPECIAL_SIZE, color, MIDDLE); break;
        case Kind::Letters: text(vg, lettersPage == Page::English ? "ABC" : "АБВ", cx, cy, SPECIAL_SIZE, color, MIDDLE); break;
        case Kind::Language: text(vg, lettersPage == Page::English ? "ENG" : "УКР", cx, cy, SPECIAL_SIZE, color, MIDDLE); break;
        case Kind::Emotes: icons::smile(vg, cx, cy, 14, LINE, color); break;
        case Kind::Submit:
            switch (submitIcon) {
                case SubmitIcon::Send: icons::send(vg, cx, cy, 15, color); break;
                case SubmitIcon::Search: icons::search(vg, cx, cy, 15, LINE, color); break;
                case SubmitIcon::Add: icons::enter(vg, cx, cy, 14, LINE, color); break;
            }
            break;
        case Kind::Text: break;
    }
}

// What is on a key: its letter or its sign.
void KeyGrid::drawFace(NVGcontext* vg, float x, float y, const Key& k) {
    float cx = x + k.w / 2, cy = y + k.h / 2;
    if (k.kind != Kind::Text) return drawIcon(vg, k, cx, cy, a(k.kind == Kind::Submit ? theme::onAccent() : theme::text()));
    text(vg, face(k), cx, cy + 1, LETTER_SIZE, a(theme::text()), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
}

// One figure: the key, and `top` risen from it (as wide as the key or wider). At the key it has
// the key's colour, which turns into the bubble's on the way up.
void KeyGrid::drawRisen(NVGcontext* vg, float x, float y, const Rect& top, const Key& k) {
    constexpr float TURN = 30, SHADOW = 12;
    const float left = x + top.getMinX(), right = x + top.getMaxX(), up = y + top.getMinY(), shoulder = y + top.getMaxY();
    const float keyLeft = x + k.x, keyRight = keyLeft + k.w, keyTop = y + k.y, bottom = keyTop + k.h;
    const float leftArm = std::min((keyLeft - left) / 2, CORNER), rightArm = std::min((right - keyRight) / 2, CORNER);

    for (auto& box : {Rect(left, up, right - left, shoulder - up), Rect(keyLeft, up, k.w, bottom - up)}) {
        nvgBeginPath(vg);
        nvgRect(vg, box.getMinX() - SHADOW, box.getMinY() - SHADOW, box.getWidth() + 2 * SHADOW, box.getHeight() + 2 * SHADOW);
        nvgFillPaint(vg, nvgBoxGradient(vg, box.getMinX(), box.getMinY() + 3, box.getWidth(), box.getHeight(), CORNER, SHADOW,
                                        a(theme::overlay(0.35f)), a(theme::overlay(0))));
        nvgFill(vg);
    }

    auto corner = [vg](float cx, float cy, float ex, float ey, float r) {
        if (r > 0.5f) nvgArcTo(vg, cx, cy, ex, ey, r);
        else nvgLineTo(vg, cx, cy);
    };
    nvgBeginPath(vg);
    nvgMoveTo(vg, left + CORNER, up);
    corner(right, up, right, shoulder, CORNER);
    corner(right, shoulder, keyRight, shoulder, rightArm);
    corner(keyRight, shoulder, keyRight, bottom, rightArm);
    corner(keyRight, bottom, keyLeft, bottom, CORNER);
    corner(keyLeft, bottom, keyLeft, shoulder, CORNER);
    corner(keyLeft, shoulder, left, shoulder, leftArm);
    corner(left, shoulder, left, up, leftArm);
    corner(left, up, left + CORNER, up, CORNER);
    nvgClosePath(vg);
    nvgFillPaint(vg, nvgLinearGradient(vg, 0, shoulder - TURN, 0, keyTop + TURN / 2, a(theme::bubble()), a(theme::pill())));
    nvgFill(vg);
    nvgStrokeColor(vg, a(theme::bubbleEdge()));
    nvgStrokeWidth(vg, 1);
    nvgStroke(vg);
    drawFace(vg, keyLeft, keyTop, k);
}

// A finger hides the key it is on: what it types stands above.
void KeyGrid::drawBubble(NVGcontext* vg, float x, float y, const Key& k, const std::string& sign) {
    const Rect top(k.x, k.y - BUBBLE_GAP - keys::KEY_HEIGHT, k.w, keys::KEY_HEIGHT);
    drawRisen(vg, x, y, top, k);
    text(vg, sign, x + top.getMidX(), y + top.getMidY() + 1, SIGN_SIZE, a(theme::text()), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
}

// Nothing hides a key pressed with a button or the pointer: it only grows for that moment.
void KeyGrid::drawGrown(NVGcontext* vg, float x, float y, const Key& k, const std::string& sign) {
    const float w = k.w * GROWN, h = k.h * GROWN, cx = x + k.x + k.w / 2, cy = y + k.y + k.h / 2;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, cx - w / 2, cy - h / 2, w, h, CORNER * GROWN);
    nvgFillColor(vg, a(lighter(theme::pill())));
    nvgFill(vg);
    nvgStrokeColor(vg, a(theme::bubbleEdge()));
    nvgStrokeWidth(vg, 1);
    nvgStroke(vg);
    text(vg, sign, cx, cy + 1, LETTER_SIZE * GROWN, a(theme::text()), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
}

void KeyGrid::drawRow(NVGcontext* vg, float x, float y) {
    drawRisen(vg, x, y, row.frame, at(row.key));
    float rx = x + row.frame.getMinX(), ry = y + row.frame.getMinY();
    for (size_t i = 0; i < row.symbols.size(); i++) {
        float kx = rx + ROW_PAD + i * keys::STEP, ky = ry + ROW_PAD;
        if ((int)i == row.selected) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, kx, ky, keys::KEY_HEIGHT, keys::KEY_HEIGHT, CORNER);
            nvgFillColor(vg, a(lighter(theme::bubble())));
            nvgFill(vg);
            nvgStrokeColor(vg, a(theme::focus()));
            nvgStrokeWidth(vg, 2);
            nvgStroke(vg);
        }
        text(vg, row.symbols[i], kx + keys::KEY_HEIGHT / 2, ky + keys::KEY_HEIGHT / 2 + 1, SIGN_SIZE, a(theme::text()), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    }
}

void KeyGrid::draw(NVGcontext* vg, float x, float y, float, float, Style, FrameContext*) {
    bool showFlash = getCPUTimeUsec() < flashUntil;
    // The plates of one colour in one drawing, then all the letters, then all
    // the small symbols (texts alike and in a row become one call too).
    struct Plates {
        NVGcolor color;
        std::vector<const Key*> keys;
    };
    std::vector<Plates> plates;
    for (int r = 0; r < (int)all.size(); r++)
        for (int c = 0; c < (int)all[r].size(); c++) {
            const Key& k = all[r][c];
            Place place{r, c};
            bool lit = showFlash && flashed == place;
            for (auto& [id, press] : presses) lit |= press.over == place;
            NVGcolor color = k.kind == Kind::Submit                             ? theme::accent()
                             : k.kind == Kind::Text || k.kind == Kind::Space ? theme::pill()
                                                                                : theme::raised();
            if (lit) color = lighter(color);
            auto same = std::find_if(plates.begin(), plates.end(), [&](const Plates& p) { return std::memcmp(&p.color, &color, sizeof(color)) == 0; });
            if (same == plates.end()) same = plates.insert(plates.end(), Plates{color, {}});
            same->keys.push_back(&k);
        }
    for (auto& group : plates) {
        nvgBeginPath(vg);
        for (const Key* k : group.keys) nvgRoundedRect(vg, x + k->x, y + k->y, k->w, k->h, CORNER);
        nvgFillColor(vg, a(group.color));
        nvgFill(vg);
    }
    for (auto& keysInRow : all)
        for (auto& k : keysInRow) drawFace(vg, x + k.x, y + k.y, k);
    for (auto& keysInRow : all)
        for (auto& k : keysInRow) {
            if (k.kind != Kind::Text || k.variants.empty()) continue;
            const std::string& first = k.variants.front();
            text(vg, capitals() ? keys::upper(first) : first, x + k.x + k.w - 7, y + k.y + 4, CORNER_SIZE, a(theme::muted()), NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
        }
    // The keys with signs that are pressed or have just typed, over their neighbours.
    Place grown;
    auto show = [&](Place place, const std::string& sign, bool touched) {
        const Key& k = at(place);
        if (k.kind != Kind::Text || row.open) return;
        if (touched) return drawBubble(vg, x, y, k, sign);
        drawGrown(vg, x, y, k, sign);
        grown = place;
    };
    bool pressedNow = false;
    for (auto& [id, press] : presses) pressedNow |= press.over == flashed;
    if (showFlash && !pressedNow && !flashedSign.empty()) show(flashed, flashedSign, flashedByTouch);
    for (auto& [id, press] : presses)
        if (press.over) show(press.over, press.typed.empty() ? face(at(press.over)) : press.typed, id != BUTTON_A_PRESS && id != HAND_FINGER);
    if (isFocused() && Application::getInputType() == InputType::GAMEPAD && !(row.open && row.key == focus)) {
        Key k = at(focus);
        if (grown == focus) {
            k.x -= k.w * (GROWN - 1) / 2;
            k.y -= k.h * (GROWN - 1) / 2;
            k.w *= GROWN;
            k.h *= GROWN;
        }
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + k.x - 1, y + k.y - 1, k.w + 2, k.h + 2, CORNER + 1);
        nvgStrokeColor(vg, a(theme::focus()));
        nvgStrokeWidth(vg, 3);
        nvgStroke(vg);
    }
    if (emotesShown()) {
        nvgBeginPath(vg);
        nvgRect(vg, x + keys::EMOTE_KEYS_X - 10, y + 6, 2, keys::DIGIT_HEIGHT - 12);
        nvgFillColor(vg, a(theme::line(nvgRGB(74, 74, 85))));
        nvgFill(vg);
    }
    if (row.open) drawRow(vg, x, y);
}

}  // namespace twns
