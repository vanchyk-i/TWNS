#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace twns::http {

struct Response {
    long status = 0;
    std::string body;
    bool ok() const { return status >= 200 && status < 300; }
};

using Headers = std::vector<std::string>;
using Params = std::vector<std::pair<std::string, std::string>>;

void globalInit();
void globalCleanup();

Response get(const std::string& url, const Headers& headers = {}, long timeoutMs = 15000);
Response post(const std::string& url, const std::string& body, const Headers& headers = {},
              long timeoutMs = 15000);

// Hands the body over piece by piece, as it arrives, with the reply's HTTP status
// (onData returns false to stop).
// Reuses the kept-open connections like get(). Returns the HTTP status; throws on a
// network error. idleMs: give up when no byte came for that long.
using DataFn = std::function<bool(long status, const char* data, size_t size)>;
long stream(const std::string& url, const Headers& headers, long timeoutMs, long idleMs, const DataFn& onData);

/// A request for the log while it runs: inFlight() names all of them. While
/// logRequests() is on, also the step it is at and, at its end, how long each step took.
class InFlight {
public:
    explicit InFlight(const std::string& url);
    ~InFlight();
    InFlight(const InFlight&) = delete;
    InFlight& operator=(const InFlight&) = delete;
    /// Before curl_easy_perform (a CURL*): counts its sockets, and its steps are known.
    void follow(void* curl);
    void got(size_t size);
    /// After curl_easy_perform, with its CURLcode. Told in the log when it made a new
    /// connection in over a second.
    void ended(void* curl, int result);
    /// "address (ms so far, step)"
    std::string describe() const;

private:
    void leave();
    struct Callbacks;
    enum class Step { Unknown, Starting, Connecting, Securing, Waiting, Receiving };
    const std::string address;  // without a token
    const std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
    void* handle = nullptr;
    std::atomic<Step> step{Step::Unknown};
    std::atomic<size_t> bytes{0};
};
/// All that run, one after another; empty when none does.
std::string inFlight();
/// For how long no request got a byte while at least one is under way; 0 when none is.
long long silentMs();
/// Every request is written to the log with its steps (core/opening_trace).
void logRequests(bool on);

/// The console has a connection to the internet now (Wi-Fi switched on is not enough). May block.
bool connected();

std::string encode(const std::string& value);
std::string form(const Params& params);

}  // namespace twns::http
