#include "player/mpv_player.hpp"

#include "core/settings.hpp"
#include "core/sysstats.hpp"
#include "core/tasks.hpp"
#include "player/low_latency.hpp"
#include "twitch/demo.hpp"

#include <borealis/core/gpu_timer.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <chrono>
#include <atomic>
#include <clocale>
#include <ctime>
#include <utility>
#include <cstdio>

#ifdef __SWITCH__
#include <switch.h>
#endif
#ifdef __SDL2__
#include <SDL2/SDL.h>
#else
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif
#include <glad/glad.h>

#ifdef __SWITCH__
// Ours, in the console's FFmpeg (scripts/switch/ffmpeg-libnx/decoder-clock.patch).
extern "C" void av_nvtegra_keep_fast(int on);
extern "C" unsigned av_nvtegra_load(unsigned* copies, unsigned* copyUs);
#endif

namespace twns {

namespace {

void* getProcAddress(void*, const char* name) {
#ifdef __SDL2__
    return SDL_GL_GetProcAddress(name);
#else
    return reinterpret_cast<void*>(glfwGetProcAddress(name));
#endif
}

}  // namespace

MpvPlayer& MpvPlayer::instance() {
    static MpvPlayer player;
    return player;
}

void MpvPlayer::init() {
    if (mpv) return;
    std::setlocale(LC_NUMERIC, "C");
    mpv = mpv_create();
    if (!mpv) brls::fatal("mpv_create failed");

    auto& s = Settings::instance();
    mpv_set_option_string(mpv, "config", "no");
    mpv_set_option_string(mpv, "ytdl", "no");
    mpv_set_option_string(mpv, "osd-level", "0");
    mpv_set_option_string(mpv, "vo", "libmpv");
    mpv_set_option_string(mpv, "keep-open", "yes");
    mpv_set_option_string(mpv, "idle", "yes");
    mpv_set_option_string(mpv, "save-position-on-quit", "no");
    mpv_set_option_string(mpv, "audio-channels", "stereo");
    // The sound output closes with each stream, so the next one never opens a
    // second output while the old one still holds the device.
    mpv_set_option_string(mpv, "gapless-audio", "no");
    mpv_set_option_string(mpv, "hwdec", s.get<bool>(key::HWDEC, true) ? "auto" : "no");
    mpv_set_option_string(mpv, "demuxer-max-bytes", "32MiB");
    mpv_set_option_string(mpv, "demuxer-max-back-bytes", "8MiB");
    mpv_set_option_string(mpv, "user-agent", "Mozilla/5.0 (Nintendo Switch; TWNS/" TWNS_VERSION ")");
    mpv_set_option_string(mpv, "referrer", "https://player.twitch.tv");
    mpv_set_option_string(mpv, "http-header-fields", "Origin: https://player.twitch.tv");
    mpv_set_option_string(mpv, "network-timeout", "15");
#ifdef __SWITCH__
    // Direct rendering off: safer with the hardware decoder across Twitch stream changes.
    mpv_set_option_string(mpv, "vd-lavc-dr", "no");
    mpv_set_option_string(mpv, "vd-lavc-threads", "3");
    mpv_set_option_string(mpv, "opengl-glfinish", "yes");
    mpv_set_option_string(mpv, "tls-verify", "no");
#endif
    currentVolume = std::clamp(s.get<int>(key::VOLUME, 140), 100, 150);
    mpv_set_option_string(mpv, "volume-max", "150");

    if (mpv_initialize(mpv) < 0) brls::fatal("mpv_initialize failed");
    applyAudioFilters();  // also sets the volume

    mpv_request_log_messages(mpv, "warn");
    brls::Logger::info("mpv {} ready", mpv_get_property_string(mpv, "mpv-version"));
    // After the console slept, the sound output failed ("Error writing audio
    // to device") and the picture froze. Away for over 10 s: open the sound output anew.
    brls::Application::getWindowFocusChangedEvent()->subscribe([this](bool focused) {
        static int64_t leftAt = 0;
        int64_t now = (int64_t)std::time(nullptr) * 1000000LL;  // wall clock: runs on in sleep
        if (!focused) {
            leftAt = now;
        } else if (leftAt && now - leftAt > 10000000LL && mpv) {
            brls::Logger::info("audio: back after {} s away, reopening the sound output", (now - leftAt) / 1000000);
            const char* cmd[] = {"ao-reload", nullptr};
            mpv_command_async(heard(), 0, cmd);
            leftAt = 0;
            if (onBackAfterLong) onBackAfterLong();
        }
    });
    mpv_observe_property(mpv, 1, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, 2, "playback-time", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, 3, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, 4, "core-idle", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, 5, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, 6, "demuxer-cache-duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, 7, "cache-speed", MPV_FORMAT_INT64);
    mpv_observe_property(mpv, 8, "frame-drop-count", MPV_FORMAT_INT64);
    mpv_observe_property(mpv, 9, "decoder-frame-drop-count", MPV_FORMAT_INT64);
    mpv_observe_property(mpv, 10, "container-fps", MPV_FORMAT_DOUBLE);

    mpv_opengl_init_params glInit{getProcAddress, nullptr};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (mpv_render_context_create(&render, mpv, params) < 0) brls::fatal("mpv render context failed");

    mpv_set_wakeup_callback(mpv, onWakeup, this);
    mpv_render_context_set_update_callback(render, onRenderUpdate, this);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &defaultFramebuffer);

    brls::Application::getExitEvent()->subscribe([this]() { shutdown(); });
}

void MpvPlayer::shutdown() {
#ifdef __SWITCH__
    // Quitting: mpv's core may be stuck on the network and would block forever;
    // the process is about to end and the system frees everything.
    return;
#endif
    if (noise) {
        mpv_terminate_destroy(noise);
        noise = nullptr;
    }
    if (render) {
        mpv_render_context_free(render);
        render = nullptr;
    }
    if (mpv) {
        mpv_terminate_destroy(mpv);
        mpv = nullptr;
    }
}

void MpvPlayer::onWakeup(void* self) {
    // The player's events (the time moves every frame) do not redraw the
    // interface by themselves; what they change on screen asks for a frame.
    brls::syncQuiet([self]() { static_cast<MpvPlayer*>(self)->processEvents(); });
}

// When the video was last put on screen (µs). The screen redraws at least every second,
// so a video that is on screen is drawn at least that often.
static std::atomic<brls::Time> lastShownUs{0};
static std::atomic<brls::Time> uncoveredUs{0};

int64_t MpvPlayer::uncoveredAt() const { return uncoveredUs.load(); }

void MpvPlayer::onRenderUpdate(void* self) {
    // A new video frame (from mpv's thread): redraw the screen for it, unless the video
    // is covered (e.g. by the keyboard): then it keeps playing but is not drawn, and
    // shows again at once when uncovered.
    auto& p = *static_cast<MpvPlayer*>(self);
    if (p.hidden) {  // left untaken, each picture would hold mpv for 0.2 s and count as lost
        if (!p.passAsked.exchange(true)) brls::syncQuiet([&p]() { p.passFrame(); });
        return;
    }
    if (brls::getCPUTimeUsec() - lastShownUs.load() < 1500000) brls::Application::requestVideoFrame();
}

static void setAsync(mpv_handle* mpv, const char* name, const char* value);

void MpvPlayer::setState(State state) {
    if (state == currentState) return;
    brls::Application::requestFrame();  // what the screen shows follows the state
    static const char* names[] = {"idle", "loading", "playing", "paused", "ended", "error"};
    brls::Logger::info("player: {}", names[(int)state]);
    currentState = state;
    // Sped up only while a stream opens, from load() to its first picture. Seeking
    // and rebuffering go without: the picture is being drawn then, and the mode slows the
    // graphics down.
    if (state == State::Playing) opened = true;
    if (state != State::Loading) openingBoost.reset();
    perf::setVideoPlaying(state == State::Playing || (state == State::Loading && opened));
    updateNoise();
    if (onStateChanged) onStateChanged(state);
}

// After one stream the next could not open the sound: mpv's audio thread
// did not start, the console was out of threads (fixed in the FFmpeg patch). Should it
// happen again, mpv is asked to open the sound again, a few times with growing pauses.
namespace {
constexpr int AUDIO_RETRIES = 4;
constexpr int AUDIO_RETRY_MS = 700;  // times the try number
}  // namespace

void MpvPlayer::recoverAudio() {
    if (!mpv || audioRetries >= AUDIO_RETRIES) {
        if (mpv && audioRetries == AUDIO_RETRIES) {
            brls::Logger::error("audio: sound output still does not open after {} tries", AUDIO_RETRIES);
            audioRetries++;
        }
        return;
    }
    if (audioRetryPending) return;  // one failure may be logged more than once
    int attempt = ++audioRetries;
    audioRetryPending = true;
#ifdef __SWITCH__
    audrenExit();  // a session mpv's output may have left open (safe when none is)
#endif
    sysstats::Memory mem = sysstats::memory();
    brls::Logger::warning("audio: sound output did not open (heap {} MB, threads {} of {}), try {} of {} in {} ms",
                          mem.heapUsed >> 20, mem.threads, mem.threadLimit, attempt, AUDIO_RETRIES,
                          attempt * AUDIO_RETRY_MS);
    int file = fileGeneration;
    brls::delay(attempt * AUDIO_RETRY_MS, [this, file]() {
        audioRetryPending = false;
        if (!mpv || file != fileGeneration || noiseApart) return;  // another stream opened meanwhile
        // Without a sound output "ao-reload" does nothing: choose the audio track again,
        // which builds the sound chain and its output anew.
        const char* off[] = {"set", "aid", "no", nullptr};
        const char* on[] = {"set", "aid", "auto", nullptr};
        mpv_command_async(mpv, 0, off);
        mpv_command_async(mpv, 0, on);
    });
}

static constexpr uint64_t ASKED_AVSYNC = 569, ASKED_LAG = 609, ASKED_FPS = 644;

static void forgetOld(std::deque<std::pair<brls::Time, double>>& values) {
    constexpr brls::Time KEPT = 3000000;
    while (!values.empty() && brls::getCPUTimeUsec() - values.front().first > KEPT) values.pop_front();
}

// Many frames dropped at once while the drawing goes on evenly. Whether the video
// ran out just before is what the log has to tell.
void MpvPlayer::noticeDrops() {
    constexpr int64_t MANY = 30;
    constexpr brls::Time SECOND = 1000000, SAY_AGAIN = 5000000;
    const brls::Time now = brls::getCPUTimeUsec();
    if (spedUp()) dropsLast = framesDropped, dropsFrom = 0;  // speedReport() tells of these
    if (framesDropped < dropsCounted || now - dropsFrom > SECOND) {
        dropsFrom = now;
        dropsCounted = std::min<int64_t>(dropsLast, framesDropped);
    }
    dropsLast = framesDropped;
    if (framesDropped - dropsCounted <= MANY || now - dropsSaid < SAY_AGAIN) return;
    dropsSaid = now;
    forgetOld(lowBuffer);
    double low = cacheAhead;
    for (auto& [at, seconds] : lowBuffer) low = std::min(low, seconds);
    brls::Logger::info("player: {} frames dropped at once: buffer {:.2f} s, least in 3 s {:.2f} s, download {} KB/s, speed {:.2f}, drawn {} in this second",
                       framesDropped - dropsCounted, cacheAhead, low, (long long)(downloadSpeed / 1024), speed(), drawnFrames.load());
    mpv_get_property_async(mpv, ASKED_AVSYNC, "avsync", MPV_FORMAT_DOUBLE);
}

void MpvPlayer::processEvents() {
    if (!mpv) return;
    drainNoise();
    watchSpeed();
    while (true) {
        mpv_event* event = mpv_wait_event(mpv, 0);
        if (event->event_id == MPV_EVENT_NONE) break;
        switch (event->event_id) {
            case MPV_EVENT_LOG_MESSAGE: {
                auto* msg = static_cast<mpv_event_log_message*>(event->data);
                std::string text = msg->text ? msg->text : "";
                // Every fMP4 piece starts with its header again: a line per piece.
                if (text.find("Found duplicated MOOV Atom") != std::string::npos) break;
                // Never write stream tokens into the log.
                auto q = text.find('?');
                if (q != std::string::npos) text = text.substr(0, q) + "?…\n";
                if (!text.empty() && text.back() == '\n') text.pop_back();
                brls::Logger::warning("mpv[{}] {}: {}", msg->level, msg->prefix, text);
                if (std::string(msg->prefix) == "ao" && text.find("Failed to initialize audio driver") != std::string::npos)
                    recoverAudio();
                break;
            }
            case MPV_EVENT_START_FILE:
                audioRetries = 0;  // the tries count for every opened stream
                audioRetryPending = false;
                fileGeneration++;
                fileLoaded = false;
                setState(State::Loading);
                break;
            case MPV_EVENT_FILE_LOADED:
                if (starting && !steps.loaded) steps.loaded = brls::getCPUTimeUsec();
                fileLoaded = true;
                if (seekWhenLoaded >= 0) {
                    playbackTime = std::exchange(seekWhenLoaded, -1);
                    seekTo(playbackTime);
                }
                break;
            case MPV_EVENT_VIDEO_RECONFIG:  // the first picture came out of the decoder
                if (starting && steps.loaded && !steps.decoded) steps.decoded = brls::getCPUTimeUsec();
                // mpv tells nothing when the new video has the rate of the one before.
                mpv_get_property_async(mpv, ASKED_FPS, "container-fps", MPV_FORMAT_DOUBLE);
                break;
            case MPV_EVENT_PLAYBACK_RESTART:
                if (starting && !steps.ready) steps.ready = brls::getCPUTimeUsec();
                setState(isPaused ? State::Paused : State::Playing);
                break;
            case MPV_EVENT_END_FILE: {
                auto* end = static_cast<mpv_event_end_file*>(event->data);
                if (end->reason == MPV_END_FILE_REASON_ERROR) {
                    errorText = mpv_error_string(end->error);
                    brls::Logger::error("playback failed: {}", errorText);
                    setState(State::Error);
                } else if (end->reason == MPV_END_FILE_REASON_EOF) {
                    setState(State::Ended);
                }
                break;
            }
            case MPV_EVENT_GET_PROPERTY_REPLY: {
                auto* prop = static_cast<mpv_event_property*>(event->data);
                if (event->reply_userdata == ASKED_LAG) lagAsked = false;
                if (event->error < 0 || !prop->data) break;
                if (event->reply_userdata == ASKED_LAG) noticeLag(*static_cast<double*>(prop->data));
                if (event->reply_userdata == ASKED_FPS) noticeFps(*static_cast<double*>(prop->data));
                if (event->reply_userdata != ASKED_AVSYNC) break;
                brls::Logger::info("player: the picture is {:+.2f} s from the sound", -*static_cast<double*>(prop->data));
                break;
            }
            case MPV_EVENT_PROPERTY_CHANGE: {
                auto* prop = static_cast<mpv_event_property*>(event->data);
                if (!prop->data) break;
                std::string name = prop->name;
                if (name == "pause") {
                    isPaused = *static_cast<int*>(prop->data);
                    if (currentState == State::Playing || currentState == State::Paused)
                        setState(isPaused ? State::Paused : State::Playing);
                } else if (name == "playback-time") {
                    playbackTime = *static_cast<double*>(prop->data);
                    noticeStart();
                } else if (name == "cache-speed") {
                    downloadSpeed = *static_cast<int64_t*>(prop->data);
                } else if (name == "frame-drop-count") {
                    framesDropped = *static_cast<int64_t*>(prop->data);
                    noticeDrops();
                } else if (name == "decoder-frame-drop-count") {
                    decoderDropped = *static_cast<int64_t*>(prop->data);
                } else if (name == "container-fps") {
                    noticeFps(*static_cast<double*>(prop->data));
                } else if (name == "demuxer-cache-duration") {
                    cacheAhead = *static_cast<double*>(prop->data);
                    lowBuffer.emplace_back(brls::getCPUTimeUsec(), cacheAhead);
                    forgetOld(lowBuffer);
                } else if (name == "duration") {
                    totalDuration = *static_cast<double*>(prop->data);
                } else if (name == "core-idle") {
                    bool idle = *static_cast<int*>(prop->data);
                    if (!idle && !stopped && currentState == State::Loading) setState(State::Playing);
                    if (idle && !isPaused && currentState == State::Playing) {
                        // Waiting for data while watching: how much was left.
                        brls::Logger::info("player: waiting for data (buffer {:.1f} s, download {} KB/s, speed {:.2f})",
                                           cacheAhead, (long long)(downloadSpeed / 1024), speed());
                        setState(State::Loading);
                    }
                } else if (name == "eof-reached") {
                    if (*static_cast<int*>(prop->data)) setState(State::Ended);
                }
                break;
            }
            default:
                break;
        }
    }
}

// Property changes while playing never wait for mpv: its core can be stuck closing a
// stream on a dead connection, and a waiting call would freeze the screen (the
// console hung on leaving the player). Requests still run in the order made.
static void setAsync(mpv_handle* mpv, const char* name, const char* value) {
    mpv_set_property_async(mpv, 0, name, MPV_FORMAT_STRING, &value);
}
static void setAsync(mpv_handle* mpv, const char* name, const std::string& value) { setAsync(mpv, name, value.c_str()); }

// After a rebuffer this much video is gathered (mpv's own default).
static constexpr double REBUFFER_WAIT = 1.0;

// So much video is gathered before playback starts or goes on.
void MpvPlayer::setCacheWait(double seconds) {
    char wait[16];
    std::snprintf(wait, sizeof wait, "%.2f", seconds);
    setAsync(mpv, "cache-pause-wait", wait);
}

// The picture moves for the first time. «Playing» comes earlier, with the first picture
// ready, while mpv still gathers video. From here on the wait is that of a rebuffer.
void MpvPlayer::noticeStart() {
    if (!starting || currentState != State::Playing) return;
    constexpr double MOVED = 0.02;
    if (startedFrom < 0) startedFrom = playbackTime;
    if (playbackTime < startedFrom + MOVED) return;
    starting = false;
    steps.moved = brls::getCPUTimeUsec();
    steps.buffer = cacheAhead;
    setAsync(mpv, "cache-pause-initial", "no");
    setCacheWait(REBUFFER_WAIT);
    // Where the time of an opening goes.
    auto ms = [this](brls::Time at) { return at ? std::to_string((at - steps.asked) / 1000) : std::string("?"); };
    brls::Logger::info("player: the picture moves (buffer {:.1f} s); ms from the start: file open {}, first picture decoded {}, ready {}, moves {}",
                       cacheAhead, ms(steps.loaded), ms(steps.decoded), ms(steps.ready), ms(steps.moved));
}

// How far ahead a video is loaded; both limits are lifted, demuxer-max-bytes is the one that holds.
static constexpr const char* CACHE_SECS = "3600000";  // mpv's default
static constexpr const char* READAHEAD = "6";

void MpvPlayer::load(const std::string& url, bool live, double startSeconds, const std::string& broadcast, bool growing) {
    init();
    stopped = false;
    playbackTime = 0;
    startAt = startSeconds;
    fileLoaded = false;
    seekWhenLoaded = -1;
    totalDuration = 0;
    recorded = 0;
    cacheAhead = 0;
    errorText.clear();
    // Values sent to the running filters while idle reached nothing: the new file
    // starts with the list as it is now.
    if (wantedAf != appliedAf) {
        setAsync(mpv, "af", wantedAf);
        appliedAf = wantedAf;
    }
    // Hardware decoding follows the setting from the next video on.
    setAsync(mpv, "hwdec", Settings::instance().get<bool>(key::HWDEC, true) ? "auto" : "no");
    liveFile = live;
    // Every video, not only live ones: a paused broadcast left its zeros here, and the
    // recordings after it played with nothing in reserve.
    setAsync(mpv, "cache", "yes");
    setAsync(mpv, "demuxer-readahead-secs", READAHEAD);
    setAsync(mpv, "cache-secs", CACHE_SECS);
    // Low latency starts on the piece being recorded, which may have begun this very moment:
    // not before 1.2 s of its life, so that a late byte does not stop the picture.
    // Its first bytes come when it is ~0.75 s old, already with ~0.3 s of video, and more at
    // the speed of the broadcast, so at 1.2 s there are ~0.75 s. An older piece has that at once.
    constexpr double FIRST_WAIT = 0.75;
    bool lowLatencyLive = live && Settings::instance().get<bool>(key::LOW_LATENCY, true);
    double firstWait = lowLatencyLive ? FIRST_WAIT : REBUFFER_WAIT;
    setAsync(mpv, "cache-pause-initial", lowLatencyLive ? "yes" : "no");
    setCacheWait(firstWait);
    starting = true;
    startedFrom = -1;
    steps = {};
    steps.asked = brls::getCPUTimeUsec();
    // A local playlist (rewind recording) lists pieces on the web; ffmpeg only lets a
    // file playlist open files unless told otherwise.
    // Live goes through the local playlist server (whole pieces; with «Низька
    // затримка» also the pieces still being made). Rewind playlists are local files.
    std::string source = url;
    bool lowLatency = false;
    if (live && url.rfind("http", 0) == 0) {
        bool wanted = Settings::instance().get<bool>(key::LOW_LATENCY, true);
        int fromEnd = wanted ? 2 : std::clamp(Settings::instance().get<int>(key::LIVE_DELAY, 2), 1, 5);
        std::string local = low_latency::wrap(url, broadcast, wanted, fromEnd);
        if (!local.empty()) {
            source = local;
            lowLatency = wanted;
        }
    }
    bool localPlaylist = url.find("://") == std::string::npos && url.size() > 5 && url.compare(url.size() - 5, 5, ".m3u8") == 0;
    // Live: start this many pieces (~2 s each) behind the live edge (setting «Затримка
    // ефіру», 2 by default: about the Twitch website's normal delay). With «Низька
    // затримка» the playlist comes through the local server with the pieces still being
    // made (see low_latency.hpp), and playback starts on the first of those.
    std::string lavf;
    if (localPlaylist) lavf = "protocol_whitelist=[file,http,https,tls,tcp,crypto,data,httpproxy]";
    else if (growing) lavf = "live_start_index=0";  // from its beginning, though it has no end yet
    else if (live)
        lavf = "live_start_index=-" + std::to_string(lowLatency ? 2 : std::clamp(Settings::instance().get<int>(key::LIVE_DELAY, 2), 1, 5));
    // A refused connection must not cost a recording ten seconds of video. A live
    // piece is asked for again by the local server.
    const bool isHls = live || growing || localPlaylist || url.find(".m3u8") != std::string::npos;
    if (isHls && !live) lavf += std::string(lavf.empty() ? "" : ",") + "seg_max_retry=5";
    setAsync(mpv, "demuxer-lavf-o", lavf);
    // When the list of pieces fails to open as HLS, mpv's own demuxers took it for
    // a playlist and opened every piece as a file of its own: a new error each, and a recording
    // ten seconds long.
    setAsync(mpv, "demuxer", isHls ? "lavf" : "");
    currentSpeed = 1.0;
    catchesUp = false;
    speedChanged = 0;
    setAsync(mpv, "speed", "1");
    containerFps = 0;  // of the video before
    thinOut();
    std::string options = startSeconds > 0 ? "start=" + std::to_string(static_cast<long>(startSeconds)) : "";
    const char* cmd[] = {"loadfile", source.c_str(), "replace", options.empty() ? nullptr : options.c_str(), nullptr};
    if (options.empty()) cmd[3] = nullptr;
    mpv_command_async(mpv, 0, cmd);
    // After `loadfile`, not before it. A stream that broke off is held at its last
    // frame by keep-open, which pauses again as soon as «pause» is lifted from that file.
    setAsync(mpv, "pause", "no");
    opened = false;
    perf::setVideoPlaying(false);
    if (!openingBoost) openingBoost = std::make_unique<perf::Boost>("opening a stream");
    setState(State::Loading);
}

void MpvPlayer::stop() {
    if (!mpv) return;
    stopped = true;
    const char* cmd[] = {"stop", nullptr};
    mpv_command_async(mpv, 0, cmd);
    setSideMargins(0, 0);
    setAlignBottom(false);
    setHidden(false);
    setState(State::Idle);
}

void MpvPlayer::togglePause() { setPaused(!isPaused); }

void MpvPlayer::setPaused(bool paused) {
    if (!mpv) return;
    setAsync(mpv, "pause", paused ? "yes" : "no");
    // Live: play after a pause opens the stream again at its edge, so a paused stream
    // stops loading (it filled ~70 s of buffer for nothing).
    if (liveFile) {
        setAsync(mpv, "cache-secs", paused ? "0" : CACHE_SECS);
        setAsync(mpv, "demuxer-readahead-secs", paused ? "0" : READAHEAD);
    }
}

void MpvPlayer::seekRelative(double seconds) {
    if (!mpv) return;
    if (!fileLoaded) return seekTo(std::max(0.0, resumePosition() + seconds));
    std::string value = std::to_string(seconds);
    const char* cmd[] = {"seek", value.c_str(), "relative", nullptr};
    mpv_command_async(mpv, 0, cmd);
}

void MpvPlayer::seekTo(double seconds) {
    if (!mpv) return;
    if (!fileLoaded) {
        seekWhenLoaded = seconds;
        return;
    }
    std::string value = std::to_string(seconds);
    const char* cmd[] = {"seek", value.c_str(), "absolute", nullptr};
    mpv_command_async(mpv, 0, cmd);
}

void MpvPlayer::setSpeed(double speed, bool catchUp) {
    catchesUp = catchUp;
    if (!mpv || speed == currentSpeed) return;
    const bool slower = speed < currentSpeed;
    currentSpeed = speed;
    char text[16];
    std::snprintf(text, sizeof text, "%.2f", speed);
    setAsync(mpv, "speed", text);
    if (!liveFile) {
        speedChanged = brls::getCPUTimeUsec();
        report = {};
    }
    thinOut();
    // Up to 0.7 s of sound made at the old speed is still to be heard. The picture kept
    // up with it at the new one, and dropped 30 frames and more. From this very place again: the
    // old sound goes.
    if (slower && !liveFile) {
        const char* cmd[] = {"seek", "0", "relative+exact", nullptr};
        mpv_command_async(mpv, 0, cmd);
    }
}

// A recording played faster has more pictures a second than the screen shows.
// Left to itself mpv decodes all of them and throws out those already late, so the rest
// come unevenly, and over ~150 a second (the console's decoder) the picture falls behind
// the sound. So as many as the screen shows are chosen at even steps, and at the highest
// speeds the pictures that no other needs are not decoded. At 4× those left are 2 to 5 pictures
// of the source apart; every second refresh of the screen shows them more evenly.
// At the usual speed too, for a stream that sends 120 pictures a second. There every
// second one goes by its number: by their times (8, 8 and 9 ms apart) «fps» left every first,
// second and third. While a live stream catches up that filter stays the same.
void MpvPlayer::thinOut() {
    constexpr double SCREEN = MpvPlayer::SCREEN_FPS, ROUNDING = 1, DECODER = 130, HALF_SCREEN_FROM = 4;
    if (!spedUp()) return thinNormal();
    const double needed = containerFps * currentSpeed;
    // The point whatever the locale: this text is mpv's.
    const bool sparing = needed > DECODER;
    const double shown = sparing && currentSpeed >= HALF_SCREEN_FROM ? SCREEN / 2 : SCREEN;
    const std::string filter = needed > SCREEN + ROUNDING ? fmt::format("fps={:.4f}", shown / currentSpeed.load()) : "";
    chooseFrames(filter, sparing);
}

void MpvPlayer::noticeFps(double told) {
    if (std::fabs(told - containerFps) > 0.5) brls::Logger::info("video: {:.2f} pictures a second", told);
    containerFps = told;
    thinOut();
}

void MpvPlayer::thinNormal() {
    constexpr double SCREEN = SCREEN_FPS, ROUNDING = 1, EVEN = 0.02;
    const double slowed = std::min(1.0, currentSpeed.load()), needed = containerFps * slowed;
    if (needed <= SCREEN + ROUNDING) return chooseFrames("", false);
    const double times = needed / SCREEN, whole = std::round(times);
    if (std::fabs(times - whole) < EVEN * whole) chooseFrames(fmt::format("framestep={}", (int)whole), false);
    else chooseFrames(fmt::format("fps={:.4f}", SCREEN / slowed), false);
}

void MpvPlayer::skipUnneeded() {
    const bool skip = decodesLess || hidden;
    if (!mpv || skip == skipsUnneeded) return;
    skipsUnneeded = skip;
    setAsync(mpv, "vd-skip-nonref", skip ? "yes" : "no");  // ours (skip-nonref.patch)
}

void MpvPlayer::setHidden(bool on) {
    if (on == hidden) return;
    hidden = on;
    skipUnneeded();
    brls::Logger::info("player: the picture is {}", on ? "hidden" : "shown again");
    brls::Application::requestFrame();
}

// A hidden picture goes by: mpv's clock runs as if it had been drawn.
void MpvPlayer::passFrame() {
    passAsked = false;
    if (!render || stopped || !hidden) return;
    int skip = 1, block = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SKIP_RENDERING, &skip},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context_render(render, params);
    mpv_render_context_report_swap(render);
}

