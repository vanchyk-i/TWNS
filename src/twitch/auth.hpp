#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace twns::twitch {

/// Twitch application registered for TWNS (public client, device-code flow).
inline const char* CLIENT_ID = "iold3wlr9wbgxx1alnna31wb8qysw3";
inline const char* SCOPES = "user:read:follows chat:read chat:edit user:read:emotes moderator:read:followers";
/// Twitch's own TV app: only its logins work with Twitch's internal API
/// (channel points, Bits rewards, watch streak). A second, optional login.
inline const char* TWITCH_TV_CLIENT_ID = "ue6666qo983tsx6so1t0vnawi233wa";

struct Session {
    std::string accessToken;
    std::string refreshToken;
    int64_t expiresAt = 0;
    std::string userId;
    std::string login;
    std::string displayName;
    std::string profileImageUrl;
    bool valid() const { return !accessToken.empty() && !userId.empty(); }
};

struct DeviceCode {
    std::string deviceCode;
    std::string userCode;
    std::string verificationUri;
    int interval = 5;
    int64_t expiresAt = 0;
};

enum class PollResult { Pending, Done, Expired, Failed };

class Auth {
public:
    /// TWNS's own login (everything but the internal API).
    static Auth& instance();
    /// The second login, as Twitch's TV app, for the internal API.
    static Auth& twitchApp();
    const std::string& clientId() const { return client; }

    void load();
    bool loggedIn();
    Session session();

    /// Valid access token, refreshed when it is about to expire. Empty if logged out.
    std::string accessToken();

    DeviceCode startDeviceLogin();
    PollResult pollDeviceLogin(const DeviceCode& code);
    /// Signed out at once; then, in the background, Twitch is asked to cancel the key.
    void logout();

    /// Forces a refresh after an HTTP 401.
    bool refresh();

private:
    /// The TV app login has no refresh; signs out only if Twitch rejects the token.
    bool checkTvLogin();
    Auth(const char* client, const char* scopes, const char* file) : client(client), scopes(scopes), file(file) {}
    std::string path() const;
    std::string client, scopes, file;
    void save();
    std::string forget();  // the session and its file; returns the access token there was
    bool fetchIdentity(Session& s);

    std::mutex mutex;
    std::mutex refreshMutex;  // one token refresh at a time (Twitch refresh tokens are single-use)
    Session current;
};

}  // namespace twns::twitch
