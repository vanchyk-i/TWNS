#pragma once

#include "ui/hint_strip.hpp"

#include <borealis.hpp>

#include <functional>

namespace twns {

/// «Навчити під руку». First a Joy-Con is chosen; there one sees which
/// is taught and can delete a lesson. After «Почати» the person twists the wrist like a
/// screwdriver, first with the Joy-Con level, then with its nose a little up; a bar shows how
/// much was turned.
class WristLessonActivity : public brls::Activity, public HintedScreen {
public:
    /// `leave`: closes the screen, or opens the next one at the first start.
    explicit WristLessonActivity(std::function<void()> leave) : leave(std::move(leave)) {}
    brls::View* createContentView() override;
    HintZone hintZone() override { return {}; }

private:
    std::function<void()> leave;
};

}  // namespace twns
