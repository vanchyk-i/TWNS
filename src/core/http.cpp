#include "core/http.hpp"

#include <curl/curl.h>

#include <borealis/core/logger.hpp>
#include "core/short_address.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>
#include <stdexcept>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::http {

namespace {

const char* USER_AGENT = "TWNS/" TWNS_VERSION " (Nintendo Switch homebrew)";

struct Download {
    std::string* body;
    InFlight* request;
};

size_t writeCallback(char* data, size_t size, size_t count, void* user) {
    auto* to = static_cast<Download*>(user);
    to->body->append(data, size * count);
    to->request->got(size * count);
    return size * count;
}

long long steadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::mutex runningMutex;
std::vector<InFlight*> running;
std::atomic<long long> lastByteAt{0};  // of any request
std::atomic<long long> loggedSince{0};  // logRequests(); 0: off

// Spare handles, reused: their connection caches keep the TLS connections to
// Twitch open, so most requests skip a slow new handshake. (Not thread_local:
// on the Switch, thread_local in worker threads crashes.)
std::mutex poolMutex;
std::vector<CURL*> spare;
// The console's own TLS service answers «SSL connect error» at once when it runs
// short (hypothesis: of connections). Fewer idle ones are kept than before (6 handles).
constexpr size_t MAX_SPARE = 3;
constexpr int TLS_RETRY_MS = 250;
std::atomic<int> openSockets{0};

int closeSocket(void*, curl_socket_t fd) {
    openSockets--;
    return close(fd);
}

}  // namespace

// What curl tells about a request while it works on it.
struct InFlight::Callbacks {
    static curl_socket_t openSocket(void* request, curlsocktype, curl_sockaddr* a) {
        if (request) advance(request, Step::Connecting);
        curl_socket_t fd = socket(a->family, a->socktype, a->protocol);
        if (fd != CURL_SOCKET_BAD) openSockets++;
        return fd;
    }
    // Comes again and again, also while curl waits. (The console's curl is 7.69: it has no
    // call of its own for a connection that is ready.)
    static int progress(void* request, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        auto* r = static_cast<InFlight*>(request);
        if (r->step == Step::Waiting || r->step == Step::Receiving) return 0;
        curl_off_t tcp = 0, ready = 0;
        curl_easy_getinfo((CURL*)r->handle, CURLINFO_CONNECT_TIME_T, &tcp);
        curl_easy_getinfo((CURL*)r->handle, CURLINFO_PRETRANSFER_TIME_T, &ready);
        if (ready > 0) r->step = Step::Waiting;
        else if (tcp > 0) r->step = Step::Securing;
        return 0;
    }
    static void advance(void* request, Step to) {
        auto* r = static_cast<InFlight*>(request);
        if (r->step != Step::Unknown) r->step = to;
    }
};

namespace {

// What every request has: the counters, and where curl writes the reason of a failure.
void setCommon(CURL* curl, char* errorText, InFlight& request) {
    errorText[0] = 0;
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorText);
    request.follow(curl);
    curl_easy_setopt(curl, CURLOPT_CLOSESOCKETFUNCTION, closeSocket);
}

// TLS was refused, or the connection broke right after it. On the console both come in
// bursts while many connections are open, so its TLS service gets room before the next try.
bool wantsRoom(CURLcode rc) { return rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_RECV_ERROR; }

// After a failed request: its reason in the log; when the console refused, the idle
// connections are closed and a moment passes before anyone tries again.
void afterFailure(CURLcode rc, const char* errorText, const std::string& url) {
    std::vector<CURL*> idle;
    if (wantsRoom(rc)) {
        std::lock_guard<std::mutex> lock(poolMutex);
        idle.swap(spare);
    }
    brls::Logger::warning("http: {} [{}] ({}), {} connections open, {} idle handles closed", curl_easy_strerror(rc), errorText,
                          shortAddress(url), openSockets.load(), idle.size());
    for (CURL* h : idle) curl_easy_cleanup(h);
    if (wantsRoom(rc)) std::this_thread::sleep_for(std::chrono::milliseconds(TLS_RETRY_MS));
}

CURL* takeHandle() {
    {
        std::lock_guard<std::mutex> lock(poolMutex);
        if (!spare.empty()) {
            CURL* h = spare.back();
            spare.pop_back();
            curl_easy_reset(h);
            return h;
        }
    }
    return curl_easy_init();
}

