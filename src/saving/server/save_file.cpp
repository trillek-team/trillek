#include "saving/server/save_file.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <sstream>
#include <vector>

#include <nlohmann/json.hpp>

#include "building/server/building_server_module.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "netcode/encoding.hpp"
#include "netcode/server/player_records.hpp"

namespace trillek::saving {

namespace {

using building::PartList;
using building::SaveKey;
using building::SaveKeyCounter;
using building::Structure;
using building::StructurePose;
using building::WireList;

// A Structure as loaded, decoded in full before any is started.
struct LoadedStructure {
	std::uint32_t key{0};
	StructurePose pose;
	PartList parts;
	WireList wires;
};

template<typename T>
nlohmann::json EncodeJson(const flecs::world& world, const T& value) {
	return nlohmann::json::parse(netcode::EncodeValue(world, world.id<T>(), &value));
}

template<typename T>
std::expected<void, std::string>
DecodeJson(const flecs::world& world, const nlohmann::json& document, const char* member, T& value) {
	const auto found = document.find(member);
	if (found == document.end()) {
		return std::unexpected(std::format("no '{}'", member));
	}
	if (const auto decoded = netcode::DecodeValue(world, world.id<T>(), &value, netcode::PlainText(*found)); !decoded) {
		return std::unexpected(std::format("'{}': {}", member, decoded.error()));
	}
	return {};
}

std::expected<LoadedStructure, std::string> DecodeStructure(const flecs::world& world, const nlohmann::json& json) {
	if (!json.is_object() || !json.contains("key") || !json["key"].is_number_unsigned()) {
		return std::unexpected("a Structure has no numeric 'key'");
	}
	LoadedStructure structure{.key = json["key"].get<std::uint32_t>()};
	const auto decoded = [&]() -> std::expected<void, std::string> {
		if (auto result = DecodeJson(world, json, "pose", structure.pose); !result) {
			return result;
		}
		if (auto result = DecodeJson(world, json, "parts", structure.parts); !result) {
			return result;
		}
		return DecodeJson(world, json, "wires", structure.wires);
	}();
	if (!decoded) {
		return std::unexpected(std::format("Structure {}: {}", structure.key, decoded.error()));
	}
	return structure;
}

} // namespace

std::expected<void, std::string>
LoadSave(flecs::world& world, netcode::PlayerRecords& records, const std::filesystem::path& path) {
	std::error_code error;
	if (!std::filesystem::exists(path, error)) {
		return {};
	}
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		return std::unexpected(std::format("can't open {}", path.string()));
	}
	std::stringstream text;
	text << file.rdbuf();
	const auto document = nlohmann::json::parse(text.str(), nullptr, false);
	if (document.is_discarded() || !document.is_object()) {
		return std::unexpected(std::format("{} isn't a JSON object", path.string()));
	}
	const auto version = document.find("version");
	if (version == document.end() || !version->is_number_integer()) {
		return std::unexpected(std::format("{} has no 'version'", path.string()));
	}
	if (version->get<int>() != kSaveVersion) {
		return std::unexpected(std::format(
			"{} is version {}, and this build reads version {}",
			path.string(),
			version->get<int>(),
			kSaveVersion
		));
	}

	std::vector<LoadedStructure> structures;
	if (const auto listed = document.find("structures"); listed != document.end()) {
		if (!listed->is_array()) {
			return std::unexpected("'structures' isn't an array");
		}
		for (const auto& entry : *listed) {
			auto structure = DecodeStructure(world, entry);
			if (!structure) {
				return std::unexpected(structure.error());
			}
			structures.push_back(std::move(*structure));
		}
	}
	if (const auto restored = records.FromJson(document); !restored) {
		return std::unexpected(restored.error());
	}

	// StartStructure moves the counter past each key it is given, so a stale `next_structure_key` can't repeat one.
	world.get_mut<SaveKeyCounter>().next = document.value("next_structure_key", 1U);
	for (auto& structure : structures) {
		building::StartStructure(
			world,
			structure.pose,
			std::move(structure.parts),
			std::move(structure.wires),
			structure.key
		);
	}
	return {};
}

std::expected<void, std::string>
WriteSave(const flecs::world& world, const netcode::PlayerRecords& records, const std::filesystem::path& path) {
	nlohmann::json document = records.ToJson();
	document["version"] = kSaveVersion;
	document["next_structure_key"] = world.get<SaveKeyCounter>().next;
	nlohmann::json structures = nlohmann::json::array();
	world.query_builder<const SaveKey, const StructurePose, const PartList, const WireList>()
		.with<Structure>()
		.build()
		.each([&](const SaveKey& key, const StructurePose& pose, const PartList& parts, const WireList& wires) {
			structures.push_back(
				{{"key", key.key},
				 {"pose", EncodeJson(world, pose)},
				 {"parts", EncodeJson(world, parts)},
				 {"wires", EncodeJson(world, wires)}}
			);
		});
	std::ranges::sort(structures.get_ref<nlohmann::json::array_t&>(), {}, [](const nlohmann::json& structure) {
		return structure["key"].get<std::uint32_t>();
	});
	document["structures"] = std::move(structures);

	std::error_code error;
	if (path.has_parent_path()) {
		std::filesystem::create_directories(path.parent_path(), error);
		if (error) {
			return std::unexpected(std::format("can't create {}: {}", path.parent_path().string(), error.message()));
		}
	}
	auto temp = path;
	temp += ".tmp";
	{
		std::ofstream file(temp, std::ios::binary | std::ios::trunc);
		file << document.dump(2) << '\n';
		file.flush();
		if (!file) {
			return std::unexpected(std::format("can't write {}", temp.string()));
		}
	}
	std::filesystem::rename(temp, path, error);
	if (error) {
		return std::unexpected(std::format("can't replace {}: {}", path.string(), error.message()));
	}
	return {};
}

} // namespace trillek::saving
