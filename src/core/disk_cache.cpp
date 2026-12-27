#include "core/disk_cache.hpp"

#include "core/cache_index.hpp"
#include "core/settings.hpp"

#include <borealis/core/logger.hpp>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::disk_cache {

namespace fs = std::filesystem;

namespace {

using Folder = CacheIndex::Folder;
using Clock = std::chrono::steady_clock;

constexpr time_t DAY = 86400;
constexpr int64_t MB = 1 << 20;
// Emotes go before the last of the avatars and covers, or those would be downloaded every time.
constexpr int64_t PICTURES_KEPT = 20 * MB;
// The card is asked in small portions, with a rest after each: a card kept busy holds up the
// network as well.
constexpr size_t READ_AT_ONCE = 64;
constexpr int REST_MS = 5, FOLDER_REST_MS = 50;
constexpr size_t MOVED_AT_ONCE = 8;
constexpr auto BUSY_TICK = std::chrono::seconds(1), IDLE_TICK = std::chrono::seconds(10);
constexpr auto SAVE_EVERY = std::chrono::seconds(60);
constexpr const char* PART = ".part";
// The card refuses to delete or rename what somebody is reading; a picture is read in milliseconds.
constexpr int TRIES = 10;
constexpr auto TRY_AGAIN = std::chrono::milliseconds(20);
constexpr const char* ASIDE = "cache-old";  // a cleared cache, deleted little by little

// Never freed: the threads of the pools may still ask while the program leaves.
struct State {
    // Held only over the memory, never while the card is asked.
    std::mutex mutex;
    CacheIndex index;
    bool settled = false;      // the index is what lies on the card
    bool dirty = false;        // not saved yet
    bool clearing = false;     // clear() was pressed, the folder is not set aside yet
    bool askedEarly = false;   // the size was wanted before it was known
    std::unordered_set<uint64_t> touched;  // changed while the folders are being read

    // Whoever writes, moves or deletes a file holds it, for one file at a time. Taken before `mutex`.
    std::mutex writing;
    bool made[CacheIndex::FOLDERS] = {};  // the folder is there

    std::mutex sleeping;
    std::condition_variable wake;
    bool stopping = false, woken = false;

    std::thread worker;
    std::atomic<int> quiet{0};
    std::function<void()> onCounted;
    std::vector<std::string> aside;  // only the worker, and stop() after it
    int asideFolder = 0;             // the worker: the one of the last of them it is at
};
State& st() {
    static auto* state = new State();
    return *state;
}

int64_t limit() { return std::clamp(Settings::instance().get<int>(key::CACHE_MB, 200), 100, 300) * MB; }

std::string root() { return configDir() + "/cache"; }
std::string indexPath() { return root() + "/index"; }

std::string under(const std::string& root, int folder) {
    const char* name = "";
    switch (CacheIndex::groupOf(folder)) {
        case Group::Emotes: name = "/emotes"; break;
        case Group::Avatars: name = "/images"; break;
        case Group::Covers: name = "/covers"; break;
        case Group::Lists: name = "/lists"; break;
    }
    const std::string flat = root + name;
    return CacheIndex::isFlat(folder) ? flat : flat + "/" + "0123456789abcdef"[CacheIndex::partOf(folder)];
}
std::string pathOf(int folder, const std::string& name) { return under(root(), folder) + "/" + name; }

// Where a file of a group may lie, the likeliest first.
std::vector<Folder> placesOf(Group group, uint64_t key) {
    std::vector<Folder> places = {CacheIndex::homeOf(group, key), CacheIndex::flatOf(group)};
    if (group == Group::Covers)  // before 0.11.19 they lay with the avatars
        for (Folder older : {CacheIndex::homeOf(Group::Avatars, key), CacheIndex::flatOf(Group::Avatars)}) places.push_back(older);
    return places;
}

// Once for each folder. Caller holds `writing`.
void makeFolder(Folder folder) {
    std::error_code ec;
    bool& made = st().made[folder];
    if (!made) made = fs::create_directories(under(root(), folder), ec) || !ec;
}

uint32_t now() { return (uint32_t)std::time(nullptr); }
long long msSince(Clock::time_point from) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count(); }

