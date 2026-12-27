#include "ui/login_activity.hpp"

#include "core/app_place.hpp"
#include "core/i18n.hpp"
#include "core/tag_filter.hpp"
#include "twitch/auth.hpp"
#include "ui/fetch.hpp"
#include "ui/navigation.hpp"
#include "ui/qr_view.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;

struct LoginActivity::State {
    twitch::DeviceCode code;
};

LoginActivity::~LoginActivity() {
    *alive = false;
    tag_filter::applyLabels();
}

twitch::Auth& LoginActivity::auth() { return twitchApp ? twitch::Auth::twitchApp() : twitch::Auth::instance(); }

View* LoginActivity::createContentView() {
    Label::substitute = nullptr;  // the code to type must be readable
    // No fill of its own: the screen is cleared with the same colour every frame.
    auto* root = new Box(Axis::COLUMN);
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);
    root->setAlignItems(AlignItems::CENTER);
    root->setJustifyContent(JustifyContent::CENTER);

    auto* brand = hbox();
    auto* logo = new Image();
    logo->setImageFromRes(std::string("icons/") + place::LOGO + ".png");
    logo->setWidth(300);
    logo->setHeight(114);
    logo->setCornerRadius(14);
    brand->addView(logo);
    brand->setMarginBottom(30);
    root->addView(brand);

    auto* panel = new Box(Axis::COLUMN);
    panel->setBackgroundColor(theme::surface());
    panel->setCornerRadius(14);
    panel->setPadding(34, 48, 34, 48);
    panel->setAlignItems(AlignItems::CENTER);
    panel->setWidth(560);
    panel->addView(makeLabel(tr(twitchApp ? "login/points_title" : "login/title"), 26, theme::text()));
    if (twitchApp) {
        auto* why = makeLabel(tr("login/points_why"), 15, theme::faint());
        why->setMarginTop(10);
        why->setHorizontalAlign(HorizontalAlign::CENTER);
        panel->addView(why);
    }
    auto* step1 = makeLabel(tr("login/step1"), 17, theme::muted());
    step1->setMarginTop(22);
    panel->addView(step1);
    url = makeLabel("twitch.tv/activate", 30, theme::accentLight());
    url->setMarginTop(8);
    panel->addView(url);
    auto* step2 = makeLabel(tr("login/step2"), 17, theme::muted());
    step2->setMarginTop(22);
    panel->addView(step2);
    code = makeLabel("· · · · · ·", 52, theme::text());
    code->setMarginTop(8);
    panel->addView(code);
    status = makeLabel(tr("login/waiting"), 15, theme::faint());
    status->setMarginTop(24);
    panel->addView(status);

    auto* again = new PillButton(tr("login/new_code"));
    again->setMarginTop(24);
    again->onClick([this]() { start(); });
    panel->addView(again);
    // The same link as a QR code with the code already in it, beside the steps.
    auto* card = new Box(Axis::ROW);
    card->setBackgroundColor(theme::surface());
    card->setCornerRadius(14);
    card->setAlignItems(AlignItems::CENTER);
    panel->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
    card->addView(panel);
    auto* side = new Box(Axis::COLUMN);
    side->setAlignItems(AlignItems::CENTER);
    side->setPadding(34, 48, 34, 0);  // the gap before it is the panel's own
    qr = new QrView(232);
    side->addView(qr);
    auto* scan = makeLabel(tr("login/scan"), 15, theme::faint());
    scan->setMarginTop(14);
    side->addView(scan);
    card->addView(side);
    root->addView(card);

    if (twitchApp)
        root->registerAction(tr("common/back"), BUTTON_B, [](View*) {
            Application::popActivity();
            return true;
        });
    else
        root->registerAction(tr("common/exit"), BUTTON_B, [](View*) {
            Application::quit();
            return true;
        });
    return root;
}

void LoginActivity::onContentAvailable() { start(); }

void LoginActivity::start() {
    code->setText("· · · · · ·");
    qr->setText("");
    status->setText(tr("common/loading"));
    fetch<twitch::DeviceCode>(
        alive, [&auth = auth()]() { return auth.startDeviceLogin(); },
        [this](const twitch::DeviceCode& c, const std::string& error) {
            if (!error.empty()) {
                status->setText(tr("login/error", error));
                return;
            }
            state = std::make_shared<State>();
            state->code = c;
            code->setText(c.userCode);
            std::string shown = c.verificationUri;
            auto pos = shown.find("://");
            if (pos != std::string::npos) shown = shown.substr(pos + 3);
            if (shown.rfind("www.", 0) == 0) shown = shown.substr(4);
            auto q = shown.find('?');
            if (q != std::string::npos) shown = shown.substr(0, q);
            url->setText(shown);
            // Twitch fills the code in from this parameter (as in its own docs' example).
            std::string link = c.verificationUri;
            if (link.find("device-code=") == std::string::npos)
                link += (link.find('?') == std::string::npos ? "?device-code=" : "&device-code=") + c.userCode;
            qr->setText(link);
            status->setText(tr("login/waiting"));
            poll();
        });
}

void LoginActivity::poll() {
    auto current = state;
    if (!current) return;
    std::weak_ptr<bool> weak = alive;
    brls::delay(current->code.interval * 1000, [this, weak, current]() {
        if (!weak.lock() || current != state) return;
        fetch<int>(
            alive, [current, &auth = auth()]() { return (int)auth.pollDeviceLogin(current->code); },
            [this, current](const int& result, const std::string&) {
                if (current != state) return;
                auto r = (twitch::PollResult)result;
                if (r == twitch::PollResult::Done) {
                    status->setText(tr("login/done"));
                    if (twitchApp) {
                        brls::Logger::info("points login: done");
                        Application::popActivity();
                    } else {
                        nav::openMain();
                    }
                } else if (r == twitch::PollResult::Pending) {
                    poll();
                } else if (r == twitch::PollResult::Expired) {
                    status->setText(tr("login/expired"));
                } else {
                    status->setText(tr("login/failed"));
                }
            });
    });
}

}  // namespace twns
