#pragma once
#include "window.hpp"

#include <array>
#include <vector>

namespace hfw {

struct Scan {
    std::vector<Window> windows;
    std::array<int, kBuckets.size()> counts{};
    int unverified = 0;
    double diedAt = -1.0; // percent, if the macro itself dies

    void tally();
};

enum class Goal { Scan, Play, Record };

} // namespace hfw
