#include "core/cache_index.hpp"

#include <algorithm>
#include <cstdio>

namespace twns {

namespace {

constexpr uint32_t VERSION = 0x31435754;  // "TWC1"
constexpr size_t HEAD = 8, ENTRY = 17, TAIL = 4;
constexpr size_t NAME_LENGTH = 16;

uint32_t crc32(const char* data, size_t size) {
    uint32_t crc = ~0u;
    for (size_t i = 0; i < size; i++) {
        crc ^= (uint8_t)data[i];
        for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

template <typename T>
void put(std::string& out, T value) {
    for (size_t i = 0; i < sizeof(T); i++) out += (char)(uint8_t)(value >> (8 * i));
}

template <typename T>
T take(const std::string& in, size_t& at) {
    T value = 0;
    for (size_t i = 0; i < sizeof(T); i++) value |= (T)(uint8_t)in[at++] << (8 * i);
    return value;
}

constexpr int PART_SHIFT = 60;  // of the key: its first digit

// Of two copies the one in the newer place stays. The avatars' flat folder had the covers too
// before 0.11.19, so it is older than the covers' own.
int newness(uint8_t folder) {
    if (!CacheIndex::isFlat(folder)) return 2;
    return folder == CacheIndex::FLAT_COVERS ? 1 : 0;
}

CacheIndex::Folder firstOf(CacheIndex::Group group) {
    switch (group) {
        case CacheIndex::Group::Emotes: return CacheIndex::FIRST_EMOTES;
        case CacheIndex::Group::Avatars: return CacheIndex::FIRST_AVATARS;
        case CacheIndex::Group::Covers: return CacheIndex::FIRST_COVERS;
        default: return CacheIndex::FIRST_LISTS;
    }
}

}  // namespace

CacheIndex::Folder CacheIndex::homeOf(Group group, uint64_t key) {
    // Lists' names are not made of the key, and they differ only at the end («…-12345»), which
    // hardly reaches the first digit.
    const uint64_t part = group == Group::Lists ? key % PARTS : key >> PART_SHIFT;
    return (Folder)(firstOf(group) + part);
}

CacheIndex::Folder CacheIndex::flatOf(Group group) {
    switch (group) {
        case Group::Emotes: return FLAT_EMOTES;
        case Group::Avatars: return FLAT_AVATARS;
        case Group::Covers: return FLAT_COVERS;
        default: return FLAT_LISTS;
    }
}

CacheIndex::Group CacheIndex::groupOf(uint8_t folder) {
    if (folder < FLAT_AVATARS) return Group::Emotes;
    if (folder == FLAT_AVATARS || (folder >= FIRST_AVATARS && folder < FIRST_COVERS)) return Group::Avatars;
    if (folder == FLAT_COVERS || (folder >= FIRST_COVERS && folder < FIRST_LISTS)) return Group::Covers;
    return Group::Lists;
}

int CacheIndex::partOf(uint8_t folder) { return folder - firstOf(groupOf(folder)); }

uint64_t CacheIndex::keyOf(const std::string& text) {
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (unsigned char c : text) h = (h ^ c) * 1099511628211ull;
    return h;
}

std::string CacheIndex::nameOf(uint64_t key) {
    char buf[NAME_LENGTH + 1];
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)key);
    return buf;
}

bool CacheIndex::keyOfFile(Folder folder, const std::string& name, uint64_t& key) {
    const Group group = groupOf(folder);
    if (group == Group::Lists) {
        const std::string part = ".part";
        key = keyOf(name);
        if (name.size() > part.size() && name.compare(name.size() - part.size(), part.size(), part) == 0) return false;
        return isFlat(folder) || homeOf(group, key) == folder;
    }
    if (name.size() != NAME_LENGTH) return false;
    key = 0;
    for (char c : name) {
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return false;
        key = key << 4 | (uint64_t)digit;
    }
    return isFlat(folder) || homeOf(group, key) == folder;
}

const CacheIndex::Entry* CacheIndex::find(uint64_t key) const {
    auto it = entries.find(key);
    return it == entries.end() ? nullptr : &it->second;
}

void CacheIndex::set(uint64_t key, const Entry& entry) {
    erase(key);
    entries[key] = entry;
    sums[entry.folder].files++;
    sums[entry.folder].bytes += entry.size;
}

void CacheIndex::erase(uint64_t key) {
    auto it = entries.find(key);
    if (it == entries.end()) return;
    sums[it->second.folder].files--;
    sums[it->second.folder].bytes -= it->second.size;
    entries.erase(it);
}

void CacheIndex::clear() {
    entries.clear();
    for (Sum& s : sums) s = {};
}

template <typename Which>
CacheIndex::Sum CacheIndex::sumOf(Which which) const {
    Sum all;
    for (int f = 0; f < FOLDERS; f++) {
        if (!which((uint8_t)f)) continue;
        all.files += sums[f].files;
        all.bytes += sums[f].bytes;
    }
    return all;
}

CacheIndex::Sum CacheIndex::sum(Group group) const {
    return sumOf([group](uint8_t folder) { return groupOf(folder) == group; });
}
CacheIndex::Sum CacheIndex::flat() const { return sumOf(isFlat); }
CacheIndex::Sum CacheIndex::all() const {
    return sumOf([](uint8_t) { return true; });
}

std::vector<std::pair<CacheIndex::Folder, uint64_t>> CacheIndex::merge(Folder folder, const std::vector<Found>& found, bool complete,
                                                                       const std::unordered_set<uint64_t>& touched, uint32_t now) {
    std::vector<std::pair<Folder, uint64_t>> twice;
    std::unordered_set<uint64_t> here;
    for (const Found& f : found) {
        here.insert(f.key);
        if (touched.count(f.key)) continue;
        const Entry* known = find(f.key);
        uint32_t used = now;
        if (known) {
            used = known->used;
            if (known->folder != folder) {
                if (newness(folder) < newness(known->folder)) {
                    twice.push_back({folder, f.key});
                    continue;
                }
                twice.push_back({(Folder)known->folder, f.key});
            }
        }
        set(f.key, {folder, f.size, used});
    }
    if (complete) {
        std::vector<uint64_t> gone;
        for (const auto& [key, entry] : entries)
            if (entry.folder == folder && !here.count(key) && !touched.count(key)) gone.push_back(key);
        for (uint64_t key : gone) erase(key);
    }
    return twice;
}

std::vector<CacheIndex::Old> CacheIndex::oldest(int64_t keep, int64_t picturesKept) const {
    std::vector<Old> pictures, emotes, out;
    for (const auto& [key, entry] : entries)
        if (const Group group = groupOf(entry.folder); group != Group::Lists)
            (group == Group::Emotes ? emotes : pictures).push_back({key, entry});
    int64_t total = all().bytes;
    auto take = [&](std::vector<Old>& group, int64_t least) {
        std::sort(group.begin(), group.end(), [](const Old& a, const Old& b) {
            return a.entry.used != b.entry.used ? a.entry.used < b.entry.used : a.key < b.key;
        });
        int64_t have = 0;
        for (const Old& o : group) have += o.entry.size;
        for (const Old& o : group) {
            if (total <= keep || have - (int64_t)o.entry.size < least) break;
            total -= o.entry.size;
            have -= o.entry.size;
            out.push_back(o);
        }
    };
    take(pictures, picturesKept);
    take(emotes, 0);
    return out;
}

std::vector<uint64_t> CacheIndex::flatPictures(size_t most) const {
    std::vector<uint64_t> keys;
    if (sums[FLAT_EMOTES].files + sums[FLAT_AVATARS].files + sums[FLAT_COVERS].files == 0) return keys;
    for (const auto& [key, entry] : entries) {
        if (keys.size() >= most) break;
        if (isFlat(entry.folder) && entry.folder != FLAT_LISTS) keys.push_back(key);
    }
    return keys;
}

std::string CacheIndex::pack() const {
    std::string out;
    out.reserve(HEAD + entries.size() * ENTRY + TAIL);
    put(out, VERSION);
    put(out, (uint32_t)entries.size());
    for (const auto& [key, entry] : entries) {
        put(out, key);
        put(out, entry.folder);
        put(out, entry.size);
        put(out, entry.used);
    }
    put(out, crc32(out.data(), out.size()));
    return out;
}

bool CacheIndex::unpack(const std::string& text) {
    clear();
    if (text.size() < HEAD + TAIL) return false;
    size_t at = 0;
    if (take<uint32_t>(text, at) != VERSION) return false;
    const uint32_t count = take<uint32_t>(text, at);
    if ((text.size() - HEAD - TAIL) / ENTRY != count || (text.size() - HEAD - TAIL) % ENTRY != 0) return false;
    size_t end = text.size() - TAIL;
    if (take<uint32_t>(text, end) != crc32(text.data(), text.size() - TAIL)) return false;
    entries.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        const uint64_t key = take<uint64_t>(text, at);
        Entry entry;
        entry.folder = take<uint8_t>(text, at);
        entry.size = take<uint32_t>(text, at);
        entry.used = take<uint32_t>(text, at);
        if (entry.folder >= FOLDERS) {
            clear();
            return false;
        }
        set(key, entry);
    }
    return true;
}

}  // namespace twns
