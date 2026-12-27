#include "core/dock.hpp"

#include "core/settings.hpp"
#include "core/sound_output.hpp"

#include <borealis/core/logger.hpp>

#ifdef __SWITCH__
#include <switch.h>
#else
#include <filesystem>
#endif

namespace twns::dock {

static bool inDock() {
#ifdef __SWITCH__
    return appletGetOperationMode() == AppletOperationMode_Console;  // kept by libnx, no system call
#else
    // On a computer a file named «dock» beside the settings stands for the dock.
    std::error_code ec;
    return std::filesystem::exists(configDir() + "/dock", ec);
#endif
}

void update() {
    const bool now = inDock(), phones = sound_output::headphones();
    auto& settings = Settings::instance();
    if (now == settings.docked() && phones == settings.headphones()) return;
    brls::Logger::info("settings: values for {}{}", now ? "the dock" : "handheld", phones ? ", the sound for headphones" : "");
    settings.setHeadphones(phones);
    if (now != settings.docked()) settings.setDocked(now);
    changed().fire();
}

brls::Event<>& changed() {
    static brls::Event<> event;
    return event;
}

}  // namespace twns::dock
