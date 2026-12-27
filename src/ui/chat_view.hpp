#pragma once

#include "ui/chat_line.hpp"
#include "ui/hint_strip.hpp"
#include "ui/image_loader.hpp"

#include <borealis.hpp>

#include <array>
#include <deque>
#include <functional>

namespace twns {

class ChatPanel : public brls::Box {
public:
    ChatPanel();
    /// `reply`: set off as an answer to the first message (a thread).
    void add(const twitch::ChatMessage& message, bool reply = false);
    /// Many at once, oldest first: they become lines a few a frame.
    void addAll(const std::vector<twitch::ChatMessage>& messages);
    /// Marks the message `told.id`, or all of a banned or muted person. Returns the
    /// person's name as the chat shows it.
    std::string markRemoved(const twitch::ChatMessage& told);
    void setFontSize(float size);
    float getFontSize() const { return fontSize; }
    /// The messages of one chatter, oldest first.
    std::vector<twitch::ChatMessage> messagesFrom(const std::string& login) const;
    /// The size of the text and the panel's width. A change builds only the lines on screen
    /// at once, the others a few a frame.
    void setTextRoom(float fontSize, float width);
    void setOverlay(bool overlay, int opacityPercent);
    /// Over the video: how wide the picture under the chat is blurred, in points; 0 not.
    float blurSigma = 0;
    void setCanSend(bool canSend);
    /// The chat takes only subscribers' messages: the field says so (it still opens
    /// onWriteRequested, which explains).
    void setSubscribersOnly(bool on);
    /// Only the messages (beside the keyboard, in the person card), under `title` if any:
    /// no field and no buttons at the bottom.
    void setBare(bool bare, const std::string& title = "");
    /// The panel sits on the left of the screen (the divider goes on its right edge).
    void setSide(bool left);
    /// Over the video: which edges lie on a screen edge (or on the info panel). The
    /// background has a sharp edge; its corners are rounded where both sides are free.
    void setEdges(bool top, bool right, bool bottom, bool left);
    void setConnecting();
    /// Removes every message (switching between live chat and a recording's replay).
    void clear();
    std::function<void()> onWriteRequested;
    /// The gear right of the input field (or, without a field, in the corner under the text).
    std::function<void()> onSettingsRequested;
    /// The rewards button left of the input field: channel points and Bits.
    std::function<void()> onRewardsRequested;
    /// The smiley left of the gear: the keyboard, straight at its emotes.
    std::function<void()> onEmotesRequested;
    /// A finger held still on a message.
    std::function<void(const twitch::ChatMessage&, brls::Point)> onMessageHold;
    /// «Завантажити ще» over the oldest message: a tap, or the stick pushed up again
    /// while the chat is at its top.
    std::function<void()> onOlderRequested;
    enum class Older { Hidden, Ready, Loading, None };
    void setOlder(Older state);
    /// Adds older messages (oldest first) above the ones shown; those already here are skipped.
    void addOlder(const std::vector<twitch::ChatMessage>& messages);
    /// When the oldest message here was sent (Unix seconds; 0: none here).
    double oldestTime() const;
    ChatLine* lineAt(brls::Point point);
    /// The rewards button green while a bonus chest waits; its place on screen.
    void setRewardsLit(bool lit);
    brls::Rect rewardsFrame();
    /// Moving the chat with a finger on its drag handle.
    /// Positions are screen points; the owner snaps the chat to the nearest place.
    std::function<void(brls::Point)> onDragMove;
    std::function<void()> onDragEnd;
    static constexpr float HOLD_SECONDS = 0.5f;  // hold on a message opens its menu
    /// How many messages can be scrolled back (setting «Історія чату»); 0 = no scrolling.
    size_t historyLines = 200;
    /// While the panel is hidden, messages are only kept as text and built
    /// into lines a few per frame once it shows (newest first).
    bool deferHidden = true;
    bool withTime = false;  // the time before each message even when the setting is off
    /// "Picked up" look while being moved: slightly bigger, with a frame.
    void setLifted(bool lifted);
    /// Being moved by its handle (over the video or beside it).
    bool isDragged() const { return dragging; }
    /// A finger rests on the chat, maybe for a hold: it does not scroll meanwhile.
    void setPressing(bool pressing);
    /// The point is on the drag handle.
    bool onDragHandle(brls::Point p);
    void frame(brls::FrameContext* ctx) override;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;
    /// Scrolls the history by dy pixels (positive = older messages).
    void scrollBy(float dy);
    /// One step up (1) or down (-1) with a button; up at the very top asks for older ones.
    void step(int way);
    /// Jumps back to the newest messages.
    void scrollToLive();
    bool isScrolled() const { return scrollOffset > 0.5f; }
    /// Reading history: scrolled at least the height of the "to new messages" button.
    /// Less than that counts as an accidental nudge and slides back by itself.
    bool inHistory() const { return scrollOffset >= HINT_MIN; }
    static constexpr float HINT_MIN = 44;
    bool atTop() const;
    /// When true the right stick scrolls the history (set by the player).
    bool stickScrolling = true;
    /// What the right stick does here now, for the strip of hints.
    std::vector<hint_strip::Hint> stickHints() const;

private:
    void blurVideo(NVGcontext* vg, float x, float y, float width, float height);
    /// The corners over the video (top left, top right, bottom right, bottom left): round
    /// only where neither side touches the screen.
    std::array<float, 4> corners() const;
    void applyScroll();
    float maxOffset() const;
    void trimLines();
    void buildPending();
    std::deque<twitch::ChatMessage> pending;  // newest last
    size_t pendingAt = 0;                     // stack index after the lines older than them
    void buildOlder();
    std::deque<twitch::ChatMessage> older;    // loaded history not built into lines yet, oldest first
    size_t olderShown = 0;                    // lines of history asked for beyond the setting
    size_t messagesBelow() const;
    size_t kept() const;                      // lines a live chat keeps
    void rebuildLines();
    std::deque<twitch::ChatMessage> allMessages() const;  // oldest first, without `older`
    void settleLines(NVGcontext* vg);
    float buildLine();
    void buildSome(const std::deque<twitch::ChatMessage>& from, const std::function<float()>& build);
    float roomFor(ChatLine* line);
    brls::Time buildAfter = 0;  // the lines above the screen wait until then
    float textWidth = 0;
    ChatLine* makeLine(const twitch::ChatMessage& message);
    Older olderState = Older::Hidden;
    bool stickRested = false;  // the stick was let go since the chat reached its top
    brls::Label* header;
    brls::Box* lines;
    bool rewardsLit = false;
    brls::Box* column;    // what scrolls: the button for older messages, then the messages
    brls::Box* olderBox;
    brls::Label* olderLabel;
    brls::Box* stack;     // the messages
    brls::Box* liveHint;
    float scrollOffset = 0;
    float hintP = 0;             // 0 = button hidden under the input field, 1 = shown
    double lastUserScroll = 0;   // when the finger or the stick last moved the chat
    void placeHint(float dt);
    float hintBottom = -1, hintSide = -1;  // where the hint was put
    float lastHeight = 0;    // the column when last drawn
    double lastPoll = 0;
    brls::Label* input;
    brls::Box* inputBox;
    bool canSendNow = false;
    bool canSendShown = false;  // setCanSend() has set the field since setConnecting()
    bool subscribersOnly = false;
    bool bare = false;
    AliveToken alive = makeAlive();
    void applyField();
    void applyInputStyle();
    brls::Box* gear;      // drawn under the messages
    brls::Box* gearHit;   // its touch zone, on top of everything
    brls::Box* rewards;   // rewards button left of the field, drawn like the gear
    brls::Box* rewardsHit;
    brls::Box* smile;     // the same pair for the emotes button
    brls::Box* smileHit;
    brls::Box* dragHandle;  // the chat moves only by this (takes the finger)
    brls::Box* dragLook;    // its picture, under the messages
    brls::View* heldIcon = nullptr;
    bool dragging = false;
    brls::Point dragStart, dragCenter;  // finger and chat middle when the drag began
    void placeGear();
    float fontSize = 16;
    bool overlayMode = false;
    NVGcolor overlayColor = nvgRGBA(0, 0, 0, 0);
    bool edges[4] = {true, true, true, true};  // top, right, bottom, left
    bool lifted = false;
    bool pressing = false;
    bool wasStill = false, liveBeforeHold = false;  // held message / its menu
    float liftP = 0;  // 0..1, animates the lifted look
    double lastLiftFrame = 0;
    bool onLeft = false;
    void applyDivider();
};

}  // namespace twns
