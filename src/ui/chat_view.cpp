#include "ui/chat_view.hpp"

#include "core/i18n.hpp"
#include "player/video_blur.hpp"
#include "twitch/demo.hpp"
#include "ui/haptics.hpp"
#include "ui/icons.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <yoga/Yoga.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace twns {

using namespace brls;

namespace {

/// Lines kept while the chat is live, whatever the history setting says.
constexpr size_t MIN_LINES = 80;
constexpr float OLDER_ROOM = 48 + 8 + 6;  // the button for older messages with its margins
constexpr float REPLY_INDENT = 18;
constexpr int LINES_AT_ONCE = 4;       // a frame, while the chat's own height is not filled
constexpr Time BUILD_TIME = 3000;      // µs a frame for the lines above it
constexpr Time SETTLE_TIME = 300000;   // after the last change of size, before those are built
constexpr double NUDGE_SECONDS = 0.2;  // after a finger or the stick has let the chat go
constexpr float STEP = 90;  // one press of up or down
constexpr float BUTTON_GAP = 10;  // the chat's buttons from its edges
constexpr float BUTTON_SIZE = 40;  // as the field; the drag handle too

// Holding a finger still on a message opens its menu as soon as the hold time
// is up (with a short buzz), the message lit meanwhile. Moving first is a scroll. The
// chat moves only by its drag handle (ChatPanel::dragHandle).
class MessageHoldRecognizer : public brls::GestureRecognizer {
public:
    explicit MessageHoldRecognizer(ChatPanel* panel) : panel(panel) {}
    brls::GestureState recognitionLoop(brls::TouchState touch, brls::MouseState mouse, brls::View*, brls::Sound*) override {
        if (!enabled) return brls::GestureState::FAILED;
        // A mouse (desktop) counts as a finger.
        if (touch.phase == brls::TouchPhase::NONE && mouse.leftButton != brls::TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
        }
        switch (touch.phase) {
            case brls::TouchPhase::START:
                start = touch.position;
                startTime = brls::getCPUTimeUsec();
                state = brls::GestureState::UNSURE;
                waiting = !panel->onDragHandle(start);
                panel->setPressing(waiting);
                break;
            case brls::TouchPhase::STAY:
                // A real finger drifts a few points while it holds still, and
                // the chat's scrolling takes over after 6 and interrupts this recognizer.
                // Its own "waiting" flag keeps the hold alive up to 14 points.
                if (!waiting) break;
                if (float dx = touch.position.x - start.x, dy = touch.position.y - start.y; dx * dx + dy * dy > 14 * 14) {
                    finish(brls::GestureState::FAILED);  // a scroll, not a hold
                } else if ((brls::getCPUTimeUsec() - startTime) / 1e6 >= ChatPanel::HOLD_SECONDS) {
                    finish(brls::GestureState::START);
                    ChatLine* line = panel->lineAt(start);
                    bool menu = line && line->message.kind == twitch::ChatMessage::Kind::Message &&
                                !line->message.text.empty() && panel->onMessageHold;
                    brls::Logger::info("chat: hold at {:.0f},{:.0f} → {}", start.x, start.y,
                                       !line ? "no message there" : menu ? "menu opened" : "message without text");
                    if (!menu) break;
                    ChatLine::held = line;
                    haptics::pulse();
                    panel->onMessageHold(line->message, start);
                }
                break;
            case brls::TouchPhase::END:
                if (state == brls::GestureState::START || state == brls::GestureState::STAY) state = brls::GestureState::END;
                else state = brls::GestureState::FAILED;
                finish(state);
                break;
            default:
                break;
        }
        return state;
    }

private:
    void finish(brls::GestureState s) {
        state = s;
        waiting = false;
        panel->setPressing(false);
    }
    ChatPanel* panel;
    brls::Point start;
    brls::Time startTime = 0;
    bool waiting = false;  // finger down, not yet held long enough
};

// A button of the chat: lit under the pointer as strongly as a message with its menu open, and
// without an outline.
class ChatButton : public Box {
public:
    using Box::Box;
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        if (pointerLeads && Application::getLit() == this) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, w, h, 8);
            nvgFillColor(vg, a(nvgRGBAf(1, 1, 1, ChatLine::HELD)));
            nvgFill(vg);
        }
        Box::draw(vg, x, y, w, h, style, ctx);
    }
    bool lightsUnderPointer() override { return true; }
};

// The messages, one under another, and the plates under their words.
class Messages : public Box {
public:
    explicit Messages(View* window) : Box(Axis::COLUMN), window(window) {}
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        const float top = window->getY(), bottom = top + window->getHeight();
        std::vector<ChatLine*> near;  // those in sight and one more on each side: its plate may reach in
        for (auto* child : getChildren()) {
            auto* line = static_cast<ChatLine*>(child);
            if (line->getY() + line->getHeight() < top) near.clear();
            near.push_back(line);
            if (line->getY() > bottom) break;
        }
        ChatLine::drawPlates(vg, near);
        Box::draw(vg, x, y, w, h, style, ctx);
    }

private:
    View* window;
};

// The chat's emotes button: a smiley.
class SmileIcon : public View {
public:
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        icons::smile(vg, x + w / 2, y + h / 2, std::min(w, h) * 0.28f, 2.2f, a(theme::text()));
    }
};

