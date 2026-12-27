#include "core/github.hpp"
#include "core/app_place.hpp"
#include "core/i18n.hpp"
#include "core/log.hpp"
#include "core/release_notes.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace twns::github {

namespace {

const char* REPORTS = "https://api.github.com/repos/vanchyk-i/TWNS-reports";
const char* REPOSITORY = "vanchyk-i/TWNS";
const char* TEST_BRANCH = "test";  // the test app's builds; the released app's are in Releases

std::string appFolder() {
#ifdef __SWITCH__
    return place::programFolder();
#else
    return ".";
#endif
}

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string token() {
    std::string t = readFile(appFolder() + "/token.txt");
    while (!t.empty() && (unsigned char)t.back() <= ' ') t.pop_back();
    while (!t.empty() && (unsigned char)t.front() <= ' ') t.erase(0, 1);
    return t;
}

std::string base64(const std::string& in) {
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8 | (unsigned char)in[i + 2];
        out += abc[v >> 18];
        out += abc[v >> 12 & 63];
        out += abc[v >> 6 & 63];
        out += abc[v & 63];
    }
    if (i < in.size()) {
        unsigned v = (unsigned char)in[i] << 16 | (i + 1 < in.size() ? (unsigned char)in[i + 1] << 8 : 0);
        out += abc[v >> 18];
        out += abc[v >> 12 & 63];
        out += i + 1 < in.size() ? abc[v >> 6 & 63] : '=';
        out += '=';
    }
    return out;
}

// One transfer's share of the whole job's progress.
struct Share {
    const Progress* progress = nullptr;
    long long before = 0, total = 0;  // total 0: the download's own size
    bool upload = false;
};

int onProgress(void* user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t ulnow) {
    auto* s = (Share*)user;
    long long total = s->total ? s->total : (long long)dltotal;
    return (*s->progress)(s->before + (long long)(s->upload ? ulnow : dlnow), total) ? 0 : 1;
}

size_t toString(char* p, size_t size, size_t n, void* user) {
    ((std::string*)user)->append(p, size * n);
    return size * n;
}

size_t toFile(char* p, size_t size, size_t n, void* user) { return std::fwrite(p, size, n, (std::FILE*)user) * size; }

struct Reply {
    long status = 0;
    std::string body;
    std::string error;
    nlohmann::json json() const { return nlohmann::json::parse(body, nullptr, false); }
};

Reply request(const std::string& method, const std::string& url, const std::string& body,
              const std::vector<std::string>& headers, Share* share = nullptr, std::FILE* out = nullptr) {
    Reply r;
    CURL* c = curl_easy_init();
    curl_slist* list = nullptr;
    for (auto& h : headers) list = curl_slist_append(list, h.c_str());
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "TWNS/" TWNS_VERSION);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
#ifdef __SWITCH__
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
#endif
    if (!body.empty()) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body.size());
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, out ? toFile : toString);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out ? (void*)out : (void*)&r.body);
    if (share) {
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, share);
    }
    CURLcode rc = curl_easy_perform(c);
    if (rc == CURLE_ABORTED_BY_CALLBACK) r.error = CANCELLED;
    else if (rc != CURLE_OK) r.error = tr("github/no_connection", std::string(curl_easy_strerror(rc)));
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
    curl_slist_free_all(list);
    curl_easy_cleanup(c);
    return r;
}

// What a failed GitHub reply means, in plain words.
std::string explain(const Reply& r) {
    if (!r.error.empty()) return r.error;
    if (r.status == 401) return tr("github/bad_key");
    if (r.status == 403 || r.status == 404)
        return tr("github/no_access", r.status);
    return tr("github/answered", r.status);
}

std::string field(const Reply& r, const char* a, const char* b = nullptr) {
    auto j = r.json();
    if (!j.is_object() || !j.contains(a)) return "";
    auto& v = b ? j[a] : j;
    const char* key = b ? b : a;
    return v.is_object() && v.contains(key) && v[key].is_string() ? v[key].get<std::string>() : "";
}

}  // namespace

bool hasToken() { return !token().empty(); }

std::string sendReport(const std::vector<std::string>& paths, const Progress& progress) {
    const std::string api = REPORTS;
    const std::vector<std::string> headers = {"Accept: application/vnd.github+json", "Authorization: Bearer " + token(),
                                              "Content-Type: application/json"};
    // The blobs carry the files in base64: their sizes are the whole job.
    std::vector<std::string> bodies;
    long long total = 0;
    for (auto& p : paths) {
        bodies.push_back("{\"encoding\":\"base64\",\"content\":\"" + base64(log::read(p)) + "\"}");
        total += (long long)bodies.back().size();
    }
    std::time_t now = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", std::localtime(&now));
    const std::string folder = std::string("reports/") + stamp + "/logs/" + place::FOLDER + "/";
    nlohmann::json tree = nlohmann::json::array();
    Share share{&progress, 0, total, true};
    for (size_t i = 0; i < paths.size(); i++) {
        Reply r = request("POST", api + "/git/blobs", bodies[i], headers, &share);
        if (r.status != 201) return explain(r);
        share.before += (long long)bodies[i].size();
        std::string name = paths[i].substr(paths[i].find_last_of('/') + 1);
        tree.push_back({{"path", folder + name}, {"mode", "100644"}, {"type", "blob"}, {"sha", field(r, "sha")}});
        bodies[i].clear();
        bodies[i].shrink_to_fit();
    }
    // One commit on top of main holding the new folder.
    Reply ref = request("GET", api + "/git/ref/heads/main", "", headers);
    std::string head = field(ref, "object", "sha");
    if (head.empty()) return explain(ref);
    Reply commit = request("GET", api + "/git/commits/" + head, "", headers);
    std::string baseTree = field(commit, "tree", "sha");
    if (baseTree.empty()) return explain(commit);
    Reply nt = request("POST", api + "/git/trees", nlohmann::json{{"base_tree", baseTree}, {"tree", tree}}.dump(),
                       headers);
    if (nt.status != 201) return explain(nt);
    std::string message = std::string(place::FOLDER) + " " TWNS_VERSION ": " + std::to_string(paths.size()) + " log(s)";
    Reply nc = request("POST", api + "/git/commits",
                       nlohmann::json{{"message", message}, {"tree", field(nt, "sha")}, {"parents", {head}}}.dump(),
                       headers);
    if (nc.status != 201) return explain(nc);
    Reply up = request("PATCH", api + "/git/refs/heads/main",
                       nlohmann::json{{"sha", field(nc, "sha")}, {"force", false}}.dump(), headers);
    if (up.status != 200) return explain(up);
    return "";
}

