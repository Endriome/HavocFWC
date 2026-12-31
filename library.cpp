#include "library.hpp"

#include <Geode/Geode.hpp>
#include <asp/fs/std.hpp>

#include <algorithm>
#include <fstream>
#include <thread>
#include <utility>

using namespace geode::prelude;

namespace hfw {

Library& Library::get() {
    static Library l;
    return l;
}

std::filesystem::path Library::replayFolder() {
    if (auto* eclipse = Loader::get()->getInstalledMod("eclipse.eclipse-menu"))
        return eclipse->getSaveDir().toStdPath().unwrapOrDefault() / "replays";
    return dirs::getModsSaveDir().toStdPath().unwrapOrDefault() / "eclipse.eclipse-menu" / "replays";
}

std::filesystem::path Library::counterFolder() {
    return Mod::get()->getSaveDir().toStdPath().unwrapOrDefault() / "counters";
}

// Runs off the main thread, so it only touches files and what it was given.
static Shelf readShelf(std::filesystem::path const& folder, bool counters, Shelf const& known) {
    std::map<std::filesystem::path, std::shared_ptr<Entry const>> before;
    for (auto const& e : known) before[e->path] = e;
    Shelf out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        auto path = it->path();
        if (path.extension() != (counters ? ".fwc" : ".gdr2")) continue;
        std::error_code timeError;
        auto time = std::filesystem::last_write_time(path, timeError);
        if (auto old = before.find(path); old != before.end() && old->second->time == time) {
            out.push_back(old->second);
            continue;
        }
        auto entry = std::make_shared<Entry>();
        entry->path = path;
        entry->time = time;
        std::string error;
        if (counters) {
            auto c = loadCounter(path, error);
            if (!c) continue;
            entry->macro = std::move(c->macro);
            entry->scan = std::move(c->scan);
        } else {
            auto m = loadMacro(path, error);
            if (!m) continue;
            entry->macro = std::move(*m);
        }
        entry->macro.fileName = asp::fs::Path::fromStdPath(path.stem()).string();
        // Eclipse saves the same press more than once; only the ones that do something are clicks.
        entry->clicks = static_cast<size_t>(std::ranges::count_if(collectActions(entry->macro, false), &Action::down));
        out.push_back(std::move(entry));
    }
    std::ranges::stable_sort(out, std::greater{}, [](auto const& e) { return e->time; });
    return out;
}

void Library::refresh() {
    if (m_loading) { m_again = true; return; }
    m_loading = true;
    std::thread([replayDir = replayFolder(), counterDir = counterFolder(), replays = m_replays, counters = m_counters] {
        auto newReplays = readShelf(replayDir, false, replays);
        auto newCounters = readShelf(counterDir, true, counters);
        Loader::get()->queueInMainThread([a = std::move(newReplays), b = std::move(newCounters)]() mutable {
            auto& l = Library::get();
            l.m_replays = std::move(a);
            l.m_counters = std::move(b);
            l.m_loading = false;
            ++l.m_version;
            if (std::exchange(l.m_again, false)) l.refresh();
        });
    }).detach();
}

std::optional<std::string> Library::save(Macro const& macro, Scan const& scan, std::string& error) {
    auto folder = counterFolder();
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    std::string name = macro.fileName;
    for (auto& c : name)
        if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").contains(c)) c = '_';
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
    if (name.empty()) name = "counter";

    auto bytes = writeCounter({macro, scan});
    auto at = [&](std::string const& n) { return folder / asp::fs::Path(n + ".fwc").toStdPath().unwrapOrDefault(); };
    std::string unique = name;
    for (int i = 2; std::filesystem::exists(at(unique), ec); ++i) unique = fmt::format("{} ({})", name, i);
    std::ofstream file(at(unique), std::ios::binary);
    file.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file) {
        error = "Couldn't write the file. Is the disk full?";
        return std::nullopt;
    }
    refresh();
    return unique + ".fwc";
}

} // namespace hfw