// `changed`: the file's date; the console tells it once, on opening.
// `notBefore`: a file older than that is not read.
bool readFile(const std::string& path, std::string& out, time_t* changed = nullptr, time_t notBefore = 0) {
    const int file = open(path.c_str(), O_RDONLY);
    if (file < 0) return false;
    struct stat st {};
    size_t have = 0;
    if (fstat(file, &st) == 0 && st.st_size > 0 && st.st_mtime >= notBefore) {
        out.resize((size_t)st.st_size);
        // Whole, not in the small steps of a stream: each is a call to the console's file system.
        while (have < out.size()) {
            const auto got = read(file, &out[have], out.size() - have);
            if (got <= 0) break;
            have += (size_t)got;
        }
    }
    close(file);
    if (changed) *changed = st.st_mtime;
    if (have == 0 || have < out.size()) out.clear();
    return !out.empty();
}

// Under its name a file is always whole. Caller holds `writing`.
// False: the old one may still be there.
bool writeFile(const std::string& path, const std::string& data) {
    std::error_code ec;
    const std::string part = path + PART;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(data.data(), (std::streamsize)data.size());
        out.close();
        if (!out) {
            fs::remove(part, ec);
            return false;
        }
    }
    for (int attempt = 0; attempt < TRIES; attempt++) {
        if (attempt > 0) std::this_thread::sleep_for(TRY_AGAIN);
        unlink(path.c_str());  // the console does not rename over a file, nor delete one being read
        if (std::rename(part.c_str(), path.c_str()) == 0) return true;
    }
    unlink(part.c_str());
    return false;
}

struct Listed {
    std::string name;
    int64_t size = 0;
};
enum class Reading { Whole, Broken };

/// The files of a folder in portions, name and size at once, without asking about each. `take`
/// returns false to stop. A folder that is not there is an empty one.
Reading readFolder(const std::string& path, const std::function<bool(const std::vector<Listed>&)>& take);
/// How many files lie in a folder (one question to the card), -1 if it does not say.
int64_t countFiles(const std::string& path);

#ifdef __SWITCH__
constexpr Result NOT_THERE = MAKERESULT(2, 1);  // the file system's PathNotFound

Result openFolder(const std::string& path, FsDir& dir) {
    char translated[FS_MAX_PATH];
    FsFileSystem* device = nullptr;
    if (fsdevTranslatePath(path.c_str(), &device, translated) != 0 || !device) return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    return fsFsOpenDirectory(device, translated, FsDirOpenMode_ReadFiles, &dir);
}

Reading readFolder(const std::string& path, const std::function<bool(const std::vector<Listed>&)>& take) {
    FsDir dir;
    const Result opened = openFolder(path, dir);
    if (R_FAILED(opened)) return opened == NOT_THERE ? Reading::Whole : Reading::Broken;
    std::vector<FsDirectoryEntry> buffer(READ_AT_ONCE);
    std::vector<Listed> files;
    Reading result = Reading::Whole;
    while (true) {
        s64 got = 0;
        if (R_FAILED(fsDirRead(&dir, &got, buffer.size(), buffer.data()))) result = Reading::Broken;
        if (result == Reading::Broken || got <= 0) break;
        files.clear();
        for (s64 i = 0; i < got; i++) files.push_back({buffer[i].name, buffer[i].file_size});
        if (!take(files)) break;
    }
    fsDirClose(&dir);
    return result;
}

