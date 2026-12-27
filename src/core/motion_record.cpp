#include "core/motion_record.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace twns {

namespace {

constexpr float TURN = 360;
constexpr size_t ROOM = 8 * 1024 * 1024;  // the steps take about three minutes, two minutes of two Joy-Cons 4 MB
constexpr int DIRECTION_EVERY = 20;       // readings
constexpr size_t KEEP = 5;
constexpr const char* PREFIX = "motion-";

const char* HEAD =
    "# S name: a step or its part starts, T seconds. In «read» the person reads and gets ready, nothing is\n"
    "# written until «count» (3-2-1): not to be judged. Then the pointer is put in the middle\n"
    "# r side sample dt_us ax ay az gx gy gz attributes: a reading; mg, 0.001 deg/s\n"
    "# d side sample 9 numbers: the system's direction, 0.0001\n"
    "# f T side points readings up*1000 speed(0.01 deg/s) x y: a frame,\n"
    "# up is counted from the wrist's axis, the readings above are not\n";

}  // namespace

void MotionRecord::begin(const std::string& about) {
    text.clear();
    text.reserve(ROOM);
    text += about + HEAD;
}

void MotionRecord::mark(float seconds, const std::string& name) {
    char line[96];
    std::snprintf(line, sizeof(line), "S %s T %.3f\n", name.c_str(), seconds);
    text += line;
}

void MotionRecord::add(const Reading& r) {
    if (paused) return;
    const char side = r.left ? 'L' : 'R';
    char line[192];
    std::snprintf(line, sizeof(line), "r %c %llu %.0f %.1f %.1f %.1f %.0f %.0f %.0f %u\n", side, r.sample, r.seconds * 1e6f, r.pull.x * 1000,
                  r.pull.y * 1000, r.pull.z * 1000, r.turns.x * TURN * 1000, r.turns.y * TURN * 1000, r.turns.z * TURN * 1000, r.attributes);
    text += line;
    if (!r.direction || sinceDirection[r.left]++ % DIRECTION_EVERY) return;
    std::snprintf(line, sizeof(line), "d %c %llu", side, r.sample);
    text += line;
    for (int i = 0; i < 9; i++) {
        std::snprintf(line, sizeof(line), " %.0f", r.direction[i / 3][i % 3] * 10000);
        text += line;
    }
    text += "\n";
}

void MotionRecord::frame(float seconds, bool left, bool points, int readings, const MotionPointer::Hand& h, float x, float y) {
    if (paused) return;
    char line[192];
    std::snprintf(line, sizeof(line), "f %.3f %c %d %d %.0f %.0f %.0f %.0f %.1f %.1f\n", seconds, left ? 'L' : 'R', points, readings,
                  h.up.x * 1000, h.up.y * 1000, h.up.z * 1000, h.speed * 100, x, y);
    text += line;
}

std::string MotionRecord::take() {
    std::string out = std::move(text);
    text = {};
    paused = false;
    return out;
}

std::string MotionRecord::newPath(std::time_t now, bool leftHand) {
    char name[48];
    std::strftime(name, sizeof(name), "%m%d-%H%M%S", std::localtime(&now));  // sorts by time
    return log::folder() + "/" + PREFIX + name + (leftHand ? "-left.txt" : "-right.txt");
}

std::string MotionRecord::save(const std::string& path, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(log::folder(), ec);
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return std::strerror(errno);
    const bool whole = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    const int error = errno;
    if (std::fclose(f) != 0 || !whole) {
        std::filesystem::remove(path, ec);
        return std::strerror(whole ? errno : error);
    }
    std::vector<std::filesystem::path> old;
    for (auto& e : std::filesystem::directory_iterator(log::folder(), ec))
        if (e.path().filename().string().rfind(PREFIX, 0) == 0) old.push_back(e.path());
    std::sort(old.begin(), old.end(), [](auto& a, auto& b) { return a.filename() > b.filename(); });
    for (size_t i = KEEP; i < old.size(); i++) std::filesystem::remove(old[i], ec);
    return "";
}

}  // namespace twns
