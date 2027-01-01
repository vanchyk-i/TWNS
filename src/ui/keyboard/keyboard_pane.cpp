#include "ui/keyboard/keyboard_pane.hpp"

#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "ui/haptics.hpp"
#include "ui/icons.hpp"
#include "ui/keyboard/emote_picker.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/keyboard/text_field.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;

/// A round button in the header, for a finger and the pointer: each has a controller button (B,
/// «−», X), so the arrows never come here.
class HeaderButton : public Box {
public:
    static constexpr float SIZE = 52;
    using Icon = std::function<void(NVGcontext*, float cx, float cy, NVGcolor)>;
    HeaderButton(Icon icon, std::function<void()> tap) : icon(std::move(icon)) {
        setPositionType(PositionType::ABSOLUTE);
        setPositionTop(10);
        setWidth(SIZE);
        setHeight(SIZE);
        setHighlightCornerRadius(SIZE / 2 + 4);
        addGestureRecognizer(new TapGestureRecognizer(this, std::move(tap)));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(plate));
        nvgFill(vg);
        icon(vg, x + w / 2, y + h / 2, a(theme::text()));
    }

protected:
    NVGcolor plate = theme::pill();

private:
    Icon icon;
};

/// The channel's rewards, as the button beside the chat's field.
class RewardsButton : public HeaderButton {
public:
    explicit RewardsButton(std::function<void()> open)
        : HeaderButton([](NVGcontext*, float, float, NVGcolor) {}, std::move(open)) {
        constexpr float PICTURE = 34;
        setJustifyContent(JustifyContent::CENTER);
        setAlignItems(AlignItems::CENTER);
        auto* picture = new Image();
        picture->setImageFromRes("icons/rewards.png");
        picture->setWidth(PICTURE);
        picture->setHeight(PICTURE);
        addView(picture);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        HeaderButton::draw(vg, x, y, w, h, style, ctx);
        Box::draw(vg, x, y, w, h, style, ctx);
    }
    void setLit(bool lit) {
        plate = lit ? theme::ready() : theme::pill();
        Application::requestFrame();
    }
};

