#pragma once
// Reads Eclipse replays (.gdr2) without touching the game, so it can be unit tested.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hfw {

struct Input {
    int64_t frame = 0;    // tick number at the macro's own TPS
    uint8_t button = 1;   // 1 jump, 2 left, 3 right
    bool player2 = false;
    bool down = false;
};

struct Macro {
    std::string fileName;
    std::string author;
    std::string levelName;
    std::string botName;
    uint32_t levelID = 0;
    double tps = 240.0;   // read straight from the file
    double duration = 0.0;
    bool platformer = false;
    uint64_t hash = 0;    // identifies the exact file contents
    std::vector<Input> inputs;

    size_t presses() const;
    double seconds() const;
};

// On failure returns nullopt and fills `error` with a sentence for the user.
std::optional<Macro> parseMacro(std::span<uint8_t const> data, std::string& error);
std::optional<Macro> loadMacro(std::filesystem::path const& path, std::string& error);

} // namespace hfw
