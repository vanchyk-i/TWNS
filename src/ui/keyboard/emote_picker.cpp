#include "ui/keyboard/emote_picker.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/emotes.hpp"
#include "ui/haptics.hpp"
#include "ui/icons.hpp"
#include "ui/keyboard/key_layout.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace twns {

using namespace brls;
using Source = EmoteCatalog::Source;

namespace {

// The tabs share the top row with the keyboard's three keys.
constexpr float TAB_W = keys::EMOTE_TAB_W, TAB_H = keys::DIGIT_HEIGHT;
constexpr float TAB_STEP = TAB_W + keys::GAP;
constexpr float LIST_TOP = TAB_H + keys::GAP;
constexpr float CELL = 80, CELL_STEP = 92;
constexpr int COLUMNS = 9;
constexpr float TITLE_H = 44, TITLE_STEP = 52;
constexpr float STAR_W = 56;       // of a title's strip, at its left end
constexpr float DRAG_FROM = 12;    // a finger moved this far scrolls
constexpr float FRICTION = 4;      // 1/s, of a flick

const Source SOURCES[] = {Source::Channel, Source::Twitch, Source::SevenTv, Source::Emoji};
const char* const TAB_NAMES[] = {"keyboard/emotes_channel", "keyboard/emotes_twitch", "keyboard/emotes_7tv", "keyboard/emotes_emoji"};

// Kept while the app runs: the tab last used and the opened groups (all start closed).
int currentTab = 0;
std::set<std::string>& openGroups() {
    static std::set<std::string> set;
    return set;
}

std::vector<std::string>& stars() {
    static auto list = Settings::instance().get<std::vector<std::string>>(key::EMOTE_STARS, {});
    return list;
}

// The cells are big: the double-size picture instead of the small one the chat uses.
std::string sharper(std::string url) {
    for (auto [small, big] : {std::pair<std::string, std::string>{"/1.0", "/2.0"}, {"/1x.webp", "/2x.webp"}})
        if (url.size() > small.size() && url.compare(url.size() - small.size(), small.size(), small) == 0)
            return url.replace(url.size() - small.size(), small.size(), big);
    return url;
}

// A set of the open tab, in openGroups() and stars().
std::string keyOf(const std::string& title) { return std::to_string(currentTab) + "\t" + title; }

bool isEmoji(const EmoteCatalog::Emote& e) { return (unsigned char)e.name[0] >= 0xE0; }

void text(NVGcontext* vg, const std::string& s, float x, float y, float size, NVGcolor color, int align) {
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, size);
    nvgFillColor(vg, color);
    nvgTextAlign(vg, align | NVG_ALIGN_MIDDLE);
    nvgText(vg, x, y, s.c_str(), nullptr);
}

void plate(NVGcontext* vg, float x, float y, float w, float h, float radius, NVGcolor color) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, radius);
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void focusFrame(NVGcontext* vg, float x, float y, float w, float h, NVGcolor color) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x - 2, y - 2, w + 4, h + 4, 10);
    nvgStrokeColor(vg, color);
    nvgStrokeWidth(vg, 3);
    nvgStroke(vg);
}

}  // namespace

/// A tap picks; a finger that moves scrolls the list.
class PickerTouch : public GestureRecognizer {
public:
    explicit PickerTouch(EmotePicker* picker) : picker(picker) {}
    GestureState recognitionLoop(TouchState touch, MouseState mouse, View*, Sound*) override {
        if (touch.phase == TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
        }
        if (!enabled || touch.phase == TouchPhase::NONE) return GestureState::FAILED;
        picker->touch(touch.phase, touch.position);
        return state = touch.phase == TouchPhase::END ? GestureState::END : GestureState::UNSURE;
    }

private:
    EmotePicker* picker;
};