int64_t countFiles(const std::string& path) {
    FsDir dir;
    const Result opened = openFolder(path, dir);
    if (R_FAILED(opened)) return opened == NOT_THERE ? 0 : -1;
    s64 count = 0;
    if (R_FAILED(fsDirGetEntryCount(&dir, &count))) count = -1;
    fsDirClose(&dir);
    return count;
}
#else
Reading readFolder(const std::string& path, const std::function<bool(const std::vector<Listed>&)>& take) {
    std::error_code ec;
    std::vector<Listed> files;
    if (!fs::exists(path, ec)) return Reading::Whole;
    for (fs::directory_iterator f(path, ec), end; !ec && f != end; f.increment(ec)) {
        std::error_code gone;
        if (!f->is_regular_file(gone)) continue;
        files.push_back({f->path().filename().string(), (int64_t)f->file_size(gone)});
        if (gone) files.pop_back();
        if (files.size() < READ_AT_ONCE) continue;
        if (!take(files)) return Reading::Whole;
        files.clear();
    }
    if (ec) return Reading::Broken;
    if (!files.empty()) take(files);
    return Reading::Whole;
}

int64_t countFiles(const std::string& path) {
    int64_t count = 0;
    const Reading result = readFolder(path, [&](const std::vector<Listed>& files) {
        count += (int64_t)files.size();
        return true;
    });
    return result == Reading::Whole ? count : -1;
}
#endif

std::string megabytes(int64_t bytes) {
    char text[24];
    std::snprintf(text, sizeof text, "%.1f MB", bytes / (double)MB);
    return text;
}

// ---- the worker: everything that takes the card for longer than one file ----

// False when the program leaves.
bool rest(Clock::duration time, bool untilWoken = false) {
    State& s = st();
    std::unique_lock<std::mutex> lock(s.sleeping);
    s.wake.wait_for(lock, time, [&]() { return s.stopping || (untilWoken && s.woken); });
    if (untilWoken) s.woken = false;
    return !s.stopping;
}

void wakeWorker() {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.sleeping);
        s.woken = true;
    }
    s.wake.notify_all();
}

bool clearAsked() {
    std::lock_guard<std::mutex> lock(st().mutex);
    return st().clearing;
}

bool mustRest() { return st().quiet > 0; }

// Reads one folder and puts what lies there into the index.
bool takeFolder(Folder folder) {
    State& s = st();
    std::vector<CacheIndex::Found> found;
    std::unordered_map<uint64_t, std::string> lists;  // their names: not made of the key
    std::vector<std::string> strangers;  // unfinished files of a run that was cut off
    bool leave = false;
    const Reading result = readFolder(under(root(), folder), [&](const std::vector<Listed>& files) {
        for (const Listed& f : files) {
            uint64_t key = 0;
            if (!CacheIndex::keyOfFile(folder, f.name, key)) {
                strangers.push_back(f.name);
                continue;
            }
            found.push_back({key, (uint32_t)f.size});
            if (CacheIndex::groupOf(folder) == Group::Lists) lists[key] = f.name;
        }
        leave = !rest(std::chrono::milliseconds(REST_MS)) || clearAsked();
        return !leave;
    });
    if (leave) return false;
    std::vector<std::pair<Folder, uint64_t>> twice;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.clearing) return false;
        twice = s.index.merge(folder, found, result == Reading::Whole, s.touched, now());
        s.dirty = true;
    }
    for (const auto& name : strangers) {
        std::lock_guard<std::mutex> lock(s.writing);  // nobody is in the middle of writing one
        unlink(pathOf(folder, name).c_str());
    }
    for (const auto& [where, key] : twice) {
        std::lock_guard<std::mutex> lock(s.writing);
        const auto list = lists.find(key);
        unlink(pathOf(where, list == lists.end() ? CacheIndex::nameOf(key) : list->second).c_str());
    }
    if (result == Reading::Broken) brls::Logger::warning("cache: folder {} could not be read", under("", folder));
    return true;
}