// The handle answers to the touch itself, not only to the first movement.
class DragTouch : public GestureRecognizer {
public:
    enum class Step { Down, Moved, Up };
    explicit DragTouch(std::function<void(Step, Point)> on) : on(std::move(on)) {}
    GestureState recognitionLoop(TouchState touch, MouseState mouse, View*, Sound*) override {
        if (touch.phase == TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
        }
        if (touch.phase == TouchPhase::START) {
            on(Step::Down, touch.position);
            return state = GestureState::START;  // interrupts the chat's scrolling
        }
        if (touch.phase == TouchPhase::STAY) {
            on(Step::Moved, touch.position);
            return state = GestureState::STAY;
        }
        if (touch.phase == TouchPhase::END) on(Step::Up, touch.position);
        return state = GestureState::FAILED;
    }

private:
    std::function<void(Step, Point)> on;
};

// Four arrows, the sign for "move this".
class DragIcon : public View {
public:
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        icons::move(vg, x + w / 2, y + h / 2, std::min(w, h) * 0.34f, 2.0f, a(theme::text()));
    }
};
}  // namespace

ChatPanel::ChatPanel() : Box(Axis::COLUMN) {
    setBackgroundColor(theme::panel());
    setLineColor(theme::line());
    setLineLeft(1);
    header = makeLabel(" ", 20, theme::text());  // only with setBare
    header->setHeight(51);
    header->setMarginLeft(16);
    header->setVisibility(Visibility::GONE);
    addView(header);
    lines = new Box(Axis::COLUMN);
    lines->setGrow(1);
    lines->setJustifyContent(JustifyContent::FLEX_END);
    lines->setPadding(8, 16, 6, 16);
    lines->setClipsToBounds(true);
    column = new Box(Axis::COLUMN);
    column->setShrink(0);
    olderBox = new Box(Axis::ROW);
    olderBox->setHeight(48);
    olderBox->setMarginTop(8);
    olderBox->setMarginBottom(6);
    olderBox->setJustifyContent(JustifyContent::CENTER);
    olderBox->setAlignItems(AlignItems::CENTER);
    olderBox->setCornerRadius(8);
    olderBox->setBackgroundColor(theme::pill());
    olderLabel = makeLabel(" ", 17, theme::text());
    olderBox->addView(olderLabel);
    olderBox->setVisibility(Visibility::GONE);
    olderBox->addGestureRecognizer(new TapGestureRecognizer(olderBox, [this]() {
        if (olderState == Older::Ready && onOlderRequested) onOlderRequested();
    }));
    column->addView(olderBox);
    stack = new Messages(lines);
    stack->setShrink(0);
    column->addView(stack);
    lines->addView(column);
    // The buttons in the bottom row: drawn before the messages (a read-only chat's text
    // runs over the gear); their touch zones are separate boxes added last.
    auto corner = [this](View* icon) {
        auto* b = new Box(Axis::ROW);
        b->setPositionType(PositionType::ABSOLUTE);
        b->setJustifyContent(JustifyContent::CENTER);
        b->setAlignItems(AlignItems::CENTER);
        b->setCornerRadius(8);
        b->addView(icon);
        addView(b);
        return b;
    };
    auto picture = [this](const char* name, float size) {
        auto* img = new Image();
        img->setImageFromRes(std::string("icons/") + name + ".png");
        img->setWidth(size);
        img->setHeight(size);
        return img;
    };
    gear = corner(picture("settings", 26));
    rewards = corner(picture("rewards", 28));  // fills 83 %: as big to the eye as the gear
    auto* smileIcon = new SmileIcon();
    smileIcon->setWidth(BUTTON_SIZE);
    smileIcon->setHeight(BUTTON_SIZE);
    smile = corner(smileIcon);
    auto* pan = new PanGestureRecognizer(
        [this](PanGestureStatus status, Sound*) {
            // Not while the chat is held up (being dragged or about to show its menu).
            if ((status.state == GestureState::START || status.state == GestureState::STAY) && !lifted && !pressing)
                scrollBy(-status.delta.y);  // finger down = older messages
        },
        PanAxis::VERTICAL);
    lines->addGestureRecognizer(pan);
    addGestureRecognizer(new MessageHoldRecognizer(this));
    // The drag handle's picture lies under the messages (drawn first); the
    // part that takes the finger (dragHandle, below) lies over them.
    dragLook = new Box(Axis::ROW);
    dragLook->setPositionType(PositionType::ABSOLUTE);
    dragLook->setCornerRadius(8);
    auto* dragIcon = new DragIcon();
    dragIcon->setWidth(BUTTON_SIZE);
    dragIcon->setHeight(BUTTON_SIZE);
    dragLook->addView(dragIcon);
    addView(dragLook);
    addView(lines);
    liveHint = new Box(Axis::ROW);
    liveHint->setJustifyContent(JustifyContent::CENTER);
    liveHint->setBackgroundColor(theme::accent());
    liveHint->setCornerRadius(8);
    liveHint->setPadding(8, 12, 8, 12);
    liveHint->addView(makeLabel(tr("player/chat_to_live"), 16, nvgRGB(255, 255, 255)));
    liveHint->addGestureRecognizer(new TapGestureRecognizer(liveHint, [this]() { scrollToLive(); }));
    liveHint->setShrink(0);
    // It floats above the input field (the chat does not jump to make room for it)
    // and slides out from under the field.
    liveHint->setPositionType(PositionType::ABSOLUTE);
    liveHint->setVisibility(Visibility::GONE);
    addView(liveHint);
    input = makeLabel(tr("player/chat_send_hint"), 21, theme::faint());
    inputBox = new ChatButton(Axis::ROW);
    inputBox->setBackgroundColor(theme::pill());
    inputBox->setCornerRadius(8);
    inputBox->setPadding(16, 16, 16, 16);
    inputBox->addGestureRecognizer(new TapGestureRecognizer(inputBox, [this]() {
        if (onWriteRequested) onWriteRequested();
    }));
    inputBox->setShrink(0);
    inputBox->setMargins(8, 14, 14, 14);
    inputBox->addView(input);
    addView(inputBox);
    auto hit = [this](std::function<void()> tap) {
        auto* b = new ChatButton();
        b->setPositionType(PositionType::ABSOLUTE);
        b->setCornerRadius(8);
        b->addGestureRecognizer(new TapGestureRecognizer(b, std::move(tap)));
        addView(b);
        return b;
    };
    gearHit = hit([this]() {
        if (onSettingsRequested) onSettingsRequested();
    });
    rewardsHit = hit([this]() {
        if (onRewardsRequested && canSendNow) onRewardsRequested();
    });
    smileHit = hit([this]() {
        if (onEmotesRequested && canSendNow) onEmotesRequested();
    });
    // The chat moves only when dragged by this handle in its top right corner.
    dragHandle = new ChatButton(Axis::ROW);
    dragHandle->setPositionType(PositionType::ABSOLUTE);
    dragHandle->setWidth(BUTTON_SIZE);
    dragHandle->setHeight(BUTTON_SIZE);
    dragHandle->setCornerRadius(8);
    dragHandle->setHighlightCornerRadius(10);
    dragHandle->setPointing(Pointing::POINTED);
    heldIcon = new DragIcon();  // seen only while held: the usual one lies under the messages
    heldIcon->setWidth(BUTTON_SIZE);
    heldIcon->setHeight(BUTTON_SIZE);
    heldIcon->setVisibility(Visibility::GONE);
    dragHandle->addView(heldIcon);
    dragHandle->addGestureRecognizer(new DragTouch([this](DragTouch::Step step, Point at) {
        if (step == DragTouch::Step::Down) {
            setLifted(true);
            // The place is chosen by where the chat's middle would be,
            // moved by as much as the finger: no jump when the drag starts.
            Rect f = getFrame();
            dragStart = at;
            dragCenter = Point(f.getMidX(), f.getMidY());
            dragging = false;
        } else if (step == DragTouch::Step::Up) {
            setLifted(false);
            bool moved = std::exchange(dragging, false);
            if (moved && onDragEnd) onDragEnd();
        } else {
            constexpr float SLIP = 10;  // a finger that only rests does not move the chat
            Point by(at.x - dragStart.x, at.y - dragStart.y);
            dragging |= std::hypot(by.x, by.y) > SLIP;
            if (dragging && onDragMove) onDragMove(Point(dragCenter.x + by.x, dragCenter.y + by.y));
        }
    }));
    addView(dragHandle);
    setClipsToBounds(true);
    placeGear();
}