bool newer(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& v) {
        std::vector<long> n;
        long cur = -1;
        for (char ch : v + ".") {
            if (ch >= '0' && ch <= '9') cur = (cur < 0 ? 0 : cur * 10) + (ch - '0');
            else if (cur >= 0) n.push_back(cur), cur = -1;
        }
        return n;
    };
    return parts(a) > parts(b);
}

static std::string failure(const Reply& r) { return r.error.empty() ? tr("github/answered", r.status) : r.error; }

// update.txt in the test branch: the version, then the changes line by line. The same in English in
// update-en.txt.
static std::string checkTestBranch(Update& out) {
    const std::string api = "https://api.github.com/repos/" + std::string(REPOSITORY) + "/commits/" + TEST_BRANCH;
    // The newest commit first: files read by its id are never an old cached copy.
    Reply sha = request("GET", api, "", {"Accept: application/vnd.github.sha"});
    const std::string commit = sha.status == 200 && sha.body.size() == 40 ? sha.body : TEST_BRANCH;
    const std::string folder = "https://raw.githubusercontent.com/" + std::string(REPOSITORY) + "/" + commit + "/";
    Reply r = request("GET", folder + "update.txt", "", {});
    if (r.status != 200 || !r.error.empty()) return failure(r);
    size_t eol = r.body.find('\n');
    std::string version = r.body.substr(0, eol);
    while (!version.empty() && (unsigned char)version.back() <= ' ') version.pop_back();
    if (!newer(version, TWNS_VERSION)) return "";
    out.version = version;
    out.changes = eol == std::string::npos ? "" : r.body.substr(eol + 1);
    out.url = folder + place::PROGRAM;
    if (english()) {
        Reply en = request("GET", folder + "update-en.txt", "", {});
        if (en.status == 200 && en.error.empty() && en.body.rfind(version, 0) == 0) out.changes = en.body.substr(std::min(en.body.size(), en.body.find('\n') + 1));
    }
    return "";
}

// The newest release: its tag is the version («v1.0.1»), its text has the changes, the program
// is among its files.
static std::string checkReleases(Update& out) {
    Reply r = request("GET", "https://api.github.com/repos/" + std::string(REPOSITORY) + "/releases/latest", "",
                      {"Accept: application/vnd.github+json"});
    if (r.status == 404 && r.error.empty()) return "";  // none is out yet
    if (r.status != 200 || !r.error.empty()) return failure(r);
    const auto release = r.json();
    std::string version = field(r, "tag_name");
    if (!version.empty() && version[0] == 'v') version.erase(0, 1);
    if (!newer(version, TWNS_VERSION) || !release.contains("assets") || !release["assets"].is_array()) return "";
    for (auto& file : release["assets"]) {
        if (!file.is_object() || file.value("name", "") != place::PROGRAM) continue;
        out.url = file.value("browser_download_url", "");
        out.size = file.value("size", 0LL);
    }
    if (out.url.empty()) return "";  // the program is still being added to it
    out.version = version;
    out.changes = changesFromRelease(field(r, "body"), english());
    return "";
}

std::string checkUpdate(Update& out) {
    out = {};
    return place::TEST ? checkTestBranch(out) : checkReleases(out);
}

// A page of a hotel's Wi-Fi or half a file must not take the program's place.
static bool isProgram(const std::string& path, long long size) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || (size > 0 && (long long)in.tellg() != size)) return false;
    constexpr int MAGIC_AT = 0x10;
    char magic[4] = {};
    in.seekg(MAGIC_AT);
    in.read(magic, sizeof(magic));
    return in && std::string(magic, sizeof(magic)) == "NRO0";
}

std::string downloadUpdate(const Update& update, const std::string& dest, const Progress& progress) {
    std::string part = dest + ".part";
    std::FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) return tr("github/write_failed", part);
    Share share{&progress, 0, 0, false};
    Reply r = request("GET", update.url, "", {}, &share, f);
    const bool written = std::fclose(f) == 0;
    if (r.status != 200 || !r.error.empty()) {
        std::remove(part.c_str());
        return r.error.empty() ? tr("github/download_failed", r.status) : r.error;
    }
    if (!written || !isProgram(part, update.size)) {
        std::remove(part.c_str());
        return tr("github/broken_file");
    }
    return "";
}

}  // namespace twns::github
