#pragma once

#include "ui/hint_strip.hpp"

#include <borealis.hpp>

namespace twns {

/// A dimmed sketch of the app with one place lit at a time and a card that
/// explains it. Opens by itself once, later from «Керування».
class TutorialActivity : public brls::Activity, public HintedScreen {
public:
    /// Opens it if it has never been shown on this console.
    static void openOnce();
    brls::View* createContentView() override;
    HintZone hintZone() override { return {0, 0, 0}; }
};

}  // namespace twns
