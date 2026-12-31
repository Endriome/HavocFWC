#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace hfw {

struct RGB { uint8_t r, g, b; };

struct Bucket {
    char const* label;
    double max;   // a window belongs to the first row whose max it doesn't exceed
    RGB color;
};

// Tightest first. Rows are drawn in reverse, so the tightest ends up at the bottom.
inline constexpr std::array<Bucket, 9> kBuckets{{
    {"0-1",   1.0,  {255, 92, 88}},
    {"1-2",   2.0,  {255, 176, 80}},
    {"2-3",   3.0,  {255, 255, 110}},
    {"3-4",   4.0,  {255, 255, 255}},
    {"5-7",   7.0,  {138, 250, 150}},
    {"8-10",  10.0, {116, 196, 255}},
    {"11-18", 18.0, {122, 126, 255}},
    {"19-23", 23.0, {186, 122, 255}},
    {"24-30", 30.0, {255, 132, 236}},
}};

inline constexpr double kMaxWindow = 30.0;

// Windows are in 240ths of a second. -1 means too wide to count.
inline int bucketFor(double frames) {
    for (size_t i = 0; i < kBuckets.size(); ++i)
        if (frames <= kBuckets[i].max + 1e-6) return static_cast<int>(i);
    return -1;
}

// Marker colours step round the wheel one frame at a time, like NaN GD's.
inline RGB markerColor(double frames) {
    static constexpr std::array<RGB, 15> wheel{{
        {255, 0, 0}, {255, 128, 0}, {255, 255, 0}, {255, 255, 255}, {0, 255, 0},
        {0, 255, 128}, {0, 255, 255}, {0, 192, 255}, {0, 128, 255}, {0, 64, 255},
        {0, 0, 255}, {64, 0, 255}, {128, 0, 255}, {192, 0, 255}, {255, 0, 255},
    }};
    int n = static_cast<int>(std::ceil(frames - 1e-6));
    if (n < 1) n = 1;
    if (n <= 15) return wheel[static_cast<size_t>(n - 1)];
    int lift = n >= 30 ? 160 : (n - 15) * 160 / 15;
    return {255, static_cast<uint8_t>(lift), 255};
}

// "6" for whole windows, "0.5" for the sub-frame ones high-TPS macros have.
inline std::string windowText(double frames) {
    char buf[32];
    if (std::abs(frames - std::round(frames)) < 0.05) std::snprintf(buf, sizeof buf, "%d", static_cast<int>(std::lround(frames)));
    else if (frames < 0.1) std::snprintf(buf, sizeof buf, "%.2f", frames);
    else std::snprintf(buf, sizeof buf, "%.1f", frames);
    return std::string(buf) == "0" ? "0.05" : buf;
}

} // namespace hfw
