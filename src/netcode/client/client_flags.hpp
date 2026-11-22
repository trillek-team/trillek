#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "netcode/server/server_flags.hpp"

namespace trillek::netcode {

// The three ways a Client plays. Offline and Hosting both run an Integrated Server; Connecting joins someone else's.
enum class PlayMode : std::uint8_t {
	// Joins its own Integrated Server, which nobody else can reach.
	Offline,
	// Joins its own Integrated Server, opened to outside connections (`--host`).
	Hosting,
	// Joins another Server, a Hosting Client's or a Dedicated Server (`--connect`).
	Connecting,
};

// How the Client was launched.
struct ClientFlags {
	PlayMode mode{PlayMode::Offline};
	// Connecting only: the Server's address with its port, as the GNS client end takes it.
	std::string address;
	// Hosting only: the UDP port the Integrated Server opens on.
	std::uint16_t hostPort{kDefaultGamePort};
	// Empty asks the Server to assign one.
	std::string username;
	// Hosting only: the most Players the Integrated Server takes, the Client's own included.
	int maxPlayers{kDefaultMaxPlayers};
	// Whether any of the flags below appeared, so they chose the Session and the Client skips the Start screen.
	bool sessionChosen{false};
};

// Reads `--connect [address[:port]] --host [port] --username <name> --max-players <N>` from the Client's command
// line, in any order, each optional. A bare `--connect` joins localhost, and an address without a port gets
// kDefaultGamePort; an IPv6 address may go with or without brackets. `--connect` and `--host` together are an error.
// Arguments that aren't one of these are left for the Game's other flags. The error names the flag and what's wrong.
std::expected<ClientFlags, std::string> ParseClientFlags(std::span<const std::string_view> arguments);

// `address` as the GNS client end takes it, with kDefaultGamePort added when it names no port, as `--connect` reads
// it. The error says what's wrong with it.
std::expected<std::string, std::string> AddressWithPort(std::string_view address);

} // namespace trillek::netcode