// The index from the card, compared with the number of files in every folder; only the folders
// where it differs are read. False if it was broken off.
bool settle() {
    State& s = st();
    const auto began = Clock::now();
    std::string saved;
    readFile(indexPath(), saved);
    CacheIndex loaded;
    const bool good = loaded.unpack(saved);
    const long long readMs = msSince(began);
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.clearing) return false;
        // What was written before this moment is newer than the file.
        for (uint64_t key : s.touched) {
            const CacheIndex::Entry* entry = s.index.find(key);
            if (entry)
                loaded.set(key, *entry);
            else
                loaded.erase(key);
        }
        s.index = std::move(loaded);
    }
    int reread = 0;
    long long askedMs = 0;
    for (int f = 0; f < CacheIndex::FOLDERS; f++) {
        const Folder folder = (Folder)f;
        bool same = false;
        if (good) {
            const auto asked = Clock::now();
            const int64_t there = countFiles(under(root(), folder));
            askedMs += msSince(asked);
            std::lock_guard<std::mutex> lock(s.mutex);
            same = there == s.index.sum(folder).files;
        }
        if (!same) {
            reread++;
            if (!takeFolder(folder)) return false;
        }
        if (!rest(std::chrono::milliseconds(same ? REST_MS : FOLDER_REST_MS)) || clearAsked()) return false;
    }
    CacheIndex::Sum all;
    bool tell = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.clearing) return false;
        s.settled = true;
        s.touched.clear();
        all = s.index.all();
        tell = s.askedEarly;
        s.askedEarly = false;
    }
    if (reread == 0)
        brls::Logger::info("cache: index read in {} ms, {} files, matches (folders counted in {} ms)", readMs, all.files, askedMs);
    else
        brls::Logger::info("cache: index {} in {} ms, {} files, rebuilt in {} ms ({} folders read again, counted in {} ms)",
                           good ? "read" : saved.empty() ? "missing, asked for" : "damaged, read", readMs, all.files, msSince(began), reread,
                           askedMs);
    if (tell && s.onCounted) s.onCounted();
    return true;
}

// Only an index that is known to be right is saved.
void save() {
    State& s = st();
    std::string text;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.dirty || !s.settled || s.clearing) return;
        text = s.index.pack();
        s.dirty = false;
    }
    std::lock_guard<std::mutex> lock(s.writing);
    writeFile(indexPath(), text);
}

// clear(): the whole folder gets another name, which is one step however many files it has. The
// card refuses it while a picture there is being read, but no new reading starts meanwhile.
void setAside() {
    State& s = st();
    std::lock_guard<std::mutex> writing(s.writing);
    if (!clearAsked()) return;
    std::error_code ec;
    std::string path;
    for (int n = 0;; n++) {
        path = configDir() + "/" + ASIDE + "-" + std::to_string(n);
        if (!fs::exists(path, ec)) break;
    }
    if (fs::exists(root(), ec)) {
        bool moved = false;
        for (int attempt = 0; attempt < TRIES && !moved; attempt++) {
            if (attempt > 0) std::this_thread::sleep_for(TRY_AGAIN);
            moved = std::rename(root().c_str(), path.c_str()) == 0;
        }
        if (!moved) {
            brls::Logger::warning("cache: could not be set aside, error {}", errno);
            return;  // again at the next tick
        }
        s.aside.push_back(path);
        s.asideFolder = 0;  // deleteAside() takes the newest first; the older one starts again after it
    }
    std::fill(std::begin(s.made), std::end(s.made), false);
    std::lock_guard<std::mutex> lock(s.mutex);
    s.index.clear();
    s.touched.clear();
    s.clearing = false;
    s.settled = s.dirty = true;
}

// A portion of the files of a cleared cache. True while something is left.
bool deleteAside() {
    State& s = st();
    if (s.aside.empty()) return false;
    const std::string path = s.aside.back();
    for (; s.asideFolder < CacheIndex::FOLDERS; s.asideFolder++) {
        std::vector<Listed> some;
        const std::string folder = under(path, s.asideFolder);
        readFolder(folder, [&](const std::vector<Listed>& files) {
            some = files;
            return false;
        });
        size_t gone = 0;
        for (const Listed& file : some) {
            gone += unlink((folder + "/" + file.name).c_str()) == 0;
            if (!rest(std::chrono::milliseconds(REST_MS)) || mustRest()) return true;
        }
        if (gone > 0) return true;
        if (!rest(std::chrono::milliseconds(REST_MS)) || mustRest()) return true;
    }
    s.asideFolder = 0;
    std::error_code ec;
    fs::remove_all(path, ec);  // only empty folders and the index are left
    s.aside.pop_back();
    return !s.aside.empty();
}

