#pragma once

#include <string_view>

#include <flecs.h>

namespace trillek::settings {

// The save slot the Player's settings live in, beside the executable under saves/ (the Framework's default save
// directory). Apart from the world's Save: settings belong to the machine, not to a world.
inline constexpr std::string_view kSettingsSlot = "trillek_settings";

// The settings modal's name under the element that opened it, as the Framework's BuildSettingsModal names it.
inline constexpr std::string_view kSettingsModalName = "SettingsModal";

// Opens the Framework's settings modal under `parent`, building it the first time from the values current then: every
// registered settings section (audio's music and effects volume and mute, for now). Its Back button closes it, and each
// change applies and saves at once. Both the Start screen and the Pause menu call it from their Settings button.
flecs::entity OpenSettings(const flecs::world& world, flecs::entity parent);

} // namespace trillek::settings
