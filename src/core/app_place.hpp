#pragma once

#include <string>

/// Two apps come from this code: the released TWNS and «TWNS тест» (cmake -DTWNS_TEST=ON). They stand
/// side by side on a console, each with its own icon, settings, logins and updates.
namespace twns::place {

#ifdef TWNS_TEST
inline constexpr bool TEST = true;
/// The folder's name on the card and in the reports, and of the program in it.
inline constexpr const char* FOLDER = "TWNS-test";
inline constexpr const char* PROGRAM = "TWNS-test.nro";
inline constexpr const char* LOGO = "logo_wide_test";
#else
inline constexpr bool TEST = false;
inline constexpr const char* FOLDER = "TWNS";
inline constexpr const char* PROGRAM = "TWNS.nro";
inline constexpr const char* LOGO = "logo_wide";
#endif

/// Folders on the card `root` ("sdmc:"), without a slash at the end.
inline std::string programFolder(const std::string& root = "sdmc:") { return root + "/switch/" + FOLDER; }
inline std::string configFolder(const std::string& root = "sdmc:") { return root + "/config/" + FOLDER; }

}  // namespace twns::place
