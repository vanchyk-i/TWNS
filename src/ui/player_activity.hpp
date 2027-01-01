#pragma once

#include "core/disk_cache.hpp"
#include "twitch/chat.hpp"
#include "twitch/playback.hpp"
#include "twitch/points.hpp"
#include "twitch/social.hpp"
#include "twitch/types.hpp"
#include "ui/hint_strip.hpp"
#include "ui/image_loader.hpp"
#include "ui/settings_list.hpp"

#include <borealis.hpp>

#include <memory>
#include <optional>

namespace twns {

namespace player_ui {
class SpeedButton;
}

class ChatPanel;
class EmoteCatalog;
class KeyboardPane;
class PillButton;
class RoundIconButton;
class SideList;
class SpeedWindow;
class VideoView;

struct PlayRequest {
    bool live = true;
    std::string login;       // channel login (live, chat)
    std::string userName;
    std::string title;
    std::string gameName;
    std::string profileImageUrl;
    long viewers = 0;
    std::string videoId;     // VOD
    // With `live`, the recording of this very broadcast: it plays from its
    // beginning, and «Наживо» goes to the stream. `startedAt`: when the broadcast began.
    std::string recordingId, startedAt;
    std::string clipSlug;    // clip
};

class PlayerActivity : public brls::Activity, public HintedScreen {
public:
    explicit PlayerActivity(PlayRequest request);
    ~PlayerActivity() override;
    brls::View* createContentView() override;
    void onContentAvailable() override;
    HintZone hintZone() override;  // under the video, while the controls are shown
    std::vector<hint_strip::Hint> stickHints() override;  // of the chat or the replies

private:
    disk_cache::Quiet cacheRests;
    /// reload: the same live stream again: the old picture plays on while the
    /// new address and its first piece load, and the round button stays as it is.
    void loadPlaylist(bool reload = false);
    /// The live stream in this quality, with as little delay as can be.
    void openLive(int index);
    int liveOpening = 0;  // number of the opening that waits for its piece
    bool openingOverPicture = false;  // while it waits, what played before plays on
    bool openLiveOnPlay = false;      // it gave way to a pause: play opens the stream
    void playVariant(int index, bool keepPosition);
    /// Another quality of what plays now, from the same place.
    void switchVariant(int index);
    /// The console went into the dock or out of it: the other values apply at once.
    void dockChanged();
    brls::VoidEvent::Subscription dockSub;
    void applyLayout();
    void showOverlay(bool focusControls);
    void hideOverlay();
    void animateControls(bool show);
    void applyControlsAnim();
    void bumpOverlayTimer();
    void openSettings();
    /// The chat gear: the settings of the chat mode in use (beside / over the video).
    void openChatSettings();
    void openRewards();
    void openChatFont();
    void placeSettings();
    bool fontMenu = false;  // what is open in settingsHolder is only openChatFont()
    void raiseSettings();
    void chatAction(const char* settingKey);
    void updateOverlayExtras();
    void updateStickMode();
    void showSettingsList(SettingsList* list, const char* step = "settings panel opened");
    void closeSettings();
    // The chat and writing in it: player_chat.cpp.
    void addPicture();
    void addTopButtons();
    void addInfoPanel();
    void addPanels();
    void registerButtons(brls::View* catcher);
    void addChatViews();
    void addGainLayer();
    void startChat();
    void loadRoomPictures();
    void receive(const twitch::ChatMessage& message);
    void showRemoved(const twitch::ChatMessage& message);
    void loadHistory();
    bool historyLoading = false;
    bool historyFruitless = false;  // the last search found nothing, only looked further back
    double historyReached = 0;      // back to when (Unix seconds)
    twitch::social::Rules rules;    // of the chat; empty while not known
    twitch::ChatAccess access;      // whether this viewer may write at all
    brls::Time sentAt = 0;          // my last message: a refusal soon after it is the answer to it
    void askAccess();
    bool stoppedByBarrier();
    bool refused(const std::string& notice);
    void showModes();
    /// What the text being written is: an ordinary message, a reply or a reward's text.
    struct Writing {
        std::optional<twitch::ChatMessage> answers;
        std::optional<twitch::points::Reward> reward;
    };
    Writing writing;
    void write(Writing what, bool withEmotes = false, const std::string& mention = "");
    std::string writingTitle() const;
    size_t writingMax() const;
    void openKeyboard(bool withEmotes);
    void closeKeyboard(bool keepText);
    void layoutKeyboard();
    float sideTop() const;
    void showWriting();
    void showThread();
    void showSideNote();
    void openThread(const std::vector<twitch::ChatMessage>& messages);
    void foldThread();
    void submitText(const std::string& text, bool held = false);
    void written(bool held);
    void takeReward(const std::string& text, bool held);
    void offerEmotes();
    KeyboardPane* keyboard = nullptr;
    // Beside the open keyboard: the picture's own buttons; in place of the chat the thread
    // being answered (folds away under its strip) or emotes for a name being typed; at the
    // bottom the message being answered or the reward's description.
    class SideVideo* sideVideo = nullptr;
    brls::Box* sideBlank = nullptr;  // in place of the hidden picture
    ChatPanel* threadPanel = nullptr;
    class ThreadStrip* threadStrip = nullptr;
    bool threadFolded = false;
    SideList* emoteList = nullptr;
    bool emoteListShown = false;
    brls::Box* sideNote = nullptr;
    float sideNoteHeight = 0;
    int threadToken = 0;
    bool takingReward = false;
    std::string draft;  // left in the keyboard when the picture was tapped
    std::shared_ptr<EmoteCatalog> emoteCatalog;
    std::string emoteCatalogRoom;
    bool highlightPriceAsked = false;
    /// What can be done with a held message.
    void showMessageMenu(const twitch::ChatMessage& message, brls::Point at);
    void closeMessageMenu();
    brls::Box* messageMenu = nullptr;
    // Points earned and the bonus chest (taken by itself).
    class GainLayer* gains = nullptr;
    long long lastPoints = -1;
    std::string claimSeen;
    brls::Time nextPointsPoll = 0;
    bool claiming = false;
    bool chestReady = false;  // setChest()
    void pollPoints();
    void setChest(bool on);
    void showGain(long long gain);
    // «Поділитися» for a subscription anniversary or the watch streak.
    brls::Box* shareBanner = nullptr;
    bool shareOffered = false;
    void offerShare();
    // The streamer takes the viewers to another channel: player_raid.cpp.
    std::optional<twitch::Raid> raid;  // under way and not declined
    brls::Time raidSeenAt = 0;
    bool raidStarted = false, streamOver = false;  // the latter: found offline meanwhile
    std::string raidShown;     // the id of the one on the banner
    std::string raidDeclined;  // «Лишитися» was pressed for this one
    class RaidBanner* raidBanner = nullptr;
    void raidTold(const twitch::Raid& told);
    void updateRaid();
    void placeRaidBanner();
    void routeRaidBanner(bool shown);
    void declineRaid();
    void followRaid();
    bool raidExpected() const;
    void showShare(const std::string& text, std::function<void()> share);
    void hideShare();
    void postponeShare();
    void tick();
    void followPointer();
    bool pointerHere = false, pointerSentAway = false;  // sent away: ZR on the picture or B hid the controls
    void updateMiniProgress();
    void exitPlayer();
    bool onTop();  // no other screen lies over this one
    bool leaving = false;  // on the way out: nothing new is opened
    void openChannelPage();
    std::vector<SettingItem> settingsRoot();

