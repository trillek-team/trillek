#include "saving/server/save_file.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>

#include "building/server/building_server_module.hpp"
#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/server/computer_record.hpp"
#include "engine/engine.hpp"
#include "logging/stopwatch.hpp"
#include "netcode/encoding.hpp"
#include "netcode/server/player_records.hpp"

namespace trillek::saving {

namespace {

using building::Cell;
using building::PartList;
using building::PartStateEntry;
using building::PartStates;
using building::SaveKey;
using building::SaveKeyCounter;
using building::Structure;
using building::StructurePose;
using building::WireList;

// A Structure as loaded, decoded in full before any is started. `computers` maps each Computer's Part name to its
// record, checked only once the Structure is started.
struct LoadedStructure {
	std::uint32_t key{0};
	StructurePose pose;
	PartList parts;
	WireList wires;
	PartStates states;
	nlohmann::json computers;
};

// A file to write: where, and its whole text.
struct FileWrite {
	std::filesystem::path path;
	std::string text;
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

// Where each Computer's record goes: `<save>.d/computers/`, beside the main file.
std::filesystem::path ComputersDirectory(const std::filesystem::path& save) {
	auto directory = save;
	directory += ".d";
	return directory / "computers";
}

// The `@file:` reference to the Computer file `fileName`, relative to the main file, as the resolver reads it.
std::string ComputerReference(const std::filesystem::path& save, const std::string& fileName) {
	return std::format("{}{}.d/computers/{}", engine::core::kFileRefSigil, save.filename().string(), fileName);
}

// Writes `text` to `<path>.tmp` and renames it over `path`, so a failure leaves the old file.
std::expected<void, std::string> WriteFileSafely(const std::filesystem::path& path, const std::string& text) {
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
		file << text;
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

// Deletes every Computer file in `directory` that isn't in `kept`: Computers removed, or in Structures gone, since.
void DeleteUnreferenced(
	const flecs::world& world,
	const std::filesystem::path& directory,
	const std::set<std::filesystem::path>& kept
) {
	std::error_code error;
	for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
		if (entry.path().extension() != ".json" || kept.contains(entry.path())) {
			continue;
		}
		std::error_code removeError;
		if (!std::filesystem::remove(entry.path(), removeError) && removeError) {
			engine::ecs::Log(world).warn(
				"[Save] Can't delete the unreferenced {}: {}",
				entry.path().string(),
				removeError.message()
			);
		}
	}
}

// The Computer in the Part of `structure` anchored at `anchor`, or a null entity.
flecs::entity ComputerAt(const flecs::entity structure, const Cell& anchor) {
	const flecs::entity part = building::FindPart(structure, anchor);
	return part ? building::ComputerOf(part) : flecs::entity();
}

// The `computers` member of the Structure `structure` keyed `key`: a reference to each Computer's file, by its Part
// name, with the file it names added to `writes`.
nlohmann::json RecordComputers(
	const flecs::world& world,
	const flecs::entity structure,
	const std::uint32_t key,
	const PartList& parts,
	const std::filesystem::path& save,
	std::vector<FileWrite>& writes
) {
	nlohmann::json computers = nlohmann::json::object();
	for (const auto& entry : parts.parts) {
		const flecs::entity computer = ComputerAt(structure, entry.anchor);
		auto record = computer ? computers::RecordComputer(computer) : std::nullopt;
		if (!record) {
			continue;
		}
		// The record names where it belongs, so a file moved or copied by hand can't restore the wrong Computer.
		(*record)["structure"] = key;
		(*record)["anchor"] = EncodeJson(world, entry.anchor);
		const std::string partName = building::PartName(entry.anchor);
		const std::string fileName = std::format("{}_{}.json", key, partName);
		computers[partName] = ComputerReference(save, fileName);
		writes.push_back({ComputersDirectory(save) / fileName, record->dump(2) + '\n'});
	}
	return computers;
}

// The Computer `record` restores in `structure`, keyed `key`, where the main file referenced it by `partName`, or why
// it restores none.
std::expected<flecs::entity, std::string> ComputerFor(
	const flecs::world& world,
	const flecs::entity structure,
	const std::uint32_t key,
	const std::string& partName,
	const nlohmann::json& record
) {
	if (!record.is_object()) {
		return std::unexpected("its record isn't an object");
	}
	const auto savedKey = record.find("structure");
	if (savedKey == record.end() || !savedKey->is_number_unsigned() || savedKey->get<std::uint32_t>() != key) {
		return std::unexpected("its record names another Structure");
	}
	Cell anchor;
	if (const auto decoded = DecodeJson(world, record, "anchor", anchor); !decoded) {
		return std::unexpected(std::format("its record's {}", decoded.error()));
	}
	if (building::PartName(anchor) != partName) {
		return std::unexpected(std::format("its record names another Part, {}", building::PartName(anchor)));
	}
	const flecs::entity computer = ComputerAt(structure, anchor);
	if (!computer) {
		return std::unexpected("no Computer is there");
	}
	return computer;
}

// Hands each of a just-started Structure's Computers its record, to apply when it boots. A record that doesn't belong
// is skipped with a warning, and its Computer cold-boots.
void PendComputers(const flecs::world& world, const flecs::entity structure, const LoadedStructure& loaded) {
	if (loaded.computers.is_null()) {
		return;
	}
	if (!loaded.computers.is_object()) {
		engine::ecs::Log(world).warn("[Save] Structure {}'s 'computers' isn't an object; they cold-boot", loaded.key);
		return;
	}
	for (const auto& [partName, record] : loaded.computers.items()) {
		const auto computer = ComputerFor(world, structure, loaded.key, partName, record);
		if (!computer) {
			engine::ecs::Log(world).warn(
				"[Save] The Computer in {} of Structure {} cold-boots: {}",
				partName,
				loaded.key,
				computer.error()
			);
			continue;
		}
		computer->set<computers::PendingComputerRecord>({record});
	}
}

// The `part_states` member of a Structure: each entry's anchor and its payload, written as a nested JSON object. A
// payload that isn't JSON (which only a bug could put there) is written as a string, and fails the load.
nlohmann::json EncodePartStates(const flecs::world& world, const PartStates& states) {
	nlohmann::json encoded = nlohmann::json::array();
	for (const PartStateEntry& entry : states.entries) {
		auto state = nlohmann::json::parse(entry.payload, nullptr, false);
		encoded.push_back(
			{{"anchor", EncodeJson(world, entry.anchor)}, {"state", state.is_discarded() ? nlohmann::json(entry.payload) : state}}
		);
	}
	return encoded;
}

// Reads the `part_states` member of `json`, absent for a save from before Part state, into `structure.states`. An entry
// whose anchor has no stateful Part, or whose payload its kind can't parse, is an error.
std::expected<void, std::string>
DecodePartStates(const flecs::world& world, const nlohmann::json& json, LoadedStructure& structure) {
	const auto listed = json.find("part_states");
	if (listed == json.end()) {
		return {};
	}
	if (!listed->is_array()) {
		return std::unexpected("'part_states' isn't an array");
	}
	for (const auto& entry : *listed) {
		if (!entry.is_object() || !entry.contains("state")) {
			return std::unexpected("a part_states entry has no 'state'");
		}
		Cell anchor;
		if (auto decoded = DecodeJson(world, entry, "anchor", anchor); !decoded) {
			return std::unexpected(std::format("a part_states entry's {}", decoded.error()));
		}
		const auto part = std::ranges::find(structure.parts.parts, anchor, &building::PartEntry::anchor);
		const auto* kind = part != structure.parts.parts.end() ? building::StateKindOf(world, part->type) : nullptr;
		if (kind == nullptr) {
			return std::unexpected(std::format("part_states names {}, which has no Part with state", building::PartName(anchor)));
		}
		if (building::FindStateEntry(structure.states.entries, anchor) != nullptr) {
			return std::unexpected(std::format("part_states names {} twice", building::PartName(anchor)));
		}
		std::string payload = entry["state"].dump();
		if (!kind->parse(payload)) {
			return std::unexpected(std::format("the state of {} can't be read: {}", building::PartName(anchor), payload));
		}
		structure.states.entries.push_back({.anchor = anchor, .payload = std::move(payload)});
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
		if (auto result = DecodeJson(world, json, "wires", structure.wires); !result) {
			return result;
		}
		return DecodePartStates(world, json, structure);
	}();
	if (!decoded) {
		return std::unexpected(std::format("Structure {}: {}", structure.key, decoded.error()));
	}
	structure.computers = json.value("computers", nlohmann::json());
	return structure;
}

} // namespace

std::filesystem::path DrivesDirectory(const std::filesystem::path& save) {
	auto directory = save;
	directory += ".d";
	return directory / "drives";
}

std::expected<void, std::string>
LoadSave(flecs::world& world, netcode::PlayerRecords& records, const std::filesystem::path& path) {
	std::error_code error;
	if (!std::filesystem::exists(path, error)) {
		return {};
	}
	const engine::profiling::Zone zone{"LoadSave"};
	const logging::Stopwatch stopwatch;
	// Every `@file:` reference (each Computer's record) arrives as the document it names.
	const auto document = [&] {
		const engine::profiling::Zone parsing{"LoadSave: parse"};
		return engine::core::LoadJsonFileResolved(path.string(), "[Save]");
	}();
	if (!document) {
		return std::unexpected(std::format("{}, or a file it references, is missing or doesn't parse", path.string()));
	}
	if (!document->is_object()) {
		return std::unexpected(std::format("{} isn't a JSON object", path.string()));
	}
	const auto version = document->find("version");
	if (version == document->end() || !version->is_number_integer()) {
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
	if (const auto listed = document->find("structures"); listed != document->end()) {
		if (!listed->is_array()) {
			return std::unexpected("'structures' isn't an array");
		}
		const engine::profiling::Zone decoding{"LoadSave: decode Structures"};
		for (const auto& entry : *listed) {
			auto structure = DecodeStructure(world, entry);
			if (!structure) {
				return std::unexpected(structure.error());
			}
			structures.push_back(std::move(*structure));
		}
	}
	if (const auto restored = records.FromJson(*document); !restored) {
		return std::unexpected(restored.error());
	}

	// StartStructure moves the counter past each key it is given, so a stale `next_structure_key` can't repeat one.
	world.get_mut<SaveKeyCounter>().next = document->value("next_structure_key", 1U);
	std::size_t partCount = 0;
	for (auto& loaded : structures) {
		partCount += loaded.parts.parts.size();
		// Starting a Structure builds its Part children, Computers among them, at once, so their records can be set
		// before the first Tick boots them.
		const flecs::entity structure = building::StartStructure(
			world,
			loaded.pose,
			std::move(loaded.parts),
			std::move(loaded.wires),
			loaded.key,
			std::move(loaded.states)
		);
		if (structure) {
			PendComputers(world, structure, loaded);
		}
	}
	engine::ecs::Log(world).info(
		"[Save] Loaded {} Structures ({} Parts) from {} in {:.0f} ms",
		structures.size(),
		partCount,
		path.string(),
		stopwatch.Milliseconds()
	);
	return {};
}

std::expected<void, std::string>
WriteSave(const flecs::world& world, const netcode::PlayerRecords& records, const std::filesystem::path& path) {
	nlohmann::json document = records.ToJson();
	document["version"] = kSaveVersion;
	document["next_structure_key"] = world.get<SaveKeyCounter>().next;
	nlohmann::json structures = nlohmann::json::array();
	std::vector<FileWrite> computerFiles;
	world.query_builder<const SaveKey, const StructurePose, const PartList, const WireList, const PartStates>()
		.with<Structure>()
		.build()
		.each([&](const flecs::entity structure,
				  const SaveKey& key,
				  const StructurePose& pose,
				  const PartList& parts,
				  const WireList& wires,
				  const PartStates& states) {
			structures.push_back(
				{{"key", key.key},
				 {"pose", EncodeJson(world, pose)},
				 {"parts", EncodeJson(world, parts)},
				 {"wires", EncodeJson(world, wires)},
				 {"part_states", EncodePartStates(world, states)},
				 {"computers", RecordComputers(world, structure, key.key, parts, path, computerFiles)}}
			);
		});
	std::ranges::sort(structures.get_ref<nlohmann::json::array_t&>(), {}, [](const nlohmann::json& structure) {
		return structure["key"].get<std::uint32_t>();
	});
	document["structures"] = std::move(structures);

	// Every file the main file references first, and the main file last, so it never references one not yet written.
	std::set<std::filesystem::path> written;
	for (const auto& file : computerFiles) {
		if (auto saved = WriteFileSafely(file.path, file.text); !saved) {
			return saved;
		}
		written.insert(file.path);
	}
	if (auto saved = WriteFileSafely(path, document.dump(2) + '\n'); !saved) {
		return saved;
	}
	DeleteUnreferenced(world, ComputersDirectory(path), written);
	return {};
}

} // namespace trillek::saving
