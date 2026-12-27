#include "ui/language_activity.hpp"

#include "core/app_place.hpp"
#include "core/i18n.hpp"
#include "ui/navigation.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;

View* LanguageActivity::createContentView() {
    auto* root = new Box(Axis::COLUMN);
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);
    root->setAlignItems(AlignItems::CENTER);
    root->setJustifyContent(JustifyContent::CENTER);

    auto* logo = new Image();
    logo->setImageFromRes(std::string("icons/") + place::LOGO + ".png");
    logo->setWidth(300);
    logo->setHeight(114);
    logo->setCornerRadius(14);
    logo->setMarginBottom(44);
    root->addView(logo);

    // Each language in its own words: the person reads at least one of them.
    auto* row = new Box(Axis::ROW);
    bool first = true;
    for (auto [name, code] : {std::pair{"Українська", "uk"}, std::pair{"English", "en-US"}}) {
        auto* button = new PillButton(name, true);
        button->setWidth(280);
        button->setHeight(84);
        button->setJustifyContent(JustifyContent::CENTER);
        if (!first) button->setMarginLeft(24);
        first = false;
        button->onClick([this, code = std::string(code)]() {
            if (chosen) return;  // a second press before the next screen
            chosen = true;
            setLanguage(code);
            nav::openFirst();
        });
        row->addView(button);
    }
    root->addView(row);
    root->registerAction("", BUTTON_B, [](View*) {
        Application::quit();
        return true;
    }, true);
    return root;
}

}  // namespace twns
