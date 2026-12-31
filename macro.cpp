#include "macro.hpp"
#include "reader.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace hfw {
double Macro::seconds() const {
    if (duration > 0.0) return duration;
    return inputs.empty() ? 0.0 : static_cast<double>(inputs.back().frame) / tps;
}

std::optional<Macro> parseMacro(std::span<uint8_t const> data, std::string& error) {
    try {
        Reader r(data);
        if (data.size() < 4 || data[0] != 'G' || data[1] != 'D' || data[2] != 'R') {
            error = "This isn't a .gdr2 replay.";
            return std::nullopt;
        }
        r.skip(3);

        Macro m;
        m.hash = fnv1a(data);
        auto version = r.varint();
        if (version != 2) {
            error = "This replay uses an unsupported format version.";
            return std::nullopt;
        }
        bool taggedInputs = !r.string().empty();
        m.author = r.string();
        r.string();                 // description
        m.duration = r.f32();
        r.varint();                 // game version
        m.tps = r.f64();
        r.varint();                 // seed
        r.varint();                 // coins
        r.varint();                 // low detail mode
        m.platformer = r.varint() != 0;
        m.botName = r.string();
        r.varint();                 // bot version
        m.levelID = static_cast<uint32_t>(r.varint());
        m.levelName = r.string();
        r.skip(r.varint());         // bot-specific extension

        for (auto deaths = r.varint(); deaths > 0; --deaths) r.varint();

        auto total = r.varint();
        auto p1Count = r.varint();
        if (total > r.left() || p1Count > total) {
            error = "This replay is damaged: its input count doesn't fit the file.";
            return std::nullopt;
        }

        m.inputs.reserve(static_cast<size_t>(total));
        int64_t frame = 0;
        for (uint64_t i = 0; i < total; ++i) {
            if (i == p1Count) frame = 0; // player 2 is stored after player 1
            auto packed = r.varint();
            // Tools that write inputs out of order store negative steps, so shift as signed.
            auto step = static_cast<int64_t>(packed) >> (m.platformer ? 3 : 1);
            if (step > kLatestTick || step < -kLatestTick) throw std::runtime_error("an input has an impossible time");
            Input in;
            in.player2 = i >= p1Count;
            in.down = packed & 1;
            if (m.platformer) {
                in.button = static_cast<uint8_t>((packed >> 1) & 3);
            }
            frame += step;
            if (frame < 0 || frame > kLatestTick) throw std::runtime_error("an input has an impossible time");
            in.frame = frame;
            if (taggedInputs) r.skip(r.varint());
            if (in.button >= 1) m.inputs.push_back(in);
        }
        std::ranges::stable_sort(m.inputs, {}, &Input::frame);

        if (!std::isfinite(m.tps) || m.tps <= 0.0) m.tps = 240.0;
        if (!std::isfinite(m.duration) || m.duration < 0.0) m.duration = 0.0;
        return m;
    } catch (std::exception const& e) {
        error = std::string("This replay is damaged: ") + e.what() + ".";
        return std::nullopt;
    }
}

std::optional<Macro> loadMacro(std::filesystem::path const& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "Couldn't open this replay.";
        return std::nullopt;
    }
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    return parseMacro(bytes, error);
}

} // namespace hfw
