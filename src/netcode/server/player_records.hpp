#pragma once

#include <map>
#include <string>
#include <string_view>

#include <flecs.h>

namespace trillek::netcode {

// The Server's Player Records: one per username, in memory for the Server's run, matched as SameUsername matches
// names. Each holds the components with the player_state trait (netcode_module.hpp) that the Player's Avatar had as
// they left, encoded through the encoding seam. Guests leave none: the Server only writes a record for a username its
// Player chose.
class PlayerRecords {
public:
	// `world` needs every Module that marks a player_state component imported, and must outlive this.
	explicit PlayerRecords(flecs::world& world);

	// Writes `username`'s record from `avatar`, replacing any record the name had.
	void Write(std::string_view username, flecs::entity avatar);

	// Puts `username`'s record on `avatar`, a fresh Avatar, and says whether there was one. A component that no longer
	// decodes is skipped with a warning.
	bool Restore(std::string_view username, flecs::entity avatar) const;

private:
	flecs::world& world;
	// By UsernameKey, then each component's value by its path.
	std::map<std::string, std::map<std::string, std::string>> records;
};

} // namespace trillek::netcode
