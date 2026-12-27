#pragma once

#include "ui/player_widgets.hpp"

#include <borealis.hpp>

#include <functional>
#include <vector>

namespace twns {

class ChoiceSlider;

/// The window that sets how fast a recording plays. It covers the screen: everything
/// around the window itself is a place to tap to close it.
class SpeedWindow : public player_ui::FocusTrap {
public:
    SpeedWindow(double speed, int opacity, std::function<void(double)> chosen, std::function<void()> close);
    /// Under the buttons at the top right of the picture, which lies from `left` to `right`.
    void place(float left, float right);
    float bottom() const;
    brls::View* firstFocus() const;

private:
    class StepButton;
    class QuickButton;
    static constexpr float TOP = 92;
    void choose(int index);
    void show();

    std::function<void(double)> chosen;
    int at;
    brls::Box* window;
    brls::Label* value;
    ChoiceSlider* slider = nullptr;
    StepButton *less, *more;
    std::vector<QuickButton*> quick;
};

}  // namespace twns
