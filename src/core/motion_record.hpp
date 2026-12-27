#pragma once

#include "core/motion_pointer.hpp"

#include <ctime>
#include <string>

namespace twns {

/// What the sensors of both Joy-Cons said while the person followed the steps on the
/// screen (ui/motion_recorder), and where the pointer was. Text lines, kept in memory until
/// the end; the letters are explained in the file's own head. No console calls here.
class MotionRecord {
public:
    struct Reading {
        bool left = false;
        unsigned long long sample = 0;
        float seconds = 0;
        MotionPointer::Vector pull, turns;  // g, full turns per second
        const float (*direction)[3] = nullptr;
        unsigned attributes = 0;
    };

    /// `about` goes into the head: versions and settings, a line each.
    void begin(const std::string& about);
    bool empty() const { return text.empty(); }
    /// While the person reads what comes next nothing is written: the marks tell where.
    void pause(bool on) { paused = on; }
    /// A step or a part of it starts now.
    void mark(float seconds, const std::string& name);
    void add(const Reading& r);
    /// Once a frame for each Joy-Con: what the pointer's logic makes of it.
    void frame(float seconds, bool left, bool points, int readings, const MotionPointer::Hand& hand, float x, float y);
    /// The whole text; the record is empty again.
    std::string take();

    /// In the folder of the logs, so that SyncBLF finds it too.
    static std::string newPath(std::time_t now, bool leftHand);
    /// "" or what went wrong. Blocks: not for the UI thread. Only the newest few are kept.
    static std::string save(const std::string& path, const std::string& text);

private:
    std::string text;
    bool paused = false;
    int sinceDirection[2] = {0, 0};
};

}  // namespace twns