// One file from the flat folder it lies in to the folder of its key. False: not now (it is being
// read, or the card is full).
bool moveHome(uint64_t key, const std::string& name) {
    State& s = st();
    std::lock_guard<std::mutex> writing(s.writing);
    CacheIndex::Entry entry;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        const CacheIndex::Entry* known = s.index.find(key);
        if (!known || !CacheIndex::isFlat(known->folder)) return true;  // downloaded again meanwhile
        entry = *known;
    }
    const Folder home = CacheIndex::homeOf(CacheIndex::groupOf(entry.folder), key);
    makeFolder(home);
    const std::string from = pathOf(entry.folder, name), to = pathOf(home, name);
    bool moved = std::rename(from.c_str(), to.c_str()) == 0;
    if (!moved && access(from.c_str(), F_OK) == 0) {
        if (access(to.c_str(), F_OK) == 0) unlink(to.c_str());  // a copy nobody knows of
        moved = std::rename(from.c_str(), to.c_str()) == 0;
        if (!moved) return false;
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    entry.folder = home;
    if (moved)
        s.index.set(key, entry);
    else
        s.index.erase(key);  // there is no such file
    s.dirty = true;
    return true;
}

// Files from before 0.11.23 into the folders of their keys. True while some are left.
bool moveSome() {
    State& s = st();
    std::vector<std::pair<uint64_t, std::string>> files;
    bool lists = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.settled || s.index.flat().files == 0) return false;
        for (uint64_t key : s.index.flatPictures(MOVED_AT_ONCE)) files.push_back({key, CacheIndex::nameOf(key)});
        lists = files.empty();
    }
    if (lists)  // last: the index does not know their names, the folder does
        readFolder(under(root(), CacheIndex::FLAT_LISTS), [&](const std::vector<Listed>& some) {
            uint64_t key = 0;
            for (const Listed& f : some)
                if (files.size() < MOVED_AT_ONCE && CacheIndex::keyOfFile(CacheIndex::FLAT_LISTS, f.name, key)) files.push_back({key, f.name});
            return false;
        });
    for (const auto& [key, name] : files) {
        if (mustRest() || clearAsked()) return true;
        if (!moveHome(key, name) || !rest(std::chrono::milliseconds(REST_MS))) return false;
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    const bool left = s.index.flat().files > 0;
    if (!left) brls::Logger::info("cache: every file is in its new folder");
    return left && !files.empty();
}

// Over the limit: down to four fifths of it, not again after every new picture.
void trimNow() {
    State& s = st();
    const int64_t most = limit(), keep = most / 10 * 8;
    std::vector<CacheIndex::Old> old;
    int64_t before = 0;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        before = s.index.all().bytes;
        if (!s.settled || before <= most) return;
        old = s.index.oldest(keep, PICTURES_KEPT);
    }
    CacheIndex::Sum pictures, emotes;
    for (const auto& o : old) {
        if (mustRest() || clearAsked() || !rest(std::chrono::milliseconds(REST_MS))) break;
        std::lock_guard<std::mutex> writing(s.writing);
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            const CacheIndex::Entry* known = s.index.find(o.key);
            if (!known || known->used != o.entry.used || known->folder != o.entry.folder) continue;  // wanted meanwhile
        }
        if (unlink(pathOf(o.entry.folder, CacheIndex::nameOf(o.key)).c_str()) != 0 && errno != ENOENT) continue;
        std::lock_guard<std::mutex> lock(s.mutex);
        s.index.erase(o.key);
        s.dirty = true;
        CacheIndex::Sum& removed = CacheIndex::groupOf(o.entry.folder) == Group::Emotes ? emotes : pictures;
        removed.files++;
        removed.bytes += o.entry.size;
    }
    int64_t left = 0;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        left = s.index.all().bytes;
    }
    brls::Logger::info("cache: {} over the limit of {}, removed {} avatars and covers ({}), {} emotes ({}), now {}", megabytes(before),
                       megabytes(most), pictures.files, megabytes(pictures.bytes), emotes.files, megabytes(emotes.bytes), megabytes(left));
}

