#include "core/app_place.hpp"
#include "core/disk_cache.hpp"
#include "core/dock.hpp"
#include "core/http.hpp"
#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "core/log.hpp"
#include "core/performance.hpp"
#include "core/settings.hpp"
#include "core/sysstats.hpp"
#include "core/tag_filter.hpp"
#include "core/tasks.hpp"
#include "player/mpv_player.hpp"
#include "twitch/auth.hpp"
#include "ui/hint_strip.hpp"
#include "ui/image_loader.hpp"
#include "ui/language_activity.hpp"
#include "ui/motion_cursor.hpp"
#include "ui/navigation.hpp"
#include "ui/settings_items.hpp"
#include "ui/settings_list.hpp"
#include "ui/theme.hpp"
#include "ui/updates.hpp"

#include <borealis.hpp>

#include <clocale>
#include <cstdlib>
#include <cstring>

#if defined(__SDL2__)
#include <SDL2/SDL_main.h>
#endif

using namespace twns;

int main(int argc, char* argv[]) {
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "-d") == 0) brls::Logger::setLogLevel(brls::LogLevel::LOG_DEBUG);
    }
    std::setlocale(LC_ALL, "C.UTF-8");
    updates::setSelfPath(argc > 0 ? argv[0] : nullptr);

    Settings::instance().load();
    twns::log::firstRun = Settings::instance().get<std::string>("last_version", "") != TWNS_VERSION;
    if (twns::log::firstRun) Settings::instance().set<std::string>("last_version", TWNS_VERSION);
    // Settings › About › Log (off by default). Off: no file is written at all.
    if (Settings::instance().get<bool>("log_enabled", false)) twns::log::init();
    brls::Logger::info("app: started from {}", argc > 0 ? argv[0] : "?");
    // The processor sped up until «Головна» is there.
    perf::setBoostEnabled(Settings::instance().get<bool>(key::CPU_BOOST, true));
    perf::start();
    perf::boostForPage(8000, "start");
    updates::removeLeftovers();
    http::globalInit();
    twitch::Auth::instance().load();
    twitch::Auth::twitchApp().load();

    brls::Platform::APP_LOCALE_DEFAULT = Settings::instance().get<std::string>(key::LANGUAGE, "uk");

    // Bundled monochrome emoji font, used as a fallback for chat messages.
    brls::FontLoader::USER_EMOJI_PATH = BRLS_ASSET("font/emoji.ttf");
    brls::prepareText = withButtons;
    if (!brls::Application::init()) {
        brls::Logger::error("Unable to init application");
        return EXIT_FAILURE;
    }
    brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
    theme::apply();
    brls::Application::getPlatform()->exitToHomeMode(true);
    brls::Application::createWindow(place::FOLDER);
    brls::Application::setGlobalQuit(false);

    settings_items::migrateChatSettings();  // before the dock: the old values are handheld ones
    dock::update();
    tag_filter::applyLabels();
    motion_cursor::applySettings();
    // Over every screen: the button hints, and the pointer over them.
    brls::Application::topDrawer = [](NVGcontext* vg) {
        hint_strip::draw(vg);
        motion_cursor::draw(vg);
    };
    brls::Application::coveredDrawer = hint_strip::drawCovered;
    MpvPlayer::instance().init();
    disk_cache::start([]() { brls::sync([]() { SettingsList::valueKnown().fire(); }); });
    dock::changed().subscribe([]() {
        MpvPlayer::instance().setVolume(settings_items::volumeDefault());
        MpvPlayer::instance().applyAudioFilters();
        motion_cursor::applySettings();
    });

    if (Settings::instance().has(key::LANGUAGE)) {
        setLanguage(Settings::instance().get<std::string>(key::LANGUAGE, "uk"));
        nav::openFirst();
    } else {
        // The language first, then the sign-in and the tutorial.
        brls::Application::pushActivity(new LanguageActivity(), brls::TransitionAnimation::NONE);
    }

    if (Settings::instance().get<bool>("log_enabled", false)) sysstats::start();
    brls::Application::slowFrameNote = sysstats::picturesLately;
    sysstats::logMemory("start");
    // After the first page has loaded its pictures.
    constexpr long CACHE_REPORT_MS = 15000;
    brls::delay(CACHE_REPORT_MS, []() {
        runAsync([]() {
            disk_cache::report();
            const auto [previews, bytes] = livePreviews();
            brls::Logger::info("cache: {} live previews in memory, {:.1f} MB", previews, bytes / 1048576.0);
        });
    });
    while (brls::Application::mainLoop()) {
        dock::update();
        motion_cursor::update();
        if (brls::Application::userMoves || motion_cursor::moving()) perf::moving();
        sysstats::frame();
    }

    brls::Logger::info("app: exit");
    sysstats::stop();
    Settings::instance().flush();
    disk_cache::stop();
    perf::stop();
    updates::finishOnExit();
    twns::log::stop();  // the last lines out of memory onto the card
#ifdef __SWITCH__
    // No waiting for workers or network cleanup: a thread stuck in a network call
    // would hang the exit, and closing sockets under a running thread crashed it
    // (0.7.7: chat thread in curl_easy_cleanup).
    // Leave without running static destructors: threads of mpv, curl and borealis
    // can still be winding down and would call into already destroyed objects
    // (0.7.4 crashed on exit: jump to address 0 from exit()). The system frees
    // everything of the process.
    // _Exit runs libnx's normal exit (the system expects it: a bare svcExitProcess
    // made it report an error). The socket service is left open there (borealis
    // userAppExit, patched), so the chat thread can't crash in close().
    std::_Exit(EXIT_SUCCESS);
#endif
    stopWorkers();
    http::globalCleanup();
    return EXIT_SUCCESS;
}
