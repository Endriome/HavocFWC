#pragma once
// The replays and saved counters on disk, read in the background so the menu opens at once.
#include "fwc.hpp"

#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace hfw {

struct Entry {
    std::filesystem::path path;
    std::filesystem::file_time_type time{};
    Macro macro;
    std::optional<Scan> scan;  // .fwc files bring their result with them
    size_t clicks = 0;
};
using Shelf = std::vector<std::shared_ptr<Entry const>>; // newest first

class Library {
public:
    static Library& get();
    static std::filesystem::path replayFolder();
    static std::filesystem::path counterFolder();

    void refresh();  
    bool loading() const { return m_loading; }
    int version() const { return m_version; }   // goes up whenever the shelves change
    Shelf const& replays() const { return m_replays; }
    Shelf const& counters() const { return m_counters; }

    // Saves a .fwc file and returns its name, or nullopt with a reason.
    std::optional<std::string> save(Macro const& macro, Scan const& scan, std::string& error);

private:
    Shelf m_replays, m_counters;
    bool m_loading = false, m_again = false;
    int m_version = 0;
};

} // namespace hfw
