#pragma once

#include <functional>
#include <string>

namespace twns::low_latency {

/// Low-latency live (setting «Низька затримка»): Twitch lists the next video pieces
/// ahead of time (#EXT-X-TWITCH-PREFETCH) while they are still being made; ffmpeg does
/// not know these lines and waits for every piece. A tiny local server hands mpv the
/// live playlist with those pieces added as ordinary ones, so playback can stay about
/// 2 s behind live without stalling (the way the Twitch website plays).
///
/// Returns the local address that serves `playlistUrl` rewritten, or "" when the
/// server could not start (then play `playlistUrl` as it is).
/// Without prefetch (normal delay) the server still passes every video piece whole,
/// tried twice, so a connection that breaks halfway never hands ffmpeg a cut piece.
/// `broadcast`: whose live stream it is (the channel): a new address of the same one keeps
/// Twitch's "now".
/// `liveStartFromEnd`: how many pieces from the end mpv starts (its live_start_index).
/// If the server stopped answering (the console slept), it is reopened on a new port.
std::string wrap(const std::string& playlistUrl, const std::string& broadcast, bool withPrefetch, int liveStartFromEnd);

/// Opening the same live stream again without a black pause: downloads the
/// piece mpv will start on (and the next) into memory, then calls `done` (on a worker
/// thread; also when that failed, but never if the pieces were let go meanwhile). mpv,
/// opened then, gets those pieces at once. A piece still being recorded is whole only when
/// the next one begins, so mpv starts on one just begun: less delay.
void warm(const std::string& playlistUrl, bool withPrefetch, int liveStartFromEnd, std::function<void()> done);

/// The player is closed: lets go of the pieces downloaded ahead and their buffers.
void leave();

/// For how long no live piece got a byte while at least one is being downloaded; 0 when none
/// is (for the log).
long long silentMs();

/// The broadcast time (seconds since 1970, UTC) of the moment playback started on,
/// from the playlist's #EXT-X-PROGRAM-DATE-TIME; 0 while unknown. mpv's playback time
/// counts from that moment, so the picture on screen was broadcast at
/// startTime() + playback time.
double startTime();

/// Twitch's "now" (seconds since 1970, by Twitch's own clock, not the console's): from
/// the moments new pieces appear in the list, counted on with the console's steady
/// timer; 0 while unknown.
double twitchNow();
/// How many seconds late Twitch itself is with new pieces, beyond the ordinary wait between
/// two of them; 0 when it is not.
double twitchLate();
/// The broadcast is ending: Twitch records no more pieces.
bool twitchEnding();

/// Broadcast time where the newest piece in the last list the server fetched ends;
/// 0 while unknown. With twitchNow(): how old Twitch's newest piece is, with no
/// request of its own.
double newestEdge();

/// This stream names the pieces still being recorded: only then can low latency get near.
bool piecesAhead();

/// Length of the newest live piece in seconds (2 normally, 4 on some streams); 0 while
/// unknown.
double pieceSeconds();

/// What the live pieces are made of, "ts" or "fMP4"; empty while unknown.
std::string pieceKind();

/// The playlist text as the server gives it (exposed for tests).
std::string rewrite(const std::string& playlist, bool withPrefetch);

}  // namespace twns::low_latency
