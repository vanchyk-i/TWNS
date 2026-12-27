#include "ui/updates.hpp"

#include "core/app_place.hpp"
#include "core/i18n.hpp"
#include "core/log.hpp"
#include "core/performance.hpp"
#include "core/settings.hpp"
#include "core/tasks.hpp"
#include "ui/widgets.hpp"

#include <atomic>
#include <chrono>
#include <thread>
#include <cstdio>
#include <memory>
#include <sstream>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::updates {

using namespace brls;

std::string sizeText(long long bytes) {
    if (bytes < 1024 * 1024) return tr("common/kilobytes", (bytes + 1023) / 1024);
    return tr("common/megabytes", decimal(bytes / 1048576.0));
}

namespace {

struct Transfer {
    std::atomic<long long> done{0}, total{0};
    std::atomic<bool> cancelled{false};
};

// The bar and "120 КБ з 350 КБ · 34 %" under it, read from the worker's numbers.
class ProgressBar : public Box {
public:
    explicit ProgressBar(std::shared_ptr<Transfer> t) : transfer(std::move(t)) {
        setHeight(48);
        setWidthPercentage(100);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        long long done = transfer->done, total = transfer->total;
        float part = total > 0 ? std::min(1.0f, (float)done / total) : 0;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, 10, 5);
        nvgFillColor(vg, a(theme::track()));
        nvgFill(vg);
        if (part > 0) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, std::max(10.0f, w * part), 10, 5);
            nvgFillColor(vg, a(theme::accent()));
            nvgFill(vg);
        }
        std::string text = total > 0 ? tr("update/progress", sizeText(done), sizeText(total), (int)(part * 100)) : tr("common/loading");
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, scaledFont(16));
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
        nvgFillColor(vg, a(theme::muted()));
        nvgText(vg, x + w / 2, y + 24, text.c_str(), nullptr);
        Application::requestFrame();  // follows the transfer
    }

private:
    std::shared_ptr<Transfer> transfer;
};

// Turns while the answer is awaited, like the arc round the player's button.
class WaitingArc : public Box {
public:
    WaitingArc() {
        setHeight(56);
        setWidth(56);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        float start = (float)(getCPUTimeUsec() % 1000000) / 1e6f * 2 * NVG_PI;
        nvgBeginPath(vg);
        nvgArc(vg, x + w / 2, y + h / 2, w / 2 - 3, start, start + NVG_PI * 0.6f, NVG_CW);
        nvgStrokeColor(vg, a(theme::accentLight()));
        nvgStrokeWidth(vg, 5);
        nvgLineCap(vg, NVG_ROUND);
        nvgStroke(vg);
        Application::requestFrame();
    }
};

std::string selfPath =
#ifdef __SWITCH__
    place::programFolder() + "/" + place::PROGRAM;
#else
    "./TWNS.nro";
#endif
std::string pendingNro;  // downloaded, put in place on exit

const char* SKIPPED = "update_skipped";
constexpr long OPENING_MS = 700;  // the opening animation of a window, with a margin

// One change of the list. A dot and a gap tell the next one from a line that wrapped.
Box* changeRow(const std::string& change) {
    constexpr float TEXT = 17, LINE = 1.3f, DOT = 6;
    auto* row = hbox();
    row->setAlignItems(AlignItems::FLEX_START);
    row->setMarginTop(12);
    auto* dot = new Box();
    dot->setBackgroundColor(theme::muted());
    dot->setWidth(DOT);
    dot->setHeight(DOT);
    dot->setCornerRadius(DOT / 2);
    dot->setShrink(0);
    dot->setMarginTop((scaledFont(TEXT) * LINE - DOT) / 2);
    dot->setMarginRight(12);
    row->addView(dot);
    auto* text = makeLabel(change, TEXT, theme::text(), false);
    text->setLineHeight(LINE);
    text->setShrink(1);
    text->setGrow(1);
    row->addView(text);
    return row;
}

// The name of a group of changes: a line that ends with a colon, «Нові функції:».
bool isGroupName(const std::string& line) { return line.size() > 1 && line.back() == ':'; }

Box* groupRow(const std::string& name, bool first) {
    auto* row = vbox();
    row->setMarginTop(first ? 0 : 26);
    row->addView(makeLabel(name.substr(0, name.size() - 1), 22, theme::text()));
    return row;
}

void openDialog(const github::Update& u) {
    auto* alert = new Alert(tr("update/title"), appName() + " " TWNS_VERSION " → " + u.version, 760);
    auto* scroll = new ScrollingFrame();
    scroll->setHeight(300);
    scroll->setWidthPercentage(100);
    scroll->setBackgroundColor(theme::surface());
    scroll->setCornerRadius(12);
    auto* content = vbox();
    content->setPadding(18, 22, 18, 22);
    std::istringstream changes(u.changes);
    for (std::string change; std::getline(changes, change);) {
        if (!change.empty() && change.back() == '\r') change.pop_back();
        if (change.empty()) continue;
        const bool first = content->getChildren().empty();
        // A list without groups keeps its one title.
        if (first && !isGroupName(change)) content->addView(makeLabel(tr("update/changes"), 18, theme::accent()));
        content->addView(isGroupName(change) ? groupRow(change, first) : changeRow(change));
    }
    scroll->setContentView(content);
    alert->addContent(scroll);
    // Up/down (the focus stays on the buttons) and a finger scroll the list.
    for (int dir : {-1, 1})
        alert->registerAction("", dir < 0 ? BUTTON_NAV_UP : BUTTON_NAV_DOWN, [scroll, content, dir](View*) {
            float max = std::max(0.0f, content->getHeight() - scroll->getHeight());
            float y = std::clamp(scroll->getContentOffsetY() + dir * 80.0f, 0.0f, max);
            scroll->setContentOffsetY(y, true);
            return true;
        }, true, true);
    // «Скасувати»: not asked again until a still newer version comes out.
    std::string version = u.version;
    alert->onCancel = [version]() { Settings::instance().set<std::string>(SKIPPED, version); };
    alert->addAction(tr("update/install"), [u]() {
        std::string dest = selfPath;
        runWithProgress(
            tr("update/downloading"),
            [u, dest](const github::Progress& p) { return github::downloadUpdate(u, dest, p); },
            [dest](const std::string& error) {
                if (!error.empty()) {
                    if (error != github::CANCELLED) (new Alert(tr("update/failed"), error))->open();
                    return;
                }
                brls::Logger::info("update: downloaded, restarting");
                pendingNro = dest;
                Application::quit();
            });
    });
    alert->open();
}

