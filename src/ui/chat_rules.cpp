#include "ui/chat_rules.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/sheet.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <ctime>
#include <map>

namespace twns::chat_rules {

using namespace brls;

namespace {

constexpr long REMEMBERED = 7 * 24 * 3600;  // seconds
constexpr float WIDTH = 640, HEIGHT = 560, PAD = 32;

using Accepted = std::map<std::string, long>;  // channel login -> Unix time

Accepted accepted() {
    auto all = Settings::instance().get<Accepted>(key::CHAT_RULES_SEEN, {});
    long now = (long)std::time(nullptr);
    for (auto it = all.begin(); it != all.end();) it = now - it->second > REMEMBERED ? all.erase(it) : std::next(it);
    return all;
}

// Streamers write rules with dashes or bullets of their own; the window has its own.
std::string plain(std::string line) {
    for (bool cut = true; cut;) {
        cut = false;
        for (const char* mark : {" ", "-", "–", "—", "•", "*"})
            if (line.rfind(mark, 0) == 0) {
                line.erase(0, std::string(mark).size());
                cut = true;
            }
    }
    return line;
}

}  // namespace

bool seen(const std::string& channelLogin) { return accepted().count(channelLogin) > 0; }

void show(const std::string& channelLogin, const twitch::social::Rules& rules, std::function<void()> onAccept) {
    auto* sheet = new Sheet(WIDTH, HEIGHT);
    Box* card = sheet->card();
    card->setPadding(PAD, PAD, PAD, PAD);

    auto* head = hbox();
    head->setAlignItems(AlignItems::CENTER);
    head->setMarginRight(40);  // the cross
    auto* avatar = new RemoteImage(64, 64, 32);
    avatar->setPlaceholder(rules.name);
    avatar->load(rules.avatarUrl);
    avatar->setMarginRight(16);
    head->addView(avatar);
    auto* names = vbox();
    names->setGrow(1);
    names->addView(makeLabel(rules.name, 24, theme::text()));
    names->addView(makeLabel(tr("rules/title"), 18, theme::muted()));
    head->addView(names);
    card->addView(head);

    auto* scroller = new ScrollingFrame();
    scroller->setGrow(1);
    scroller->setMargins(20, 0, 20, 0);
    auto* list = vbox();
    for (auto& rule : rules.lines) {
        std::string text = plain(rule);
        if (text.empty()) continue;
        auto* row = hbox();
        row->setMarginBottom(12);
        auto* bullet = makeLabel("•", 19, theme::accentLight());
        bullet->setMarginRight(12);
        row->addView(bullet);
        auto* label = makeLabel(text, 19, theme::text(), false);
        label->setGrow(1);
        label->setShrink(1);
        row->addView(label);
        list->addView(row);
    }
    scroller->setContentView(list);
    card->addView(scroller);

    auto* ok = new PillButton(plusLabel(tr("rules/accept")), true);
    ok->setJustifyContent(JustifyContent::CENTER);
    auto accept = [sheet, channelLogin, onAccept]() {
        auto all = accepted();
        all[channelLogin] = (long)std::time(nullptr);
        Settings::instance().set(key::CHAT_RULES_SEEN, all);
        sheet->close(onAccept);
    };
    ok->onClick(accept);
    ok->registerAction(tr("rules/accept"), BUTTON_START, [accept](View*) {
        accept();
        return true;
    });
    // The only thing to focus: up and down scroll the rules.
    for (auto [button, dy] : {std::pair(BUTTON_NAV_UP, -80.f), {BUTTON_NAV_DOWN, 80.f}})
        ok->registerAction("", button, [scroller, list, dy = dy](View*) {
            float most = std::max(0.0f, list->getHeight() - scroller->getHeight());
            scroller->setContentOffsetY(std::clamp(scroller->getContentOffsetY() + dy, 0.0f, most), true);
            return true;
        }, true, true);
    card->addView(ok);
    sheet->open(ok);
}

}  // namespace twns::chat_rules