void giveBack(CURL* h) {
    std::lock_guard<std::mutex> lock(poolMutex);
    if (spare.size() < MAX_SPARE) spare.push_back(h);
    else curl_easy_cleanup(h);
}

Response performOnce(const std::string& url, const std::string* body, const Headers& headers, long timeoutMs,
                     CURLcode& rc) {
    CURL* curl = takeHandle();
    if (!curl) throw std::runtime_error("curl init failed");

    Response response;
    curl_slist* list = nullptr;
    for (const auto& h : headers) list = curl_slist_append(list, h.c_str());

    InFlight request(url);
    Download download{&response.body, &request};
    char errorText[CURL_ERROR_SIZE];
    setCommon(curl, errorText, request);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeoutMs);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    // At most 2 kept-open connections per spare handle (default 5): the console runs
    // out of sockets/TLS memory ("SSL connect error", "No buffer space available").
    curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, 2L);
#ifdef __SWITCH__
    // The Switch has no CA bundle that libcurl can use.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
#endif
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
    if (list) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    if (body) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body->c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
    }

    rc = curl_easy_perform(curl);
    request.ended(curl, rc);
    if (rc == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);

    if (list) curl_slist_free_all(list);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, nullptr);  // it ends with this function
    giveBack(curl);
    if (rc != CURLE_OK) afterFailure(rc, errorText, url);
    return response;
}

Response perform(const std::string& url, const std::string* body, const Headers& headers, long timeoutMs) {
    CURLcode rc = CURLE_OK;
    Response r = performOnce(url, body, headers, timeoutMs, rc);
    // A network hiccup (Wi-Fi, a dead kept-alive connection): try once more.
    if (rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_COULDNT_CONNECT || rc == CURLE_COULDNT_RESOLVE_HOST ||
        rc == CURLE_SEND_ERROR || rc == CURLE_RECV_ERROR || rc == CURLE_GOT_NOTHING || rc == CURLE_SSL_CONNECT_ERROR) {
        r = performOnce(url, body, headers, timeoutMs, rc);
    }
    if (rc != CURLE_OK) throw std::runtime_error(curl_easy_strerror(rc));
    return r;
}

struct StreamState {
    const DataFn* onData;
    CURL* curl;
    InFlight* request;
    bool stopped = false;
};

size_t streamCallback(char* data, size_t size, size_t count, void* user) {
    auto* state = static_cast<StreamState*>(user);
    state->request->got(size * count);
    long status = 0;
    curl_easy_getinfo(state->curl, CURLINFO_RESPONSE_CODE, &status);
    if (!(*state->onData)(status, data, size * count)) {
        state->stopped = true;
        return 0;
    }
    return size * count;
}

}  // namespace

InFlight::InFlight(const std::string& url) : address(shortAddress(url)) {
    std::lock_guard<std::mutex> lock(runningMutex);
    if (running.empty()) lastByteAt = steadyMs();
    running.push_back(this);
}

InFlight::~InFlight() { leave(); }

void InFlight::leave() {
    std::lock_guard<std::mutex> lock(runningMutex);
    running.erase(std::remove(running.begin(), running.end(), this), running.end());
}

void InFlight::follow(void* curl) {
    curl_easy_setopt((CURL*)curl, CURLOPT_OPENSOCKETFUNCTION, Callbacks::openSocket);
    curl_easy_setopt((CURL*)curl, CURLOPT_OPENSOCKETDATA, this);
    if (!loggedSince) return;
    handle = curl;
    step = Step::Starting;
    curl_easy_setopt((CURL*)curl, CURLOPT_XFERINFOFUNCTION, Callbacks::progress);
    curl_easy_setopt((CURL*)curl, CURLOPT_XFERINFODATA, this);
    curl_easy_setopt((CURL*)curl, CURLOPT_NOPROGRESS, 0L);
}

void InFlight::got(size_t size) {
    lastByteAt = steadyMs();
    bytes += size;
    Callbacks::advance(this, Step::Receiving);
}