// The bottom row: rewards, the field, emotes, the gear. Without the field only the gear,
// see-through in the corner under the messages; beside the keyboard at the top.
void ChatPanel::placeGear() {
    NVGcolor bg = theme::pill();
    if (overlayMode) bg.a = 0.4f;
    bool field = canSendNow && !bare;
    auto place = [&](Box* look, Box* touch, float right, bool shown) {
        for (Box* b : {look, touch}) {
            b->setWidth(BUTTON_SIZE);
            b->setHeight(BUTTON_SIZE);
            b->setPositionBottom(BUTTON_GAP);
            if (right >= 0) b->setPositionRight(right);
            else b->setPositionLeft(BUTTON_GAP);
            b->setVisibility(shown ? Visibility::VISIBLE : Visibility::GONE);
        }
        look->setBackgroundColor(bg);
    };
    place(gear, gearHit, BUTTON_GAP, !bare || onSettingsRequested);
    for (Box* b : {gear, gearHit}) {
        b->setPositionTop(bare ? BUTTON_GAP : View::AUTO);
        if (bare) b->setPositionBottom(View::AUTO);
    }
    gear->setAlpha(bare ? 0.7f : canSendNow ? 1.0f : 0.45f);
    place(smile, smileHit, BUTTON_GAP * 2 + BUTTON_SIZE, field);
    place(rewards, rewardsHit, -1, field);  // on the field's left
    if (rewardsLit) rewards->setBackgroundColor(theme::ready());
    if (canSendNow) {
        inputBox->setMarginLeft(BUTTON_GAP * 2 + BUTTON_SIZE);
        inputBox->setMarginRight(BUTTON_GAP * 3 + BUTTON_SIZE * 2);
    }
    for (Box* b : {dragLook, dragHandle}) {
        b->setPositionTop(BUTTON_GAP);
        b->setPositionRight(BUTTON_GAP);
        b->setVisibility(bare ? Visibility::GONE : Visibility::VISIBLE);
    }
    NVGcolor handleBg = theme::pill();
    handleBg.a = 0.25f;  // fainter, under the messages
    dragLook->setBackgroundColor(handleBg);
    dragLook->setAlpha(0.45f);
}

