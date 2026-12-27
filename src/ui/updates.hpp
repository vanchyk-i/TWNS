#pragma once

#include "core/github.hpp"

#include <functional>
#include <string>

namespace brls {
class Box;
}

namespace twns::updates {

/// "84 КБ", "1,2 МБ".
std::string sizeText(long long bytes);

/// A dialog with one bar that fills by the bytes moved; `job` runs on a worker, `done`
/// gets its error text ("" = fine) on the UI thread. «Скасувати» stops the job.
void runWithProgress(const std::string& title, std::function<std::string(const github::Progress&)> job,
                     std::function<void(const std::string& error)> done);

/// Where this TWNS.nro lies (argv[0] when started from the homebrew menu).
void setSelfPath(const char* argv0);
/// After the start: a newer version (not cancelled before) opens the update dialog.
void checkOnStart();
/// Опції › «Перевірити оновлення»: the dialog, or a note that this is the newest.
void checkNow();
/// The list of logs to tick and send (Опції › Функції › Додатково).
brls::Box* createSendLogs();
/// In the background, on every start: files that TWNS made and nothing reads any more.
void removeLeftovers();
/// On exit, after an update was downloaded: puts the new TWNS.nro in place and starts it.
void finishOnExit();

}  // namespace twns::updates
