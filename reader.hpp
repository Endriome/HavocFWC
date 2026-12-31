#pragma once
// Bounds-checked reading shared by the .gdr2 and .fwc formats: big endian floats,
// LEB128 integers and length-prefixed text. Throws when the data runs out.
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace hfw {

inline constexpr int64_t kLatestTick = int64_t{1} << 40; // far beyond any real level

class Reader {
public:
    explicit Reader(std::span<uint8_t const> d) : m_d(d) {}

    size_t left() const { return m_d.size() - m_p; }

    uint8_t byte() {
        if (m_p >= m_d.size()) throw std::runtime_error("the file ends too early");
        return m_d[m_p++];
    }
    uint64_t varint() {
        uint64_t out = 0;
        for (int shift = 0; shift < 70; shift += 7) {
            uint8_t b = byte();
            if (shift < 64) out |= static_cast<uint64_t>(b & 0x7F) << shift;
            if (!(b & 0x80)) return out;
        }
        throw std::runtime_error("a number in the file is malformed");
    }
    int64_t signedVarint() {
        auto v = varint();
        return static_cast<int64_t>(v >> 1) ^ -static_cast<int64_t>(v & 1);
    }
    std::string string() {
        auto n = varint();
        if (n > left()) throw std::runtime_error("a text field is longer than the file");
        std::string s(reinterpret_cast<char const*>(m_d.data() + m_p), static_cast<size_t>(n));
        m_p += static_cast<size_t>(n);
        return s;
    }
    void skip(uint64_t n) {
        if (n > left()) throw std::runtime_error("a block is longer than the file");
        m_p += static_cast<size_t>(n);
    }
    float f32() { return std::bit_cast<float>(static_cast<uint32_t>(big(4))); }
    double f64() { return std::bit_cast<double>(big(8)); }

private:
    uint64_t big(int n) {
        uint64_t v = 0;
        while (n--) v = v << 8 | byte();
        return v;
    }
    std::span<uint8_t const> m_d;
    size_t m_p = 0;
};

inline uint64_t fnv1a(std::span<uint8_t const> d) {
    uint64_t h = 14695981039346656037ull;
    for (auto b : d) h = (h ^ b) * 1099511628211ull;
    return h;
}

} // namespace hfw
