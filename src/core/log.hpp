#pragma once

#include <ctime>
#include <string>
#include <vector>

namespace twns::log {

/// Starts writing the log to <app folder>/twns-now.log. Earlier runs are kept as
/// twns-DDMM-HHMM.log (the time each run started), the newest 5 of them.
/// Also installs handlers that write crashes and uncaught errors into the same file.
void init();
/// Writes what is still waiting in memory and stops the writer thread (before _Exit).
void stop();
/// The app's folder on the card.
std::string folder();
std::string path();
/// This run's log file is open for writing.
bool writing();
/// Whether the console finds it on the card: "yes", or "no" with the reason.
std::string existence();
/// Set at the start: this version runs for the first time.
inline bool firstRun = false;

struct File {
    std::string path;
    std::time_t started;  // 0: unknown
    long long size;
    bool current;  // this run's log, still being written
};
/// A log's text; this run's log is read through the open file (all written so far).
std::string read(const std::string& path);
/// The logs on the card: this run's first, then the newest.
std::vector<File> files();

}  // namespace twns::log