// One round of the slow work. True while something is left to do soon.
bool tick() {
    if (clearAsked()) setAside();
    if (clearAsked() || mustRest()) return true;
    trimNow();
    const bool moving = moveSome();
    return deleteAside() || moving;
}

// An error (out of memory) ends only the step it is in: clear() needs this thread.
template <typename Step>
void guarded(Step step) {
    try {
        step();
    } catch (const std::exception& e) {
        brls::Logger::error("cache: {}", e.what());
    }
}

void work() {
    State& s = st();
    guarded([&]() {
        std::error_code ec;
        for (fs::directory_iterator f(configDir(), ec), end; !ec && f != end; f.increment(ec))
            if (f->path().filename().string().rfind(ASIDE, 0) == 0) s.aside.push_back(f->path().string());
    });
    guarded(settle);
    auto saved = Clock::now() - SAVE_EVERY;
    bool more = true;
    while (rest(more ? Clock::duration(BUSY_TICK) : Clock::duration(IDLE_TICK), true)) {
        more = false;
        guarded([&]() { more = tick(); });
        if (Clock::now() - saved < SAVE_EVERY) continue;
        guarded(save);
        saved = Clock::now();
    }
}

void write(Group group, const std::string& name, uint64_t key, const std::string& data) {
    State& s = st();
    std::lock_guard<std::mutex> writing(s.writing);
    const Folder home = CacheIndex::homeOf(group, key);
    int before = -1;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.clearing) return;
        if (const CacheIndex::Entry* known = s.index.find(key)) before = known->folder;
    }
    makeFolder(home);
    const bool written = writeFile(pathOf(home, name), data);
    if (written && before >= 0 && before != home) unlink(pathOf(before, name).c_str());
    const bool gone = !written && before == home && access(pathOf(home, name).c_str(), F_OK) != 0;
    std::lock_guard<std::mutex> lock(s.mutex);
    if (written)
        s.index.set(key, {home, (uint32_t)data.size(), now()});
    else if (gone)
        s.index.erase(key);
    if (!s.settled) s.touched.insert(key);
    s.dirty = true;
}

// The file could not be read or is not of the size the index says (cut short by a power loss, or
// the index is older): neither is worth keeping.
void forget(uint64_t key, const CacheIndex::Entry& seen) {
    State& s = st();
    std::lock_guard<std::mutex> writing(s.writing);
    struct stat there {};
    const std::string path = pathOf(seen.folder, CacheIndex::nameOf(key));
    if (stat(path.c_str(), &there) == 0 && there.st_size == (off_t)seen.size) return;  // written again meanwhile
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        const CacheIndex::Entry* known = s.index.find(key);
        if (!known || known->folder != seen.folder || known->size != seen.size) return;
        s.index.erase(key);
        if (!s.settled) s.touched.insert(key);
        s.dirty = true;
    }
    unlink(path.c_str());
}

}  // namespace

Quiet::Quiet() { st().quiet++; }
Quiet::~Quiet() { st().quiet--; }

void start(std::function<void()> onCounted) {
    State& s = st();
    if (s.worker.joinable()) return;
    s.onCounted = std::move(onCounted);
    s.worker = std::thread(work);
}

void stop() {
    State& s = st();
    if (!s.worker.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(s.sleeping);
        s.stopping = true;
    }
    s.wake.notify_all();
    s.worker.join();
    if (clearAsked()) setAside();
    save();
}