void ChatPanel::setRewardsLit(bool lit) {
    if (rewardsLit == lit) return;
    rewardsLit = lit;
    placeGear();
}

Rect ChatPanel::rewardsFrame() {
    if (rewards->getVisibility() != Visibility::VISIBLE || getVisibility() != Visibility::VISIBLE) return Rect();
    return rewards->getFrame();
}

ChatLine* ChatPanel::lineAt(Point point) {
    for (View* v : stack->getChildren()) {
        auto* line = dynamic_cast<ChatLine*>(v);
        if (line && line->getVisibility() == Visibility::VISIBLE && line->getFrame().pointInside(point)) return line;
    }
    return nullptr;
}

// With the history on a live chat keeps as many messages as it may scroll back.
size_t ChatPanel::kept() const { return std::max(historyLines, MIN_LINES); }

ChatLine* ChatPanel::makeLine(const twitch::ChatMessage& message) {
    auto* line = new ChatLine(message, fontSize, withTime || ChatLine::showTime);
    line->setMarginTop(ChatLine::gap(fontSize));
    return line;
}

void ChatPanel::add(const twitch::ChatMessage& message, bool reply) {
    if (message.reward && !ChatLine::showRewards) return;
    if (getVisibility() != Visibility::VISIBLE && (deferHidden || !pending.empty())) {
        // Hidden while the older ones were still being built: the new one goes after the lines.
        if (!pending.empty() && pendingAt < stack->getChildren().size()) rebuildLines();
        if (pending.empty()) pendingAt = stack->getChildren().size();
        pending.push_back(message);
        if (pending.size() > kept()) pending.pop_front();
        return;
    }
    auto* line = makeLine(message);
    if (reply) {
        line->inThread = true;
        line->setMarginLeft(REPLY_INDENT);
    }
    stack->addView(line);
    if (pending.empty()) trimLines();  // trimming would move pendingAt
}

std::string ChatPanel::markRemoved(const twitch::ChatMessage& told) {
    std::string name = told.login;
    auto meant = [&](const twitch::ChatMessage& m) {
        if (m.kind != twitch::ChatMessage::Kind::Message) return false;
        const bool same = told.id.empty() ? !told.login.empty() && m.login == told.login : m.id == told.id;
        if (same) name = m.user;
        // One already removed tells the newest: deleted, then muted, then banned.
        return same && (!m.removed || (told.muteSeconds && told.muteSeconds != m.muteSeconds));
    };
    auto hide = [&](twitch::ChatMessage& m) {
        m.removed = true;
        m.muteSeconds = told.muteSeconds;
    };
    bool found = false, changed = false;
    for (auto* waiting : {&older, &pending})
        for (auto& m : *waiting)
            if (meant(m)) hide(m), found = true;
    const float bottom = lines->getY() + lines->getHeight();
    auto mark = [&](ChatLine* line) {
        const float before = line->measured, width = line->getWidth();
        line->setRemoved(told.muteSeconds);
        changed = true;
        // A line in view or over it that grows is not a new one below: the text being read stays.
        if (width > 0 && line->getY() < bottom) lastHeight += line->heightAt(Application::getNVGContext(), width) - before;
    };
    const auto& all = stack->getChildren();
    for (View* child : all) {
        auto* line = static_cast<ChatLine*>(child);
        if (meant(line->message)) mark(line);
    }
    // A message of my own has no id: Twitch does not send it back. The latest with these words.
    auto mine = [&](const twitch::ChatMessage& m) {
        return m.kind == twitch::ChatMessage::Kind::Message && m.id.empty() && !m.removed && m.login == told.login &&
               !m.text.empty() && told.text.size() >= m.text.size() &&
               told.text.compare(told.text.size() - m.text.size(), m.text.size(), m.text) == 0;
    };
    if (!told.id.empty() && !found && !changed) {
        for (size_t i = all.size(); i-- > 0 && !changed;)
            if (auto* line = static_cast<ChatLine*>(all[i]); mine(line->message)) mark(line);
        for (size_t i = pending.size(); i-- > 0 && !changed && !found;)
            if (mine(pending[i])) hide(pending[i]), found = true;
    }
    if (changed) stack->invalidate();
    return name;
}

void ChatPanel::addAll(const std::vector<twitch::ChatMessage>& messages) {
    // Lines newer than the waiting messages are there already: these go after them.
    const bool atEnd = pending.empty() || pendingAt >= stack->getChildren().size();
    // Lines put in above the newest would move what is being read or held.
    const bool still = isScrolled() || pressing || ChatLine::held;
    if (messages.size() <= (size_t)LINES_AT_ONCE || getVisibility() != Visibility::VISIBLE || !atEnd || still) {
        for (auto& m : messages) add(m);
        return;
    }
    if (pending.empty()) pendingAt = stack->getChildren().size();
    for (auto& m : messages)
        if (!m.reward || ChatLine::showRewards) pending.push_back(m);
    while (pending.size() > kept()) pending.pop_front();
    Application::requestFrame();
}

// Shown again: the kept messages become lines, a few a frame so the video does not stutter,
// newest first, each placed above the one before (under the lines that were already
// there). The chat shows the latest at once, older ones fill in above.
void ChatPanel::buildPending() {
    // A held line, or one whose menu is open, must stay: the rest come after.
    if (pressing || ChatLine::held) return;
    if (pending.size() >= kept() && pendingAt > 0) {
        // The old lines would all be trimmed anyway.
        stack->clearViews();
        pendingAt = 0;
    }
    buildSome(pending, [this]() { return buildLine(); });
    if (pending.empty()) trimLines();
    else Application::requestFrame();
}

