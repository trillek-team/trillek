#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace trillek::saving {

// Reads `--save <path>` from a Game's command line, wherever it sits, and returns the path. Without the flag the save
// is `saves/hangar.json` in `executableDirectory`. Other arguments are left for the Game's other flags. The error
// names the flag when it has no value.
std::expected<std::filesystem::path, std::string>
ParseSaveFlag(std::span<const std::string_view> arguments, const std::filesystem::path& executableDirectory);

// The directory the executable `argv0` sits in, found from how the process was launched. When that can't be worked
// out, the working directory, as the Dedicated Server's asset directory does.
std::filesystem::path ExecutableDirectory(const char* argv0);

} // namespace trillek::saving