void MpvPlayer::chooseFrames(const std::string& filter, bool sparing) {
    if (filter == thinFilter && sparing == decodesLess) return;
    if (filter != thinFilter) setAsync(mpv, "vf", filter);
#ifdef __SWITCH__
    if (sparing != decodesLess) av_nvtegra_keep_fast(sparing);
#endif
    thinFilter = filter;
    decodesLess = sparing;
    skipUnneeded();
    brls::Logger::info("speed: {:.2f} of {:.0f} pictures/s, chosen: {}, decoding {}", speed(), containerFps.load(),
                       filter.empty() ? "all" : filter, sparing ? "only those needed" : "all");
}

namespace {
constexpr brls::Time LAG_EVERY = 500000;     // how often the lag is asked for
constexpr brls::Time LAG_AFTER = 5000000;    // and for so long after the return to 1×
constexpr brls::Time LAG_SETTLES = 1000000;  // changing the speed takes a moment itself
constexpr brls::Time LAG_JUMP_EVERY = 5000000;
constexpr double LAG_FAST = 1.0, LAG_NORMAL = 0.3;  // s of the recording, more is a jump
constexpr brls::Time REPORT_EVERY = 5000000;
}  // namespace

// While a recording plays at another speed, and just after.
void MpvPlayer::watchSpeed() {
    if (liveFile || !speedChanged || currentState != State::Playing) return;
    const brls::Time now = brls::getCPUTimeUsec();
    if (currentSpeed == 1.0 && now - speedChanged > LAG_AFTER) return;
    if (!lagAsked && now - lagAskedAt > LAG_EVERY && now - speedChanged > LAG_SETTLES) {
        lagAskedAt = now;
        lagAsked = mpv_get_property_async(mpv, ASKED_LAG, "avsync", MPV_FORMAT_DOUBLE) >= 0;
    }
    if (currentSpeed != 1.0) speedReport();
}

