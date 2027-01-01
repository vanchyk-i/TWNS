#pragma once

#include <algorithm>
#include <cstdint>

#include <borealis.hpp>
#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>

#include "core/performance.hpp"

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace twns {

/// One mpv instance for the whole app, rendered with OpenGL into the default framebuffer.
class MpvPlayer {
public:
    enum class State { Idle, Loading, Playing, Paused, Ended, Error };

    static MpvPlayer& instance();

    void init();
    void shutdown();

    /// `broadcast`: whose live stream it is, see low_latency::wrap().
    /// `growing`: the recording of a running broadcast; its list of pieces is read again as it ends.
    void load(const std::string& url, bool live, double startSeconds = 0, const std::string& broadcast = "", bool growing = false);
    void stop();
    void togglePause();
    void setPaused(bool paused);
    bool paused() const { return isPaused; }
    void seekRelative(double seconds);
    void seekTo(double seconds);
    void setVolume(int volume);
    /// Mute: TWNS's sound only, kept until switched back or TWNS closes.
    void setMuted(bool muted);
    bool muted() const { return isMuted; }
    /// Rebuilds the sound processing from Player › Аудіо (compressor, limiter).
    void applyAudioFilters();
    /// The equalizer's bands (Hz) for where the sound goes now, and the setting key of each.
    static const std::vector<int>& eqBands();
    static std::string eqKey(int hz);
    /// Pink noise instead of the stream's sound, through the same processing, to
    /// measure the equalizer with a phone. Works with the stream paused too. Not kept between runs.
    void setPinkNoise(bool on);
    bool pinkNoise() const { return pinkNoiseOn; }
    /// While the player's settings are open, a band that is in the filter list stays in
    /// it even at 0, so moving the sliders does not restart the sound; closing them
    /// leaves the bands at 0 out again and turns the pink noise off.
    void setTuning(bool on);
    /// Playback speed (1 = normal); live catch-up uses a little more.
    /// `catchUp`: frames are skipped on purpose, not lost.
    void setSpeed(double speed, bool catchUp = false);
    bool catchingUp() const { return catchesUp && currentSpeed > 1.0; }
    /// The open file is a live stream (after «rewind» still so until the recording opens).
    bool playsLive() const { return liveFile; }
    /// A recording plays faster than recorded, by the viewer's choice.
    bool spedUp() const { return !liveFile && !catchesUp && currentSpeed > 1.0; }
    double speed() const { return currentSpeed; }
    /// When the speed of a recording changed last (getCPUTimeUsec), 0: never.
    brls::Time speedChangedAt() const { return speedChanged; }
    /// Frame rate of the open video (0 when unknown).
    double videoFps() const { return containerFps; }
    /// The Switch shows no more pictures a second.
    static constexpr double SCREEN_FPS = 60;
    /// How many of them come to the screen at the usual speed.
    double shownFps() const { return std::min<double>(containerFps, SCREEN_FPS); }
    int volume() const { return currentVolume; }

    /// Leave room on the right (chat panel) by shrinking the video area.
    /// Leaves room for a side panel: fractions of the window width on each side.
    /// Parts of the screen (0..1) kept free of the picture: left, right and bottom.
    void setSideMargins(float left, float right, float bottom = 0, float top = 0);
    /// true: a picture smaller than its area sits on the area's bottom edge (not centred).
    void setAlignBottom(bool bottom);
    /// Nobody sees the picture, the sound plays on: pictures are taken from mpv on time but not
    /// drawn, and those that no other picture needs are not decoded. It is back at once.
    void setHidden(bool hidden);

    double position() const { return seekWhenLoaded >= 0 ? seekWhenLoaded : playbackTime; }
    /// The picture of the video opened last has not started to move yet.
    bool opening() const { return starting; }
    /// When each step of the last opening was done.
    struct OpeningSteps {
        brls::Time asked = 0, loaded = 0, decoded = 0, ready = 0, moved = 0;
        double buffer = 0;  // when the picture moved
    };
    const OpeningSteps& openingSteps() const { return steps; }
    /// Where to go on when the same video is opened again: while it is still opening, the
    /// place it was asked to start from.
    double resumePosition() const {
        if (seekWhenLoaded >= 0) return seekWhenLoaded;
        return playbackTime > 0 || opened ? playbackTime : startAt;
    }
    double duration() const { return std::max(totalDuration, recorded); }
    /// How much of a growing recording there is by now, when that is more than mpv has seen.
    void setRecorded(double seconds) { recorded = seconds; }
    /// Seconds of downloaded video ahead of the playing moment.
    double bufferedAhead() const { return cacheAhead; }
    /// For the playback statistics: download speed (bytes/s) and frames dropped by the
    /// video output / by the decoder (the console not keeping up) since the file opened.
    int64_t downloadBytesPerSecond() const { return downloadSpeed; }
    int64_t droppedFrames() const { return framesDropped; }
    int64_t decoderDroppedFrames() const { return decoderDropped; }
    /// Frames the player drew on screen since the last call (log stats: a player covered
    /// by another screen, such as the keyboard, is not drawn and mpv counts its frames as
    /// dropped).
    uint32_t takeDrawnFrames() { return drawnFrames.exchange(0); }
    /// When the video was drawn again after a time not drawn (covered by the keyboard),
    /// getCPUTimeUsec() time; 0 never.
    int64_t uncoveredAt() const;
    State state() const { return currentState; }
    std::string lastError() const { return errorText; }

    /// Draws the current frame to the whole window. Call from a view's draw().
    void draw(float alpha);

    std::function<void(State)> onStateChanged;
    /// The app was away from the screen for over 10 s: the console slept, or the HOME menu.
    std::function<void()> onBackAfterLong;

private:
    void recoverAudio();
    void drainNoise();
    void updateNoise();
    /// Plays the noise while no stream plays (null: the noise goes through `mpv`).
    mpv_handle* noise = nullptr;
    bool noiseApart = false;       // wanted: the noise comes from `noise`
    bool noiseMoving = false;      // a worker opens or closes `noise`
    /// The player whose sound is heard: the filters and the volume go to it.
    mpv_handle* heard() const { return noise ? noise : mpv; }
    int audioRetries = 0;    // tries to open the sound for this stream
    int fileGeneration = 0;  // counts opened streams
    bool audioRetryPending = false;  // a retry is waiting for its pause
    MpvPlayer() = default;
    static void onWakeup(void* self);
    static void onRenderUpdate(void* self);
    void processEvents();
    void noticeDrops();
    int64_t dropsCounted = 0, dropsLast = 0;  // frames dropped when the second began, and last told
    brls::Time dropsFrom = 0, dropsSaid = 0;
    std::deque<std::pair<brls::Time, double>> lowBuffer;  // s of video ahead in the last 3 s
    void setState(State state);

    mpv_handle* mpv = nullptr;
    mpv_render_context* render = nullptr;
    State currentState = State::Idle;
    std::unique_ptr<perf::Boost> openingBoost;  // from load() to the first picture
    bool opened = false;                        // the current file has played already
    bool isPaused = false;
    std::atomic<bool> liveFile{false};  // the file playing is a live stream
    bool stopped = true;
    double playbackTime = 0;
    double startAt = 0;  // the start asked for by the last load()
    bool fileLoaded = false;      // mpv loses a seek asked for before this
    double seekWhenLoaded = -1;   // so it waits here, and is the position meanwhile
    double totalDuration = 0;
    double recorded = 0;
    double cacheAhead = 0;
    int64_t downloadSpeed = 0;
    std::atomic<uint32_t> drawnFrames{0};
    std::atomic<int64_t> framesDropped{0}, decoderDropped{0};  // also read by the log's stats thread
    int currentVolume = 100;
    bool isMuted = false;
    bool pinkNoiseOn = false;
    bool tuning = false;
    std::set<int> keptBands;  // bands in the list while tuning
    bool limiterOn = false;   // the volume over 100 % goes through the limiter's gain
    double audioGain = 1.0;   // that gain, as last sent
    struct AudioFilter {
        std::string label, name;
        std::vector<std::pair<std::string, std::string>> options;
    };
    std::vector<AudioFilter> audioFilters();
    double limiterGain() const;
    std::string wantedAf, appliedAf, appliedShape;   // mpv's filter list: wanted, set, its parts
    std::map<std::string, std::string> appliedValues;  // "label/option" -> value last sent
    // Read by the log's stats thread too.
    std::atomic<double> currentSpeed{1.0};
    std::atomic<bool> catchesUp{false};
    std::atomic<brls::Time> speedChanged{0};  // of this recording, by the viewer
    void thinOut();
    void thinNormal();
    void noticeFps(double told);
    void chooseFrames(const std::string& filter, bool sparing);
    void skipUnneeded();
    void passFrame();
    std::string thinFilter;    // mpv's video filters as last set
    bool decodesLess = false;
    std::atomic<bool> hidden{false};  // also read by mpv's thread
    std::atomic<bool> passAsked{false};
    bool skipsUnneeded = false;  // as last told to mpv: decodesLess or hidden
    void watchSpeed();
    void noticeLag(double lag);
    void speedReport();
    double pictureLag = 0;
    bool lagAsked = false;  // the answer is on its way
    brls::Time lagAskedAt = 0, lagJumpedAt = 0;
    struct SpeedReport {
        brls::Time from = 0;
        int64_t dropped = 0;
    };
    SpeedReport report;
    uint32_t drawnAtSpeed = 0;
    OpeningSteps steps;
    std::atomic<double> containerFps{0};
    bool starting = false;     // opened, the picture has not moved yet
    double startedFrom = -1;   // where it stands meanwhile
    void noticeStart();
    void setCacheWait(double seconds);
    std::string errorText;
    int defaultFramebuffer = 0;
};

/// A view that shows the video behind everything placed after it.
class VideoView : public brls::Box {
public:
    VideoView();
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;
};

}  // namespace twns