// Asks GitHub on a worker, then `done` on the UI thread.
void ask(std::function<void(const github::Update&, const std::string& error)> done) {
    runAsync([done]() {
        github::Update u;
        std::string error = github::checkUpdate(u);
        brls::Logger::info("update: newest {} {}", u.version.empty() ? "is this one" : u.version, error);
        brls::sync([u, error, done]() { done(u, error); });
    });
}

}  // namespace

void runWithProgress(const std::string& title, std::function<std::string(const github::Progress&)> job,
                     std::function<void(const std::string& error)> done) {
    auto transfer = std::make_shared<Transfer>();
    auto* alert = new Alert(title);
    alert->addContent(new ProgressBar(transfer));
    alert->onCancel = [transfer]() { transfer->cancelled = true; };
    alert->open();
    auto start = std::chrono::steady_clock::now();
    runAsync([transfer, job, done, start]() {
        perf::Boost boost("update or logs");  // the download / upload with the processor sped up
        std::string error = job([transfer](long long d, long long t) {
            transfer->done = d;
            transfer->total = t;
            return !transfer->cancelled.load();
        });
        // The dialog's opening animation must be over before it closes: closing it
        // halfway left the input blocked (a quick error came back within 0.1 s).
        std::this_thread::sleep_until(start + std::chrono::milliseconds(OPENING_MS));
        brls::sync([transfer, error, done]() {
            if (transfer->cancelled) return;  // the dialog is closed already
            Application::popActivity();
            done(error);
        });
    });
}

void setSelfPath(const char* argv0) {
    std::string p = argv0 ? argv0 : "";
    if (p.size() > 4 && p.compare(p.size() - 4, 4, ".nro") == 0) selfPath = p;
}

void checkOnStart() {
    ask([](const github::Update& u, const std::string&) {
        // Only over the main screen (not into a stream that was opened meanwhile).
        if (u.version.empty() || u.version == Settings::instance().get<std::string>(SKIPPED, "") ||
            Application::getActivitiesStack().size() > 1)
            return;
        openDialog(u);
    });
}

// A window at once, and the answer in the same window.
void checkNow() {
    auto open = std::make_shared<bool>(true);
    auto* alert = new Alert(tr("update/checking"));
    alert->addContent(new WaitingArc());
    alert->onCancel = [open]() { *open = false; };
    alert->open();
    auto start = std::chrono::steady_clock::now();
    ask([open, alert, start](const github::Update& u, const std::string& error) {
        // Closed before its opening animation ends, the window would leave the input blocked.
        auto shown = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        brls::delay(std::max<long>(1, OPENING_MS - (long)shown), [open, alert, u, error]() {
            if (!*open) return;  // the window is closed already
            if (!error.empty()) alert->showResult(tr("update/check_failed"), error);
            else if (u.version.empty()) alert->showResult(tr("update/newest"), appName() + " " TWNS_VERSION);
            else {
                alert->close();
                openDialog(u);
            }
        });
    });
}

void removeLeftovers() {
    const std::string config = configDir() + "/", logs = log::folder() + "/";
    const std::vector<std::string> files = {
        config + "rewind.m3u8",                              // the list for rewinding before 0.8.0
        config + "rewind-a.m3u8", config + "rewind-b.m3u8",  // and of the last run (PlayerActivity)
        selfPath + ".part", selfPath + ".old",               // an update that was broken off
        logs + "twns.log", logs + "twns-previous.log",       // names before 0.10.14; with the log on they were renamed by now
    };
    runAsync([files]() {
        for (const auto& path : files)
            if (std::remove(path.c_str()) == 0) brls::Logger::info("leftovers: removed {}", path);
    });
}

void finishOnExit() {
#ifdef __SWITCH__
    if (pendingNro.empty()) return;
    // The running file holds the pictures and fonts (romfs): let go of it first.
    romfsExit();
    std::string part = pendingNro + ".part";
    std::string old = pendingNro + ".old";
    std::remove(old.c_str());
    std::rename(pendingNro.c_str(), old.c_str());
    if (std::rename(part.c_str(), pendingNro.c_str()) != 0) {
        std::rename(old.c_str(), pendingNro.c_str());  // the old version stays
        return;
    }
    std::remove(old.c_str());
    envSetNextLoad(pendingNro.c_str(), pendingNro.c_str());
#endif
}

}  // namespace twns::updates