// The picture is `lag` behind the sound. It would come back decoding everything between,
// for seconds, showing next to nothing: jump to where the sound is instead.
void MpvPlayer::noticeLag(double lag) {
    pictureLag = lag;
    const brls::Time now = brls::getCPUTimeUsec();
    if (liveFile || !speedChanged || currentState != State::Playing || now - speedChanged < LAG_SETTLES) return;
    if (lag < (currentSpeed == 1.0 ? LAG_NORMAL : LAG_FAST) || now - lagJumpedAt < LAG_JUMP_EVERY) return;
    lagJumpedAt = now;
    brls::Logger::info("speed: the picture is {:.2f} s behind the sound at {:.2f}, jumping to the sound", lag, speed());
    const std::string by = fmt::format("{:.3f}", lag);
    const char* cmd[] = {"seek", by.c_str(), "relative+exact", nullptr};
    mpv_command_async(mpv, 0, cmd);
}

// One line every 5 s of how the speed goes.
void MpvPlayer::speedReport() {
    const brls::Time now = brls::getCPUTimeUsec();
    if (!report.from) {
        report = {now, framesDropped};
        drawnAtSpeed = 0;
#ifdef __SWITCH__
        unsigned copies, copyUs;
        av_nvtegra_load(&copies, &copyUs);
#endif
        return;
    }
    if (now - report.from < REPORT_EVERY) return;
    const double seconds = (now - report.from) / 1e6;
    std::string decoder;
#ifdef __SWITCH__
    unsigned copies = 0, copyUs = 0;
    const unsigned clock = av_nvtegra_load(&copies, &copyUs);
    decoder = fmt::format(", decoded {:.0f}/s, decoder {} MHz, copying {:.1f} ms a picture", copies / seconds, clock / 1000000,
                          copies ? copyUs / 1000.0 / copies : 0.0);
#endif
    brls::Logger::info("speed: {:.2f}: drawn {:.0f}/s, dropped late {:.0f}/s, picture {:+.2f} s behind the sound{}, buffer {:.1f} s, download {} KB/s",
                       speed(), drawnAtSpeed / seconds, std::max<int64_t>(0, framesDropped - report.dropped) / seconds, pictureLag,
                       decoder, cacheAhead, (long long)(downloadSpeed / 1024));
    report = {now, framesDropped};
    drawnAtSpeed = 0;
}

