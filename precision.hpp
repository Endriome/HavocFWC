#pragma once
// NaN GD's precision model (nandl.pages.dev), without its optional nerve, fatigue and CPS modifiers.
//   A player with precision L hits a window of w seconds with chance P(|X| <= wL/2), X ~ N(0, 1).
//   Precision is the L at which the level takes 24 hours to beat on average.
#include "window.hpp"

#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace hfw {

inline constexpr double kRespawn = 0.5;          // seconds added to every attempt
inline constexpr double kGoal = 24.0 * 3600.0;

struct Hurdle { double time, window; }; // both in seconds

inline double expectedClear(std::vector<Hurdle> const& h, size_t n, double L) {
    double reach = 1.0, lost = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double x = 0.5 * h[i].window * L / std::numbers::sqrt2;
        if (x > 6.0) continue; // never missed
        double miss = std::erfc(x);
        lost += (h[i].time + kRespawn) * reach * miss;
        reach *= std::erf(x);
        if (reach < 1e-290) return std::numeric_limits<double>::infinity();
    }
    return (h[n - 1].time + kRespawn) + lost / reach;
}

// Precision for the first n hurdles. `atLeast` is the answer for n - 1: another click never lowers it.
inline double solvePrecision(std::vector<Hurdle> const& h, size_t n, double atLeast = 0.0) {
    if (n == 0 || h[n - 1].time + kRespawn >= kGoal) return atLeast;
    double lo = atLeast, step = std::max(1e-4, atLeast * 0.01), hi = lo + step;
    while (expectedClear(h, n, hi) > kGoal && hi < 1e9) { lo = hi; step *= 2; hi += step; }
    while (hi - lo > 1e-6 * hi) {
        double mid = 0.5 * (lo + hi);
        (expectedClear(h, n, mid) > kGoal ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

// How much of the level's difficulty is behind you after each hurdle, in percent. Each one weighs
// -ln(chance of making it) for a player at the level's final precision, so the weights add up the
// way the chances multiply.
inline std::vector<double> difficultySoFar(std::vector<Hurdle> const& h, double precision) {
    std::vector<double> out;
    double sum = 0.0;
    for (auto const& x : h) {
        double z = 0.5 * x.window * precision / std::numbers::sqrt2;
        sum += z < 1.0 ? -std::log(std::max(std::erf(z), 1e-300)) : -std::log1p(-std::erfc(z));
        out.push_back(sum);
    }
    for (auto& v : out) v = sum > 0.0 ? v / sum * 100.0 : 0.0;
    return out;
}

} // namespace hfw
