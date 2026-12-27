#pragma once

#include <algorithm>
#include <deque>
#include <string>

namespace twns {

/// Twitch's "now" and how late Twitch itself is, from the lists of live pieces. The console clock
/// may be off, so nothing is measured against it. When a piece first
/// shows up in the list as finished, Twitch has just finished recording it: the broadcast
/// time it ends at is Twitch's "now" at that moment. Between lists a steady timer counts on.
/// Seeing a piece late only makes the estimate smaller, so the largest of the recent ones is
/// the best, and how much smaller the newest one is says how late that piece came.
/// All times in seconds.
class BroadcastClock {
public:
    /// The list is asked for at another address. The same broadcast (a new address, another
    /// quality) keeps its "now"; how late Twitch is has to be seen again.
    void changeAddress(bool sameBroadcast) {
        lastPiece.clear();
        seenAt = latest = 0;
        recorded = nothingRecorded = false;
        if (sameBroadcast) return;
        offsets.clear();
        edge = length = 0;
    }

    /// A list asked for at `asked` arrived at `steady`: its last finished piece starts at
    /// `start`. `recording`: how many pieces it names that are still being recorded. `ended`: the
    /// broadcast is over, nothing more will come. A list slow to come is the network's fault, so
    /// lateness is counted to the moment it was asked for.
    void observe(const std::string& piece, double start, double duration, double asked, double steady, int recording, bool ended) {
        recorded |= recording > 0;
        nothingRecorded = recorded && recording == 0;
        const bool fresh = piece != lastPiece, first = lastPiece.empty();
        edge = start + duration;
        length = duration;
        seenAt = ended ? 0 : asked;
        lastPiece = piece;
        if (!fresh || first) return;  // the first list may be old news: no "just appeared" moment
        offsets.push_back(edge - steady);
        latest = asked;
        latestEdge = edge;
        while (offsets.size() > REMEMBERED) offsets.pop_front();
    }

    /// 0 while unknown: the first estimates can be late by the time between two lists.
    double now(double steady) const { return known() ? best() + steady : 0; }

    /// How much later than usual the newest piece came, or how long the next one is overdue
    /// (counted to the last list, so a pause without lists adds nothing); 0 while unknown.
    double late() const {
        if (!known() || seenAt <= 0) return 0;
        const double came = latest > 0 ? best() + latest - latestEdge : 0;
        return std::max({0.0, came, best() + seenAt - edge - length});
    }

    /// Nothing is being recorded any more: the broadcast is ending, or an advertisement
    /// runs. A broadcast without low latency never names such pieces, so there it says nothing.
    bool ending() const { return nothingRecorded; }

    /// The time from which late() is no longer the ordinary wait between two lists.
    double lateFrom() const { return length + 1; }

    double newestEdge() const { return edge; }
    double pieceSeconds() const { return length; }

private:
    // About two minutes: Twitch may be late for longer than a few pieces (84 s in the
    // report of 23.12), and by then the late ones must not pass for the usual.
    static constexpr size_t REMEMBERED = 60;

    bool known() const { return offsets.size() >= 3; }
    double best() const { return *std::max_element(offsets.begin(), offsets.end()); }

    std::deque<double> offsets;  // edge - steady when a piece appeared, newest last
    std::string lastPiece;
    bool recorded = false;  // the lists of this address have named pieces still being recorded
    bool nothingRecorded = false;  // and the last one does not
    double edge = 0, length = 0;
    double seenAt = 0;  // steady time of the last list
    double latest = 0, latestEdge = 0;  // when the newest piece appeared (0: none yet here), its end
};

}  // namespace twns