void InFlight::ended(void* handleUsed, int result) {
    auto* curl = (CURL*)handleUsed;
    // The handle outlives this request: nothing in it may call back here.
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETDATA, nullptr);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L);
    leave();
    if (result == CURLE_OK) lastByteAt = steadyMs();  // an answer without a body, or a connection only

    constexpr curl_off_t SLOW_US = 1000000;
    long made = 0;
    curl_off_t name = 0, tcp = 0, tls = 0, first = 0, all = 0;
    curl_easy_getinfo(curl, CURLINFO_NUM_CONNECTS, &made);
    curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME_T, &name);
    curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME_T, &tcp);
    curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME_T, &tls);
    curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME_T, &first);
    curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME_T, &all);
    if (const long long from = loggedSince) {
        const long long began = std::chrono::duration_cast<std::chrono::milliseconds>(since.time_since_epoch()).count() - from;
        brls::Logger::info("opening: +{} ms: {}: {}, {} connection; ms: name {}, connected {}, secured {}, first byte {}, end {}; {} KB{}",
                           began, address, result == CURLE_OK ? "done" : curl_easy_strerror((CURLcode)result), made ? "new" : "old",
                           (long long)(name / 1000), (long long)(tcp / 1000), (long long)(tls / 1000), (long long)(first / 1000),
                           (long long)(all / 1000), bytes / 1024, result == CURLE_OK ? "" : ", it was " + describe());
    } else if (made && std::max({name, tcp, tls}) >= SLOW_US) {
        brls::Logger::info("http: slow connection to {}: name found after {} ms, connected {} ms, secured {} ms", address,
                           (long long)(name / 1000), (long long)(tcp / 1000), (long long)(tls / 1000));
    }
}

std::string InFlight::describe() const {
    const char* at = "";
    switch (step) {
        case Step::Unknown: break;
        case Step::Starting: at = ", finding the address"; break;
        case Step::Connecting: at = ", connecting"; break;
        case Step::Securing: at = ", securing"; break;
        case Step::Waiting: at = ", waiting for the answer"; break;
        case Step::Receiving: at = ", receiving"; break;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count();
    return address + " (" + std::to_string(ms) + " ms" + at + ")";
}

std::string inFlight() {
    std::string out;
    std::lock_guard<std::mutex> lock(runningMutex);
    for (const auto* request : running) out += (out.empty() ? "" : ", ") + request->describe();
    return out;
}

long long silentMs() {
    std::lock_guard<std::mutex> lock(runningMutex);
    return running.empty() ? 0 : steadyMs() - lastByteAt;
}

void logRequests(bool on) { loggedSince = on ? steadyMs() : 0; }

long stream(const std::string& url, const Headers& headers, long timeoutMs, long idleMs, const DataFn& onData) {
    CURL* curl = takeHandle();
    if (!curl) throw std::runtime_error("curl init failed");
    curl_slist* list = nullptr;
    for (const auto& h : headers) list = curl_slist_append(list, h.c_str());
    InFlight request(url);
    StreamState state{&onData, curl, &request};
    char errorText[CURL_ERROR_SIZE];
    setCommon(curl, errorText, request);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeoutMs);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, std::max(1L, idleMs / 1000));
    curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, 2L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
#ifdef __SWITCH__
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
#endif
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, streamCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
    if (list) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    const CURLcode rc = curl_easy_perform(curl);
    request.ended(curl, rc);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (list) curl_slist_free_all(list);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, nullptr);
    giveBack(curl);
    if (rc != CURLE_OK && !(rc == CURLE_WRITE_ERROR && state.stopped)) {
        afterFailure(rc, errorText, url);
        throw std::runtime_error(curl_easy_strerror(rc));
    }
    return status;
}

void globalInit() { curl_global_init(CURL_GLOBAL_ALL); }
void globalCleanup() { curl_global_cleanup(); }

Response get(const std::string& url, const Headers& headers, long timeoutMs) {
    return perform(url, nullptr, headers, timeoutMs);
}

Response post(const std::string& url, const std::string& body, const Headers& headers, long timeoutMs) {
    return perform(url, &body, headers, timeoutMs);
}

bool connected() {
#ifdef __SWITCH__
    NifmInternetConnectionType type;
    u32 strength = 0;
    NifmInternetConnectionStatus status;
    return R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status)) && status == NifmInternetConnectionStatus_Connected;
#else
    return true;
#endif
}

std::string encode(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string form(const Params& params) {
    std::string out;
    for (const auto& [k, v] : params) {
        if (!out.empty()) out += '&';
        out += encode(k) + "=" + encode(v);
    }
    return out;
}

}  // namespace twns::http
