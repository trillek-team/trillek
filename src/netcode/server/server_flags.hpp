#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace trillek::netcode {

// The UDP port a Server opens to outside connections unless told otherwise.
inline constexpr std::uint16_t kDefaultGamePort = 27800;

// The most Players a Server takes unless told otherwise.
inline constexpr int kDefaultMaxPlayers = 8;

// How a Server opens to outside connections.
struct ServerFlags {
	std::uint16_t port{kDefaultGamePort};
	int maxPlayers{kDefaultMaxPlayers};
};

// Reads `--port <N> --max-players <N>` from the Dedicated Server's command line, in any order, each optional.
// Arguments that aren't one of these are left for the Game's other flags. The port is 1 to 65535 and the Player count
// at least 1. The error names the flag and its bad value.
std::expected<ServerFlags, std::string> ParseServerFlags(std::span<const std::string_view> arguments);

} // namespace trillek::netcode
