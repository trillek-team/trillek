#include "netcode/server/player_records.hpp"

#include <format>

#include <nlohmann/json.hpp>

#include "engine/engine.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/usernames.hpp"

namespace trillek::netcode {

namespace {

nlohmann::json RecordToJson(const std::map<std::string, std::string>& record) {
	nlohmann::json json = nlohmann::json::object();
	for (const auto& [name, value] : record) {
		json[name] = nlohmann::json::parse(value);
	}
	return json;
}

std::expected<std::map<std::string, std::string>, std::string> RecordFromJson(const nlohmann::json& json) {
	if (!json.is_object()) {
		return std::unexpected("a record isn't an object");
	}
	std::map<std::string, std::string> record;
	for (const auto& [name, value] : json.items()) {
		record[name] = PlainText(value);
	}
	return record;
}

} // namespace

PlayerRecords::PlayerRecords(flecs::world& world) : world(world) {}

PlayerRecords::Record PlayerRecords::Capture(const flecs::entity avatar) const {
	Record record;
	for (const auto& [id, name] : FindPlayerStateComponents(world)) {
		if (const void* value = avatar.try_get(id)) {
			record[name] = EncodeValue(world, id, value);
		}
	}
	return record;
}

bool PlayerRecords::Apply(const Record& record, const std::string_view who, const flecs::entity avatar) const {
	for (const auto& [id, name] : FindPlayerStateComponents(world)) {
		const auto value = record.find(name);
		if (value == record.end()) {
			continue;
		}
		if (const auto decoded = DecodeValue(world, id, avatar.ensure(id), value->second); !decoded) {
			engine::ecs::WorldLog(world).warn("[Server] Skipping {}'s {}: {}", who, name, decoded.error());
			continue;
		}
		avatar.modified(id);
	}
	return true;
}

void PlayerRecords::Write(const std::string_view username, const flecs::entity avatar) {
	records[UsernameKey(username)] = Capture(avatar);
}

bool PlayerRecords::Restore(const std::string_view username, const flecs::entity avatar) const {
	const auto record = records.find(UsernameKey(username));
	return record != records.end() && Apply(record->second, username, avatar);
}

void PlayerRecords::WriteLocal(const flecs::entity avatar) { local = Capture(avatar); }

bool PlayerRecords::RestoreLocal(const flecs::entity avatar) const {
	return local && Apply(*local, "Player", avatar);
}

nlohmann::json PlayerRecords::ToJson() const {
	nlohmann::json players = nlohmann::json::object();
	for (const auto& [key, record] : records) {
		players[key] = RecordToJson(record);
	}
	return {{"players", std::move(players)}, {"local_player", local ? RecordToJson(*local) : nlohmann::json()}};
}

std::expected<void, std::string> PlayerRecords::FromJson(const nlohmann::json& json) {
	std::map<std::string, Record> loaded;
	std::optional<Record> loadedLocal;
	if (const auto players = json.find("players"); players != json.end()) {
		if (!players->is_object()) {
			return std::unexpected("'players' isn't an object");
		}
		for (const auto& [key, value] : players->items()) {
			auto record = RecordFromJson(value);
			if (!record) {
				return std::unexpected(std::format("player '{}': {}", key, record.error()));
			}
			loaded[key] = std::move(*record);
		}
	}
	if (const auto localPlayer = json.find("local_player"); localPlayer != json.end() && !localPlayer->is_null()) {
		auto record = RecordFromJson(*localPlayer);
		if (!record) {
			return std::unexpected(std::format("local_player: {}", record.error()));
		}
		loadedLocal = std::move(*record);
	}
	records = std::move(loaded);
	local = std::move(loadedLocal);
	return {};
}

} // namespace trillek::netcode