EmotePicker::EmotePicker(std::shared_ptr<EmoteCatalog> c, std::function<void(const Emote&)> pick)
    : catalog(std::move(c)), onPick(std::move(pick)) {
    setFocusable(true);
    setHideHighlight(true);
    addGestureRecognizer(new PickerTouch(this));
    registerAction("", BUTTON_A, [this](View*) {
        activate(focusedRow, focusedColumn);
        return true;
    }, true, false, SOUND_CLICK);
    for (auto [button, dr, dc] : {std::tuple(BUTTON_NAV_UP, -1, 0), {BUTTON_NAV_DOWN, 1, 0}, {BUTTON_NAV_LEFT, 0, -1}, {BUTTON_NAV_RIGHT, 0, 1}})
        registerAction("", button, [this, dr = dr, dc = dc](View*) {
            move(dr, dc);
            return true;
        }, true, true, SOUND_FOCUS_CHANGE);
}

EmotePicker::~EmotePicker() {
    catalog->onChanged = nullptr;  // it may outlive the keyboard
    close();
}

void EmotePicker::close() { emotes::windowShows({}); }

void EmotePicker::open() {
    catalog->load();
    catalog->onChanged = [this](Source source) {
        if (source == SOURCES[currentTab]) show(source);
    };
    focusedRow = TABS;
    focusedColumn = currentTab;
    scroll = scrollTo = 0;
    show(SOURCES[currentTab]);
}

void EmotePicker::show(Source source) {
    groups = catalog->groups(source);
    // The channel's own emotes are one group: no strip over them.
    if (groups.size() == 1 && source == Source::Channel) groups[0].title.clear();
    // The sets with a star first, the one that got it last before the others.
    const auto& starred = stars();
    auto place = [&starred](const EmoteCatalog::Group& g) { return std::find(starred.begin(), starred.end(), keyOf(g.title)) - starred.begin(); };
    std::stable_sort(groups.begin(), groups.end(), [&place](const auto& a, const auto& b) { return place(a) < place(b); });
    layoutRows();
}

std::string EmotePicker::groupKey(int group) const { return keyOf(groups[group].title); }

void EmotePicker::layoutRows() {
    rows.clear();
    float y = 0;
    for (int g = 0; g < (int)groups.size(); g++) {
        bool titled = !groups[g].title.empty();
        if (titled) {
            rows.push_back({y, g, true, 0, 2});
            y += TITLE_STEP;
        }
        if (titled && !openGroups().count(groupKey(g))) continue;
        size_t count = groups[g].emotes.size();
        for (size_t first = 0; first < count; first += COLUMNS) {
            rows.push_back({y, g, false, first, std::min(count - first, (size_t)COLUMNS)});
            y += CELL_STEP;
        }
    }
    contentHeight = y;
    if (focusedRow >= (int)rows.size()) focusedRow = rows.empty() ? TABS : (int)rows.size() - 1;
    if (focusedColumn >= columnsIn(focusedRow)) focusedColumn = focusedRow == TABS ? currentTab : columnsIn(focusedRow) - 1;
    clampScroll();
    Application::requestFrame();
}

void EmotePicker::toggle(int group) {
    std::string key = groupKey(group);
    if (!openGroups().erase(key)) openGroups().insert(key);
    layoutRows();
    focusTitle(key, NAME);  // the strip may have moved
}

void EmotePicker::focusTitle(const std::string& key, int column) {
    for (int r = 0; r < (int)rows.size(); r++)
        if (rows[r].title && groupKey(rows[r].group) == key) {
            focusedRow = r;
            focusedColumn = column;
        }
}

// The set goes to its new place; the list stays where a finger or the pointer left it.
void EmotePicker::star(int group) {
    const std::string key = groupKey(group);
    auto& starred = stars();
    if (auto old = std::find(starred.begin(), starred.end(), key); old != starred.end()) starred.erase(old);
    else starred.insert(starred.begin(), key);
    Settings::instance().set<std::vector<std::string>>(key::EMOTE_STARS, starred);
    haptics::pulse();
    show(SOURCES[currentTab]);
    focusTitle(key, STAR);
    if (Application::getInputType() == InputType::GAMEPAD && !brls::pointerLeads) scrollToFocus();
}

