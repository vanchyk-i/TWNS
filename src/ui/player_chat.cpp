// The player's chat: the messages (live, a recording's, earlier ones), writing beside the
// keyboard, the menu of a message, channel points. The rest is in player_activity.cpp.
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "player/mpv_player.hpp"
#include "twitch/auth.hpp"
#include "twitch/demo.hpp"
#include "twitch/helix.hpp"
#include "twitch/points.hpp"
#include "ui/chat_rules.hpp"
#include "ui/chat_view.hpp"
#include "ui/emotes.hpp"
#include "ui/fetch.hpp"
#include "ui/icons.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/person_card.hpp"
#include "ui/player_activity.hpp"
#include "ui/player_widgets.hpp"
#include "ui/rewards_view.hpp"
#include "ui/side_list.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace twns {

using namespace brls;
using player_ui::PlayCenter;

namespace {

/// Beside the keyboard: the picture on top, the chat under it.
constexpr float SIDE_W = KeyboardPane::SIDE_WIDTH;
constexpr float SIDE_VIDEO_H = SIDE_W * 9 / 16;
constexpr float SIDE_NOTE_MAX = 240, SIDE_NOTE_PAD = 14;
constexpr float THREAD_STRIP_H = 52;
constexpr size_t MESSAGE_MAX = 500, REWARD_TEXT_MAX = 200;
constexpr size_t EMOTES_OFFERED = 40;

/// Takes the focus for the chat beside the keyboard, so the D-pad scrolls it too.
class ScrollCatcher : public Box {
public:
    /// `on`: X goes on to the picture's buttons, the rest leads back to the keys.
    ScrollCatcher(std::function<ChatPanel*()> panel, std::function<void()> on, std::function<void(ControllerButton)> back) {
        registerAction(tr("settings/chat_font"), BUTTON_A, [panel](View*) {
            panel()->onSettingsRequested();
            return true;
        });
        setFocusable(true);
        setHideHighlightBackground(true);
        setHighlightCornerRadius(4);
        for (auto [button, way] : {std::pair(BUTTON_NAV_UP, 1), {BUTTON_NAV_DOWN, -1}})
            registerAction("", button, [panel, way = way](View*) {
                panel()->step(way);
                return true;
            }, true, true);
        registerAction("", BUTTON_X, [on, back](View*) {
            if (brls::pointerLeads) back(BUTTON_X);
            else on();
            return true;
        }, true);
        for (auto button : {BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT, BUTTON_B})
            registerAction("", button, [back, button = button](View*) {
                back(button);
                return true;
            }, true);
    }
    View* hitTest(Point) override { return nullptr; }  // fingers go to the messages
};

class EmotePicture : public View {
public:
    explicit EmotePicture(std::string url) : url(std::move(url)) {
        setWidth(SIZE);
        setHeight(SIZE);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        const emotes::Image* img = emotes::get(url);
        if (!img || img->width <= 0) return;
        float scale = SIZE / std::max(img->width, img->height), iw = img->width * scale, ih = img->height * scale;
        float ix = x + (w - iw) / 2, iy = y + (h - ih) / 2;
        nvgBeginPath(vg);
        nvgRect(vg, ix, iy, iw, ih);
        nvgFillPaint(vg, emotes::paint(vg, *img, true, ix, iy, iw, ih, getAlpha()));
        nvgFill(vg);
    }

private:
    static constexpr float SIZE = 40;
    std::string url;
};

/// Under the picture, `top` lower and `bottom` higher than all the room there.
void coverSide(View* view, float left, float top = 0, float bottom = 0) {
    view->setPositionType(PositionType::ABSOLUTE);
    view->setPositionLeft(left);
    view->setPositionTop(SIDE_VIDEO_H + top);
    view->setWidth(SIDE_W);
    view->setHeight(720 - SIDE_VIDEO_H - top - bottom);
}

void showView(View* view, bool on) {
    if (view) view->setVisibility(on ? Visibility::VISIBLE : Visibility::GONE);
}

/// What the text is for, at the bottom of the chat: tells how high it came out.
class SideNote : public Box {
public:
    explicit SideNote(std::function<void(float)> onHeight) : Box(Axis::COLUMN), onHeight(std::move(onHeight)) {
        setPositionType(PositionType::ABSOLUTE);
        setPositionBottom(0);
        setWidth(SIDE_W);
        setMaxHeight(SIDE_NOTE_MAX);
        setPadding(8, SIDE_NOTE_PAD, 12, SIDE_NOTE_PAD);
        setBackgroundColor(nvgRGB(31, 26, 43));
        setLineColor(theme::accent());
        setLineTop(2);
        setClipsToBounds(true);
    }
    void frame(FrameContext* ctx) override {
        if (float h = std::ceil(getHeight()); h != told) onHeight(told = h);
        Box::frame(ctx);
    }

private:
    std::function<void(float)> onHeight;
    float told = 0;
};

/// «↰ Відповідь» over the message being answered.
class ReplyCaption : public Box {
public:
    ReplyCaption() : Box(Axis::ROW) {
        setAlignItems(AlignItems::CENTER);
        setPaddingLeft(24);
        addView(makeLabel(tr("player/reply"), 16, theme::muted()));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        icons::reply(vg, x + 8, y + h / 2, 6, 1.6f, a(theme::muted()));
        Box::draw(vg, x, y, w, h, style, ctx);
    }
};

/// A round button on the small picture, drawn by `icon`.
class PictureButton : public Box {
public:
    using Icon = std::function<void(NVGcontext*, float cx, float cy, NVGcolor)>;
    PictureButton(float size, Icon icon, std::function<void()> press) : icon(std::move(icon)) {
        setPositionType(PositionType::ABSOLUTE);
        setWidth(size);
        setHeight(size);
        setFocusable(true);
        setHideHighlightBackground(true);
        setHighlightCornerRadius(size / 2 + 4);
        registerClickAction([press](View*) {
            press();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 150)));
        nvgFill(vg);
        icon(vg, x + w / 2, y + h / 2, a(theme::mediaText()));
    }

private:
    Icon icon;
};

/// Adds a view just under another one of the same box.
void addUnder(Box* box, View* view, View* above) {
    auto& all = box->getChildren();
    box->addView(view, std::find(all.begin(), all.end(), above) - all.begin());
}

}  // namespace

