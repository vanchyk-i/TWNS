#pragma once

namespace twns::perf {

/// Processor boost (the system boost mode, 1785 MHz) while heavy work runs, if
/// «Прискорення процесора» is on. The mode lowers the graphics clock to its minimum, so it is only
/// for work the user waits for: the start, a page until its data is
/// there, a stream until its picture, an update, sending logs. Never while a video plays
/// or the app is not in front. A thread of its own switches it.
void start();
/// At exit: boost off.
void stop();
void setBoostEnabled(bool on);
/// Told by the player: no boost while a video plays.
void setVideoPlaying(bool playing);

/// Speeds the processor up while it exists. Any thread. `reason` (a literal) goes to the log.
class Boost {
public:
    explicit Boost(const char* reason);
    ~Boost();
    Boost(const Boost&) = delete;
    Boost& operator=(const Boost&) = delete;

private:
    const char* reason;
};

/// Speeds the processor up until pageReady(), but no longer than `ms`. Gives way to
/// moving(), unlike Boost.
void boostForPage(int ms, const char* reason);
/// The page's data is on the screen.
void pageReady();

/// The user scrolls or moves the cursor: smooth drawing matters more, so no boost for a
/// page now and for a second after.
void moving();

}  // namespace twns::perf
