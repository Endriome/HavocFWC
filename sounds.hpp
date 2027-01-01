#pragma once
// The bells as the player has set them up.
#include "bells.hpp"

#include <optional>
#include <span>

namespace hfw {

struct BellSlot { char const* key; char const* fileKey; std::span<BellChoice const> choices; };
inline constexpr BellSlot kBellSlot{"bell", "bell-file", kBells}, kReaperSlot{"reaper", "reaper-file", kReapers};

// Chosen sound: an id from the list, "custom" or "off".
std::string chosen(BellSlot const& slot);
void choose(BellSlot const& slot, std::string const& id);
std::string customFile(BellSlot const& slot);            // UTF-8 path
void setCustomFile(BellSlot const& slot, std::string const& path);
float bellVolume();
void setBellVolume(float volume);

std::string resourcePath(char const* file);
std::optional<Ring> ringFor(Window const& window);       // nothing if that bell is off
void playSound(std::string const& path, float pitch = 1.f, float volume = 1.f);

} // namespace hfw
