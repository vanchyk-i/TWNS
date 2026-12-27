#pragma once

#include "ui/hint_strip.hpp"

#include <borealis.hpp>

namespace twns {

/// The first screen of the first start, before the sign-in and the tutorial.
class LanguageActivity : public brls::Activity, public HintedScreen {
public:
    brls::View* createContentView() override;
    HintZone hintZone() override { return {0, 0, 0}; }  // there is no language for its texts yet

private:
    bool chosen = false;
};

}  // namespace twns
