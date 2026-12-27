#pragma once

#include "ui/hint_strip.hpp"

#include <borealis.hpp>

namespace twns {

/// Records how both Joy-Cons move, step by step. The screen says before each step
/// which one to take, which to leave alone and what to do, and leads through it with big
/// words, an arrow and a countdown. Opened from Опції › «Рух Joy-Con».
class MotionRecorderActivity : public brls::Activity, public HintedScreen {
public:
    brls::View* createContentView() override;
    HintZone hintZone() override { return {}; }
};

}  // namespace twns