// One layout for all the lines of a frame: each one of its own goes through the whole screen.
void ChatPanel::buildSome(const std::deque<twitch::ChatMessage>& from, const std::function<float()>& build) {
    const int least = stack->getHeight() < lines->getHeight() ? LINES_AT_ONCE : 1;
    const Time start = getCPUTimeUsec();
    {
        View::LayoutHold hold;
        for (int n = 0; !from.empty() && (n < least || getCPUTimeUsec() - start < BUILD_TIME); n++) build();
    }
    stack->invalidate();
}

// The height a new line takes with the room above it.
float ChatPanel::roomFor(ChatLine* line) {
    const float width = stack->getWidth();
    return width > 0 ? line->heightAt(Application::getNVGContext(), width) + ChatLine::gap(fontSize) : 0;
}

// The newest of the waiting messages; returns the height it adds.
float ChatPanel::buildLine() {
    const size_t at = std::min(pendingAt, stack->getChildren().size());
    const bool above = at < stack->getChildren().size();
    auto* line = makeLine(pending.back());
    pending.pop_back();
    stack->addView(line, at);
    const float height = roomFor(line);
    // Over the lines that are there: it does not move what is being read.
    if (above) lastHeight += height;
    return height;
}

std::deque<twitch::ChatMessage> ChatPanel::allMessages() const {
    const auto& shown = stack->getChildren();
    const size_t before = pending.empty() ? shown.size() : std::min(pendingAt, shown.size());
    std::deque<twitch::ChatMessage> all;
    for (size_t i = 0; i < before; i++) all.push_back(static_cast<ChatLine*>(shown[i])->message);
    all.insert(all.end(), pending.begin(), pending.end());
    for (size_t i = before; i < shown.size(); i++) all.push_back(static_cast<ChatLine*>(shown[i])->message);
    return all;
}

// How many newer messages lie under the screen while history is read.
size_t ChatPanel::messagesBelow() const {
    const float bottom = lines->getY() + lines->getHeight();
    size_t below = 0;
    for (auto& all = stack->getChildren(); below < all.size() && all[all.size() - 1 - below]->getY() > bottom;) below++;
    return below;
}

// All messages wait as text again and come back as new lines, the newest first: at once those
// on the screen (and the newer ones, while history is read), the others a few a frame.
void ChatPanel::rebuildLines() {
    const bool visible = getVisibility() == Visibility::VISIBLE, reading = visible && inHistory();
    const size_t below = reading ? messagesBelow() : 0;
    pending = allMessages();
    pendingAt = 0;
    stack->clearViews();
    lastHeight = 0;
    if (!reading) scrollToLive();
    if (textWidth > 0) setWidth(textWidth);
    if (!visible) return;
    float newer = 0;
    {
        View::LayoutHold hold;
        for (size_t i = 0; i < below && !pending.empty(); i++) newer += buildLine();
        for (float shown = 0; !pending.empty() && shown < lines->getHeight();) {
            const float height = buildLine();
            if (height <= 0) break;  // not laid out yet: the rest comes with the frames
            shown += height;
        }
    }
    stack->invalidate();
    lastHeight = column->getHeight();
    buildAfter = getCPUTimeUsec() + SETTLE_TIME;  // a slider that still moves would throw them away
    if (!reading) return;
    scrollOffset = std::max(HINT_MIN, newer);
    applyScroll();
}

// Every line laid out again, one after another, each time with the whole list, froze the
// picture for more than a second.
void ChatPanel::setTextRoom(float size, float width) {
    if (size == fontSize && width == textWidth) return;
    fontSize = size;
    textWidth = width;
    rebuildLines();
}

void ChatPanel::addOlder(const std::vector<twitch::ChatMessage>& messages) {
    std::set<std::string> here;
    for (View* v : stack->getChildren()) here.insert(static_cast<ChatLine*>(v)->message.id);
    for (auto& m : pending) here.insert(m.id);
    for (auto& m : older) here.insert(m.id);
    std::vector<twitch::ChatMessage> fresh;
    for (auto& m : messages)
        if (!here.count(m.id)) fresh.push_back(m);
    older.insert(older.begin(), fresh.begin(), fresh.end());
    if (isScrolled()) olderShown += fresh.size();  // the viewer asked for them: over the setting
    Application::requestFrame();
}

// History above the messages, a few lines a frame, the newest of it first.
void ChatPanel::buildOlder() {
    buildSome(older, [this]() {
        auto* line = makeLine(older.back());
        older.pop_back();
        stack->addView(line, 0);
        if (pendingAt > 0 || !pending.empty()) pendingAt++;
        // It grows upwards: what is on screen stays where it is.
        const float height = roomFor(line);
        lastHeight += height;
        return height;
    });
    if (!older.empty()) Application::requestFrame();
}

double ChatPanel::oldestTime() const {
    if (!older.empty()) return older.front().time;
    for (auto& m : allMessages())
        if (m.time > 0) return m.time;
    return 0;
}

