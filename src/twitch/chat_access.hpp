#pragma once

namespace twns::twitch {

/// What keeps this viewer from writing in a chat for good, until they or a moderator do something.
enum class Barrier { None, Banned, Phone, Email };

/// Who the viewer is in a channel's chat.
struct Standing {
    bool subscriber = false, vip = false;
    bool moderator = false;  // or the streamer, or Twitch's staff
    /// The chat's modes do not hold for them.
    bool free() const { return vip || moderator; }
};

/// What Twitch says about it beforehand (social::chatAccess) and what it has refused already.
struct ChatAccess {
    bool known = false;  // Twitch has answered
    bool banned = false;
    bool phoneVerified = false, emailVerified = false;  // of the account
    bool needsPhone = false, needsEmail = false;        // the channel wants it of everyone but these:
    bool subscriberExempt = false, vipExempt = false, moderatorExempt = false;

    bool refusedBanned = false, refusedPhone = false, refusedEmail = false;  // a message was sent and refused

    Barrier barrier(const Standing& me) const {
        const bool exempt = (subscriberExempt && me.subscriber) || (vipExempt && me.vip) || (moderatorExempt && me.moderator);
        if (banned || refusedBanned) return Barrier::Banned;
        // A channel may want it only of some (new accounts): that shows when it refuses.
        if (!phoneVerified && (refusedPhone || (needsPhone && !exempt))) return Barrier::Phone;
        if (!emailVerified && (refusedEmail || (needsEmail && !exempt))) return Barrier::Email;
        return Barrier::None;
    }

    /// A new answer: a ban may be over, the refusals over the phone and the email hold until verified.
    /// With no answer there is nothing to tell when they end: the next message shows it.
    void update(ChatAccess answer) {
        if (!answer.known) {
            refusedBanned = refusedPhone = refusedEmail = false;
            return;
        }
        answer.refusedPhone = refusedPhone;
        answer.refusedEmail = refusedEmail;
        *this = answer;
    }
};

}  // namespace twns::twitch
