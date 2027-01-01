#pragma once
// Which bell a click rings, and mixing them into a recording's sound.
#include "window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace hfw {

struct BellChoice { char const* id; char const* name; char const* file; };
inline constexpr BellChoice kBells[] = {{"bell", "Hand bell", "hfw-bell.wav"}, {"chime", "Chime", "hfw-chime.wav"}, {"glass", "Glass", "hfw-glass.wav"},
    {"wood", "Marimba", "hfw-wood.wav"}, {"blip", "Blip", "hfw-blip.wav"}, {"classic", "Classic", "hfw-click.wav"}};
inline constexpr BellChoice kReapers[] = {{"reaper", "Reaper's bell", "hfw-reaper.wav"}, {"church", "Church bell", "hfw-church.wav"},
    {"gong", "Gong", "hfw-gong.wav"}, {"doom", "Doom", "hfw-doom.wav"}};

// 1-frame clicks and several clicks in one frame get the heavy bell.
inline bool isReaper(Window const& w) { return w.frames <= 1.0 + 1e-6 || w.together > 1; }

// Playback speed of the sound, and so its pitch. Up and light for easy clicks, low and heavy for hard ones.
inline float bellPitch(Window const& w) {
    if (isReaper(w)) {
        double less = 0.05 * std::min(w.together - 1, 4) + 0.2 * (1.0 - std::min(w.frames, 1.0));
        return static_cast<float>(1.0 - less);
    }
    double ease = std::clamp(std::log(w.frames) / std::log(kMaxWindow), 0.0, 1.0);
    return static_cast<float>(0.55 * std::pow(2.0 / 0.55, ease));
}

struct Ring {
    double time = 0.0;     // seconds into the video
    std::string path;
    float pitch = 1.f, volume = 1.f;
};
using Samples = std::vector<int16_t>; // stereo, 48 kHz

// Lays every ring over a silent track `length` seconds long.
inline Samples mixBells(std::vector<Ring> const& rings, std::map<std::string, Samples> const& sounds, double length) {
    auto frames = static_cast<size_t>(std::max(0.0, length) * 48000.0);
    std::vector<float> mix(frames * 2);
    for (auto const& r : rings) {
        auto it = sounds.find(r.path);
        if (it == sounds.end() || it->second.size() < 4 || r.pitch <= 0.f || r.time < 0.0) continue;
        auto const& s = it->second;
        size_t last = s.size() / 2 - 1;
        auto start = static_cast<size_t>(r.time * 48000.0);
        for (size_t n = 0; start + n < frames; ++n) {
            double at = static_cast<double>(n) * r.pitch;
            auto i = static_cast<size_t>(at);
            if (i >= last) break;
            auto part = static_cast<float>(at - static_cast<double>(i));
            for (size_t ch = 0; ch < 2; ++ch)
                mix[(start + n) * 2 + ch] += r.volume * (static_cast<float>(s[i * 2 + ch]) * (1.f - part) + static_cast<float>(s[i * 2 + 2 + ch]) * part) / 32768.f;
        }
    }
    Samples out(mix.size());
    // Straight up to 0.6, then bending gently instead of crackling when many ring at once.
    std::ranges::transform(mix, out.begin(), [](float v) {
        float a = std::abs(v);
        if (a > 0.6f) a = 0.6f + 0.4f * std::tanh((a - 0.6f) / 0.4f);
        return static_cast<int16_t>(std::lround(std::copysign(a, v) * 32767.f));
    });
    return out;
}

inline std::vector<uint8_t> wavFile(Samples const& s) {
    std::vector<uint8_t> out;
    out.reserve(44 + s.size() * 2);
    auto text = [&](char const* t) { out.insert(out.end(), t, t + 4); };
    auto put = [&](uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    auto size = static_cast<uint32_t>(s.size() * 2);
    text("RIFF"); put(36 + size, 4); text("WAVE"); text("fmt ");
    put(16, 4); put(1, 2); put(2, 2); put(48000, 4); put(192000, 4); put(4, 2); put(16, 2);
    text("data"); put(size, 4);
    for (auto v : s) put(static_cast<uint16_t>(v), 2);
    return out;
}

} // namespace hfw