void EmotePicker::activate(int row, int column) {
    if (row == TABS) {
        haptics::pulse();
        currentTab = column;
        scroll = scrollTo = speed = 0;
        catalog->load();
        return show(SOURCES[currentTab]);
    }
    if (row >= (int)rows.size()) return;
    const Row& r = rows[row];
    if (r.title) return column == STAR ? star(r.group) : toggle(r.group);
    const Emote& emote = groups[r.group].emotes[r.first + column];
    // A picture still on its way types nothing: one cannot see what it would be.
    if (!isEmoji(emote) && !emotes::ready(sharper(emote.url))) return;
    haptics::pulse();
    onPick(emote);
}

// --- Scrolling and touch ---

float EmotePicker::listHeight() { return getHeight() - LIST_TOP; }

void EmotePicker::clampScroll() {
    float most = std::max(0.0f, contentHeight - listHeight());
    scroll = std::clamp(scroll, 0.0f, most);
    scrollTo = std::clamp(scrollTo, 0.0f, most);
}

View* EmotePicker::hitTest(Point point) { return getVisibility() == Visibility::VISIBLE && getFrame().pointInside(point) ? this : nullptr; }

void EmotePicker::touch(TouchPhase phase, Point point) {
    Time now = getCPUTimeUsec();
    Application::requestFrame();
    if (phase == TouchPhase::START) {
        touching = true;
        // A touch stops a flick; that touch does not pick anything.
        dragging = std::fabs(speed) > 60;
        speed = 0;
        gliding = false;
        touchFrom = point;
        lastY = point.y;
        lastTouch = now;
        return;
    }
    if (!touching) return;
    bool onList = touchFrom.y > getY() + LIST_TOP;
    if (onList && !dragging && std::fabs(point.y - touchFrom.y) > DRAG_FROM) dragging = true;
    float moved = lastY - point.y, seconds = std::max(1.0f, (float)(now - lastTouch)) / 1e6f;
    if (dragging && onList) {
        scroll += moved;
        clampScroll();
        if (phase != TouchPhase::END) speed = speed * 0.6f + moved / std::max(seconds, 0.004f) * 0.4f;
    }
    lastY = point.y;
    lastTouch = now;
    if (phase != TouchPhase::END) return;
    touching = false;
    if (!dragging) tap(point);
}

void EmotePicker::tap(Point point) {
    Application::giveFocus(this);
    int row, column;
    if (!cellAt(point, row, column)) return;
    focusedRow = row;
    focusedColumn = column;
    activate(row, column);
}

bool EmotePicker::onPointer(Point point) {
    int row, column;
    if (!cellAt(point, row, column)) return false;
    if (row != focusedRow || column != focusedColumn) Application::requestFrame();
    focusedRow = row;
    focusedColumn = column;
    return true;
}

bool EmotePicker::stickScroll(float, float dy) {
    if (dy == 0 || contentHeight <= listHeight()) return false;
    scroll += dy;
    speed = 0;
    gliding = false;
    clampScroll();
    Application::requestFrame();
    return true;
}

bool EmotePicker::cellAt(Point point, int& atRow, int& atColumn) {
    float x = point.x - getX(), y = point.y - getY();
    if (y < TAB_H) {
        atRow = TABS;
        atColumn = (int)(x / TAB_STEP);
        return atColumn >= 0 && atColumn <= 3;
    }
    if (y < LIST_TOP) return false;
    y += scroll - LIST_TOP;
    for (int r = 0; r < (int)rows.size(); r++) {
        const Row& row = rows[r];
        if (y < row.y || y >= row.y + (row.title ? TITLE_H : CELL)) continue;
        int column = row.title ? (x < STAR_W ? STAR : NAME) : (int)std::floor((x - columnX(r, 0)) / CELL_STEP + 0.5f);
        if (column < 0 || column >= (int)row.count) return false;
        atRow = r;
        atColumn = column;
        return true;
    }
    return false;
}

