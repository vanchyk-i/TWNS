#include "ui/navigation.hpp"

#include "core/performance.hpp"
#include "core/settings.hpp"

#include "twitch/auth.hpp"
#include "ui/channel_activity.hpp"
#include "ui/grip_activity.hpp"
#include "ui/image_loader.hpp"
#include "ui/login_activity.hpp"
#include "ui/main_activity.hpp"
#include "ui/player_activity.hpp"
#include "ui/updates.hpp"

namespace twns::nav {

using namespace brls;

// Opening a page: the processor sped up until its data is there, at most this long.
constexpr int PAGE_BOOST_MS = 1500;

void openChannel(const std::string& login) {
    brls::Logger::info("page: channel {}", login);
    perf::boostForPage(PAGE_BOOST_MS, "page");
    forgetLivePreviews();
    Application::pushActivity(new ChannelActivity(login));
}

void openCategory(const twitch::Game& game) {
    brls::Logger::info("page: category {}", game.name);
    perf::boostForPage(PAGE_BOOST_MS, "page");
    forgetLivePreviews();
    Application::pushActivity(new CategoryActivity(game));
}

// The last 10 channels whose streams were opened, newest first (the Home hero).
static void remember(const std::string& login) {
    if (login.empty()) return;
    auto& st = Settings::instance();
    std::string list = st.get<std::string>(key::WATCH_HISTORY, "");
    std::string out = login;
    int n = 1;
    size_t pos = 0;
    while (pos <= list.size() && n < 10) {
        size_t comma = list.find(',', pos);
        std::string item = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        if (!item.empty() && item != login) {
            out += "," + item;
            n++;
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    st.set<std::string>(key::WATCH_HISTORY, out);
}

static PlayRequest liveRequest(const twitch::Stream& s) {
    PlayRequest r;
    r.live = true;
    r.login = s.userLogin;
    r.userName = s.userName;
    r.title = s.title;
    r.gameName = s.gameName;
    r.profileImageUrl = s.profileImageUrl;
    r.viewers = s.viewers;
    return r;
}

// One player at a time: both would use the same mpv, and only the upper one can be left.
static void openPlayer(const PlayRequest& request) {
    if (dynamic_cast<PlayerActivity*>(Application::getActivitiesStack().back())) {
        brls::Logger::warning("player: one is open already, a second not opened ({})", Application::getLastPress());
        return;
    }
    Application::pushActivity(new PlayerActivity(request));
}

void playLive(const twitch::Stream& s) {
    remember(s.userLogin);
    openPlayer(liveRequest(s));
}

void playRecording(const twitch::Stream& s, const twitch::Video& v) {
    remember(s.userLogin);
    PlayRequest r = liveRequest(s);
    r.recordingId = v.id;
    r.startedAt = s.startedAt.empty() ? v.createdAt : s.startedAt;
    openPlayer(r);
}

void playVideo(const twitch::Video& v) {
    PlayRequest r;
    r.live = false;
    r.login = v.userLogin;
    r.userName = v.userName;
    r.title = v.title;
    if (v.isClip) {
        r.clipSlug = v.id;
        r.login.clear();  // no live chat for clips
    } else {
        r.videoId = v.id;  // with the login: the recording's own chat is shown beside it
    }
    openPlayer(r);
}

void openLogin() {
    // Replace everything with the login screen (deferred: we may be inside a view callback).
    brls::sync([]() {
        Application::clear();
        Application::pushActivity(new LoginActivity(), TransitionAnimation::NONE);
    });
}

void openMain() {
    brls::sync([]() {
        Application::clear();
        Application::pushActivity(new MainActivity(), TransitionAnimation::NONE);
    });
}

void openFirst() {
    brls::sync([]() {
        Application::clear();
        if (GripActivity::isDue()) {
            Application::pushActivity(new GripActivity(), TransitionAnimation::NONE);  // comes back here
            return;
        }
        Activity* first = twitch::Auth::instance().loggedIn() ? (Activity*)new MainActivity() : new LoginActivity();
        Application::pushActivity(first, TransitionAnimation::NONE);
        updates::checkOnStart();
    });
}

}  // namespace twns::nav
