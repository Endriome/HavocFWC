#include "fwc.hpp"
#include "reader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <iterator>

namespace hfw {
namespace {

constexpr std::string_view kMagic = "FWC1";

class Writer {
public:
    std::vector<uint8_t> out;
    void varint(uint64_t v) {
        for (; v > 127; v >>= 7) out.push_back(static_cast<uint8_t>(v | 128));
        out.push_back(static_cast<uint8_t>(v));
    }
    void signedVarint(int64_t v) { varint(static_cast<uint64_t>(v) << 1 ^ static_cast<uint64_t>(v >> 63)); }
    void string(std::string const& s) { varint(s.size()); out.insert(out.end(), s.begin(), s.end()); }
    void f64(double d) {
        auto v = std::bit_cast<uint64_t>(d);
        for (int shift = 56; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
    }
};

double finite(Reader& r) {
    double d = r.f64();
    if (!std::isfinite(d)) throw std::runtime_error("a value isn't a number");
    return d;
}

} // namespace

std::vector<uint8_t> writeCounter(Counter const& c) {
    Writer w;
    w.out.assign(kMagic.begin(), kMagic.end());
    auto const& m = c.macro;
    w.string(m.fileName);
    w.string(m.author);
    w.string(m.levelName);
    w.string(m.botName);
    w.varint(m.levelID);
    w.f64(m.tps);
    w.f64(m.duration);
    w.varint(m.platformer);
    w.varint(m.inputs.size());
    int64_t last = 0;
    for (auto const& in : m.inputs) {
        w.signedVarint(in.frame - last);
        w.varint(static_cast<uint64_t>(in.button) << 2 | (in.player2 ? 2u : 0u) | (in.down ? 1u : 0u));
        last = in.frame;
    }
    auto const& s = c.scan;
    w.f64(s.diedAt);
    w.f64(s.length);
    w.f64(s.precision);
    w.varint(static_cast<uint64_t>(s.fast));
    w.varint(s.windows.size());
    for (auto const& k : s.windows) {
        w.varint(k.input);
        for (double d : {k.frames, k.time, k.percent, k.precision, k.gain, k.difficulty}) w.f64(d);
        w.signedVarint(k.early);
        w.signedVarint(k.late);
        w.varint((k.down ? 1u : 0u) | (k.counted ? 2u : 0u) | (k.verified ? 4u : 0u) | (k.openEarly ? 8u : 0u) | (k.openLate ? 16u : 0u));
    }
    return w.out;
}

std::optional<Counter> readCounter(std::span<uint8_t const> data, std::string& error) {
    if (data.size() < kMagic.size() || !std::equal(kMagic.begin(), kMagic.end(), data.begin())) {
        error = "This isn't a .fwc counter.";
        return std::nullopt;
    }
    try {
        // These get passed between people, so nothing in the file is taken on trust.
        Reader r(data);
        r.skip(kMagic.size());
        Counter c;
        auto& m = c.macro;
        m.fileName = r.string();
        m.author = r.string();
        m.levelName = r.string();
        m.botName = r.string();
        m.levelID = static_cast<uint32_t>(r.varint());
        m.tps = finite(r);
        m.duration = finite(r);
        if (m.tps < 1.0 || m.tps > 1e6 || m.duration < 0.0) throw std::runtime_error("its TPS or length is impossible");
        m.platformer = r.varint() != 0;
        auto inputs = r.varint();
        if (inputs > r.left() / 2) throw std::runtime_error("its input count doesn't fit the file");
        int64_t frame = 0;
        for (uint64_t i = 0; i < inputs; ++i) {
            auto step = r.signedVarint();
            if (step < 0 || step > kLatestTick - frame) throw std::runtime_error("an input has an impossible time");
            frame += step;
            auto bits = r.varint();
            Input in{frame, static_cast<uint8_t>(bits >> 2 & 3), (bits & 2) != 0, (bits & 1) != 0};
            if (in.button == 0 || bits >> 4) throw std::runtime_error("an input has an unknown button");
            m.inputs.push_back(in);
        }
        auto& s = c.scan;
        s.diedAt = finite(r);
        s.length = finite(r);
        s.precision = finite(r);
        s.fast = static_cast<int>(std::min<uint64_t>(r.varint(), 2));
        auto windows = r.varint();
        if (windows > m.inputs.size()) throw std::runtime_error("it has more windows than inputs");
        for (uint64_t i = 0; i < windows; ++i) {
            Window k;
            k.input = static_cast<size_t>(r.varint());
            if (k.input >= m.inputs.size()) throw std::runtime_error("a window belongs to no input");
            for (double* d : {&k.frames, &k.time, &k.percent, &k.precision, &k.gain, &k.difficulty}) *d = finite(r);
            k.early = r.signedVarint();
            k.late = r.signedVarint();
            auto bits = r.varint();
            k.down = bits & 1;
            k.counted = (bits & 2) != 0 && k.frames > 0.0 && bucketFor(k.frames) >= 0;
            k.verified = (bits & 4) != 0;
            k.openEarly = (bits & 8) != 0;
            k.openLate = (bits & 16) != 0;
            s.windows.push_back(k);
        }
        s.tally();
        s.markSwift(m);
        m.hash = fnv1a(data);
        return c;
    } catch (std::exception const& e) {
        error = std::string("This counter is damaged: ") + e.what() + ".";
        return std::nullopt;
    }
}

std::optional<Counter> loadCounter(std::filesystem::path const& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "Couldn't open this counter.";
        return std::nullopt;
    }
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    return readCounter(bytes, error);
}

} // namespace hfw