void EmotePicker::frame(FrameContext* ctx) {
    Time now = getCPUTimeUsec();
    float dt = lastStep ? std::min(0.1f, (now - lastStep) / 1e6f) : 0;
    lastStep = now;
    if (gliding) {
        scroll += (scrollTo - scroll) * (1 - std::exp(-dt * 14));
        if (std::fabs(scrollTo - scroll) < 0.5f) {
            scroll = scrollTo;
            gliding = false;
        }
    } else if (!touching && speed != 0) {
        float before = scroll;
        scroll += speed * dt;
        speed *= std::exp(-dt * FRICTION);
        clampScroll();
        if (std::fabs(speed) < 20 || (dt > 0 && scroll == before)) speed = 0;
    }
    if (gliding || speed != 0) Application::requestFrame();
    else lastStep = 0;
    View::frame(ctx);
}

// --- Focus ---

int EmotePicker::columnsIn(int row) { return row == TABS ? 4 : (int)rows[row].count; }

float EmotePicker::columnX(int row, int column) {
    if (row == TABS) return column * TAB_STEP + TAB_W / 2;
    if (rows[row].title) return column == STAR ? STAR_W / 2 : getWidth() / 2;
    float margin = (getWidth() - (COLUMNS - 1) * CELL_STEP - CELL) / 2;
    return margin + column * CELL_STEP + CELL / 2;
}

void EmotePicker::focusRow(int row, float x) {
    focusedRow = row;
    const bool title = row != TABS && rows[row].title;
    focusedColumn = title ? NAME : 0;
    for (int c = 1; !title && c < columnsIn(row); c++)
        if (std::fabs(columnX(row, c) - x) < std::fabs(columnX(row, focusedColumn) - x)) focusedColumn = c;
    scrollToFocus();
}

int EmotePicker::firstVisibleRow() {
    for (int r = 0; r < (int)rows.size(); r++)
        if (rows[r].y >= scroll - 1) return r;
    return (int)rows.size() - 1;
}

void EmotePicker::enter(bool fromAbove, float x) {
    if (fromAbove || rows.empty()) {
        focusRow(TABS, x - getX());
    } else {
        int r = firstVisibleRow();
        while (r + 1 < (int)rows.size() && rows[r + 1].y + CELL <= scroll + listHeight()) r++;
        focusRow(r, x - getX());
    }
    Application::giveFocus(this);
}

void EmotePicker::enterTab(bool last) {
    focusedRow = TABS;
    focusedColumn = last ? 3 : 0;
    Application::requestFrame();
    Application::giveFocus(this);
}

// Up from the list goes to the tabs and past them to what is above, or round to the end
// of the list; the last tab leads to the keys beside.
void EmotePicker::move(int dr, int dc) {
    Application::requestFrame();
    if (dc) {
        int count = columnsIn(focusedRow);
        if (focusedRow == TABS && (focusedColumn + dc < 0 || focusedColumn + dc >= count)) return onBeside(dc > 0);
        focusedColumn = (focusedColumn + dc + count) % count;
        return;
    }
    float x = columnX(focusedRow, focusedColumn);
    if (focusedRow == TABS) {
        if ((dr < 0 && onLeave(getX() + x)) || rows.empty()) return;
        return focusRow(dr < 0 ? (int)rows.size() - 1 : firstVisibleRow(), x);
    }
    if (focusedRow + dr >= (int)rows.size()) return focusRow(TABS, x);
    focusRow(focusedRow + dr < 0 ? TABS : focusedRow + dr, x);
}

// The focused row goes to the middle of the list.
void EmotePicker::scrollToFocus() {
    Application::requestFrame();
    if (focusedRow == TABS) return;
    scrollTo = rows[focusedRow].y + CELL / 2 - listHeight() / 2;
    clampScroll();
    speed = 0;
    gliding = true;
}

// --- Drawing ---

void EmotePicker::drawTabs(NVGcontext* vg, float x, float y) {
    for (int i = 0; i < 4; i++) {
        float tx = x + i * TAB_STEP;
        plate(vg, tx, y, TAB_W, TAB_H, 8, a(i == currentTab ? theme::accent() : theme::raised()));
        text(vg, tr(TAB_NAMES[i]), tx + TAB_W / 2, y + TAB_H / 2, 22, a(i == currentTab ? theme::onAccent() : theme::text()), NVG_ALIGN_CENTER);
    }
}