namespace {

constexpr float MARGIN = 16;
constexpr float KEYS_Y = 720 - MARGIN - keys::HEIGHT;
constexpr float FIELD_Y = 74, FIELD_H = KEYS_Y - 10 - FIELD_Y;
constexpr float PICKER_H = 720 - KEYS_Y;  // its rows run on to the screen's edge
constexpr float HEADER_GAP = 12;          // between the header's buttons and from the edge
constexpr float TITLE_W = 600;
constexpr float CANCEL = 44;
constexpr float PASTE_W = 60, PASTE_H = 48;
constexpr Time LEAVE_AGAIN = 2500000;  // the second press of «back» counts this long

void place(View* view, float x, float y) {
    view->setPositionType(PositionType::ABSOLUTE);
    view->setPositionLeft(x);
    view->setPositionTop(y);
}

/// «Вставити» and «Копіювати» in the field's corner.
class ClipboardButton : public Box {
public:
    using Icon = void (*)(NVGcontext*, float cx, float cy, float r, float stroke, NVGcolor);
    ClipboardButton(Icon icon, std::function<void()> press) : icon(icon) {
        setWidth(PASTE_W);
        setHeight(PASTE_H);
        setCornerRadius(8);
        setHighlightCornerRadius(10);
        setBackgroundColor(theme::pill());
        registerClickAction([press](View*) {
            press();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        icon(vg, x + w / 2, y + h / 2, 13, 2.2f, a(theme::text()));
        Box::draw(vg, x, y, w, h, style, ctx);
    }

private:
    Icon icon;
};

/// The cross after the title: no plate, as high as the line of text.
class CancelCross : public Box {
public:
    explicit CancelCross(std::function<void()> cancel) {
        setWidth(CANCEL);
        setHeight(CANCEL);
        setMarginLeft(8);
        setShrink(0);
        setFocusable(true);
        setHideHighlightBackground(true);
        setHighlightCornerRadius(8);
        registerClickAction([cancel](View*) {
            cancel();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        icons::cross(vg, x + w / 2, y + h / 2, 7, 2.6f, a(theme::text()));
    }
};

}  // namespace

KeyboardPane::KeyboardPane(Options o) : options(std::move(o)), buffer(options.maxLength) {
    brls::Logger::info("keyboard: opened («{}»)", options.title);
    setWidth(WIDTH);
    setHeight(720);
    setBackgroundColor(theme::background());

    auto cross = [](NVGcontext* vg, float cx, float cy, NVGcolor color) { icons::cross(vg, cx, cy, 8, 3, color); };
    closeButton = new HeaderButton(cross, [this]() { leave(true); });
    addView(closeButton);
    moveButton = new HeaderButton([](NVGcontext* vg, float cx, float cy, NVGcolor color) { icons::moveAside(vg, cx, cy, 14, 2.4f, color); },
                                  [this]() {
                                      if (options.onMove) options.onMove();
                                  });
    addView(moveButton);
    if (options.onRewards) {
        rewardsButton = new RewardsButton([this]() { options.onRewards(); });
        addView(rewardsButton);
    }
    if (options.onVideo) {
        videoButton = new HeaderButton(
            [this](NVGcontext* vg, float cx, float cy, NVGcolor color) { icons::player(vg, cx, cy, 14, 2.4f, color, theme::pill(), options.videoHidden); },
            [this]() { options.onVideo(); });
        addView(videoButton);
    }
    titleRow = new Box(Axis::ROW);
    titleRow->setAlignItems(AlignItems::CENTER);
    titleRow->setWidth(videoButton ? TITLE_W - HeaderButton::SIZE - HEADER_GAP : TITLE_W);
    titleRow->setHeight(HeaderButton::SIZE);
    place(titleRow, MARGIN, 10);
    title = makeLabel(options.title, 22, theme::text());
    title->setShrink(1);
    titleRow->addView(title);
    cancel = new CancelCross([this]() {
        std::weak_ptr<bool> weak = alive;
        brls::sync([this, weak]() {
            if (weak.lock() && onCancel) onCancel();
        });
    });
    cancel->setVisibility(Visibility::GONE);
    for (auto button : {BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT})
        cancel->registerAction("", button, [this](View* v) {
            focusBelow(v->getX() + CANCEL / 2);
            return true;
        }, true, false, SOUND_FOCUS_CHANGE);
    titleRow->addView(cancel);
    addView(titleRow);
    counter = makeLabel(" ", 16, theme::faint());
    counter->setPositionType(PositionType::ABSOLUTE);
    counter->setPositionTop(10);
    counter->setHeight(HeaderButton::SIZE);
    addView(counter);
    setMirrored(false);

    field = new TextField(&buffer);
    field->setHint(options.hint);
    field->setWidth(keys::WIDTH);
    field->setHeight(FIELD_H);
    place(field, MARGIN, FIELD_Y);
    addView(field);
    field->setButtonHints([this]() { return buttonHints(); }, options.emotes ? PASTE_W + 24 : 18);
    if (options.emotes) field->setRightRoom(PASTE_W + 12);  // neither text nor drops under «Вставити» and «Копіювати»
    if (options.emotes) {
        pasteButton = new ClipboardButton(icons::paste, [this]() { paste(); });
        copyButton = new ClipboardButton(icons::copy, [this]() { copy(); });
        float top = FIELD_Y + FIELD_H;
        for (Box* button : {pasteButton, copyButton}) {
            top -= PASTE_H + 12;
            place(button, WIDTH - MARGIN - PASTE_W - 12, top);
            addView(button);
            for (auto way : {BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT, BUTTON_NAV_UP})
                button->registerAction("", way, [this, way](View* v) { return moveFromClipboard(v, way); }, true, false, SOUND_FOCUS_CHANGE);
        }
        copyButton->setFocusable(true);
        copyButton->setVisibility(Visibility::GONE);
    }
    field->onTouched = [this]() { changed(); };

    keys = new KeyGrid(
        {
            [this](const std::string& s) {
                buffer.insert(s, lookup());
                changed();
            },
            [this]() {
                buffer.erase();
                changed();
            },
            [this]() { submit(); },
            options.onSubmitHeld ? std::function<void()>([this]() { submit(true); }) : nullptr,
            [this](bool open) { showEmotes(open); },
            [this](bool down, float x) {
                if (down && keys->emotesShown()) return picker->enter(true, x), true;
                return !down && focusAbove(x);
            },
            [this](int way) {
                picker->enterTab(way < 0);
                return true;
            },
        },
        options.submitIcon, options.emotes != nullptr);
    place(keys, MARGIN, KEYS_Y);
    if (options.emotes) {
        picker = new EmotePicker(options.emotes, [this](const EmoteCatalog::Emote& e) {
            // An emoji is a character like any other; an emote is a word.
            if (e.emoji) buffer.insert(e.name);
            else buffer.insertEmote({e.name, e.url});
            changed();
        });
        picker->setWidth(keys::WIDTH);
        picker->setHeight(PICKER_H);
        picker->onLeave = [this](float x) { return focusAbove(x); };
        picker->onBeside = [this](bool toRight) { keys->enterBeside(toRight); };
        place(picker, MARGIN, KEYS_Y);
        picker->setVisibility(Visibility::GONE);
        addView(picker);
        options.emotes->load();  // for «:name» too
    }
    addView(keys);  // last: its row of extra symbols lies over everything

    auto action = [this](ControllerButton button, std::function<void()> run) {
        registerAction("", button, [run](View*) {
            run();
            return true;
        }, true);
    };
    action(BUTTON_B, [this]() {
        if (!uncovered()) goBack();
    });
    action(BUTTON_START, [this]() {
        if (!uncovered()) keys->holdSubmit(BUTTON_START);
    });
    action(BUTTON_Y, [this]() { keys->holdErase(BUTTON_Y); });
    action(BUTTON_BACK, [this]() {
        if (options.onVideo) options.onVideo();
        else if (options.onMove) options.onMove();
    });
    action(BUTTON_X, [this]() {
        if (brls::pointerLeads) space();
        else if (options.onSide) options.onSide();
    });

    buffer.insert(options.text, lookup());
    showEmotes(options.openEmotes);
    changed();
}

KeyboardPane::~KeyboardPane() {
    *alive = false;
    brls::Logger::info("keyboard: closed");
}

// The right stick: to the sides the cursor in the text, up and down what lies beside the keys;
// there is room only for a short label.
static std::vector<hint_strip::Hint> withStick(std::vector<hint_strip::Hint> hints, bool movesCursor) {
    if (movesCursor) hints.push_back({"stick lr", tr("keyboard/cursor")});
    for (auto& h : hint_strip::stickHints()) hints.push_back({h.letter, h.letter == "stick ud" ? tr("hints/scroll") : h.label});
    return hints;
}

// What the buttons do now, most needed first.
std::vector<hint_strip::Hint> KeyboardPane::buttonHints() const {
    std::string submit = tr(options.submitIcon == KeyGrid::SubmitIcon::Send     ? "keyboard/send"
                            : options.submitIcon == KeyGrid::SubmitIcon::Search ? "keyboard/search"
                                                                                : "keyboard/add");
    std::string back = tr(keys->emotesShown() ? "keyboard/to_letters" : "keyboard/close");
    // With a pointing Joy-Con the others do nothing here.
    if (brls::pointerLeads) return withStick({{"+", submit}, {"X", tr("keyboard/space")}, {"Y", tr("keyboard/backspace")}, {"B", back}}, stickSteps());
    if (!holdsFocus()) return withStick({{"X", tr("keyboard/to_keys")}}, stickSteps());
    return withStick({{"+", submit}, {"Y", tr("keyboard/backspace")}, {"B", back}, {"X", options.sideName ? options.sideName() : tr("keyboard/to_list")},
                      {joycon::MINUS, tr(options.onVideo ? "keyboard/video" : "keyboard/other_side")}}, stickSteps());
}

EditBuffer::Lookup KeyboardPane::lookup() const {
    if (!options.emotes) return nullptr;
    return [catalog = options.emotes](const std::string& name, bool loosely) -> EditBuffer::Emote {
        const auto* emote = catalog->find(name, loosely);
        if (!emote) return {};
        return {emote->name, emote->url};
    };
}

// X of a pointing Joy-Con, whose way to the panel beside is the pointer itself.
void KeyboardPane::space() {
    haptics::pulse();  // as the key itself
    buffer.insert(" ", lookup());
    changed();
}

void KeyboardPane::changed() {
    leaveAsked = 0;
    if (shownVersion == buffer.version()) return;
    shownVersion = buffer.version();
    counter->setText(std::to_string(buffer.length()) + " / " + std::to_string(buffer.limit()));
    updateClipboardButtons();
    Application::requestFrame();
    if (options.onChange) options.onChange(buffer.text());
}

void KeyboardPane::updateClipboardButtons() {
    if (!pasteButton) return;
    const bool copies = buffer.hasSelection();
    if (!copies && Application::getCurrentFocus() == copyButton) focusKeys();
    copyButton->setVisibility(copies ? Visibility::VISIBLE : Visibility::GONE);
    pasteButton->setAlpha(canPaste() ? 1.0f : 0.4f);
    pasteButton->setFocusable(canPaste());
}

void KeyboardPane::clipboardChanged() {
    updateClipboardButtons();
    Application::requestFrame();
}

void KeyboardPane::setRewardsLit(bool lit) {
    if (rewardsButton) rewardsButton->setLit(lit);
}

bool KeyboardPane::uncovered() { return options.uncover && options.uncover(); }

void KeyboardPane::goBack() {
    if (keys->closeSymbolRow()) return;
    if (keys->emotesShown()) showEmotes(false);
    else leave(false);
}

void KeyboardPane::pressedBeside(ControllerButton button) {
    if (!brls::pointerLeads) return focusKeys();
    if ((button == BUTTON_B || button == BUTTON_START) && uncovered()) return;
    if (button == BUTTON_B) goBack();
    else if (button == BUTTON_Y) keys->holdErase(BUTTON_Y);
    else if (button == BUTTON_X) space();
    else if (button == BUTTON_START) keys->holdSubmit(BUTTON_START);
    else focusKeys();
}

void KeyboardPane::submitBy(ControllerButton button) { keys->holdSubmit(button); }

void KeyboardPane::submit(bool held) {
    buffer.finish(lookup());
    changed();
    // The handler may close the keyboard, whose key is still being pressed.
    std::weak_ptr<bool> weak = alive;
    brls::sync([this, weak, held, value = buffer.text()]() {
        if (!weak.lock()) return;
        const auto& send = held ? options.onSubmitHeld : options.onSubmit;
        if (send) send(value);
    });
}

// With something typed the first press only asks for another one.
void KeyboardPane::leave(bool byTouch) {
    Time now = getCPUTimeUsec();
    if (!buffer.empty() && (!leaveAsked || now - leaveAsked > LEAVE_AGAIN)) {
        leaveAsked = now;
        // A pointing Joy-Con presses the cross with ZR or A, not with a finger.
        toast(byTouch ? tr(brls::pointerLeads ? "keyboard/leave_click_again" : "keyboard/leave_tap_again") : tr("keyboard/leave_press_again"));
        return;
    }
    std::weak_ptr<bool> weak = alive;
    brls::sync([this, weak]() {
        if (weak.lock() && options.onClose) options.onClose();
    });
}

void KeyboardPane::paste() {
    if (clipboardText().empty()) return;
    buffer.insert(clipboardText(), lookup());
    changed();
}

void KeyboardPane::copy() {
    if (!buffer.hasSelection()) return;
    setClipboardText(buffer.selected());
    clipboardChanged();
    toast(tr("player/copied"));
}

// The arrows on «Вставити» and on «Копіювати» over it.
bool KeyboardPane::moveFromClipboard(View* from, ControllerButton button) {
    const float middle = from->getX() + PASTE_W / 2;
    const bool copyShown = copyButton->getVisibility() == Visibility::VISIBLE;
    if (button == BUTTON_NAV_UP) {
        if (from == pasteButton && copyShown) Application::giveFocus(copyButton);
        else if (focusCancel()) return true;
        else if (keys->emotesShown()) picker->enter(false, middle);
        else keys->enter(false, middle);
    } else if (button == BUTTON_NAV_DOWN && from == copyButton && canPaste()) {
        Application::giveFocus(pasteButton);
    } else {
        focusBelow(button == BUTTON_NAV_LEFT ? middle - PASTE_W * 1.5f : middle);
    }
    return true;
}

void KeyboardPane::completeColon(const EmoteCatalog::Emote& emote) {
    if (buffer.colonName().empty()) return;
    buffer.completeColon({emote.name, emote.url});
    changed();
}

bool KeyboardPane::canPaste() const { return pasteButton && !clipboardText().empty(); }

void KeyboardPane::frame(FrameContext* ctx) {
    stepByStick();
    Box::frame(ctx);
}

bool KeyboardPane::holdsFocus() const {
    for (View* v = Application::getCurrentFocus(); v; v = v->getParent())
        if (v == this) return true;
    return false;
}

// Not while the stick moves the focus, nor from a list beside the keys.
bool KeyboardPane::stickSteps() const {
    return stickMovesCursor && !brls::rightStickNavigation && (brls::pointerLeads || holdsFocus());
}

// The right stick pushed to a side moves the cursor: once at the push, then on and on.
void KeyboardPane::stepByStick() {
    constexpr float PUSH = 0.5f;
    constexpr Time FIRST = 350000, NEXT = 70000;
    const auto& state = Application::getControllerState();
    const float x = state.axes[RIGHT_X];
    const int way = std::fabs(x) < PUSH || std::fabs(x) < std::fabs(state.axes[RIGHT_Y]) ? 0 : x < 0 ? -1 : 1;
    const Time now = getCPUTimeUsec();
    if (way != stickWay) stickNext = 0;
    stickWay = way;
    if (!way || now < stickNext) return;
    if (!stickSteps() || keys->rowShown() || Application::getActivitiesStack().back() != getParentActivity()) return;
    stickNext = now + (stickNext ? NEXT : FIRST);
    buffer.step(way);
    changed();
}

bool KeyboardPane::focusAbove(float x) {
    if (canPaste() && x >= pasteButton->getX() - PASTE_W) {
        Application::giveFocus(pasteButton);
        return true;
    }
    if (copyButton && copyButton->getVisibility() == Visibility::VISIBLE && x >= copyButton->getX() - PASTE_W) {
        Application::giveFocus(copyButton);
        return true;
    }
    return focusCancel();
}

bool KeyboardPane::focusCancel() {
    if (cancel->getVisibility() != Visibility::VISIBLE) return false;
    Application::giveFocus(cancel);
    return true;
}

void KeyboardPane::focusBelow(float x) {
    if (keys->emotesShown() && x < keys->getX() + keys::EMOTE_KEYS_X) picker->enter(true, x);
    else keys->enter(true, x);
}

void KeyboardPane::setMirrored(bool on) {
    mirrored = on;
    constexpr float STEP = HeaderButton::SIZE + HEADER_GAP;
    const float closeAt = HEADER_GAP, moveAt = closeAt + STEP, rewardsAt = moveAt + STEP;
    const float counterAt = (rewardsButton ? rewardsAt : moveAt) + HeaderButton::SIZE + 20;
    auto put = [on](View* view, float fromEdge) {
        view->setPositionLeft(on ? fromEdge : View::AUTO);
        view->setPositionRight(on ? View::AUTO : fromEdge);
    };
    put(closeButton, closeAt);
    put(moveButton, moveAt);
    if (rewardsButton) put(rewardsButton, rewardsAt);
    put(counter, counterAt);
    // The picture's button stands at the picture's side, the title after it.
    float titleAt = MARGIN;
    if (videoButton) {
        videoButton->setPositionLeft(on ? View::AUTO : MARGIN);
        videoButton->setPositionRight(on ? MARGIN : View::AUTO);
        titleAt += STEP;
    }
    titleRow->setPositionLeft(on ? View::AUTO : titleAt);
    titleRow->setPositionRight(on ? titleAt : View::AUTO);
    titleRow->setJustifyContent(on ? JustifyContent::FLEX_END : JustifyContent::FLEX_START);
}

void KeyboardPane::setTitle(const std::string& text, std::function<void()> giveUp) {
    title->setText(text);
    onCancel = std::move(giveUp);
    if (!onCancel && Application::getCurrentFocus() == cancel) focusKeys();
    cancel->setVisibility(onCancel ? Visibility::VISIBLE : Visibility::GONE);
    Application::requestFrame();
}

void KeyboardPane::setVideoHidden(bool hidden) {
    options.videoHidden = hidden;
    Application::requestFrame();
}

void KeyboardPane::setHint(const std::string& hint) {
    field->setHint(hint);
    Application::requestFrame();
}

void KeyboardPane::setMaxLength(size_t length) {
    if (length == buffer.limit()) return;
    buffer.setLimit(length);
    setText(text());  // what is over the new limit goes
}

void KeyboardPane::setText(const std::string& text) {
    buffer.clear();
    buffer.insert(text, lookup());
    changed();
}

void KeyboardPane::showEmotes(bool on) {
    on = on && picker;
    if (picker) picker->setVisibility(on ? Visibility::VISIBLE : Visibility::GONE);
    if (on) picker->open();
    else if (picker) picker->close();
    keys->showEmotes(on);
    // Not while it is being built: the owner gives the focus then.
    if (getParent()) Application::giveFocus(getDefaultFocus());
}

void KeyboardPane::focusKeys() { Application::giveFocus(getDefaultFocus()); }

View* KeyboardPane::getDefaultFocus() { return keys->emotesShown() ? static_cast<View*>(picker) : keys; }

}  // namespace twns
