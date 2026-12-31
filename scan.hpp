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
    bool fast = false;    // measured with once-a-frame camera updates, see Session::step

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

} // namespace hfw