    PlayRequest request;
    std::string roomId;  // the channel's Twitch id, from chat (for its emotes)
    AliveToken alive = makeAlive();
    twitch::playback::Playlist playlist;
    brls::Time playlistAtUs = 0;  // when `playlist` was fetched
    // Twitch itself is late with new pieces.
    brls::View* swipeTip = nullptr;    // SwipeTip: a finger rewinds
    brls::Time swipeTipUntil = 0;
    bool swipeTipTold = false;  // for this recording
    void updateSwipeTip();
    brls::View* lateNotice = nullptr;  // LateNotice (player_widgets.hpp)
    void updateLateNotice();
    float lateBottom = -1, lateRight = -1;    // where it stands
    double twitchLate = 0, latestTwitch = 0;  // s, now and the most since it began
    brls::Time lateSince = 0, lateSeenAt = 0;
    bool waitingForTwitch = false;            // told in the log that a reconnect would not help
    brls::Time lastLiveJumpUs = 0;  // last reconnect to the live edge (catchUp)
    int variant = -1;
    std::shared_ptr<twitch::ChatClient> chat = std::make_shared<twitch::ChatClient>();

    brls::Box* root = nullptr;
    VideoView* video = nullptr;
    brls::Box* overlay = nullptr;
    brls::Box* topRight = nullptr;
    brls::Box* channelName = nullptr;
    brls::Label* titleLabel = nullptr;
    brls::Box* metaRow = nullptr;  // the line over the title: channel, category, viewers
    class RemoteImage* avatar = nullptr;
    std::string titleShown;  // the title as drawn (shortened with "…" when needed)
    void fitTitle();
    float titleWidth = -1;  // what it was last fitted to
    int titleLines = 0;
    /// The seek bar comes to the info panel or goes; the panel's height stays.
    void showSeekRow(bool on);
    RoundIconButton* settingsButton = nullptr;
    brls::Box* playButton = nullptr;
    brls::Box* skipBack = nullptr;     // «−20 s» / «+10 s» beside play (recordings)
    brls::Box* skipForward = nullptr;
    void showSkipButtons(bool show);
    brls::View* leftOfPlay() const;
    brls::Box* swipeHint = nullptr;  // seeking with a finger over the picture: where to
    brls::Label* swipeLabel = nullptr;
    double swipeFrom = 0;
    brls::Box* backButton = nullptr;
    brls::View* statsButton = nullptr;
    void placeStatsButton();
    RoundIconButton* rewardsButton = nullptr;  // right of the back arrow
    RoundIconButton* chatButton = nullptr;
    brls::Label* status = nullptr;
    brls::Box* seekRow = nullptr;
    brls::Box* seekBar = nullptr;
    PillButton* liveButton = nullptr;
    brls::View* miniProgress = nullptr;
    brls::Box* liveBadge = nullptr;
    brls::Box* recordBadge = nullptr;
    RoundIconButton* rewindButton = nullptr;
    // The speed of a recording: player_speed.cpp.
    player_ui::SpeedButton* speedButton = nullptr;
    SpeedWindow* speedWindow = nullptr;  // while it is open
    double recordingSpeed = 1;
    /// A past broadcast, a clip or the rewound stream plays, not the live one.
    bool isRecording() const;
    void keepRecordingSpeed();
    void setRecordingSpeed(double speed);
    void showSpeedButton(bool show);
    void openSpeed();
    void placeSpeed();
    void closeSpeed();
    RoundIconButton* muteButton = nullptr;   // tap = mute TWNS (no console volume)
    brls::Box* reloadButton = nullptr;       // open the stream again
    void reloadStream();
    int loadCount = 0;  // videos opened (playVariant): a reload checks nothing else opened meanwhile
    // Rewinding a live stream through the recording of the current broadcast.
    std::string vodId;
    bool rewinding = false, reloadingVod = false, vodReady = false;
    double vodFrom = -1;  // where the recording was last opened: a failed opening is tried again from there
    // Chat replay of a recording (rewound stream or a past broadcast): messages
    // fetched ahead of the playback position and shown when it reaches them.
    std::string replayVideo;  // recording whose chat is shown; empty = live chat
    std::vector<twitch::social::ReplayMessage> replay;
    size_t replayNext = 0;
    std::string replayCursor;
    bool replayFetching = false, replayFailed = false;
    double replayPos = -1;  // playback position at the last tick
    int replayMisses = 0;          // answers in a row without messages or with an error
    brls::Time replayRetryAt = 0;  // not asked again before this
    void replayMissed(bool failed);
    int replayToken = 0;
    double watchedSeconds = 0;  // playing time, for core/watch_stats
    brls::Time lastTickUs = 0;
    std::string replaySource() const;
    void offerWriting();
    void updateReplay();
    void fetchReplay(double offset);
    double vodLength = 0;
    bool vodGrows = false;  // its list is read again as it ends
    std::string vodUrl;
    bool askingVodLength = false;
    brls::Time vodLengthAt = 0;
    void askVodLength();
    static constexpr brls::Time VOD_PATIENCE = 4000000;
    double vodPos = -1;     // where the picture is, and since when it stands there
    brls::Time vodPosAt = 0;
    double streamStart = 0;  // when the broadcast began (Unix seconds), to measure the lag behind live
    int vodWaitToken = 0;
    // A recording after a long sleep.
    void reopenRecording();
    void reopenWhenConnected(int triesLeft);
    bool pausedMeanwhile();
    bool reopenOnPlay = false;  // paused: opened again when the viewer presses play
    bool playWanted = false;    // play was pressed, the network is awaited
    bool reopening = false;     // from the request until the answer that opens it
    // Live: how long the stream has been on and how far behind the broadcast the picture is.
    brls::Box* liveStats = nullptr;
    brls::Label* uptimeLabel = nullptr;
    brls::Label* latencyLabel = nullptr;
    double latencyAskedAt = 0;
    double latencyShownAt = 0;
    double delayStart = 0;   // catch-up: the stream start it measures against
    double delayFloor = -1;  // catch-up: the smallest delay seen on this stream
    double delayClock = 0;   // Twitch's "now" minus the console's when the floor was measured
    brls::Time movingSince = 0;  // the picture of this start moves without a stop, 0: not yet
    void measureFloor(double delay);
    bool keepFloor = false;  // the next start goes on with that delay
    double currentDelay();
    void catchUp();
    void restartLater();
    void restartNow();
    bool restartPending = false;
    int restartGeneration = 0;
    static constexpr int CATCHUP_FRAMES_DEFAULT = 2;  // skipped per second
    double streamFps() const;
    double sourceFps = 0;  // how many pictures a second the broadcast really has, 0: not known
    bool tooFast(const twitch::playback::Variant& v) const;
    std::string qualityLabel(const twitch::playback::Variant& v) const;
    void reconnectLive();
    bool latencyBusy = false;
    void updateLiveStats();
    double edgeAge = -1;  // how old Twitch's newest piece was at the last check (s)
    brls::View* statsPanel = nullptr;  // StatsPanel (player_activity.cpp)
    bool statsShown() const;
    void updateStatsPanel();
    void waitForRecording(double at, int seconds);
    std::string chosenQuality;  // picked in this player ("720p60", "audio"); empty: settings default
    int wantedVariant() const;
    struct FirstOpening {
        brls::Time asked = 0, listed = 0;
    } firstOpening;  // of this run, until it is told in the log
    void tellFirstOpening(double delay);
    std::string wantedQuality() const;  // seconds recorded when last loaded
    void findStreamRecording();
    bool retryPlayback();
    int retries = 0;
    int retryWaiting = 0;  // number of the retry that waits for its moment, 0: none
    void startRewind();
    /// The recording of the running stream instead of the stream, from `at` (see loadVod()).
    void playRecording(double at);
    void showRewindButton(bool show);
    void loadVod(double at);
    void goLive();
    ChatPanel* chatPanel = nullptr;
    brls::Box* settingsHolder = nullptr;
    SettingsList* settingsList = nullptr;
    bool overlayVisible = true;
    brls::Animatable controlsAnim = 0.0f;
    float controlsShown = 1;  // how far the info panel is in (0..1), for the chat above it
    // Chat beside the video: the info panel stays and the picture sits above it.
    bool besideMode = false;
    float marginL = 0, marginR = 0, marginB = -1;
    brls::View* panelFade = nullptr;
    float fadeLeft = -1, fadeRight = -1, fadeBottom = -1;
    // Overlay chat that sits at the bottom edge moves up above the info panel.
    bool chatAtBottom = false;
    float chatFrom = 0, chatTo = 0;  // chat's x range (for the panel's soft top edge)
    float chatLift = -1;
    float dragMiddle = -1;  // a chat too tall for its places to lie in order: its middle at the start
    float dragLift = -1;  // how high the chat being moved stays above the bottom edge; -1 not moved
    bool chatLeft = false, chatCompactTop = false, chatCompactBottom = false, chatCompact = false;
    void updateChatBottom();
    int overlayToken = 0;
    brls::RepeatingTimer timer;
    brls::RepeatingTimer backTimer;  // while B is held to leave
    brls::Time backPressedAt = 0;
    void leaveWhenHeld(bool tells);
    brls::Time tickPeriod = 500;  // ms
    brls::GenericEvent::Subscription focusSub;
};

}  // namespace twns