// With the limiter on, mpv's own volume stops at 100 % and the rest is a gain in front
// of the limiter: mpv applies its volume after all filters, where nothing would catch
// the peaks (the crackle over 110 % at a low system volume). The gain follows
// mpv's own cubic volume curve, so 130 % is as loud either way (0.10.12 used
// 1.3 for 130 % instead of 2.2 and it hardly got louder).
void MpvPlayer::setVolume(int volume) {
    currentVolume = std::max(100, std::min(150, volume));  // 100–150 %
    if (!mpv) return;
    if (limiterOn && limiterGain() != audioGain) {
        applyAudioFilters();  // sets the volume too
        return;
    }
    setAsync(heard(), "volume", std::to_string(limiterOn ? std::min(100, currentVolume) : currentVolume));
}

void MpvPlayer::setMuted(bool muted) {
    isMuted = muted;
    if (mpv) setAsync(mpv, "mute", muted ? "yes" : "no");
    if (noise) setAsync(noise, "mute", muted ? "yes" : "no");
    brls::Logger::info("player: sound {}", muted ? "muted" : "on");
}

double MpvPlayer::limiterGain() const {
    double v = currentVolume / 100.0;
    return v > 1 ? v * v * v : 1.0;
}

const std::vector<int>& MpvPlayer::eqBands() {
    // Dense from 3 to 8 kHz, to find one ringing tone. The low end
    // evenly spaced in octaves from 200 Hz (650 Hz and 1.4 kHz sit on the speakers'
    // peaks), and 11 and 13 kHz. 100 Hz first, and 100 / 200 Hz are ordinary
    // bands, not a shelf (a shelf also lifted the deep bass the low cut takes away).
    static const std::vector<int> bands{100,  200,  300,  400,  500,  650,  800,   1000,  1400,  2000,  3000,
                                        4000, 5000, 6000, 7000, 8000, 10000, 11000, 12000, 13000, 16000};
    // The old lowest band (250 Hz) becomes the new one, once.
    static const bool moved = []() {
        auto& s = Settings::instance();
        int old = s.get<int>(eqKey(250), 0);
        if (old != 0 && !s.has(eqKey(200))) s.set(eqKey(200), old);
        return true;
    }();
    (void)moved;
    // 1.4 kHz is there for a peak of the console's own speakers.
    static const std::vector<int> elsewhere = []() {
        auto rest = bands;
        rest.erase(std::remove(rest.begin(), rest.end(), 1400), rest.end());
        return rest;
    }();
    return Settings::instance().ownSpeakers() ? bands : elsewhere;
}