/// The picture beside the keyboard. A tap shows its two buttons for a moment:
/// play / pause in the middle and «на весь екран» (closes the keyboard) in the corner.
class SideVideo : public Box {
public:
    SideVideo(std::function<void()> toggle, std::function<void()> whole, std::function<void(ControllerButton)> back) : back(back) {
        setPositionType(PositionType::ABSOLUTE);
        setPositionTop(0);
        setWidth(SIDE_W);
        setHeight(SIDE_VIDEO_H);
        play = new PictureButton(PLAY, [](NVGcontext* vg, float cx, float cy, NVGcolor color) {
            constexpr float S = 14;
            nvgBeginPath(vg);
            if (MpvPlayer::instance().state() == MpvPlayer::State::Paused) {
                nvgMoveTo(vg, cx - S * 0.7f, cy - S);
                nvgLineTo(vg, cx + S, cy);
                nvgLineTo(vg, cx - S * 0.7f, cy + S);
                nvgClosePath(vg);
            } else {
                nvgRect(vg, cx - S * 0.8f, cy - S, S * 0.55f, S * 2);
                nvgRect(vg, cx + S * 0.25f, cy - S, S * 0.55f, S * 2);
            }
            nvgFillColor(vg, color);
            nvgFill(vg);
        }, [this, toggle]() {
            stay();
            toggle();
        });
        play->setPositionLeft((SIDE_W - PLAY) / 2);
        play->setPositionTop((SIDE_VIDEO_H - PLAY) / 2);
        full = new PictureButton(FULL, [](NVGcontext* vg, float cx, float cy, NVGcolor color) { icons::fullScreen(vg, cx, cy, 11, 2.6f, color); },
                                 std::move(whole));
        full->setPositionRight(10);
        full->setPositionBottom(10);
        for (View* v : {play, full}) {
            v->setVisibility(Visibility::GONE);
            addView(v);
            for (auto button : {BUTTON_X, BUTTON_B})
                v->registerAction("", button, [back, button = button](View*) {
                    back(button);
                    return true;
                }, true);
            for (auto way : {FocusDirection::UP, FocusDirection::DOWN, FocusDirection::LEFT, FocusDirection::RIGHT})
                v->setCustomNavigationRoute(way, v == play ? full : play);
        }
        setPointing(Pointing::NOT_POINTED);
        setHideClickAnimation(true);
        addGestureRecognizer(new TapGestureRecognizer(this, [this]() { shownUntil > getCPUTimeUsec() ? hide() : stay(); }));
    }
    /// A view under the picture's middle that «down» leads to instead of the full screen button.
    void setUnder(View* view) { play->setCustomNavigationRoute(FocusDirection::DOWN, view ? view : full); }
    /// From the buttons of the controller: shown with the focus on play.
    void enter() {
        stay();
        Application::giveFocus(play);
    }
    void frame(FrameContext* ctx) override {
        Time now = getCPUTimeUsec();
        // With a controller they stay while they are used; a finger only leaves the focus behind.
        if (shownUntil && focusInside() && Application::getInputType() == InputType::GAMEPAD) shownUntil = now + SHOWN;
        if (now >= shownUntil) hide();
        else Application::requestFrameAt(shownUntil + 1000);
        Box::frame(ctx);
    }

private:
    static constexpr float PLAY = 64, FULL = 52;
    static constexpr Time SHOWN = 4000000;
    void stay() {
        shownUntil = getCPUTimeUsec() + SHOWN;
        for (View* v : {play, full}) v->setVisibility(Visibility::VISIBLE);
        Application::requestFrame();
    }
    bool focusInside() const { return Application::getCurrentFocus() == play || Application::getCurrentFocus() == full; }
    void hide() {
        shownUntil = 0;
        if (focusInside()) back(BUTTON_NAV_LEFT);  // a hidden view must not keep it; no button of the keyboard
        for (View* v : {play, full})
            if (v->getVisibility() != Visibility::GONE) v->setVisibility(Visibility::GONE);
    }
    std::function<void(ControllerButton)> back;  // to the keys
    View *play, *full;
    Time shownUntil = 0;
};

