#include "netcode/client/client_flags.hpp"

#include <algorithm>
#include <format>
#include <optional>

#include "netcode/flag_number.hpp"

namespace trillek::netcode {

namespace {

// The value after the flag at `i`, if the next argument is one rather than another flag, advancing `i` past it.
std::optional<std::string_view> OptionalValue(const std::span<const std::string_view> arguments, std::size_t& i) {
	if (i + 1 < arguments.size() && !arguments[i + 1].starts_with("--")) {
		return arguments[++i];
	}
	return std::nullopt;
}

} // namespace

// An address with more than one ':' is IPv6 without brackets.
std::expected<std::string, std::string> AddressWithPort(const std::string_view address) {
	std::string host(address);
	std::optional<std::string_view> port;
	if (address.starts_with('[')) {
		const auto close = address.find(']');
		if (close == std::string_view::npos) {
			return std::unexpected("its IPv6 address has no closing ']'");
		}
		host = address.substr(0, close + 1);
		if (close + 1 < address.size()) {
			if (address[close + 1] != ':') {
				return std::unexpected("something follows its IPv6 address that isn't ':port'");
			}
			port = address.substr(close + 2);
		}
	}
	else if (const auto colons = std::ranges::count(address, ':'); colons == 1) {
		const auto colon = address.find(':');
		host = address.substr(0, colon);
		port = address.substr(colon + 1);
	}
	else if (colons > 1) {
		host = std::format("[{}]", address);
	}
	if (!port) {
		return std::format("{}:{}", host, kDefaultGamePort);
	}
	if (!ParseNumber<std::uint16_t>(*port, 1, 65535)) {
		return std::unexpected(std::format("'{}' isn't a port from 1 to 65535", *port));
	}
	return std::format("{}:{}", host, *port);
}

std::expected<ClientFlags, std::string> ParseClientFlags(const std::span<const std::string_view> arguments) {
	ClientFlags flags;
	bool connecting = false;
	bool hosting = false;
	for (std::size_t i = 0; i < arguments.size(); ++i) {
		const std::string_view flag = arguments[i];
		if (flag == "--connect") {
			connecting = true;
			const auto address = AddressWithPort(OptionalValue(arguments, i).value_or("localhost"));
			if (!address) {
				return std::unexpected(std::format("--connect '{}': {}", arguments[i], address.error()));
			}
			flags.address = *address;
		}
		else if (flag == "--host") {
			hosting = true;
			if (const auto value = OptionalValue(arguments, i)) {
				const auto port = ParseNumber<std::uint16_t>(*value, 1, 65535);
				if (!port) {
					return std::unexpected(std::format("--host '{}' isn't a port from 1 to 65535", *value));
				}
				flags.hostPort = *port;
			}
		}
		else if (flag == "--username") {
			const auto value = OptionalValue(arguments, i);
			if (!value) {
				return std::unexpected("--username needs a name");
			}
			flags.username = *value;
		}
		else if (flag == "--max-players") {
			const auto value = OptionalValue(arguments, i);
			const auto players = value ? ParseNumber<int>(*value, 1, 1'000'000) : std::nullopt;
			if (!players) {
				return std::unexpected(std::format(
					"--max-players '{}' isn't a whole number of Players, 1 or more", value.value_or("")
				));
			}
			flags.maxPlayers = *players;
		}
		else {
			continue;
		}
		// Any of the flags above chooses the Session.
		flags.sessionChosen = true;
	}
	if (connecting && hosting) {
		return std::unexpected("--connect and --host can't go together: a Client either joins a Server or hosts one");
	}
	flags.mode = connecting ? PlayMode::Connecting : hosting ? PlayMode::Hosting : PlayMode::Offline;
	return flags;
}

} // namespace trillek::netcode
