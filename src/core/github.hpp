#pragma once

#include <functional>
#include <string>
#include <vector>

// Talks to GitHub: sends logs to TWNS-reports, finds and downloads new versions: the
// released app in Releases of the TWNS repository, the test app in its branch «test».
// Every call blocks: run them on a worker.
namespace twns::github {

/// Bytes moved so far of all bytes of the whole job; return false to stop it.
using Progress = std::function<bool(long long done, long long total)>;

/// Sending logs needs a key in token.txt beside the program (copied there by hand).
bool hasToken();
/// All logs in one new folder of TWNS-reports (one commit). Returns "" or what went wrong.
std::string sendReport(const std::vector<std::string>& paths, const Progress& progress);

/// The "what went wrong" of a job that `progress` stopped.
inline const char* CANCELLED = "cancelled";

struct Update {
    std::string version;  // empty: nothing newer
    std::string changes;  // the change list, one item per line
    std::string url;      // the program
    long long size = 0;   // its bytes; 0: unknown
};
/// Looks for a newer version. Returns "" or what went wrong.
std::string checkUpdate(Update& out);
/// Downloads that version next to `dest` (dest + ".part"). Returns "" or what went wrong.
std::string downloadUpdate(const Update& update, const std::string& dest, const Progress& progress);
/// True when version a (like 0.10.14) is newer than b.
bool newer(const std::string& a, const std::string& b);

}  // namespace twns::github