// Each band as wide (in octaves) as the mean gap to its neighbours, a little narrower
// (0.9): two neighbours raised alike give a level shelf between them (within ~1 dB)
// instead of a hump, and one band barely touches the next.
static double eqWidth(size_t i) {
    const auto& b = MpvPlayer::eqBands();
    double sum = 0;
    int n = 0;
    if (i > 0) sum += std::log2((double)b[i] / b[i - 1]), n++;
    if (i + 1 < b.size()) sum += std::log2((double)b[i + 1] / b[i]), n++;
    return 0.9 * sum / n;
}

// RBJ cookbook biquads at 48 kHz (the formulas of ffmpeg's equalizer / lowshelf /
// highshelf / highpass): the response in dB at one frequency.
namespace {
constexpr double EQ_FS = 48000, EQ_PI = 3.14159265358979323846;

double biquadDb(double hz, double b0, double b1, double b2, double a0, double a1, double a2) {
    std::complex<double> z = std::polar(1.0, -2 * EQ_PI * hz / EQ_FS);  // z^-1
    return 20 * std::log10(std::abs((b0 + b1 * z + b2 * z * z) / (a0 + a1 * z + a2 * z * z)));
}

// Peaking band at f0, `octaves` wide, g dB.
double bellDb(double hz, double f0, double octaves, double g) {
    double A = std::pow(10.0, g / 40.0), w0 = 2 * EQ_PI * f0 / EQ_FS, cw = std::cos(w0), sw = std::sin(w0);
    double alpha = sw * std::sinh(std::log(2.0) / 2 * octaves * w0 / sw);
    return biquadDb(hz, 1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw, 1 - alpha / A);
}

// Shelf (slope 1) around f0: low (everything below) or high (everything above), g dB.
double shelfDb(double hz, double f0, double g, bool low) {
    double A = std::pow(10.0, g / 40.0), w0 = 2 * EQ_PI * f0 / EQ_FS, cw = std::cos(w0), sw = std::sin(w0);
    double alpha = sw / 2 * std::sqrt(2.0), sA = 2 * std::sqrt(A) * alpha;
    double sign = low ? 1 : -1;  // the two shelves differ only in these signs
    return biquadDb(hz, A * ((A + 1) - sign * (A - 1) * cw + sA), sign * 2 * A * ((A - 1) - sign * (A + 1) * cw),
                    A * ((A + 1) - sign * (A - 1) * cw - sA), (A + 1) + sign * (A - 1) * cw + sA,
                    -sign * 2 * ((A - 1) + sign * (A + 1) * cw), (A + 1) + sign * (A - 1) * cw - sA);
}

// Second-order high-pass at f0 (Q 0.707, as ffmpeg's highpass).
double highpassDb(double hz, double f0) {
    double w0 = 2 * EQ_PI * f0 / EQ_FS, cw = std::cos(w0), alpha = std::sin(w0) / (2 * 0.70710678);
    return biquadDb(hz, (1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}

constexpr int HPF_STAGES = 2;  // two in a row: 24 dB per octave below the frequency
}  // namespace

// The whole equalizer at one frequency (dB), for the single filter (the same
// shapes as the separate bands). The high-pass filter is part of the curve too.
static double eqCurveDb(double hz) {
    auto& s = Settings::instance();
    const auto& bands = MpvPlayer::eqBands();
    double total = 0;
    for (size_t i = 0; i < bands.size(); i++) {
        int g = std::clamp(s.get<int>(MpvPlayer::eqKey(bands[i]), 0), -12, 12);
        if (g == 0) continue;
        if (i + 1 == bands.size()) total += shelfDb(hz, 14500, g, false);
        else total += bellDb(hz, bands[i], eqWidth(i), g);
    }
    if (s.get<bool>(key::AUDIO_HPF, true))
        total += HPF_STAGES * highpassDb(hz, std::clamp(s.get<int>(key::AUDIO_HPF_HZ, 100), 100, 300));
    return total;
}

std::string MpvPlayer::eqKey(int hz) { return std::string(key::AUDIO_EQ) + "_" + std::to_string(hz); }

// The sound processing as a list of mpv filters, each with its own label so that a
// value can be sent to it on its own: equalizer → compressor → gain → limiter.
std::vector<MpvPlayer::AudioFilter> MpvPlayer::audioFilters() {
    auto& s = Settings::instance();
    auto linear = [](double db) { return std::pow(10.0, db / 20.0); };
    auto num = [](double v, int digits) { return fmt::format("{:.{}f}", v, digits); };
    std::vector<AudioFilter> out;
    // The stream's sound silenced and pink noise mixed in, before the rest.
    // A fixed seed: without one the filter asks for a random seed, which
    // crashed mpv's thread on the Switch.
    if (pinkNoiseOn && !noiseApart) {
        out.push_back({"twnsnoise", "lavfi",
                       {{"graph", "volume=0[s];anoisesrc=c=pink:r=48000:a=0.5:s=12345[n];[s][n]amix=inputs=2:duration=first:normalize=0"}}});
    }
    // One peaking filter per band. A band at 0 is left out, so a
    // band leaving 0 or coming back to it sets the list again (the sound restarts once);
    // with «Пропускати смуги на 0» off all bands stay in and a move only sends a value.
    // All bands as one filter, applied with an FFT: tested on a computer, 20
    // bands cost ~50× less than as separate filters, and a slider move only sends new
    // points (no restart). It gets the exact curve the separate bands make together
    // (straight lines between the bands' own values sounded different, e.g.
    // the 200 Hz shelf also lifts 300 Hz), at 160 points from 40 Hz to 20 kHz; checked
    // against the separate bands within 0.5 dB. scale=linlog: with loglog the whole
    // curve took the first point's value. 20 ms of delay gives it ~25 Hz of
    // precision at the low end.
    if (s.get<bool>(key::AUDIO_EQ, true) && s.get<bool>(key::AUDIO_EQ_SINGLE, true)) {
        std::string entries;
        const int POINTS = 160;
        for (int p = 0; p < POINTS; p++) {
            double hz = 40.0 * std::pow(500.0, p / (double)(POINTS - 1));  // 40 Hz … 20 kHz
            entries += (entries.empty() ? "" : ";") + fmt::format("entry({:.0f},{:.1f})", hz, eqCurveDb(hz));
        }
        out.push_back({"twnseq", "firequalizer", {{"gain_entry", entries}, {"scale", "linlog"}, {"delay", "0.02"}}});
    } else if (s.get<bool>(key::AUDIO_EQ, true)) {
        bool skipZero = s.get<bool>(key::AUDIO_EQ_SKIP_ZERO, true);
        const auto& bands = eqBands();
        for (size_t i = 0; i < bands.size(); i++) {
            int hz = bands[i], g = std::clamp(s.get<int>(eqKey(hz), 0), -12, 12);
            if (g == 0 && skipZero && !(tuning && keptBands.count(hz))) continue;
            if (tuning) keptBands.insert(hz);
            // The top band is a shelf: everything above 16 kHz moves by the
            // band's amount, with a smooth slope towards the neighbour (centred at
            // 14.5 kHz, 16 kHz gets ~85 % of the amount).
            if (i + 1 == bands.size())
                out.push_back({"twnseq" + std::to_string(hz), "highshelf",
                               {{"f", "14500"}, {"t", "s"}, {"w", "1"}, {"g", std::to_string(g)}}});
            else
                out.push_back({"twnseq" + std::to_string(hz), "equalizer",
                               {{"f", std::to_string(hz)}, {"t", "o"}, {"w", num(eqWidth(i), 3)}, {"g", std::to_string(g)}}});
        }
    }
    // The low end cut below the chosen frequency (the console's speakers do
    // not play it, it only takes loudness). Separate bands: two high-pass filters in a
    // row; the single filter has it in its curve.
    if (s.get<bool>(key::AUDIO_EQ, true) && s.get<bool>(key::AUDIO_HPF, true) && !s.get<bool>(key::AUDIO_EQ_SINGLE, true)) {
        std::string f = std::to_string(std::clamp(s.get<int>(key::AUDIO_HPF_HZ, 100), 100, 300));
        for (int n = 1; n <= HPF_STAGES; n++)
            out.push_back({"twnshpf" + std::to_string(n), "highpass", {{"f", f}, {"p", "2"}, {"w", "0.707"}, {"t", "q"}}});
    }
    if (s.get<bool>(key::AUDIO_COMPRESSOR, false)) {
        // The knee in dB as acompressor takes it (1..8 = 0..18 dB).
        auto knee = [&](const char* k) { return num(std::clamp(linear(std::clamp(s.get<int>(k, 9), 0, 18)), 1.0, 8.0), 3); };
        std::string attack = std::to_string(std::clamp(s.get<int>(key::COMP_ATTACK, 20), 5, 100));
        std::string release = std::to_string(std::clamp(s.get<int>(key::COMP_RELEASE, 250), 50, 1000));
        // Quiet sounds pulled up towards their threshold (upward), then loud ones pressed
        // down; the makeup gain at the end raises everything.
        out.push_back({"twnscomplow", "acompressor",
                       {{"mode", "upward"},
                        {"threshold", num(linear(std::clamp(s.get<int>(key::COMP_LOW_THRESHOLD, -40), -60, -20)), 6)},
                        {"ratio", num(std::clamp(s.get<int>(key::COMP_LOW_RATIO, 10), 10, 100) / 10.0, 1)},
                        {"knee", knee(key::COMP_LOW_KNEE)},
                        {"attack", attack},
                        {"release", release}}});
        out.push_back({"twnscomp", "acompressor",
                       {{"threshold", num(linear(std::clamp(s.get<int>(key::COMP_THRESHOLD, -10), -40, -6)), 5)},
                        {"ratio", num(std::clamp(s.get<int>(key::COMP_RATIO, 40), 10, 100) / 10.0, 1)},
                        {"knee", knee(key::COMP_KNEE)},
                        {"attack", attack},
                        {"release", release},
                        {"makeup", num(linear(std::clamp(s.get<int>(key::COMP_MAKEUP, 1), 0, 18)), 3)}}});
    }
    if (s.get<bool>(key::AUDIO_LIMITER, true)) {
        out.push_back({"twnsgain", "volume", {{"volume", num(limiterGain(), 3)}}});
        out.push_back({"twnslim", "alimiter",
                       {{"limit", num(std::max(0.0625, linear(std::clamp(s.get<int>(key::LIMITER_LIMIT, 0), -60, 0) / 10.0)), 4)},
                        {"attack", std::to_string(std::clamp(s.get<int>(key::LIMITER_ATTACK, 5), 1, 20))},
                        {"release", std::to_string(std::clamp(s.get<int>(key::LIMITER_RELEASE, 60), 20, 500))},
                        {"level", "0"}}});
    }
    return out;
}

// Turning a part on or off sets mpv's filter list again (the sound restarts once).
// Moving a value while playing only sends that value to the running filter, so the
// sound goes on and the change is heard at once (every slider step rebuilt
// the list, which made the live video load again). mpv answers such a command with an
// error even when the filter took it (libavfilter reports the last filter in the
// graph), so the answer is not looked at.
void MpvPlayer::applyAudioFilters() {
    if (!mpv) return;
    limiterOn = Settings::instance().get<bool>(key::AUDIO_LIMITER, true);
    audioGain = limiterOn ? limiterGain() : 1.0;
    auto filters = audioFilters();
    // Always the format that mpv's speed filter gives: catching up adds and removes it, and
    // another format opened the sound output again each time, with a gap.
    filters.push_back({"twnsformat", "format", {{"format", "floatp"}}});
    std::string shape, af;
    std::map<std::string, std::string> values;
    for (auto& f : filters) {
        shape += f.label + ",";
        std::string opts;
        for (auto& [name, value] : f.options) {
            // A value with mpv's separators in it goes as %length%value.
            bool plain = value.find_first_of(",:;=%[]'\\\"") == std::string::npos;
            opts += (opts.empty() ? "" : ":") + name + "=" + (plain ? value : "%" + std::to_string(value.size()) + "%" + value);
            values[f.label + "/" + name] = value;
        }
        af += (af.empty() ? "" : ",") + ("@" + f.label + ":" + f.name + "=" + opts);
    }
    if (!noise) wantedAf = af;
    if (shape == appliedShape && (noise || !stopped)) {
        for (auto& [id, value] : values) {
            if (appliedValues[id] == value) continue;
            auto slash = id.find('/');
            std::string label = id.substr(0, slash), option = id.substr(slash + 1);
            const char* cmd[] = {"af-command", label.c_str(), option.c_str(), value.c_str(), nullptr};
            mpv_command_async(heard(), 0, cmd);
        }
    } else {
        setAsync(heard(), "af", af);
        if (!noise) appliedAf = af;
        appliedShape = shape;
        if (!af.empty()) brls::Logger::info("audio: {}", af);
    }
    appliedValues = values;
    setVolume(currentVolume);
}

void MpvPlayer::setTuning(bool on) {
    if (on == tuning && (on || !pinkNoiseOn)) return;
    tuning = on;
    keptBands.clear();
    if (on) {
        // The bands in the list now stay there.
        for (int hz : eqBands())
            if (appliedShape.find("twnseq" + std::to_string(hz) + ",") != std::string::npos) keptBands.insert(hz);
        return;
    }
    if (pinkNoiseOn) brls::Logger::info("audio: pink noise off");
    pinkNoiseOn = false;
    updateNoise();
    applyAudioFilters();  // sets the list again only if its shape changed
}

void MpvPlayer::setPinkNoise(bool on) {
    if (on == pinkNoiseOn) return;
    pinkNoiseOn = on;
    brls::Logger::info("audio: pink noise {}", on ? "on" : "off");
    updateNoise();
    applyAudioFilters();
}

// No sound goes through the filters of a paused stream, so its noise was heard only
// after «play». While no stream plays, a second, small mpv makes the noise and takes the same
// filters. The console gives one sound output to a program: the stream's is closed first.
static mpv_handle* openNoise() {
    mpv_handle* h = mpv_create();
    if (!h) return nullptr;
    static const char* const options[][2] = {
        {"config", "no"}, {"ytdl", "no"}, {"osd-level", "0"}, {"vo", "null"}, {"vid", "no"}, {"idle", "yes"},
        {"audio-channels", "stereo"}, {"volume-max", "150"}, {"demuxer", "rawaudio"},
        // The same noise as in audioFilters(). The file below is only there to be open.
        {"lavfi-complex", "anoisesrc=c=pink:r=48000:a=0.5:s=12345[ao]"},
    };
    for (auto& [name, value] : options) mpv_set_option_string(h, name, value);
    mpv_request_log_messages(h, "warn");
    if (mpv_initialize(h) < 0) {
        mpv_terminate_destroy(h);
        return nullptr;
    }
    const char* cmd[] = {"loadfile", "memory://00000000", nullptr};
    mpv_command_async(h, 0, cmd);
    return h;
}

void MpvPlayer::updateNoise() {
    if (!mpv || noiseMoving) return;  // looked at again when the worker is done
    bool plays = currentState == State::Playing || currentState == State::Loading;
    bool apart = pinkNoiseOn && !plays;
    if (apart == noiseApart) return;
    noiseApart = apart;
    noiseMoving = true;
    if (apart) {
        runAsync([this]() {
            mpv_set_property_string(mpv, "aid", "no");  // waits until the output is closed
            mpv_handle* opened = openNoise();
            brls::sync([this, opened]() {
                noiseMoving = false;
                noise = opened;
                if (opened) {
                    mpv_set_wakeup_callback(opened, onWakeup, this);
                    setAsync(opened, "mute", isMuted ? "yes" : "no");
                    appliedShape.clear();
                    applyAudioFilters();
                } else {
                    brls::Logger::error("audio: the noise player did not open");
                }
                updateNoise();
            });
        });
        return;
    }
    mpv_handle* closing = noise;
    noise = nullptr;
    appliedShape.clear();
    applyAudioFilters();  // the stream's own again
    runAsync([this, closing]() {
        if (closing) mpv_terminate_destroy(closing);
        brls::sync([this]() {
            noiseMoving = false;
            setAsync(mpv, "aid", "auto");
            updateNoise();
        });
    });
}

void MpvPlayer::drainNoise() {
    while (noise) {
        mpv_event* event = mpv_wait_event(noise, 0);
        if (event->event_id == MPV_EVENT_NONE) return;
        if (event->event_id != MPV_EVENT_LOG_MESSAGE) continue;
        auto* msg = static_cast<mpv_event_log_message*>(event->data);
        std::string text = msg->text ? msg->text : "";
        if (!text.empty() && text.back() == '\n') text.pop_back();
        brls::Logger::warning("noise[{}] {}: {}", msg->level, msg->prefix, text);
    }
}

void MpvPlayer::setSideMargins(float left, float right, float bottom, float top) {
    if (!mpv) return;
    setAsync(mpv, "video-margin-ratio-top", std::to_string(top).c_str());
    setAsync(mpv, "video-margin-ratio-bottom", std::to_string(bottom).c_str());
    setAsync(mpv, "video-margin-ratio-left", std::to_string(left).c_str());
    setAsync(mpv, "video-margin-ratio-right", std::to_string(right).c_str());
}

void MpvPlayer::setAlignBottom(bool bottom) {
    if (!mpv) return;
    setAsync(mpv, "video-align-y", bottom ? "1" : "0");
}

void MpvPlayer::draw(float alpha) {
    if (!render || stopped || hidden) {
        // No picture: black under the messages, not the theme's background.
        if (alpha >= 1.0f) {
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        return;
    }
    brls::Time now = brls::getCPUTimeUsec(), shownBefore = lastShownUs.exchange(now);
    if (shownBefore && now - shownBefore > 500000) uncoveredUs = now;  // was not on screen
    if (alpha < 1.0f) return;
    mpv_opengl_fbo fbo{defaultFramebuffer, static_cast<int>(brls::Application::windowWidth),
                       static_cast<int>(brls::Application::windowHeight), 0};
    int flipY = 1;
    // No waiting for the frame's display time: the screen's 60 Hz already paces the
    // drawing. Waiting, the whole interface froze for ~6 s when the player stalled
    // (0 frames, processor idle).
    int block = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    auto before = brls::getCPUTimeUsec();
    const char* outer = brls::Application::loopPhase;
    brls::Application::loopPhase = "drawing the video";
    brls::GpuTimer::mark(brls::GpuTimer::VIDEO);
    if (speedChanged) {  // speedReport() counts new pictures, not the same one drawn again
        mpv_render_frame_info next{};
        mpv_render_param info{MPV_RENDER_PARAM_NEXT_FRAME_INFO, &next};
        if (mpv_render_context_get_info(render, info) >= 0 && (next.flags & MPV_RENDER_FRAME_INFO_PRESENT) &&
            !(next.flags & (MPV_RENDER_FRAME_INFO_REDRAW | MPV_RENDER_FRAME_INFO_REPEAT)))
            drawnAtSpeed++;
    }
    mpv_render_context_render(render, params);
    brls::GpuTimer::mark(brls::GpuTimer::UI);
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebuffer);
    glViewport(0, 0, brls::Application::windowWidth, brls::Application::windowHeight);
    brls::Application::loopPhase = "video swap report";
    mpv_render_context_report_swap(render);
    brls::Application::loopPhase = outer;
    brls::Application::frameParts.video += brls::getCPUTimeUsec() - before;
    drawnFrames++;
}

VideoView::VideoView() { setFocusable(false); }

void VideoView::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                     brls::FrameContext* ctx) {
    // nanovg queues its drawing until the end of the frame, so the video drawn here ends up
    // underneath every view of the frame. Views behind the player must stay transparent.
    // While the interface is kept as a picture, the video is drawn under
    // it each frame instead.
    if (brls::Application::isDrawingLayer()) {
        float alpha = getAlpha();
        brls::Application::addLayerUnderlay([alpha] { MpvPlayer::instance().draw(alpha); });
    } else {
        MpvPlayer::instance().draw(getAlpha());
    }
    if (const char* bg = twitch::demo::mockBackground()) {
        static int img = 0;
        if (!img) img = nvgCreateImage(vg, bg, 0);
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillPaint(vg, nvgImagePattern(vg, x, y, width, height, 0, img, 1));
        nvgFill(vg);
    }
    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

}  // namespace twns
