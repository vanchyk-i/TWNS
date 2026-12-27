// The list of what lies in the cache on the card (core/cache_index.hpp).
// g++ -std=c++17 -I src tests/cache_index_test.cpp src/core/cache_index.cpp -o cache_index && ./cache_index
#include "core/cache_index.hpp"

#include <algorithm>
#include <cstdio>

using twns::CacheIndex;

static int failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

int main() {
    const uint64_t A = 0xa000000000000001ull, B = 0xb000000000000002ull;
    const auto inA = CacheIndex::homeOf(CacheIndex::Group::Emotes, A);
    {
        CacheIndex index;
        index.set(A, {inA, 100, 5});
        index.set(B, {CacheIndex::FLAT_AVATARS, 200, 6});
        index.set(A, {inA, 150, 7});
        check(index.all().files == 2 && index.all().bytes == 350, "a file written again counts once");
        CacheIndex other;
        const std::string text = index.pack();
        check(other.unpack(text) && other.all().bytes == 350 && other.find(A)->used == 7, "saved and read");
        std::string damaged = text;
        damaged[12] ^= 1;
        check(!other.unpack(damaged) && other.all().files == 0, "a changed bit is noticed");
        check(!other.unpack(text.substr(0, text.size() - 5)), "a file cut short is noticed");
        check(!other.unpack(""), "no file");
    }
    {
        uint64_t key = 0;
        check(CacheIndex::keyOfFile(inA, CacheIndex::nameOf(A), key) && key == A, "the name leads back to the key");
        check(CacheIndex::nameOf(A)[0] == 'a' && inA == CacheIndex::FIRST_EMOTES + 10, "the folder is the first character");
        check(!CacheIndex::keyOfFile(inA, CacheIndex::nameOf(B), key), "an emote in a wrong folder");
        check(!CacheIndex::keyOfFile(CacheIndex::FLAT_COVERS, CacheIndex::nameOf(A) + ".part", key), "an unfinished picture");
        check(!CacheIndex::keyOfFile(CacheIndex::FLAT_LISTS, "7tv-global.json.part", key), "an unfinished list");
        check(CacheIndex::keyOfFile(CacheIndex::FLAT_LISTS, "7tv-global.json", key) && key == CacheIndex::keyOf("7tv-global.json"), "a list");
    }
    {
        CacheIndex index;
        index.set(A, {inA, 100, 5});
        index.set(0xa2, {inA, 100, 5});
        index.set(0xa3, {inA, 100, 5});
        index.merge(inA, {{A, 120}, {0xa4, 40}, {0xa5, 40}}, true, {0xa3, 0xa5}, 99);
        check(index.find(A)->size == 120 && index.find(A)->used == 5, "a known file keeps its date");
        check(!index.find(0xa2), "a file that is gone");
        check(index.find(0xa3) && !index.find(0xa5), "what changed meanwhile stays as it is");
        check(index.find(0xa4) && index.find(0xa4)->used == 99, "a new file");
        index.merge(inA, {}, false, {}, 99);
        check(index.find(A), "a folder not read to its end takes nothing away");
    }
    {
        CacheIndex index;
        index.set(A, {inA, 100, 5});
        auto twice = index.merge(CacheIndex::FLAT_EMOTES, {{A, 100}}, true, {}, 9);
        check(twice.size() == 1 && twice[0].first == CacheIndex::FLAT_EMOTES && index.find(A)->folder == inA, "the copy in the old folder goes");
        index.set(A, {CacheIndex::FLAT_EMOTES, 100, 5});
        twice = index.merge(inA, {{A, 100}}, true, {}, 9);
        check(twice.size() == 1 && twice[0].first == CacheIndex::FLAT_EMOTES && index.find(A)->folder == inA, "also when it was found first");
        check(index.all().files == 1, "and it counts once");
    }
    {
        CacheIndex index;
        for (uint64_t i = 1; i <= 10; i++) index.set(i, {CacheIndex::FLAT_AVATARS, 10, (uint32_t)i});
        for (uint64_t i = 11; i <= 20; i++) index.set(i, {CacheIndex::FLAT_EMOTES, 10, (uint32_t)i});
        index.set(21, {CacheIndex::FLAT_LISTS, 1000, 0});
        const auto old = index.oldest(1100, 50);
        check(old.size() == 10 && old[0].key == 1 && old[4].key == 5 && old[5].key == 11, "the oldest pictures, then the oldest emotes");
        check(index.oldest(5000, 0).empty(), "nothing over the limit");
        check(index.flatPictures(14).size() == 14, "a portion of the pictures to move");
    }
    {
        using Group = CacheIndex::Group;
        bool placed = true, own = true;
        for (Group group : {Group::Emotes, Group::Avatars, Group::Covers, Group::Lists}) {
            const auto home = CacheIndex::homeOf(group, B);
            placed &= CacheIndex::groupOf(home) == group && !CacheIndex::isFlat(home) && CacheIndex::partOf(home) == (group == Group::Lists ? (int)(B % 16) : 11);
            placed &= CacheIndex::groupOf(CacheIndex::flatOf(group)) == group && CacheIndex::isFlat(CacheIndex::flatOf(group));
        }
        std::vector<int> count(4);
        for (int f = 0; f < CacheIndex::FOLDERS; f++) count[(int)CacheIndex::groupOf((uint8_t)f)]++;
        for (int c : count) own &= c == CacheIndex::PARTS + 1;
        check(placed, "every group has its folders");
        check(own && CacheIndex::FOLDERS == 68, "sixteen and the flat one each");
        check(CacheIndex::FLAT_AVATARS == 17 && CacheIndex::FLAT_COVERS == 18 && CacheIndex::FLAT_LISTS == 19, "an index of 0.11.22 means the same");
        uint64_t key = 0;
        const std::string list = "7tv-global.json";
        const auto listHome = CacheIndex::homeOf(Group::Lists, CacheIndex::keyOf(list));
        check(CacheIndex::keyOfFile(listHome, list, key) && !CacheIndex::keyOfFile((CacheIndex::Folder)(listHome == CacheIndex::FIRST_LISTS ? listHome + 1 : CacheIndex::FIRST_LISTS), list, key), "a list only in its own folder");
        CacheIndex index;
        index.set(B, {CacheIndex::FLAT_AVATARS, 10, 5});
        auto twice = index.merge(CacheIndex::FLAT_COVERS, {{B, 10}}, true, {}, 9);
        check(twice.size() == 1 && twice[0].first == CacheIndex::FLAT_AVATARS, "the covers' own folder is newer than the avatars'");
        twice = index.merge(CacheIndex::homeOf(Group::Covers, B), {{B, 10}}, true, {}, 9);
        check(twice.size() == 1 && twice[0].first == CacheIndex::FLAT_COVERS && index.flat().files == 0 && index.sum(Group::Covers).files == 1, "and the sixteen are newer than both");
    }
    {
        // Lists are named alike, only the number at the end differs: they must not pile up in one folder.
        int inFolder[CacheIndex::PARTS] = {}, most = 0;
        for (int i = 0; i < 160; i++) {
            const auto key = CacheIndex::keyOf("7tv-channel-" + std::to_string(1000 + i));
            most = std::max(most, ++inFolder[CacheIndex::partOf(CacheIndex::homeOf(CacheIndex::Group::Lists, key))]);
        }
        check(most <= 30, "lists spread over the folders");
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed != 0;
}
