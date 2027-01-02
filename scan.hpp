#pragma once
#include "precision.hpp"
#include "window.hpp"

#include <array>
#include <vector>

namespace hfw {

struct Scan {
    std::vector<Window> windows;
    std::array<int, kBuckets.size()> counts{};
    int unverified = 0;
    double diedAt = -1.0; // percent, if the macro itself dies
    double length = 0.0;  // seconds the macro was followed for
    double precision = 0.0;
    int fast = 0;         // how often the camera moved above 240 TPS: 0 every tick, 1 at 60 Hz, 2 at 240 Hz

    int total() const {
        int n = 0;
        for (int c : counts) n += c;
        return n;
    }
    Window const* tightest() const {
        Window const* best = nullptr;
        for (auto const& w : windows)
            if (w.counted && w.verified && (!best || w.frames < best->frames)) best = &w;
        return best;
    }

    // Finds the clicks that share a frame. A frame is 1/240 s from the first of them, so it means the
    // same thing at any TPS. Worked out from the macro, so older scans and .fwc files get it too.
    void markSwift(Macro const& m) {
        std::vector<Window*> group;
        int64_t first = 0;
        auto close = [&] {
            for (auto* w : group) w->together = static_cast<int>(group.size());
            group.clear();
        };
        for (auto& w : windows) {
            w.together = 1;
            auto const& in = m.inputs[w.input];
            if (!w.down || in.button != 1) continue; // letting go or walking isn't a click
            if (!group.empty() && (in.frame < first || static_cast<double>(in.frame - first) * 240.0 >= m.tps - 1e-6)) close();
            if (group.empty()) first = in.frame;
            group.push_back(&w);
        }
        close();
    }

    void tally() {
        counts.fill(0);
        unverified = 0;
        for (auto const& w : windows) {
            if (!w.verified) ++unverified;
            else if (w.counted) ++counts[static_cast<size_t>(bucketFor(w.frames))];
        }
    }
};

enum class Goal { Scan, Play, Record };

// How a replay should look and sound.
struct Look {
    bool counter = true;     // everything of ours; without it there's no need to scan either
    bool bells = true;
    bool hitboxes = false;
    bool levelUI = true;     // the game's progress bar, percentage, attempt and pause button
    bool song = true;        // in a recording
    float speed = 1.f;
    int height = 0;          // of a recording, 0 for the window's own
};
inline constexpr std::array<float, 6> kSpeeds{0.05f, 0.1f, 0.25f, 0.5f, 0.75f, 1.f};

} // namespace hfw
