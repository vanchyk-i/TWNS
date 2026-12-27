#pragma once

#include "ui/hint_strip.hpp"

#include <borealis.hpp>

#include <optional>

namespace twns {

class CloseCross;
class Page;

class MainActivity : public brls::Activity, public HintedScreen {
public:
    MainActivity();
    brls::View* createContentView() override;
    void onContentAvailable() override;
    HintZone hintZone() override;  // beside the menu

    static MainActivity* current();
    /// Width of a page's content (screen minus the menu, minus the page's side gaps).
    static float pageWidth();
    void focusSidebar();
    /// Back from the settings root: the tab that was open before Settings.
    void leaveSettings();
    void refreshCurrent(bool focusContent = false);
    void refreshAfterPlayer();
    /// Builds the whole screen again (after the interface font size changed) and
    /// returns to Settings › Interface.
    void rebuildForFont(size_t focusItem = 0);

private:
    void select(int index, bool focusContent);
    bool leavesFromPage() const;
    void nameBack();
    std::optional<bool> backNamed;  // what B's hint says now: quits (true) or goes on

    brls::Box* sidebar = nullptr;
    brls::View* refreshButton = nullptr;
    CloseCross* quitCross = nullptr;
    brls::Box* contentArea = nullptr;
    std::vector<brls::Box*> navItems;
    Page* page = nullptr;
    int selected = -1;
    int beforeSettings = 0;
};

}  // namespace twns
