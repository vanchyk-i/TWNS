#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/// What lies in the cache on the card, kept in memory and in one small file, so that nobody has
/// to ask the card about thousands of files one by one (that took 8 s and held up the
/// network). Only the list: the files themselves are read and written by core/disk_cache.
/// Test: tests/cache_index_test.cpp.
namespace twns {

class CacheIndex {
public:
    enum class Group { Emotes, Avatars, Covers, Lists };
    /// Each group lies in PARTS folders by the first digit of the key (lists by the last one). FLAT_…: the one folder it
    /// had before (emotes until 0.11.22, the others until 0.11.23); files are moved out of there
    /// little by little. The numbers are written into the saved index: never change them.
    static constexpr int PARTS = 16;
    enum Folder : uint8_t {
        FLAT_EMOTES = 0,
        FIRST_EMOTES = 1,
        FLAT_AVATARS = FIRST_EMOTES + PARTS,
        FLAT_COVERS,
        FLAT_LISTS,
        FIRST_AVATARS,
        FIRST_COVERS = FIRST_AVATARS + PARTS,
        FIRST_LISTS = FIRST_COVERS + PARTS,
        FOLDERS = FIRST_LISTS + PARTS
    };

    struct Entry {
        uint8_t folder = 0;
        uint32_t size = 0;
        uint32_t used = 0;  // Unix time
    };
    struct Sum {
        int files = 0;
        int64_t bytes = 0;
    };
    struct Found {  // a file met while reading a folder
        uint64_t key = 0;
        uint32_t size = 0;
    };

    /// The key of an address or of a list's name, and a picture's file name made of it.
    static uint64_t keyOf(const std::string& text);
    static std::string nameOf(uint64_t key);
    /// The key of a file name; false if the cache does not name files so.
    static bool keyOfFile(Folder folder, const std::string& name, uint64_t& key);
    static Folder homeOf(Group group, uint64_t key);
    static Folder flatOf(Group group);
    static Group groupOf(uint8_t folder);
    static bool isFlat(uint8_t folder) { return folder == flatOf(groupOf(folder)); }
    /// Which of the PARTS it is; not for a flat one.
    static int partOf(uint8_t folder);

    const Entry* find(uint64_t key) const;
    void set(uint64_t key, const Entry& entry);
    void erase(uint64_t key);
    void clear();

    Sum sum(Folder folder) const { return sums[folder]; }
    Sum sum(Group group) const;
    /// What still lies in the folders from before.
    Sum flat() const;
    Sum all() const;

    /// Makes the list of a folder what was found in it. `complete`: the folder was read to its
    /// end, so what was not found is gone. Keys in `touched` changed meanwhile and stay as they
    /// are. New files count as used `now`. Returns the second copies to be deleted.
    std::vector<std::pair<Folder, uint64_t>> merge(Folder folder, const std::vector<Found>& found, bool complete,
                                                   const std::unordered_set<uint64_t>& touched, uint32_t now);

    struct Old {
        uint64_t key = 0;
        Entry entry;
    };
    /// What to delete to come down to `keep` bytes, the longest unused first: avatars and covers
    /// while more than `picturesKept` of them is left, then emotes. Lists stay.
    std::vector<Old> oldest(int64_t keep, int64_t picturesKept) const;
    /// Up to `most` pictures that still lie in a flat folder. (Lists are not named by their key.)
    std::vector<uint64_t> flatPictures(size_t most) const;

    /// The file: version, number of entries, entries, CRC32.
    std::string pack() const;
    /// False and empty if the text is damaged or of another version.
    bool unpack(const std::string& text);

private:
    template <typename Which>
    Sum sumOf(Which which) const;

    std::unordered_map<uint64_t, Entry> entries;
    Sum sums[FOLDERS];
};

}  // namespace twns
