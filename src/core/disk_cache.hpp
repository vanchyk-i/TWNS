#pragma once

#include "core/cache_index.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

/// Downloaded pictures and lists on the card (sdmc:/config/TWNS/cache), up to the size chosen in
/// the settings (key::CACHE_MB). What lies there is known from a list in memory
/// (core/cache_index.hpp), so no question here waits for the card but those for a file itself.
/// Every function may be called from any thread.
namespace twns::disk_cache {

/// When the cache is full, avatars and covers go first and emotes last; the lists stay.
using Group = CacheIndex::Group;

/// Starts the thread that reads the list, compares it with the card and does the slow work in
/// small portions: deleting, moving old files, saving the list. `onCounted`: the size is known
/// now, and bytes() was asked for it before (called on that thread).
void start(std::function<void()> onCounted);
/// While one exists (the player does, from the opening of a stream on), nothing is deleted or
/// moved: that work holds up the network.
struct Quiet {
    Quiet();
    ~Quiet();
    Quiet(const Quiet&) = delete;
    Quiet& operator=(const Quiet&) = delete;
};
/// Before leaving: saves the list.
void stop();

/// The picture of an address, if it is there. `maxAgeDays` > 0: a copy downloaded earlier counts
/// as missing. A picture is marked as used, once a day.
bool picture(Group group, const std::string& url, int maxAgeDays, std::string& out);
void savePicture(Group group, const std::string& url, const std::string& data);

/// Text saved under a name (a downloaded list), "" if none.
std::string text(const std::string& name);
void saveText(const std::string& name, const std::string& text);

/// What the cache takes; nothing while it is still being counted (the first seconds after the
/// start, only if the list was missing or wrong).
std::optional<uint64_t> bytes();
/// After the size in the settings was lowered: what is over it goes, once the player is closed.
void trim();
/// Empty at once for everybody; the files are deleted little by little afterwards.
void clear();
/// How much each group takes, in the log.
void report();

}  // namespace twns::disk_cache
