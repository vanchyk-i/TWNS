#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace twns::sysstats {

/// Memory in bytes: the C heap (used of what it took from the system) and the
/// whole process (used of what the system lets it have). Process figures are 0 on the
/// desktop.
struct Memory {
    uint64_t heapUsed = 0, heapTotal = 0;
    uint64_t holes = 0, topFree = 0;  // free blocks inside the heap; bytes free at its end
    uint64_t processUsed = 0, processTotal = 0;
    int64_t threads = -1, threadLimit = -1;  // threads of TWNS's resource limit (-1 unknown)
    double tookMs = 0;                       // how long the counting took
};
Memory memory();
/// The same, measured at most a minute ago and never on the calling thread: counting the heap
/// walks through all its free blocks, ~100 thousand of them. Asks for a new
/// measurement in the background when the last one is older.
Memory memoryLately();
/// The statistics panel over the video is on screen; told in the «stats:» line.
void setPanelShown(bool shown);
/// A picture was handed to the graphics (UI thread). The last second of them is
/// told by picturesLately(), for the log line about a slow frame.
void pictureUploaded(size_t bytes);
std::string picturesLately();
/// One "memory: <step>: …" line in the log (start, player opened/closed, panels). Measured in
/// the background: counting the heap takes long.
void logMemory(const std::string& step);

/// Writes one line of console load figures to the log every 5 s (CPU per core,
/// clocks, GPU load, memory, frame times, emote pictures, temperature, battery).
/// A thread of its own reads the system counters, so the drawing loop only counts
/// frames. Only started while the log is on.
void start();
/// Stops that thread and closes the system services it reads. Before leaving the app:
/// left running, it could be inside a service call while the exit closes the services
/// (a crash there took down the whole console).
void stop();
/// Called after every main loop iteration (a clock read, no locks); counts drawn frames.
void frame();
/// Whether the stats line is being written (the log is on).
bool running();
/// Frames the player lost in the current video, not counting those while another
/// screen covered it (and a few seconds after) or skipped by catch-up.
/// Counted only while running().
long long droppedFrames();
/// The live delay last estimated by the player (seconds), shown in the next line.
void setLatency(double seconds);
/// Power the console draws from its battery, in watts, from the battery gauge
/// (positive = draining; negative = the charger fills it). NaN when unknown.
double batteryWatts();

}  // namespace twns::sysstats