void EmotePicker::drawTitle(NVGcontext* vg, float x, float y, const Row& row, bool focused) {
    const auto& group = groups[row.group];
    float w = getWidth(), middle = y + TITLE_H / 2;
    plate(vg, x, y, w, TITLE_H, 8, a(theme::raised()));
    const auto& starred = stars();
    const bool on = std::find(starred.begin(), starred.end(), groupKey(row.group)) != starred.end();
    icons::star(vg, x + STAR_W / 2, middle, 11, a(on ? theme::starred() : theme::muted()), on);
    text(vg, group.title, x + STAR_W + 6, middle, 20, a(theme::text()), NVG_ALIGN_LEFT);
    text(vg, std::to_string(group.emotes.size()), x + w - 46, middle, 20, a(theme::muted()), NVG_ALIGN_RIGHT);
    icons::chevron(vg, x + w - 24, middle, 6, 2.2f, a(theme::muted()), !openGroups().count(groupKey(row.group)));
    if (!focused) return;
    if (focusedColumn == STAR) focusFrame(vg, x, y, STAR_W, TITLE_H, a(theme::focus()));
    else focusFrame(vg, x + STAR_W, y, w - STAR_W, TITLE_H, a(theme::focus()));
}

void EmotePicker::drawCell(NVGcontext* vg, float x, float y, const Emote& emote, const std::string& url, bool focused) {
    constexpr float INSET = 4;
    plate(vg, x, y, CELL, CELL, 8, a(theme::raised()));
    const emotes::Image* img = emotes::ready(url);
    if (img && img->width > 0) {
        float scale = (CELL - INSET * 2) / std::max(img->width, img->height), w = img->width * scale, h = img->height * scale;
        float ix = x + (CELL - w) / 2, iy = y + (CELL - h) / 2;
        nvgBeginPath(vg);
        nvgRect(vg, ix, iy, w, h);
        nvgFillPaint(vg, emotes::paint(vg, *img, true, ix, iy, w, h, a(nvgRGB(255, 255, 255)).a));
        nvgFill(vg);
    } else if (isEmoji(emote)) {
        text(vg, emote.name, x + CELL / 2, y + CELL / 2, 50, a(theme::text()), NVG_ALIGN_CENTER);
    }
    if (focused) focusFrame(vg, x, y, CELL, CELL, a(theme::focus()));
}

void EmotePicker::draw(NVGcontext* vg, float x, float y, float width, float height, Style, FrameContext*) {
    bool showFocus = isFocused() && Application::getInputType() == InputType::GAMEPAD;
    drawTabs(vg, x, y);
    if (showFocus && focusedRow == TABS) focusFrame(vg, x + focusedColumn * TAB_STEP, y, TAB_W, TAB_H, a(theme::focus()));
    if (rows.empty()) {
        emotes::windowShows({});
        return text(vg, tr("keyboard/emotes_empty"), x, y + LIST_TOP + 20, 18, a(theme::muted()), NVG_ALIGN_LEFT);
    }
    float top = y + LIST_TOP, bottom = y + height;
    nvgSave(vg);
    nvgIntersectScissor(vg, x - 4, top - 4, width + 8, bottom - top + 4);
    std::vector<std::string> shown;
    for (int r = 0; r < (int)rows.size(); r++) {
        const Row& row = rows[r];
        float ry = top + row.y - scroll;
        if (ry + CELL < top) continue;
        if (ry > bottom) break;
        if (row.title) {
            drawTitle(vg, x, ry, row, showFocus && r == focusedRow);
            continue;
        }
        for (int c = 0; c < (int)row.count; c++) {
            const Emote& emote = groups[row.group].emotes[row.first + c];
            shown.push_back(sharper(emote.url));
            drawCell(vg, x + columnX(r, c) - CELL / 2, ry, emote, shown.back(), showFocus && r == focusedRow && c == focusedColumn);
        }
    }
    nvgRestore(vg);
    emotes::windowShows(shown);
}

}  // namespace twns
