#pragma once

#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>
#include <nlohmann/json_fwd.hpp>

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

	// The Local Player's record, in a slot of its own outside the by-username map. Otherwise as Write and Restore.
	void WriteLocal(flecs::entity avatar);
	bool RestoreLocal(flecs::entity avatar) const;

	// Every record as `{"players": {<UsernameKey>: {<component path>: <value>}}, "local_player": {...} or null}`,
	// each value as the encoding seam wrote it, parsed into JSON.
	[[nodiscard]] nlohmann::json ToJson() const;

	// Replaces every record with those in `json`, as ToJson writes it. A missing "players" or "local_player" means
	// none. The error says what in `json` isn't a record; nothing changes then.
	std::expected<void, std::string> FromJson(const nlohmann::json& json);

private:
	using Record = std::map<std::string, std::string>;
	[[nodiscard]] Record Capture(flecs::entity avatar) const;
	bool Apply(const Record& record, std::string_view who, flecs::entity avatar) const;

	flecs::world& world;
	// By UsernameKey, then each component's value by its path.
	std::map<std::string, Record> records;
	std::optional<Record> local;
};

} // namespace trillek::netcode
