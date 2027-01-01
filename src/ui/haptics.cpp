#include "ui/haptics.hpp"

#include "core/settings.hpp"

#include <borealis.hpp>
#ifdef __SWITCH__
#include <borealis/platforms/switch/switch_input.hpp>
#endif

#include <algorithm>

namespace twns::haptics {

void pulse() {
#ifdef __SWITCH__
    // Levels: off, weak, medium, strong, very strong.
    static constexpr float AMPLITUDE[] = {0, 0.14f, 0.24f, 0.38f, 0.55f};
    auto& s = Settings::instance();
    int level = s.get<int>(key::KEYBOARD_VIBRATION_LEVEL, 4);
    if (level <= 0 || level > 4) return;
    int ms = std::clamp(s.get<int>(key::KEYBOARD_VIBRATION_MS, 30), 5, 60);
    float hz = (float)std::clamp(s.get<int>(key::KEYBOARD_VIBRATION_HZ, 125), 100, 325);
    static auto pads = []() {
        return dynamic_cast<brls::SwitchInputManager*>(brls::Application::getPlatform()->getInputManager());
    };
    auto* input = pads();
    if (!input) return;
    float amplitude = AMPLITUDE[level];
    // On the rails the two Joy-Con shake the whole console, which is felt (and heard) more.
    if (input->bothJoyConsAttached())
        amplitude /= std::clamp(s.get<int>(key::ATTACHED_VIBRATION, 20), 10, 20) / 10.0f;
    static uint64_t generation = 0;
    uint64_t mine = ++generation;
    // The lower band an octave down and weak: body without the buzz.
    input->sendRumbleRaw(hz / 2, hz, amplitude * 0.25f, amplitude);
    brls::delay(ms, [mine, hz]() {
        if (mine != generation) return;  // a newer buzz ends by itself
        if (auto* in = pads()) in->sendRumbleRaw(hz / 2, hz, 0.0f, 0.0f);
    });
#endif
}

}  // namespace twns::haptics
