#include "core/sound_output.hpp"

#include "core/settings.hpp"

#include <borealis/core/logger.hpp>

#include <atomic>
#include <chrono>
#include <thread>

#ifdef __SWITCH__
#include <switch.h>
#else
#include <filesystem>
#endif

namespace twns::sound_output {

namespace {

constexpr auto ASK_EVERY = std::chrono::milliseconds(500);
std::atomic<bool> toHeadphones{false};

#ifdef __SWITCH__
const char* nameOf(AudioTarget target) {
    switch (target) {
        case AudioTarget_Speaker: return "the console's speakers";
        case AudioTarget_Headphone: return "headphones";
        case AudioTarget_Tv: return "the TV";
        case AudioTarget_UsbOutputDevice: return "USB";
        case AudioTarget_Bluetooth: return "Bluetooth";
        default: return "unknown";
    }
}

void ask() {
    static AudioTarget before = AudioTarget_Invalid;
    static Result failed = 0;
    AudioTarget target = AudioTarget_Invalid;
    Result rc = audctlGetActiveOutputTarget(&target);
    if (R_FAILED(rc)) rc = audctlGetDefaultTarget(&target);
    if (R_FAILED(rc)) {
        if (rc != failed) brls::Logger::warning("audio: the console does not tell where the sound goes ({:#x})", rc);
        failed = rc;
        return;
    }
    if (target == before) return;
    before = target;
    brls::Logger::info("audio: the sound goes to {}", nameOf(target));
    toHeadphones = target == AudioTarget_Headphone || target == AudioTarget_UsbOutputDevice || target == AudioTarget_Bluetooth;
}

bool canAsk() {
    const Result rc = audctlInitialize();
    if (R_FAILED(rc)) brls::Logger::warning("audio: no service that tells where the sound goes ({:#x})", rc);
    return R_SUCCEEDED(rc);
}
#else
// On a computer a file named «headphones» beside the settings stands for them.
void ask() {
    std::error_code ec;
    toHeadphones = std::filesystem::exists(configDir() + "/headphones", ec);
}

bool canAsk() { return true; }
#endif

bool start() {
    if (!canAsk()) return false;
    ask();
    try {
        // Kept for the whole run, like the threads of core/tasks.
        new std::thread([]() {
            while (true) {
                std::this_thread::sleep_for(ASK_EVERY);
                ask();
            }
        });
    } catch (const std::exception& e) {
        brls::Logger::warning("audio: headphones are noticed only at the start ({})", e.what());
    }
    return true;
}

}  // namespace

bool headphones() {
    static const bool started = start();
    return started && toHeadphones;
}

}  // namespace twns::sound_output