std::vector<twitch::ChatMessage> ChatPanel::messagesFrom(const std::string& login) const {
    std::vector<twitch::ChatMessage> out;
    auto take = [&](const twitch::ChatMessage& m) {
        if (m.login == login && !m.text.empty()) out.push_back(m);
    };
    for (auto& m : older) take(m);
    for (auto& m : allMessages()) take(m);
    return out;
}

void ChatPanel::step(int way) {
    if (way > 0 && (atTop() || maxOffset() == 0) && olderState == Older::Ready && onOlderRequested) return onOlderRequested();
    scrollBy(way * STEP);
}

void ChatPanel::setOlder(Older state) {
    if (state == olderState) return;
    olderState = state;
    olderLabel->setText(tr(state == Older::Loading ? "common/loading" : state == Older::None ? "player/chat_no_older" : "player/chat_load_older"));
    olderLabel->setTextColor(state == Older::Ready ? theme::text() : theme::faint());
    // «Loading» and «that is all» are not buttons.
    olderBox->setPointing(state == Older::Ready ? Pointing::AS_TAPPED : Pointing::NOT_POINTED);
    olderBox->setBackgroundColor(state == Older::Ready ? theme::pill() : nvgRGBA(0, 0, 0, 0));
    bool shown = state != Older::Hidden && historyLines > 0;
    bool was = olderBox->getVisibility() == Visibility::VISIBLE;
    olderBox->setVisibility(shown ? Visibility::VISIBLE : Visibility::GONE);
    if (shown != was) lastHeight += shown ? OLDER_ROOM : -OLDER_ROOM;  // on top, as the older lines
}

void ChatPanel::trimLines() {
    // Not while a message is held or its menu is open: the held line must stay.
    if (pressing || ChatLine::held) return;
    if (!isScrolled()) olderShown = 0;  // back at the newest: the setting counts again
    size_t cap = kept() + olderShown;
    bool removed = false;
    auto hold = std::make_unique<View::LayoutHold>();
    while (stack->getChildren().size() > cap) {
        // Removing from the top does not move the bottom-anchored view, but the column
        // gets shorter: keep lastHeight in step so it is not mistaken for new lines.
        View* first = stack->getChildren()[0];
        if (isScrolled()) lastHeight -= first->getHeight() + ChatLine::gap(fontSize);
        stack->removeView(first);
        removed = true;
    }
    hold.reset();
    if (removed) stack->invalidate();
    if (removed && olderState == Older::None) setOlder(Older::Ready);  // there are older ones again
    if (removed && isScrolled()) applyScroll();
}

void ChatPanel::applyScroll() {
    scrollOffset = std::clamp(scrollOffset, 0.0f, maxOffset());
    column->setTranslationY(scrollOffset);
}

float ChatPanel::maxOffset() const { return std::max(0.0f, column->getHeight() - lines->getHeight() + 6); }

std::vector<hint_strip::Hint> ChatPanel::stickHints() const {
    if (!stickScrolling || historyLines <= 0 || maxOffset() <= 0) return {};
    std::vector<hint_strip::Hint> hints = {{"stick ud", tr("hints/scroll_chat")}};
    if (inHistory()) hints.push_back({"stick press", tr("hints/to_new")});
    return hints;
}

bool ChatPanel::atTop() const { return maxOffset() > 0 && scrollOffset >= maxOffset() - 1; }

void ChatPanel::placeHint(float dt) {
    // Slide toward shown / hidden (about 0.2 s).
    float target = inHistory() ? 1.0f : 0.0f;
    if (hintP != target) Application::requestFrame();  // sliding
    if (hintP < target) hintP = std::min(target, hintP + dt / 0.2f);
    else if (hintP > target) hintP = std::max(target, hintP - dt / 0.2f);
    Visibility v = hintP > 0 ? Visibility::VISIBLE : Visibility::GONE;
    if (liveHint->getVisibility() != v) liveHint->setVisibility(v);
    // Not before the hint has been laid out once (its place is not known yet).
    ChatLine::overlayLimit = v == Visibility::GONE || liveHint->getHeight() <= 0 ? 1e6f : liveHint->getY();
    if (v == Visibility::GONE) return;
    bool field = inputBox->getVisibility() == Visibility::VISIBLE;
    float bottom = field ? YGNodeStyleGetMargin(inputBox->getYGNode(), YGEdgeBottom).value + inputBox->getHeight() + 6 : 6;
    // As wide as the chat, from the rewards button's edge to the gear's.
    float side = field ? BUTTON_GAP : 14;
    if (hintBottom != bottom || hintSide != side) {
        hintBottom = bottom;
        hintSide = side;
        liveHint->setPositionBottom(bottom);
        liveHint->setPositionLeft(side);
        liveHint->setPositionRight(side);
    }
    float e = 1 - (1 - hintP) * (1 - hintP);  // ease out
    liveHint->setTranslationY((1 - e) * (liveHint->getHeight() + 6));
    liveHint->setAlpha(field ? 1.0f : e);
}

void ChatPanel::scrollBy(float dy) {
    if (historyLines == 0) return;  // «Історія чату»: off
    scrollOffset += dy;
    lastUserScroll = brls::getCPUTimeUsec() / 1e6;
    applyScroll();
}

void ChatPanel::clear() {
    pending.clear();
    older.clear();
    olderShown = 0;
    stack->clearViews();
    lastHeight = 0;
    scrollOffset = 0;
    applyScroll();
}

void ChatPanel::scrollToLive() {
    scrollOffset = 0;
    applyScroll();
    trimLines();
}

