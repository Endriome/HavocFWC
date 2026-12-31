#pragma once
// .fwc: a finished frame window counter in one file. It holds the replay's inputs and every
// measured window, so it plays back without the original replay and without scanning again.
#include "scan.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hfw {

struct Counter {
    Macro macro;
    Scan scan;
};

std::vector<uint8_t> writeCounter(Counter const& counter);
std::optional<Counter> readCounter(std::span<uint8_t const> data, std::string& error);
std::optional<Counter> loadCounter(std::filesystem::path const& path, std::string& error);

} // namespace hfw
