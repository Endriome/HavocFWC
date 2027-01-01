#include "sounds.hpp"
#include "process.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <asp/fs/std.hpp>

using namespace geode::prelude;

namespace hfw {

std::string chosen(BellSlot const& slot) { return Mod::get()->getSavedValue<std::string>(slot.key, slot.choices.front().id); }
void choose(BellSlot const& slot, std::string const& id) { Mod::get()->setSavedValue<std::string>(slot.key, id); }
std::string customFile(BellSlot const& slot) { return Mod::get()->getSavedValue<std::string>(slot.fileKey, ""); }
void setCustomFile(BellSlot const& slot, std::string const& path) { Mod::get()->setSavedValue<std::string>(slot.fileKey, path); }
float bellVolume() { return std::clamp(static_cast<float>(Mod::get()->getSavedValue<double>("bell-volume", 0.7)), 0.f, 1.5f); }
void setBellVolume(float volume) { Mod::get()->setSavedValue<double>("bell-volume", volume); }

std::string resourcePath(char const* file) { return utf8(Mod::get()->getResourcesDir().toStdPath().unwrapOrDefault() / file); }

std::optional<Ring> ringFor(Window const& w) {
    auto const& slot = isReaper(w) ? kReaperSlot : kBellSlot;
    auto id = chosen(slot);
    if (id == "off") return std::nullopt;
    Ring r;
    r.pitch = bellPitch(w);
    r.volume = bellVolume();
    if (id == "custom") r.path = customFile(slot);
    std::error_code ec;
    if (r.path.empty() || !std::filesystem::is_regular_file(fromUtf8(r.path), ec)) {
        auto const* pick = &slot.choices.front(); // also stands in for a custom file that's gone
        for (auto const& c : slot.choices) if (id == c.id) pick = &c;
        r.path = resourcePath(pick->file);
    }
    return r;
}

void playSound(std::string const& path, float pitch, float volume) {
    FMODAudioEngine::sharedEngine()->playEffect(path, pitch, 0.f, volume);
}

} // namespace hfw
