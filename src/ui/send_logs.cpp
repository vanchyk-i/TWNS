// Опції › Функції › Додатково › «Надіслати журнал»: tick logs, + sends them to TWNS-reports.
#include "core/i18n.hpp"
#include "core/log.hpp"
#include "ui/updates.hpp"
#include "ui/widgets.hpp"

#include <ctime>

namespace twns::updates {

using namespace brls;

namespace {

// "14:05 · 12 грудня 2026"
std::string when(const log::File& f) {
    if (!f.started) return f.path.substr(f.path.find_last_of('/') + 1);
    std::tm tm = *std::localtime(&f.started);
    char time[16];
    std::snprintf(time, sizeof(time), "%02d:%02d · ", tm.tm_hour, tm.tm_min);
    return time + tr("date/day_month_year", tm.tm_mday, tr("date/month_" + std::to_string(tm.tm_mon + 1)), tm.tm_year + 1900);
}

class Checkbox : public View {
public:
    bool on = false;
    Checkbox() {
        setWidth(30);
        setHeight(30);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + 1, y + 1, w - 2, h - 2, 6);
        if (on) {
            nvgFillColor(vg, a(theme::accent()));
            nvgFill(vg);
            nvgBeginPath(vg);
            nvgMoveTo(vg, x + w * 0.27f, y + h * 0.52f);
            nvgLineTo(vg, x + w * 0.44f, y + h * 0.69f);
            nvgLineTo(vg, x + w * 0.74f, y + h * 0.33f);
            nvgStrokeColor(vg, a(nvgRGB(255, 255, 255)));
            nvgStrokeWidth(vg, 3);
            nvgLineCap(vg, NVG_ROUND);
            nvgLineJoin(vg, NVG_ROUND);
        } else {
            nvgStrokeColor(vg, a(theme::faint()));
            nvgStrokeWidth(vg, 2);
        }
        nvgStroke(vg);
    }
};

class SendLogs : public Box {
public:
    SendLogs() : Box(Axis::COLUMN) {
        files = log::files();
        // What the list showed (once the current log was missing from it).
        bool current = !files.empty() && files[0].current;
        brls::Logger::info("send log: list of {} logs, this run's {}, seen on the card: {}, first run of this version: {}", files.size(),
                           current ? "first" : log::writing() ? "MISSING" : "not written", log::existence(), log::firstRun ? "yes" : "no");
        auto* hint = makeLabel(tr("report/hint"), 16, theme::faint(), false);
        hint->setMarginBottom(14);
        addView(hint);
        for (size_t i = 0; i < files.size(); i++) addView(row(i));
        if (files.empty()) addView(makeLabel(tr("report/none"), 18, theme::muted()));
        auto* bottom = hbox();
        bottom->setAlignItems(AlignItems::CENTER);
        bottom->setMarginTop(10);
        auto* keys = makeLabel(tr("report/keys"), 16, theme::faint());
        keys->setGrow(1);
        bottom->addView(keys);
        button = new PillButton("", true);
        button->onClick([this]() { send(); });
        bottom->addView(button);
        addView(bottom);
        registerAction(tr("report/send"), BUTTON_START, [this](View*) {
            send();
            return true;
        });
        refresh();
    }

private:
    Box* row(size_t i) {
        auto& f = files[i];
        auto* r = hbox();
        r->setFocusable(true);
        r->setHideHighlightBackground(true);
        r->setAlignItems(AlignItems::CENTER);
        r->setPadding(18, 24, 18, 24);
        r->setMarginBottom(6);
        r->setCornerRadius(8);
        r->setHighlightCornerRadius(10);
        r->setBackgroundColor(theme::surface());
        auto* box = new Checkbox();
        box->setMarginRight(22);
        r->addView(box);
        auto* text = vbox();
        text->setGrow(1);
        auto* top = hbox();
        top->setAlignItems(AlignItems::CENTER);
        top->addView(makeLabel(when(f), 20, theme::text()));
        if (f.current) {
            auto* badge = makeBadge(tr("report/current"), theme::pill(), 13);
            badge->setMarginLeft(12);
            top->addView(badge);
        }
        text->addView(top);
        std::string sub = f.current ? tr("report/current_sub") : i == 1 && files[0].current ? tr("report/previous") : "";
        if (!sub.empty()) {
            auto* s = makeLabel(sub, 15, theme::faint());
            s->setMarginTop(4);
            text->addView(s);
        }
        r->addView(text);
        r->addView(makeLabel(sizeText(f.size), 18, theme::muted()));
        r->addGestureRecognizer(new TapGestureRecognizer(r));
        r->registerClickAction([this, box](View*) {
            box->on = !box->on;
            refresh();
            return true;
        });
        boxes.push_back(box);
        return r;
    }

    std::vector<std::string> picked(long long& bytes) {
        std::vector<std::string> out;
        bytes = 0;
        for (size_t i = 0; i < files.size(); i++)
            if (boxes[i]->on) out.push_back(files[i].path), bytes += files[i].size;
        return out;
    }

    void refresh() {
        long long bytes;
        size_t n = picked(bytes).size();
        button->setText(plusLabel(tr("report/send")) + (n ? " (" + std::to_string(n) + ")" : ""));
    }

    void send() {
        long long bytes;
        auto paths = picked(bytes);
        if (paths.empty()) {
            toast(tr("report/pick"));
            return;
        }
        std::string what = tr("report/count") + " " + std::to_string(paths.size()) + " (" + sizeText(bytes) + ")";
        auto* alert = new Alert(tr("report/confirm"), what + " · " + tr("report/where"));
        alert->addAction(tr("report/send"), [this, paths, what]() {
            runWithProgress(
                tr("report/sending"), [paths](const github::Progress& p) { return github::sendReport(paths, p); },
                [this, what](const std::string& error) {
                    if (error == github::CANCELLED) return;
                    auto* done = new Alert(error.empty() ? tr("report/sent") : tr("report/failed"),
                                           error.empty() ? what + " · " + tr("report/where") : error);
                    done->setCancelText(tr("report/close"));
                    done->open();
                    if (error.empty()) {
                        for (auto* b : boxes) b->on = false;
                        refresh();
                    }
                });
        });
        alert->open();
    }

    std::vector<log::File> files;
    std::vector<Checkbox*> boxes;
    PillButton* button;
};

}  // namespace

Box* createSendLogs() { return new SendLogs(); }

}  // namespace twns::updates
