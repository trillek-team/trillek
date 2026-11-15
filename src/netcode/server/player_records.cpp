#include "netcode/server/player_records.hpp"

#include "engine/engine.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/usernames.hpp"

namespace trillek::netcode {

PlayerRecords::PlayerRecords(flecs::world& world) : world(world) {}

void PlayerRecords::Write(const std::string_view username, const flecs::entity avatar) {
	auto& record = records[UsernameKey(username)];
	record.clear();
	for (const auto& [id, name] : FindPlayerStateComponents(world)) {
		if (const void* value = avatar.try_get(id)) {
			record[name] = EncodeValue(world, id, value);
		}
	}
}

bool PlayerRecords::Restore(const std::string_view username, const flecs::entity avatar) const {
	const auto record = records.find(UsernameKey(username));
	if (record == records.end()) {
		return false;
	}
	for (const auto& [id, name] : FindPlayerStateComponents(world)) {
		const auto value = record->second.find(name);
		if (value == record->second.end()) {
			continue;
		}
		if (const auto decoded = DecodeValue(world, id, avatar.ensure(id), value->second); !decoded) {
			engine::ecs::WorldLog(world).warn("[Server] Skipping {}'s {}: {}", username, name, decoded.error());
			continue;
		}
		avatar.modified(id);
	}
	return true;
}

} // namespace trillek::netcode