bool picture(Group group, const std::string& url, int maxAgeDays, std::string& out) {
    State& s = st();
    const uint64_t key = CacheIndex::keyOf(url);
    const std::string name = CacheIndex::nameOf(key);
    const time_t notBefore = maxAgeDays > 0 ? std::time(nullptr) - maxAgeDays * DAY : 0;
    // Twice: the file may be moved to its new folder between the question and the reading.
    for (int attempt = 0; attempt < 2; attempt++) {
        CacheIndex::Entry entry;
        bool known = false;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            if (s.clearing) return false;
            if (const CacheIndex::Entry* found = s.index.find(key)) {
                known = true;
                entry = *found;
            } else if (s.settled) {
                return false;
            }
        }
        if (!known) {
            // The folders are still being read: look where it may lie.
            for (Folder place : placesOf(group, key))
                if (readFile(pathOf(place, name), out, nullptr, notBefore)) return true;
            return false;
        }
        time_t changed = 0;
        const bool read = readFile(pathOf(entry.folder, name), out, &changed, notBefore);
        if (!read && changed && changed < notBefore) return false;  // too old, but whole
        if (read && out.size() == entry.size) {
            std::lock_guard<std::mutex> lock(s.mutex);
            const CacheIndex::Entry* still = s.index.find(key);
            if (still && (time_t)now() - (time_t)still->used >= DAY) {
                entry = *still;
                entry.used = now();
                s.index.set(key, entry);
                s.dirty = true;
            }
            return true;
        }
        out.clear();
        bool moved = false;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            const CacheIndex::Entry* still = s.index.find(key);
            moved = still && still->folder != entry.folder;
        }
        if (!moved) {
            forget(key, entry);
            return false;
        }
    }
    return false;
}

void savePicture(Group group, const std::string& url, const std::string& data) {
    if (data.empty()) return;
    const uint64_t key = CacheIndex::keyOf(url);
    write(group, CacheIndex::nameOf(key), key, data);
}

std::string text(const std::string& name) {
    if (clearAsked()) return "";
    const uint64_t key = CacheIndex::keyOf(name);
    std::string out;
    const auto look = [&]() {
        for (Folder place : placesOf(Group::Lists, key))
            if (readFile(pathOf(place, name), out)) return true;
        return false;
    };
    // Without waiting for who writes: under its name a list is always whole. Only while a new
    // one takes the place of the old, or it is moved, there is none for a moment.
    if (look()) return out;
    {
        std::lock_guard<std::mutex> lock(st().mutex);
        if (!st().index.find(key)) return "";
    }
    std::lock_guard<std::mutex> writing(st().writing);
    look();
    return out;
}

void saveText(const std::string& name, const std::string& text) {
    if (!text.empty()) write(Group::Lists, name, CacheIndex::keyOf(name), text);
}

std::optional<uint64_t> bytes() {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.clearing) return 0;
    if (s.settled) return (uint64_t)s.index.all().bytes;
    s.askedEarly = true;
    return std::nullopt;
}

void trim() { wakeWorker(); }

void clear() {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.clearing = true;
        s.index.clear();
    }
    wakeWorker();
}

void report() {
    State& s = st();
    CacheIndex::Sum emotes, avatars, covers, lists, flat;
    bool settled = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        settled = s.settled;
        emotes = s.index.sum(Group::Emotes);
        avatars = s.index.sum(Group::Avatars);
        covers = s.index.sum(Group::Covers);
        lists = s.index.sum(Group::Lists);
        flat = s.index.flat();
    }
    brls::Logger::info("cache: {}emotes {} ({} files), avatars and banners {} ({} files), covers {} ({} files), "
                       "lists {} ({} files); {} of {}; {} files still in the old folders",
                       settled ? "" : "not counted yet, so far ", megabytes(emotes.bytes), emotes.files, megabytes(avatars.bytes),
                       avatars.files, megabytes(covers.bytes), covers.files, megabytes(lists.bytes), lists.files,
                       megabytes(emotes.bytes + avatars.bytes + covers.bytes + lists.bytes), megabytes(limit()), flat.files);
}

}  // namespace twns::disk_cache
