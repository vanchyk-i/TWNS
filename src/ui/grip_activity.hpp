#pragma once

#include "ui/hint_strip.hpp"

#include <borealis.hpp>

namespace twns {

/// Which finger is for which buttons, with pictures of them (ui/button_text). Also on
/// the page «Керування».
inline constexpr const char* GRIP_WORDS[] = {"grip/hold", "grip/index", "grip/thumb", "grip/middle", "grip/left"};

/// How to hold the Joy-Con that moves the pointer, and the offer to teach it the
/// person's hand. Shown once, after the choice of the language and before the sign-in.
class GripActivity : public brls::Activity, public HintedScreen {
public:
    /// Not shown yet, and the pointer is not turned off.
    static bool isDue();
    brls::View* createContentView() override;
    HintZone hintZone() override { return {0, 0, 0}; }

private:
    void goOn();
    void teach();
    bool leaving = false;
};

}  // namespace twns
