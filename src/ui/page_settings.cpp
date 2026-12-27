#include "core/i18n.hpp"
#include "player/mpv_player.hpp"
#include "ui/main_activity.hpp"
#include "ui/pages.hpp"
#include "ui/settings_items.hpp"

namespace twns {

using namespace brls;
namespace si = settings_items;

namespace {

class SettingsPage : public Page {
public:
    SettingsPage() {
        // The sound can be tuned here by the pink noise, at the volume a video starts with.
        MpvPlayer::instance().setVolume(si::volumeDefault());
        MpvPlayer::instance().setTuning(true);
        // The settings list scrolls by itself.
        removeView(scroll);
        setPadding(0, 0, 0, 0);
        list = new SettingsList(tr("nav/settings"), root(), false);
        list->setRebuild(root);
        list->onCloseRequested = []() {
            brls::sync([]() {
                if (auto* main = MainActivity::current()) main->leaveSettings();
            });
        };
        addView(list);
        if (pendingGroup >= 0) list->openGroup((size_t)pendingGroup, pendingFocus);
        pendingGroup = -1;
        pendingFocus = 0;
    }
    ~SettingsPage() override { MpvPlayer::instance().setTuning(false); }  // the noise off too
    std::string hintY() const override { return ""; }  // nothing to refresh
    static inline int pendingGroup = -1;
    static inline size_t pendingFocus = 0;

private:
    static std::vector<SettingItem> root() {
        return {
            si::group(tr("settings/video_audio"), "play", []() {
                auto items = si::video();
                items.push_back(si::hwdec());
                for (auto& i : si::audioRows(si::audio().front())) items.push_back(i);
                return items;
            }),
            si::group(tr("settings/interface"), "grid", []() { return si::interfaceFonts(); }),
            si::group(tr("settings/features"), "grid", []() { return si::features(); }),
            si::tagFilter(),
            si::motion(),
            si::group(tr("settings/account"), "profile", []() { return si::account(); }),
            si::group(tr("settings/about"), "info", []() { return si::about(); }),
            si::sendLogs(),
            si::recordMotion(),
        };
    }

    SettingsList* list;
};

}  // namespace

Page* createSettingsPage() { return new SettingsPage(); }

void setPendingSettingsGroup(int index, size_t focusItem) {
    SettingsPage::pendingGroup = index;
    SettingsPage::pendingFocus = focusItem;
}

}  // namespace twns
