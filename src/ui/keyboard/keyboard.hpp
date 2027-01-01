#pragma once

#include "ui/hint_strip.hpp"
#include "ui/keyboard/keyboard_pane.hpp"

#include <borealis.hpp>

#include <functional>
#include <string>

namespace twns {

/// The Nintendo keyboard is chosen in the settings instead of the one of TWNS.
bool useSystemKeyboard();
void openSystemKeyboard(const std::string& title, const std::string& text, size_t maxLength,
                        std::function<void(const std::string&)> onSubmit);

/// Text copied from the chat, kept until TWNS closes.
void setClipboardText(const std::string& text);
const std::string& clipboardText();

/// The side of the screen the keyboard was last moved to (right at first).
bool keyboardOnLeft();
void setKeyboardOnLeft(bool left);

/// The viewer has hidden the stream's picture beside the keyboard; the sound goes on.
bool keyboardHidesVideo();
/// How much of the height beside the keyboard the picture takes: none when hidden.
float keyboardPictureHeight();

/// The keyboard as a screen of its own, with `side` (SIDE_WIDTH wide) beside it. «−» and
/// the header's button swap the two.
class KeyboardActivity : public brls::Activity, public HintedScreen {
public:
    /// `options.onSubmit` gets the text; the keyboard stays open until close() or B.
    /// onClose, onMove and onSide are set here.
    KeyboardActivity(KeyboardPane::Options options, brls::View* side);
    brls::View* createContentView() override;
    void onContentAvailable() override;
    HintZone hintZone() override { return {0, 0, 0}; }  // its keys fill the screen
    KeyboardPane* keyboard() const { return pane; }
    /// Closes the keyboard, then runs `after`.
    void close(std::function<void()> after = nullptr);

private:
    void placeParts();
    KeyboardPane* pane;
    brls::View* side;
};

}  // namespace twns