/// «Ланцюжок відповідей». All of the strip folds the replies away and back.
class ThreadStrip : public Box {
public:
    ThreadStrip(std::function<void()> fold, std::function<void()> down, std::function<void(ControllerButton)> back) : Box(Axis::ROW) {
        setFocusable(true);
        setHideHighlightBackground(true);
        setHighlightCornerRadius(4);
        setAlignItems(AlignItems::CENTER);
        setPadding(0, 52, 0, SIDE_NOTE_PAD);
        setBackgroundColor(theme::panel());
        setLineColor(theme::line(nvgRGB(47, 47, 53)));
        setLineBottom(1);
        addView(makeLabel(tr("player/thread"), 20, theme::text()));
        registerClickAction([fold](View*) {
            fold();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
        registerAction("", BUTTON_NAV_DOWN, [down](View*) {
            down();
            return true;
        }, true);
        for (auto button : {BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT, BUTTON_X, BUTTON_B})
            registerAction("", button, [back, button = button](View*) {
                back(button);
                return true;
            }, true);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        Box::draw(vg, x, y, w, h, style, ctx);
        if (folded) icons::chevron(vg, x + w - 30, y + h / 2, 8, 2.6f, a(theme::text()), false);
        else icons::chevronUp(vg, x + w - 30, y + h / 2, 8, 2.6f, a(theme::text()));
    }
    bool folded = false;
};

// «Поділитися» over the bottom of the picture, as Twitch's phone app: a green
// star, the text, the button, a cross, and a thin line that runs out with the time.
class ShareBanner : public Box {
public:
    ShareBanner(const std::string& text, std::function<void()> share, std::function<void()> close)
        : Box(Axis::ROW), start(getCPUTimeUsec()) {
        setPositionType(PositionType::ABSOLUTE);
        setWidth(WIDTH);
        setHeight(72);
        setPositionLeft((1280 - WIDTH) / 2);
        setPositionBottom(150);
        setAlignItems(AlignItems::CENTER);
        setBackgroundColor(theme::accent());
        setCornerRadius(12);
        setPadding(0, 0, 0, 60);  // the star is drawn in this room
        auto* label = makeLabel(text, 19, theme::onAccent());
        label->setGrow(1);
        label->setShrink(1);
        addView(label);
        auto* button = new PillButton(tr("player/share"));
        button->setMarginLeft(12);
        button->onClick(std::move(share));
        addView(button);
        addView(new CloseCross(std::move(close)));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        Box::draw(vg, x, y, w, h, style, ctx);
        // The star, green, at the left.
        float cx = x + 32, cy = y + h / 2, R = 14, r = 6;
        nvgBeginPath(vg);
        for (int i = 0; i < 10; i++) {
            float ang = -NVG_PI / 2 + i * NVG_PI / 5, rad = i % 2 ? r : R;
            float px = cx + std::cos(ang) * rad, py = cy + std::sin(ang) * rad;
            if (i == 0) nvgMoveTo(vg, px, py);
            else nvgLineTo(vg, px, py);
        }
        nvgClosePath(vg);
        nvgFillColor(vg, a(nvgRGB(0, 214, 110)));
        nvgFill(vg);
        // The time left: a thin line along the bottom that shortens.
        float left = 1 - std::min(1.0f, (getCPUTimeUsec() - start) / (float)DURATION);
        nvgBeginPath(vg);
        nvgRect(vg, x + 12, y + h - 5, (w - 24) * left, 3);
        nvgFillColor(vg, a(nvgRGBA(255, 255, 255, 200)));
        nvgFill(vg);
        Application::requestFrame();  // a time-based animation
    }

private:
    static constexpr float WIDTH = 680;
    static constexpr Time DURATION = 15000000;
    Time start;
};

// Green «+N» that floats from a rewards button and fades: up from the one by
// the chat field, down from the one in the top row. Draws over everything, takes no touch.
class GainLayer : public View {
public:
    GainLayer() {
        setPositionType(PositionType::ABSOLUTE);
        setPositionTop(0);
        setPositionLeft(0);
        setWidth(1280);
        setHeight(720);
        setFocusable(false);
    }
    View* hitTest(Point) override { return nullptr; }
    void add(Rect from, bool up, const std::string& text) {
        if (from.size.width <= 0) return;
        float y = up ? from.origin.y : from.origin.y + from.size.height;
        items.push_back({from.origin.x + from.size.width / 2, y, up ? -1.0f : 1.0f, getCPUTimeUsec(), text});
        Application::requestFrame();
    }
    void draw(NVGcontext* vg, float, float, float, float, Style, FrameContext*) override {
        if (items.empty()) return;
        Time now = getCPUTimeUsec();
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, 24);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        for (auto it = items.begin(); it != items.end();) {
            float t = (now - it->start) / (float)DURATION;
            if (t >= 1) {
                it = items.erase(it);
                continue;
            }
            float ease = 1 - (1 - t) * (1 - t);
            NVGcolor c = nvgRGB(0, 214, 110);
            c.a = t < 0.6f ? 1.0f : 1 - (t - 0.6f) / 0.4f;
            nvgFillColor(vg, c);
            nvgText(vg, it->x, it->y + it->dir * (14 + 44 * ease), it->text.c_str(), nullptr);
            ++it;
        }
        if (!items.empty()) Application::requestFrame();  // a time-based animation
    }

private:
    static constexpr Time DURATION = 1400000;
    struct Item {
        float x, y, dir;
        Time start;
        std::string text;
    };
    std::vector<Item> items;
};

void PlayerActivity::addChatViews() {
    chatPanel = new ChatPanel();
    // Most of the player's views are its messages; nothing inside calls the player by itself.
    chatPanel->setFreedInParts(true);
    chatPanel->onWriteRequested = [this]() { write({}); };
    chatPanel->onEmotesRequested = [this]() { write({}, true); };
    chatPanel->onMessageHold = [this](const twitch::ChatMessage& m, Point at) { showMessageMenu(m, at); };
    chatPanel->onSettingsRequested = [this]() { keyboard ? openChatFont() : openChatSettings(); };
    chatPanel->onRewardsRequested = [this]() { openRewards(); };
    chatPanel->onOlderRequested = [this]() { loadHistory(); };
    // Drag by the handle (p = where the chat's middle would be): it jumps to the nearest place the settings offer and
    // the setting changes right away (with that place's edges, corners and lift).
    chatPanel->onDragMove = [this](Point p) {
        auto& st = Settings::instance();
        bool overlayMode = st.get<std::string>(key::CHAT_MODE, "overlay") == "overlay";
        int heightPct = std::clamp(st.get<int>(key::CHAT_OVERLAY_HEIGHT, 50), 20, 100);
        bool compact = overlayMode && heightPct < 100;
        const char* k = overlayMode ? key::CHAT_OVERLAY_ZONE : key::CHAT_SIDE_ZONE;
        std::string old = st.get<std::string>(k, "lb");
        // It goes from where it is seen, so at the bottom the panel under it counts
        // until the chat leaves that place.
        const float half = 720 * heightPct / 200.0f;
        if (dragLift < 0) {
            dragLift = chatAtBottom ? std::max(0.0f, chatLift) : 0;
            // Lifted, a tall chat stands higher than its middle place: then the way moved decides.
            dragMiddle = compact && dragLift > 0 && 720 - half - dragLift <= 360 ? 720 - half - dragLift : -1;
        }
        char row = old.size() == 2 ? old[1] : 'b';
        if (dragMiddle >= 0) {
            constexpr float FAR = 40;
            row = p.y < dragMiddle - FAR ? 't' : p.y > dragMiddle + FAR ? 'c' : 'b';
        } else if (compact) {
            float nearest = 1e9f;
            for (auto [name, middle] : {std::pair('t', half), std::pair('c', 360.0f), std::pair('b', 720 - half - dragLift)})
                if (float away = std::fabs(p.y - middle); away < nearest) {
                    nearest = away;
                    row = name;
                }
        }
        std::string value{p.x < 640 ? 'l' : 'r', row};
        if (old == value) return updateChatBottom();
        if (dragMiddle < 0) dragLift = 0;
        st.set<std::string>(k, value);
        applyLayout();
    };
    chatPanel->onDragEnd = [this]() {
        dragLift = dragMiddle = -1;
        updateChatBottom();  // back above the panel
    };
    root->addView(chatPanel);
}

void PlayerActivity::addGainLayer() {
    gains = new GainLayer();
    root->addView(gains);
}

void PlayerActivity::startChat() {
    if (ChatLine::showEmotes && ChatLine::use7tv) emotes::load7tvGlobal();
    if (!request.live) {
        // A recording shows its own chat (updateReplay); only the channel's emotes and
        // badges are needed, for which the chat connection would give the channel's id.
        fetch<std::string>(
            alive,
            [login = request.login]() {
                auto users = twitch::helix::users({}, {login});
                return users.empty() ? std::string() : users.front().id;
            },
            [this](const std::string& id, const std::string&) {
                if (id.empty()) return;
                roomId = id;
                loadRoomPictures();
            });
        return;
    }
    chatPanel->setConnecting();
    if (!twitch::demo::enabled())
        fetch<twitch::social::Rules>(
            alive, [login = request.login]() { return twitch::social::rules(login); },
            [this](const twitch::social::Rules& r, const std::string&) { rules = r; });
    std::weak_ptr<bool> weak = alive;
    chat->start(request.login, [this, weak](const twitch::ChatMessage& m) {
        brls::sync([this, weak, m]() {
            if (weak.lock()) receive(m);
        });
    }, [this, weak](const twitch::Raid& told) {
        brls::sync([this, weak, told]() {
            if (weak.lock()) raidTold(told);
        });
    });
}

void PlayerActivity::loadRoomPictures() {
    if (ChatLine::showEmotes && ChatLine::use7tv) emotes::load7tvChannel(roomId);
    emotes::loadBadges(roomId);
}

// What a moderator removed stays in the chat, marked; a ban or a mute is told in
// a line like Twitch's own.
void PlayerActivity::showRemoved(const twitch::ChatMessage& m) {
    if (!replayVideo.empty()) return;  // a recording shows its own chat
    const std::string name = chatPanel->markRemoved(m);
    if (threadPanel) threadPanel->markRemoved(m);
    if (!m.id.empty()) return;
    twitch::ChatMessage line;
    line.kind = twitch::ChatMessage::Kind::Event;
    line.event = m.login.empty() ? tr("event/cleared")
                 : m.muteSeconds == twitch::ChatMessage::BANNED ? tr("event/ban", name)
                                                              : tr("event/mute", name, lengthText(m.muteSeconds));
    chatPanel->add(line);
}

void PlayerActivity::receive(const twitch::ChatMessage& m) {
    using Kind = twitch::ChatMessage::Kind;
    if (m.kind == Kind::Room) {
        roomId = m.id;
        loadRoomPictures();
        highlightPriceAsked = false;
        ChatLine::setHighlightPrice("", 0);
        if (replayVideo.empty()) loadHistory();
        return;
    }
    if (m.kind == Kind::Modes) {
        chatPanel->setSubscribersOnly(chat->subscribersOnly());
        if (keyboard) showWriting();
        return;
    }
    if (m.kind == Kind::Removed) return showRemoved(m);
    chatPanel->setCanSend(chat->canSend() && replayVideo.empty());
    if (m.highlighted && !highlightPriceAsked) {  // only a chat that has such messages asks
        highlightPriceAsked = true;
        fetch<twitch::points::HighlightPrice>(
            alive, [login = request.login]() { return twitch::points::highlightPrice(login); },
            [this, room = roomId](const twitch::points::HighlightPrice& price, const std::string& error) {
                if (room != roomId) return;
                if (!error.empty()) {
                    highlightPriceAsked = false;  // the next such message asks again
                    return;
                }
                ChatLine::setHighlightPrice(price.icon, price.cost);
                Application::requestFrame();
            });
    }
    if (replayVideo.empty()) chatPanel->add(m);  // a recording shows its own chat
}

// Messages from before: as many as the chat keeps, and as many again on request.
void PlayerActivity::loadHistory() {
    size_t count = chatPanel->historyLines;
    if (count == 0 || historyLoading || !replayVideo.empty()) return;
    historyLoading = true;
    chatPanel->setOlder(ChatPanel::Older::Loading);
    double before = chatPanel->oldestTime();
    // The last search may have gone further back than the messages it found.
    if (historyFruitless && historyReached > 0) before = historyReached;
    int token = replayToken;
    fetch<twitch::social::History>(
        alive, [login = request.login, before, count]() { return twitch::social::history(login, before, count); },
        [this, token](const twitch::social::History& h, const std::string& error) {
            if (token != replayToken) return;  // the chat was changed for another since then
            historyLoading = false;
            historyReached = h.reached;
            historyFruitless = h.messages.empty();
            chatPanel->addOlder(h.messages);
            chatPanel->setOlder(!error.empty() || h.more ? ChatPanel::Older::Ready : ChatPanel::Older::None);
        });
}

// --- Writing ---

// Everything that opens the keyboard comes here: the field, Y, the smiley, a reply, a
// reward. With the keyboard open only what is being written changes.
void PlayerActivity::write(Writing what, bool withEmotes, const std::string& mention) {
    if (!replayVideo.empty()) return;  // a recording's chat has no input
    bool demo = twitch::demo::mockBackground();
    if (!chat->canSend() && !demo) return toast(tr("player/chat_readonly"));
    if (chat->subscribersOnly() && !what.reward) return toast(tr("player/chat_subs_only_toast"));
    if (!chat_rules::seen(request.login) && !rules.lines.empty()) {
        std::weak_ptr<bool> weak = alive;
        chat_rules::show(request.login, rules, [this, weak, what, withEmotes, mention]() {
            if (weak.lock()) write(what, withEmotes, mention);
        });
        return;
    }
    writing = std::move(what);
    if (useSystemKeyboard()) {
        std::weak_ptr<bool> weak = alive;
        openSystemKeyboard(writingTitle(), mention, writingMax(), [this, weak](const std::string& text) {
            if (weak.lock()) submitText(text);
        });
        return;
    }
    if (keyboard) closeSettings();  // the rewards over the keys
    else openKeyboard(withEmotes);
    if (!mention.empty()) keyboard->setText(mention + keyboard->text());
    if (withEmotes) keyboard->showEmotes(true);
    showWriting();
}

std::string PlayerActivity::writingTitle() const {
    if (writing.reward) return rewardTitle(*writing.reward);
    if (writing.answers) return tr("player/reply_to", writing.answers->user);
    return tr("player/write_title");
}

size_t PlayerActivity::writingMax() const { return writing.reward ? REWARD_TEXT_MAX : MESSAGE_MAX; }

void PlayerActivity::openKeyboard(bool withEmotes) {
    closeSettings();
    hideShare();
    if (!emoteCatalog || emoteCatalogRoom != roomId) {
        emoteCatalog = std::make_shared<EmoteCatalog>(roomId);
        emoteCatalogRoom = roomId;
    }
    KeyboardPane::Options options;
    options.title = writingTitle();
    options.maxLength = writingMax();
    options.emotes = emoteCatalog;
    options.openEmotes = withEmotes;
    options.onSubmit = [this](const std::string& text) { submitText(text); };
    options.onSubmitHeld = [this](const std::string& text) { submitText(text, true); };
    options.onClose = [this]() { closeKeyboard(false); };
    options.onMove = [this]() {
        setKeyboardOnLeft(!keyboardOnLeft());
        applyLayout();
    };
    options.onSide = [this]() {
        Application::giveFocus(emoteListShown ? emoteList->getDefaultFocus() : threadStrip ? static_cast<View*>(threadStrip) : sideFocus);
    };
    options.sideName = tr("player/chat");
    if (request.live && !request.login.empty()) options.onRewards = [this]() { openRewards(); };
    options.uncover = [this]() {
        const bool covered = settingsList != nullptr;
        closeSettings();
        return covered;
    };
    options.onChange = [this](const std::string&) { offerEmotes(); };
    keyboard = new KeyboardPane(std::move(options));
    keyboard->setPositionType(PositionType::ABSOLUTE);
    keyboard->setPositionTop(0);

    sideVideo = new SideVideo(
        []() {
            if (!PlayCenter::onToggle || !PlayCenter::onToggle()) MpvPlayer::instance().togglePause();
        },
        [this, weak = std::weak_ptr<bool>(alive)]() {
            brls::sync([this, weak]() {
                if (weak.lock()) closeKeyboard(true);
            });
        },
        [this](ControllerButton button) { keyboard->pressedBeside(button); });
    if (request.live && !rewinding) {
        auto* badge = makeBadge(tr("common/live"), theme::live(), 13);
        badge->setPositionType(PositionType::ABSOLUTE);
        badge->setPositionTop(10);
        badge->setPositionLeft(10);
        sideVideo->addView(badge);
    }
    sideFocus = new ScrollCatcher([this]() { return threadPanel && !threadFolded ? threadPanel : chatPanel; },
                                  [this]() { sideVideo->enter(); },
                                  [this](ControllerButton button) { keyboard->pressedBeside(button); });

    for (View* v : {static_cast<View*>(sideVideo), sideFocus, static_cast<View*>(keyboard)}) addUnder(root, v, gains);
    overlayVisible = false;
    controlsAnim.stop();
    controlsAnim.reset(0);
    chatPanel->scrollToLive();
    applyLayout();
    keyboard->setRewardsLit(chestReady);
    if (!draft.empty()) keyboard->setText(draft);
    draft.clear();
}

// The panel of the rewards goes over the keyboard, which was added after it.
void PlayerActivity::raiseSettings() {
    root->removeView(settingsHolder, false);
    addUnder(root, settingsHolder, gains);
}

void PlayerActivity::closeKeyboard(bool keepText) {
    if (!keyboard) return;
    closeSettings();  // the rewards opened over it
    draft = keepText && !writing.reward ? keyboard->text() : "";
    writing = {};
    Application::giveFocus(video->getChildren()[0]);
    showThread();
    showSideNote();
    if (emoteList) root->removeView(emoteList);
    emoteList = nullptr;
    emoteListShown = false;
    for (View* v : {static_cast<View*>(sideVideo), sideFocus, static_cast<View*>(keyboard)}) root->removeView(v);
    sideVideo = nullptr;
    sideFocus = nullptr;
    keyboard = nullptr;
    chatPanel->setBare(false);
    applyLayout();
}

// The side of the screen the keyboard leaves free (see applyLayout). What is covered is
// not drawn at all: moving emotes come through whatever lies over them.
void PlayerActivity::layoutKeyboard() {
    bool onLeft = keyboardOnLeft();
    float side = onLeft ? KeyboardPane::WIDTH : 0;
    keyboard->setPositionLeft(onLeft ? 0 : SIDE_W);
    keyboard->setMirrored(onLeft);
    sideVideo->setPositionLeft(side);
    bool replies = threadPanel && !threadFolded;
    showView(emoteList, emoteListShown);
    showView(threadStrip, !emoteListShown);
    showView(threadPanel, !emoteListShown && replies);
    showView(sideNote, !emoteListShown);
    showView(chatPanel, !emoteListShown && !replies);
    // The rewards lie over what is beside a keyboard on the left. Not drawn, or
    // moving emotes would come through.
    if (settingsList && onLeft && !fontMenu)
        for (View* v : {static_cast<View*>(emoteList), static_cast<View*>(threadPanel), static_cast<View*>(chatPanel)}) showView(v, false);
    chatPanel->setBare(true);
    float top = threadStrip ? THREAD_STRIP_H : 0;
    coverSide(chatPanel, side, top, sideNote ? sideNoteHeight : 0);
    if (threadPanel) coverSide(threadPanel, side, top);
    if (threadStrip) {
        coverSide(threadStrip, side);
        threadStrip->setHeight(THREAD_STRIP_H);
        threadStrip->folded = threadFolded;
    }
    coverSide(sideFocus, side, top);
    if (emoteList) coverSide(emoteList, side);
    if (sideNote) sideNote->setPositionLeft(side);
    for (ChatPanel* p : {chatPanel, threadPanel})
        if (p) p->setSide(!onLeft);
}

// The title, the field's hint and the panel beside for what is being written.
void PlayerActivity::showWriting() {
    if (!keyboard) return;
    keyboard->focusKeys();  // the strip that has the focus may go away
    bool closed = !writing.reward && chat->subscribersOnly();
    std::function<void()> giveUp;
    if (writing.answers || writing.reward)
        giveUp = [this]() {
            writing = {};
            showWriting();
        };
    keyboard->setTitle(writingTitle(), closed ? tr("player/chat_subs_only") : "", giveUp);
    keyboard->setMaxLength(writingMax());
    showThread();
    showSideNote();
    applyLayout();
}

// A reply: everything said around the message, if there is anything, in place of the chat.
void PlayerActivity::showThread() {
    for (View* v : {static_cast<View*>(threadPanel), static_cast<View*>(threadStrip)})
        if (v) root->removeView(v);
    threadPanel = nullptr;
    threadStrip = nullptr;
    threadFolded = false;
    int token = ++threadToken;
    if (!writing.answers) return;
    chatPanel->scrollToLive();  // the message was picked in the past, the chat goes on
    const twitch::ChatMessage& m = *writing.answers;
    std::string rootId = m.threadId.empty() ? m.id : m.threadId;
    fetch<std::vector<twitch::ChatMessage>>(
        alive, [rootId]() { return twitch::social::thread(rootId); },
        [this, token](const std::vector<twitch::ChatMessage>& messages, const std::string&) {
            if (token != threadToken || !keyboard || messages.size() < 2) return;
            openThread(messages);
        });
}

void PlayerActivity::openThread(const std::vector<twitch::ChatMessage>& messages) {
    threadPanel = new ChatPanel();
    threadPanel->deferHidden = false;
    threadPanel->setFontSize(chatPanel->getFontSize());
    threadPanel->setOverlay(false, 0);
    threadPanel->onSettingsRequested = chatPanel->onSettingsRequested;
    threadPanel->setBare(true);
    threadPanel->onMessageHold = chatPanel->onMessageHold;
    for (size_t i = 0; i < messages.size(); i++) threadPanel->add(messages[i], i > 0);
    threadStrip = new ThreadStrip([this]() { foldThread(); }, [this]() { Application::giveFocus(sideFocus); },
                                  [this](ControllerButton button) { keyboard->pressedBeside(button); });
    addUnder(root, threadPanel, sideFocus);
    addUnder(root, threadStrip, sideFocus);
    showSideNote();  // the message is in the thread now
    applyLayout();
}

void PlayerActivity::foldThread() {
    threadFolded = !threadFolded;
    applyLayout();
}

// At the bottom of the chat, which goes on above it: the message being answered (with no
// thread around it) or, for a reward that takes text, its name, price and what it does.
void PlayerActivity::showSideNote() {
    if (sideNote) root->removeView(sideNote);
    sideNote = nullptr;
    sideNoteHeight = 0;
    bool answer = writing.answers && !threadPanel;
    if (!answer && !writing.reward) return;
    sideNote = new SideNote([this, weak = std::weak_ptr<bool>(alive)](float height) {
        brls::sync([this, weak, height]() {
            if (!weak.lock() || !keyboard || !sideNote || sideNoteHeight == height) return;
            sideNoteHeight = height;
            applyLayout();
        });
    });
    if (answer) {
        sideNote->addView(new ReplyCaption());
        twitch::ChatMessage plain = *writing.answers;
        plain.first = plain.highlighted = false;  // their grounds are drawn by the chat (ChatLine::drawPlates)
        auto* line = new ChatLine(plain, chatPanel->getFontSize(), false);
        line->setMarginTop(4);
        line->divided = false;  // it ran across «Відповідь» above
        sideNote->addView(line);
    } else {
        const auto& r = *writing.reward;
        sideNote->addView(makeLabel(tr("rewards/name_cost", rewardTitle(r), fullNumber(r.cost)), 18, theme::text()));
        if (std::string text = rewardAbout(r); !text.empty()) {
            auto* about = makeLabel(text, 16, theme::muted(), false);
            about->setMarginTop(4);
            sideNote->addView(about);
        }
    }
    addUnder(root, sideNote, sideFocus);
}

// `held`: the key was held, so the keyboard does the opposite of what the setting says.
void PlayerActivity::submitText(const std::string& typed, bool held) {
    std::string text = typed;
    while (!text.empty() && text.back() == ' ') text.pop_back();
    if (text.empty()) return;
    if (writing.reward) return takeReward(text, held);
    if (chat->subscribersOnly()) return toast(tr("player/chat_subs_only_toast"));
    const twitch::ChatMessage* answers = writing.answers ? &*writing.answers : nullptr;
    if (!chat->send(text, answers, emoteCatalog ? emoteCatalog->places(text) : std::vector<twitch::ChatEmote>{}))
        return toast(tr("player/chat_readonly"));
    written(held);
}

// Sent: the next message is an ordinary one.
void PlayerActivity::written(bool held) {
    bool wasSpecial = writing.answers || writing.reward;
    writing = {};
    if (!keyboard) return;
    if (Settings::instance().get<bool>(key::CHAT_HIDE_KEYBOARD, false) != held) {
        // The finger that holds the key would land on what the keyboard uncovers.
        if (held) Application::dropTouches();
        return closeKeyboard(false);
    }
    keyboard->setText("");
    if (wasSpecial) showWriting();
}

void PlayerActivity::takeReward(const std::string& text, bool held) {
    if (takingReward) return;
    takingReward = true;
    twitch::points::Reward r = *writing.reward;
    fetch<std::string>(
        alive, [id = roomId, r, text]() { return twitch::points::redeem(id, r, text); },
        [this, r, held](const std::string& code, const std::string& error) {
            takingReward = false;
            // Refused: the text stays, to try again or to give up.
            if (!error.empty() || !code.empty()) return toast(rewardError(error.empty() ? code : "FAILED"));
            toast(tr("rewards/taken", rewardTitle(r)));
            if (writing.reward && writing.reward->id == r.id) written(held);
        });
}

// Emotes for a name being typed after a colon, over the chat.
void PlayerActivity::offerEmotes() {
    if (!keyboard) return;
    std::string typed = keyboard->colonName();
    std::vector<EmoteCatalog::Emote> found;
    if (!typed.empty()) found = emoteCatalog->similar(typed, EMOTES_OFFERED);
    if (bool was = emoteListShown; was != (emoteListShown = !found.empty()) && emoteList) layoutKeyboard();
    if (!emoteListShown) return;
    if (!emoteList) {
        emoteList = new SideList(" ");
        for (auto button : {BUTTON_X, BUTTON_B})
            emoteList->registerAction("", button, [this, button = button](View*) {
                keyboard->pressedBeside(button);
                return true;
            }, true);
        addUnder(root, emoteList, sideFocus);
        layoutKeyboard();
    }
    emoteList->setTitle(tr("keyboard/emotes_for", typed));
    emoteList->clear();
    for (auto& e : found) {
        SideList::Item item;
        item.name = e.name;
        item.picture = new EmotePicture(e.url);
        std::weak_ptr<bool> weak = alive;
        emoteList->addItem(item, [this, weak, e]() {
            // Picking hides the list whose row is being pressed.
            brls::sync([this, weak, e]() {
                if (!weak.lock() || !keyboard) return;
                keyboard->focusKeys();
                keyboard->completeColon(e);
            });
        });
    }
}

// --- The menu of a message ---

void PlayerActivity::closeMessageMenu() {
    if (!messageMenu) return;
    messageMenu->setVisibility(Visibility::GONE);
    messageMenu->clearViews();
    Application::firstForButtons = nullptr;
    ChatLine::held = nullptr;  // the message is no longer lit
    Application::requestFrame();
}

// A small menu where the finger was; a tap anywhere else closes it. Touch only for now
// (buttons come with item М4).
void PlayerActivity::showMessageMenu(const twitch::ChatMessage& m, Point at) {
    if (!messageMenu) {
        ChatLine::held = nullptr;
        return;
    }
    constexpr float MENU_W = 260, ROW_H = 56, EDGE = 10;
    struct Entry {
        std::string label;
        std::function<void()> run;
    };
    std::vector<Entry> entries;
    bool canWrite = replayVideo.empty() && (chat->canSend() || twitch::demo::mockBackground());
    if (canWrite && !m.id.empty())
        entries.push_back({tr("player/menu_reply"), [this, m]() {
            Writing reply;
            reply.answers = m;
            write(std::move(reply));
        }});
    entries.push_back({tr("player/menu_copy"), [this, text = m.text]() {
        setClipboardText(text);
        if (keyboard) keyboard->clipboardChanged();
        toast(tr("player/copied"));
    }});
    if (canWrite && !m.user.empty())
        // What is being written on the open keyboard stays what it is; the nick goes to its
        // beginning. (A cancelled system keyboard leaves its reply or reward in `writing`.)
        entries.push_back({tr("player/menu_mention"), [this, user = m.user]() {
            write(keyboard ? writing : Writing{}, false, "@" + user + " ");
        }});
    if (!m.login.empty())
        entries.push_back({tr("player/menu_person"), [this, m]() {
            person_card::Request card{m.login, roomId, request.login, chatPanel->messagesFrom(m.login), chatPanel->oldestTime()};
            card.canLoadOlder = replayVideo.empty() && request.live;
            person_card::show(std::move(card));
        }});

    messageMenu->clearViews();
    auto* menu = new Box(Axis::COLUMN);
    float menuH = ROW_H * entries.size();
    menu->setPositionType(PositionType::ABSOLUTE);
    menu->setPositionLeft(std::clamp(at.x - MENU_W / 2, EDGE, 1280 - MENU_W - EDGE));
    const float lowest = 720 - menuH - EDGE - (hint_strip::on() ? hint_strip::HEIGHT : 0);  // the strip is drawn over it
    menu->setPositionTop(std::clamp(at.y - menuH - 12, EDGE, lowest));
    menu->setWidth(MENU_W);
    menu->setBackgroundColor(theme::sheet());
    menu->setCornerRadius(12);
    std::weak_ptr<bool> weak = alive;
    for (auto& entry : entries) {
        auto* row = new Box(Axis::ROW);
        row->setHeight(ROW_H);
        row->setAlignItems(AlignItems::CENTER);
        row->setPadding(0, 20, 0, 20);
        row->addView(makeLabel(entry.label, 20, theme::text()));
        row->addGestureRecognizer(new TapGestureRecognizer(row, [this, weak, run = entry.run]() {
            // After this tap: the menu goes away with the row.
            brls::sync([this, weak, run]() {
                if (!weak.lock()) return;
                closeMessageMenu();
                run();
            });
        }));
        menu->addView(row);
    }
    messageMenu->addView(menu);
    messageMenu->setVisibility(Visibility::VISIBLE);
    // B closes the menu first, wherever the focus is.
    Application::firstForButtons = [this](ControllerButton button, bool repeating) {
        if (button != BUTTON_B || repeating || Application::getActivitiesStack().back() != this) return false;
        brls::sync([this, weak = std::weak_ptr<bool>(alive)]() {
            if (weak.lock()) closeMessageMenu();
        });
        return true;
    };
}

// --- Channel points ---

namespace {
std::set<std::string> streaksOffered;  // logins: once per channel per run
}

// Once a stream has played a little, offer to share a subscription
// anniversary, or else the watch streak (once per channel while TWNS runs).
void PlayerActivity::offerShare() {
    std::string login = request.login;
    fetch<twitch::points::Resub>(
        alive, [login]() { return twitch::points::resub(login); },
        [this, login](const twitch::points::Resub& r, const std::string& error) {
            if (rewinding) {  // asked for live, answered over a recording
                shareOffered = false;
                return;
            }
            if (error.empty() && !r.token.empty()) {
                std::string token = r.token;
                return showShare(tr("player/share_sub", std::to_string(r.months)), [this, login, token]() {
                    fetch<std::string>(
                        alive, [login, token]() { return twitch::points::shareResub(login, token); },
                        [](const std::string& code, const std::string& err) {
                            toast(code.empty() && err.empty() ? tr("player/shared") : tr("player/share_failed"));
                        });
                });
            }
            if (streaksOffered.count(login)) return;
            fetch<twitch::points::Channel>(
                alive, [login]() { return twitch::points::load(login); },
                [this, login](const twitch::points::Channel& c, const std::string& err) {
                    if (rewinding) {
                        shareOffered = false;
                        return;
                    }
                    if (!err.empty() || c.streak <= 0 || c.streakId.empty() || !c.streakShareable) return;
                    streaksOffered.insert(login);
                    std::string channelId = c.id, milestone = c.streakId;
                    showShare(tr("player/share_streak", std::to_string(c.streak)), [this, channelId, milestone]() {
                        fetch<std::string>(
                            alive, [channelId, milestone]() { return twitch::points::shareStreak(channelId, milestone); },
                            [](const std::string& code, const std::string& e) {
                                toast(code.empty() && e.empty() ? tr("player/shared") : tr("player/share_failed"));
                            });
                    });
                });
        });
}

void PlayerActivity::showShare(const std::string& text, std::function<void()> share) {
    if (shareBanner || raidBanner) return;
    std::weak_ptr<bool> weak = alive;
    auto close = [this, weak]() {
        brls::sync([this, weak]() {
            if (weak.lock()) hideShare();
        });
    };
    shareBanner = new ShareBanner(text, [share, close]() {
        share();
        close();
    }, close);
    root->addView(shareBanner, root->getChildren().size() - 2);  // under the gains and the menu
    brls::delay(15100, [this, weak, close, mine = shareBanner]() {
        if (weak.lock() && shareBanner == mine) close();
    });
}

void PlayerActivity::linkSideVideo(View* under) {
    if (sideVideo) sideVideo->setUnder(under);
}

void PlayerActivity::hideShare() {
    if (!shareBanner) return;
    if (Application::getCurrentFocus() && Application::getCurrentFocus()->getParent() == shareBanner)
        Application::giveFocus(video->getChildren()[0]);
    root->removeView(shareBanner);
    shareBanner = nullptr;
}

/// A recording is watched without offers; this one comes back with the broadcast.
void PlayerActivity::postponeShare() {
    if (!shareBanner) return;
    hideShare();
    streaksOffered.erase(request.login);
    shareOffered = false;
}

void PlayerActivity::showGain(long long gain) {
    if (gain <= 0 || !gains || keyboard || rewinding) return;
    std::string text = "+" + std::to_string(gain);
    gains->add(chatPanel->rewardsFrame(), true, text);
    if (rewardsButton->getVisibility() == Visibility::VISIBLE) gains->add(rewardsButton->getFrame(), false, text);
}

void PlayerActivity::setChest(bool on) {
    chatPanel->setRewardsLit(on);
    rewardsButton->setLit(on);
    chestReady = on;
    if (keyboard) keyboard->setRewardsLit(on);
}

void PlayerActivity::pollPoints() {
    if (claiming) return;
    std::string login = request.login;
    fetch<twitch::points::Status>(
        alive, [login]() { return twitch::points::status(login); },
        [this](const twitch::points::Status& st, const std::string& error) {
            if (!error.empty() || st.points < 0 || claiming) return;
            if (lastPoints >= 0 && st.points > lastPoints) showGain(st.points - lastPoints);
            lastPoints = st.points;
            if (st.claimId.empty() || st.claimId == claimSeen) return;
            // The chest: green at once, taken by itself 2 s later.
            claiming = true;
            setChest(true);
            std::weak_ptr<bool> weak = alive;
            std::string channelId = st.channelId, claimId = st.claimId;
            brls::delay(2000, [this, weak, channelId, claimId]() {
                if (!weak.lock()) return;
                fetch<long long>(
                    alive, [channelId, claimId]() { return twitch::points::claim(channelId, claimId); },
                    [this, claimId](const long long& balance, const std::string& error) {
                        claiming = false;
                        setChest(false);
                        // Failed: the next poll tries the same chest again.
                        if (!error.empty() || balance < 0) return;
                        claimSeen = claimId;
                        showGain(lastPoints >= 0 ? balance - lastPoints : 50);
                        lastPoints = balance;
                    });
            });
        });
}

// Chat replay. The recording whose chat goes with the picture: the
// stream's archive while rewound, or the past broadcast being watched (not clips).
std::string PlayerActivity::replaySource() const {
    if (rewinding) return vodId;
    if (!request.live && request.clipSlug.empty()) return request.videoId;
    return "";
}

void PlayerActivity::fetchReplay(double offset) {
    replayFetching = true;
    int token = replayToken;
    std::string id = replayVideo, cursor = replayCursor;
    std::weak_ptr<bool> weak = alive;
    fetch<twitch::social::ReplayPage>(
        alive, [id, offset, cursor]() { return twitch::social::comments(id, offset, cursor); },
        [this, weak, token, offset](const twitch::social::ReplayPage& page, const std::string& error) {
            if (!weak.lock() || token != replayToken) return;
            replayFetching = false;
            if (!error.empty()) {
                brls::Logger::warning("chat replay: {}", error);
                replayMissed(true);
                return;  // the same page is asked for again
            }
            brls::Logger::info("chat replay: {} messages from {:.0f} s", page.messages.size(), offset);
            // Pages overlap the position asked for: keep the ones not shown yet, in order.
            double last = replay.empty() ? -1 : replay.back().offset;
            std::string lastId = replay.empty() ? "" : replay.back().message.id;
            for (auto& r : page.messages)
                if (r.offset > last || (r.offset == last && r.message.id != lastId)) replay.push_back(r);
            replayCursor = page.cursor;
            if (page.messages.empty()) replayMissed(false);
            else replayMisses = 0;
        });
}

// An error or a page without messages was asked for again at every tick. Now
// after 10 s, then 20 s, then every 30 s; after a few errors in a row the chat says so
// once and still goes on trying.
void PlayerActivity::replayMissed(bool failed) {
    constexpr int STEP_S = 10, MOST_S = 30, TELL_AFTER = 3;
    replayMisses++;
    replayRetryAt = getCPUTimeUsec() + std::min(MOST_S, STEP_S * replayMisses) * (Time)1000000;
    if (!failed || replayMisses < TELL_AFTER || replayFailed || !replay.empty()) return;
    replayFailed = true;
    twitch::ChatMessage m;
    m.kind = twitch::ChatMessage::Kind::Notice;
    m.text = tr("player/chat_replay_failed");
    chatPanel->add(m);
}

// A recording's chat takes no messages, so Y does nothing there and has no hint.
void PlayerActivity::offerWriting() { root->setActionAvailable(BUTTON_Y, request.live && !rewinding); }

void PlayerActivity::updateReplay() {
    std::string source = replaySource();
    if (source != replayVideo) {
        replayVideo = source;
        offerWriting();
        ++replayToken;
        replay.clear();
        replayNext = 0;
        replayCursor.clear();
        replayFetching = replayFailed = false;
        replayPos = -1;
        replayMisses = 0;
        replayRetryAt = 0;
        historyLoading = historyFruitless = false;
        historyReached = 0;
        chatPanel->clear();
        // No input field under a recording's chat; it comes back with the live chat.
        chatPanel->setCanSend(source.empty() && chat->canSend());
        twitch::ChatMessage m;
        m.kind = twitch::ChatMessage::Kind::System;
        m.text = tr(source.empty() ? "player/chat_live" : "player/chat_replay");
        chatPanel->add(m);
        // Older messages by request belong to the live chat only.
        if (source.empty()) loadHistory();
        else chatPanel->setOlder(ChatPanel::Older::Hidden);
    }
    if (replayVideo.empty()) return;
    if (rewinding && (!vodReady || reloadingVod)) return;  // the recording is not playing yet
    auto& p = MpvPlayer::instance();
    if (p.duration() <= 0) return;  // not playing the recording yet
    double pos = p.position();
    // A jump (seek, reload far away): start over from the new place.
    if (replayPos >= 0 && (pos < replayPos - 3 || pos > replayPos + 20)) {
        ++replayToken;
        replay.clear();
        replayNext = 0;
        replayCursor.clear();
        replayFetching = false;
        replayRetryAt = 0;  // another place may well have messages
    }
    replayPos = pos;
    bool mayAsk = !replayFetching && getCPUTimeUsec() >= replayRetryAt;
    if (replay.empty()) {
        if (!mayAsk) return;
        // About half a minute of earlier messages, so the chat is not empty.
        fetchReplay(std::max(0.0, pos - 30));
        return;
    }
    // Messages the position has reached; after a jump only the last screenful.
    size_t end = replayNext;
    while (end < replay.size() && replay[end].offset <= pos) end++;
    std::vector<twitch::ChatMessage> reached;
    for (size_t i = end - replayNext > 40 ? end - 40 : replayNext; i < end; i++) reached.push_back(replay[i].message);
    if (!reached.empty()) chatPanel->addAll(reached);
    replayNext = end;
    // The next page when less than 20 messages are left.
    if (mayAsk && !replayCursor.empty() && replay.size() - replayNext < 20) fetchReplay(pos);
    // Shown messages are not kept.
    if (replayNext > 200) {
        replay.erase(replay.begin(), replay.begin() + replayNext);
        replayNext = 0;
    }
}

}  // namespace twns