// A picture that has just come can make its line a row higher. Found out only while
// drawing, that row was cut off under the last line for a frame, with every such message.
void ChatPanel::settleLines(NVGcontext* vg) {
    const float top = lines->getY(), bottom = top + lines->getHeight();
    bool changed = false;
    auto& all = stack->getChildren();
    for (size_t i = all.size(); i-- > 0;) {
        auto* line = static_cast<ChatLine*>(all[i]);
        const float y = line->getY();
        if (y > bottom) continue;
        if (y + line->getHeight() < top) break;
        if (!line->outgrown(vg)) continue;
        YGNodeMarkDirty(line->getYGNode());
        changed = true;
    }
    if (changed) stack->invalidate();
}

void ChatPanel::draw(NVGcontext* vg, float x, float y, float width, float height, Style style,
                     FrameContext* ctx) {
    settleLines(vg);
    double now = brls::getCPUTimeUsec() / 1e6;
    float dt = lastPoll > 0 ? (float)std::min(0.1, now - lastPoll) : 0.0f;
    lastPoll = now;

    // New lines grow the stack at the bottom; while reading history keep the view still.
    float h = column->getHeight();
    // Also while a finger holds a message and while its menu is open.
    bool still = pressing || ChatLine::held;
    if (still && !wasStill) liveBeforeHold = !inHistory();
    if ((inHistory() || still) && h > lastHeight) scrollOffset += h - lastHeight;
    // A chat nudged by accident hid the lower part of each new message until it slid back.
    else if (isScrolled() && h > lastHeight && now - lastUserScroll > NUDGE_SECONDS) scrollOffset = 0;
    lastHeight = h;
    // Lines that came in meanwhile pushed the view into history: a chat that was live
    // before the hold goes back to live once the finger lifts and the menu closes.
    if (wasStill && !still && liveBeforeHold) scrollToLive();
    wasStill = still;

    // Read the stick whatever the last input was (after a touch the input type stays TOUCH).
    // Not while something else lies over it (a person's card).
    if (stickScrolling && historyLines > 0 && Application::getActivitiesStack().back() == getParentActivity()) {
        const auto& state = Application::getControllerState();
        float axis = state.axes[RIGHT_Y];
        if (bare && std::fabs(state.axes[RIGHT_X]) > std::fabs(axis)) axis = 0;  // the cursor of the keyboard beside
        constexpr float DEAD = 0.2f;
        if (std::fabs(axis) > DEAD) {
            float m = (std::fabs(axis) - DEAD) / (1 - DEAD);
            float speed = 120 + 1000 * m * m;
            // Stick up = older messages.
            scrollOffset += (axis < 0 ? 1 : -1) * speed * dt;
            lastUserScroll = now;
            // Up once more at the very top: older messages.
            if (axis < 0 && stickRested && atTop() && olderState == Older::Ready && onOlderRequested) onOlderRequested();
            stickRested = false;
        } else {
            stickRested = atTop();
        }
        if (state.buttons[BUTTON_RSB]) scrollOffset = 0;
    }
    // A small accidental nudge (less than the button's height): back to live by itself
    // after a moment, so the chat does not look frozen.
    if (isScrolled() && !inHistory() && !still) {
        if (now - lastUserScroll > 1.5) scrollOffset = std::max(0.0f, scrollOffset - 200 * dt);
        Application::requestFrame();  // still on its way back
    }
    applyScroll();
    placeHint(dt);
    if (!isScrolled()) trimLines();
    if (overlayMode) {
        if (blurSigma > 0 && getAlpha() >= 1) blurVideo(vg, x, y, width, height);
        const auto r = corners();
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, x, y, width, height, r[0], r[1], r[2], r[3]);
        nvgFillColor(vg, a(overlayColor));
        nvgFill(vg);
    }
    Box::draw(vg, x, y, width, height, style, ctx);
}

std::array<float, 4> ChatPanel::corners() const {
    const float R = 10;
    auto r = [&](int e1, int e2) { return edges[e1] || edges[e2] ? 0.0f : R; };
    return {r(0, 3), r(0, 1), r(2, 1), r(2, 3)};
}

// The video is on the screen already (nanovg draws at the end of the frame), or it
// is drawn under the kept picture of the interface, and this right after it.
void ChatPanel::blurVideo(NVGcontext* vg, float x, float y, float width, float height) {
    float t[6];
    nvgCurrentTransform(vg, t);  // points to pixels; a held chat is a little larger
    video_blur::Area area{t[0] * x + t[4], t[3] * y + t[5], t[0] * width, t[3] * height, {}, blurSigma * t[0]};
    const auto r = corners();
    for (size_t i = 0; i < r.size(); i++) area.radius[i] = r[i] * t[0];
    if (Application::isDrawingLayer()) Application::addLayerUnderlay([area] { video_blur::draw(area); });
    else video_blur::draw(area);
}

void ChatPanel::setLifted(bool l) {
    lifted = l;
    heldIcon->setVisibility(l ? Visibility::VISIBLE : Visibility::GONE);
    // No outline around the handle while it is held; the accent colour says it.
    dragHandle->setPointing(l ? Pointing::NOT_POINTED : Pointing::POINTED);
    dragHandle->setBackgroundColor(l ? theme::accent() : nvgRGBA(0, 0, 0, 0));
    Application::requestFrame();
}
void ChatPanel::setPressing(bool p) { pressing = p; }
bool ChatPanel::onDragHandle(Point p) { return dragHandle->getFrame().pointInside(p); }

