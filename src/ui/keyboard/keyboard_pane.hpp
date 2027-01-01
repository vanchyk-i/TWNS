#pragma once

#include "ui/emote_catalog.hpp"
#include "ui/hint_strip.hpp"
#include "ui/keyboard/edit_buffer.hpp"
#include "ui/keyboard/key_grid.hpp"

#include <borealis.hpp>

#include <functional>
#include <memory>
#include <string>

namespace twns {

class EmotePicker;
class HeaderButton;
class RewardsButton;
class TextField;

/// The on-screen keyboard with its header and text field: 70 % of the screen; what lies
/// beside it is up to the owner (keyboard.hpp has a ready screen).
/// Buttons: B back, «+» submit, Y erase, the right stick the cursor, «−» the picture
/// beside the keyboard, or the other side of the screen where there is none, X the list beside the keyboard or what the owner gives it.
class KeyboardPane : public brls::Box {
public:
    static constexpr float WIDTH = 896;
    static constexpr float SIDE_WIDTH = 1280 - WIDTH;

    struct Options {
        std::string title;
        std::string hint;   // grey, while the field is empty
        std::string text;
        size_t maxLength = 500;
        KeyGrid::SubmitIcon submitIcon = KeyGrid::SubmitIcon::Send;
        std::shared_ptr<EmoteCatalog> emotes;  // null: no emotes and no «paste»
        bool openEmotes = false;
        std::function<void(const std::string&)> onSubmit;
        /// The same with the key held; null: holding it is a press like any other.
        std::function<void(const std::string&)> onSubmitHeld;
        /// Close the keyboard; the text has been given up. Never called from inside a
        /// touch or a button's handler.
        std::function<void()> onClose;
        std::function<void()> onMove;
        /// Hides or shows the stream's picture beside the keys: a button before the title and
        /// «−», which then does not change the side. null: no picture there.
        std::function<void()> onVideo;
        bool videoHidden = false;
        std::function<void()> onRewards;  // null: no button for the channel's rewards
        /// Closes what lies over the keys (B and «+» do that first); false: nothing did.
        std::function<bool()> uncover;
        std::function<void()> onSide;           // X
        std::function<std::string()> sideName;  // what X does now, for the button hints; null: «to the list»
        /// The text or the cursor changed.
        std::function<void(const std::string&)> onChange;
    };

    explicit KeyboardPane(Options options);
    ~KeyboardPane() override;

    /// Another purpose for the open keyboard (e.g. a reply); the text stays. `onCancel`:
    /// a cross after the title gives that purpose up (never called inside its own tap).
    void setTitle(const std::string& title, std::function<void()> onCancel = nullptr);
    /// Grey, while the field is empty; may have several lines.
    void setHint(const std::string& hint);
    /// The pane is on the left of the screen: the header is mirrored, the title stays
    /// next to what lies beside the keyboard.
    void setMirrored(bool on);
    void setVideoHidden(bool hidden);
    void setMaxLength(size_t length);
    void setText(const std::string& text);
    std::string text() const { return buffer.text(); }
    /// The emote name being typed after a colon ("" if none), and the emote picked for it.
    std::string colonName() const { return buffer.colonName(); }
    void completeColon(const EmoteCatalog::Emote& emote);
    void showEmotes(bool on);
    void focusKeys();
    /// Something was copied: the paste button lights up at once.
    void clipboardChanged();
    /// The rewards button turns green: there is something to take.
    void setRewardsLit(bool lit);
    /// B, Y and «+» pressed while something beside the keyboard has the focus. The keys take
    /// it back; with a pointing Joy-Con, whose focus is only where it points, the button
    /// does what it does on the keys.
    void pressedBeside(brls::ControllerButton button);
    /// As if this button had been pressed on the keys to submit; it may be held.
    void submitBy(brls::ControllerButton button);
    brls::View* getDefaultFocus() override;
    void frame(brls::FrameContext* ctx) override;
    /// The right stick pushed to a side moves the cursor (not under what lies over the keys).
    bool stickMovesCursor = true;

private:
    bool holdsFocus() const;
    bool stickSteps() const;  // now
    void changed();
    void space();
    void updateClipboardButtons();
    void submit(bool held = false);
    void leave(bool byTouch);
    void goBack();
    bool uncovered();  // something lay over the keys and is closed now
    void paste();
    void copy();
    bool moveFromClipboard(brls::View* from, brls::ControllerButton button);
    EditBuffer::Lookup lookup() const;
    std::vector<hint_strip::Hint> buttonHints() const;

    Options options;
    EditBuffer buffer;
    int shownVersion = -1;
    void stepByStick();
    int stickWay = 0;
    brls::Time stickNext = 0;  // the next step of a stick that is held; 0: not pushed
    /// Up from the keys: the paste button, the copy button or the cross, whichever is there.
    bool focusAbove(float x);
    bool focusCancel();
    void focusBelow(float x);
    bool canPaste() const;
    brls::Box* titleRow;
    brls::Label* title;
    brls::Box* cancel;
    std::function<void()> onCancel;
    HeaderButton* closeButton;
    HeaderButton* moveButton;
    RewardsButton* rewardsButton = nullptr;
    HeaderButton* videoButton = nullptr;
    brls::Label* counter;
    TextField* field;
    brls::Box* pasteButton = nullptr;
    brls::Box* copyButton = nullptr;  // over it, only while something is selected
    KeyGrid* keys;
    EmotePicker* picker = nullptr;
    bool mirrored = false;  // setMirrored()
    brls::Time leaveAsked = 0;
    AliveToken alive = makeAlive();
};

}  // namespace twns
