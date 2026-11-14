#include "netcode/server/server_flags.hpp"

#include <format>

#include "netcode/flag_number.hpp"

namespace trillek::netcode {

std::expected<ServerFlags, std::string> ParseServerFlags(const std::span<const std::string_view> arguments) {
	ServerFlags flags;
	for (std::size_t i = 0; i < arguments.size(); ++i) {
		const std::string_view flag = arguments[i];
		if (flag != "--port" && flag != "--max-players") {
			continue;
		}
		if (i + 1 >= arguments.size()) {
			return std::unexpected(std::format("{} needs a value", flag));
		}
		const std::string_view value = arguments[++i];
		if (flag == "--port") {
			const auto port = ParseNumber<std::uint16_t>(value, 1, 65535);
			if (!port) {
				return std::unexpected(std::format("{} '{}' isn't a port from 1 to 65535", flag, value));
			}
			flags.port = *port;
			continue;
		}
		const auto players = ParseNumber<int>(value, 1, 1'000'000);
		if (!players) {
			return std::unexpected(std::format("{} '{}' isn't a whole number of Players, 1 or more", flag, value));
		}
		flags.maxPlayers = *players;
	}
	return flags;
}

} // namespace trillek::netcode