void ChatPanel::frame(brls::FrameContext* ctx) {
    if (getVisibility() == brls::Visibility::VISIBLE) {
        const bool waits = getCPUTimeUsec() < buildAfter && !isScrolled();
        if (waits && !(pending.empty() && older.empty())) Application::requestFrameAt(buildAfter);
        else if (!pending.empty()) buildPending();
        else if (!older.empty() && stack->getWidth() > 0) buildOlder();
    }
    // Picked up: grows by 3 % around its centre (0.15 s), with an accent frame.
    double now = brls::getCPUTimeUsec() / 1e6;
    float dt = lastLiftFrame > 0 ? (float)std::min(0.1, now - lastLiftFrame) : 0.0f;
    lastLiftFrame = now;
    float target = lifted ? 1.0f : 0.0f;
    if (liftP != target) Application::requestFrame();  // growing / shrinking
    liftP = lifted ? std::min(1.0f, liftP + dt / 0.15f) : std::max(0.0f, liftP - dt / 0.15f);
    if (liftP <= 0 || getVisibility() != brls::Visibility::VISIBLE) return Box::frame(ctx);
    brls::Rect f = getFrame();
    float k = 1 + 0.03f * liftP;
    float cx = f.getMidX(), cy = f.getMidY();
    nvgSave(ctx->vg);
    nvgTranslate(ctx->vg, cx, cy);
    nvgScale(ctx->vg, k, k);
    nvgTranslate(ctx->vg, -cx, -cy);
    Box::frame(ctx);
    nvgBeginPath(ctx->vg);
    nvgRoundedRect(ctx->vg, f.getMinX() + 1, f.getMinY() + 1, f.getWidth() - 2, f.getHeight() - 2, 10);
    nvgStrokeColor(ctx->vg, nvgRGBAf(0.66f, 0.44f, 1.0f, 0.9f * liftP));
    nvgStrokeWidth(ctx->vg, 3);
    nvgStroke(ctx->vg);
    nvgRestore(ctx->vg);
}

void ChatPanel::setFontSize(float size) {
    if (size == fontSize) return;  // every line would be laid out again
    fontSize = size;
    rebuildLines();
}

void ChatPanel::setOverlay(bool overlay, int opacityPercent) {
    overlayMode = overlay;
    // Over the video the background is painted in draw() with rounded inner corners.
    overlayColor = nvgRGBAf(0.06f, 0.06f, 0.08f, opacityPercent / 100.0f);
    if (overlay) setBackgroundColor(nvgRGBA(0, 0, 0, 0));
    else setBackgroundColor(theme::panel());
    applyDivider();
    applyInputStyle();
}

void ChatPanel::setSide(bool left) {
    onLeft = left;
    applyDivider();
}

void ChatPanel::applyDivider() {
    setLineLeft(!overlayMode && !onLeft ? 1 : 0);
    setLineRight(!overlayMode && onLeft ? 1 : 0);
}

void ChatPanel::setEdges(bool top, bool right, bool bottom, bool left) {
    edges[0] = top;
    edges[1] = right;
    edges[2] = bottom;
    edges[3] = left;
}

void ChatPanel::applyInputStyle() {
    // One small field for every chat; over the video it is mostly see-through.
    NVGcolor bg = theme::pill();
    if (overlayMode) bg.a = 0.4f;
    inputBox->setBackgroundColor(bg);
    inputBox->setPadding(0, 12, 0, 12);
    inputBox->setHeight(40);  // as tall as the gear next to it
    inputBox->setAlignItems(AlignItems::CENTER);
    inputBox->setMargins(6, 10, 10, 10);
    input->setFontSize(scaledFont(14));
    input->setTextColor(overlayMode ? nvgRGBA(255, 255, 255, 150) : theme::faint());
    placeGear();
}

void ChatPanel::setConnecting() {
    canSendShown = false;
    applyField();
}

void ChatPanel::setCanSend(bool canSend) {
    if (twitch::demo::mockBackground()) canSend = true;
    // Called for every message: nothing to lay out again when nothing changed.
    if (canSendShown && canSend == canSendNow) return;
    canSendShown = true;
    canSendNow = canSend;
    applyField();
}

void ChatPanel::setSubscribersOnly(bool on) {
    if (subscribersOnly == on) return;
    subscribersOnly = on;
    applyField();
}

void ChatPanel::setBare(bool on, const std::string& title) {
    if (!title.empty()) header->setText(title);
    header->setVisibility(title.empty() ? Visibility::GONE : Visibility::VISIBLE);
    if (bare == on) return;
    bare = on;
    scrollToLive();
    applyField();
}

void ChatPanel::applyField() {
    input->setText(tr(!canSendShown     ? "player/chat_connecting"
                      : !canSendNow     ? "player/chat_readonly"
                      : subscribersOnly ? "player/chat_subs_only"
                                        : "player/chat_send_hint"));
    // A read-only chat has no input field at all: one more message fits instead.
    bool field = (canSendNow || !canSendShown) && !bare;
    inputBox->setVisibility(field ? Visibility::VISIBLE : Visibility::GONE);
    lines->setPaddingBottom(field ? 6 : 12);
    placeGear();
}

}  // namespace twns
