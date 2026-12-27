#pragma once

#include "core/motion_pointer.hpp"

#include <cmath>
#include <cstdio>
#include <string>

namespace twns {

/// How the pointer and its Joy-Con moved, in short, for the usual log: a step five times
/// a second while the pointer is used, given out by the second. No console calls here, so it can be
/// tested on a computer (tests/motion_trace_test.cpp).
///
/// A step: the Joy-Con's side, the pointer's x,y; how far the sensor turned round its x,y,z,
/// degrees, as measured; the mean acceleration x,y,z, mg («-» without a reading); C when the pointer
/// was put in the middle, P when the pose it counts from was taken anew, with how high the nose and
/// the right side were then, degrees; T while the Joy-Con lies on something.
class MotionTrace {
public:
    /// What one Joy-Con's sensor said during a step.
    struct Way {
        MotionPointer::Vector turned, pull;  // degrees; g, a sum
        int count = 0;
        void add(const MotionPointer::Vector& pulls, const MotionPointer::Vector& turns, float seconds) {
            constexpr float TURN = 360;
            turned = {turned.x + turns.x * TURN * seconds, turned.y + turns.y * TURN * seconds, turned.z + turns.z * TURN * seconds};
            pull = {pull.x + pulls.x, pull.y + pulls.y, pull.z + pulls.z};
            count++;
        }
    };
    struct Step {
        bool left = false;
        float x = 0, y = 0;
        Way way;
        bool centred = false;
        int poses = 0;  // MotionPointer::Hand::poses
        MotionPointer::Vector poseUp;
        bool onTable = false;
    };

    /// Whether a step ends now. The caller then gives it to add() and begins new ways.
    bool due(double seconds) {
        const double since = seconds - from;
        if (since < EVERY) return false;
        whole = since < BROKEN;
        from = seconds;
        return true;
    }
    /// `used`: the pointer goes or has just stopped. One that creeps by itself counts too.
    /// Returns what is to be written now, mostly nothing.
    std::string add(const Step& s, bool used) {
        const bool creeps = whole && std::hypot(s.x - lastX, s.y - lastY) >= CREEPS;
        const bool newPose = s.poses != lastPoses;
        lastX = s.x, lastY = s.y, lastPoses = s.poses;
        const bool wanted = whole && (used || creeps);
        if (wanted) {
            char line[160];
            const auto& w = s.way;
            int n = std::snprintf(line, sizeof(line), "%s%c%.0f,%.0f %.2f,%.2f,%.2f ", steps ? "; " : "", s.left ? 'L' : 'R', s.x, s.y, w.turned.x, w.turned.y, w.turned.z);
            if (w.count) std::snprintf(line + n, sizeof(line) - n, "%.0f,%.0f,%.0f", w.pull.x * 1000 / w.count, w.pull.y * 1000 / w.count, w.pull.z * 1000 / w.count);
            else std::snprintf(line + n, sizeof(line) - n, "-");
            text += line;
            if (s.centred || newPose || s.onTable) text += " ";
            if (s.onTable) text += "T";
            if (s.centred) text += "C";
            if (newPose) {
                constexpr float DEGREES = 57.29578f;
                const auto& up = s.poseUp;
                std::snprintf(line, sizeof(line), "P%.0f,%.0f", std::atan2(up.y, std::hypot(up.x, up.z)) * DEGREES, std::atan2(up.x, up.z) * DEGREES);
                text += line;
            }
            steps++;
        }
        if (steps < TOGETHER && (wanted || !steps)) return "";
        std::string out;
        out.swap(text);
        steps = 0;
        return out;
    }

private:
    static constexpr double EVERY = 0.2;   // s
    static constexpr double BROKEN = 1;    // s: nobody asked meanwhile (a lesson, no Joy-Con), what was added up is of no use
    static constexpr float CREEPS = 1;     // px in a step
    static constexpr int TOGETHER = 5;     // steps in a line of the log

    double from = 0;
    bool whole = false;
    float lastX = 0, lastY = 0;
    int lastPoses = 0;
    std::string text;
    int steps = 0;
};

}  // namespace twns
