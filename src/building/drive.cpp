#include "building/drive.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <mutex>
#include <utility>

#include <nlohmann/json.hpp>

#include "building/part.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

using json = nlohmann::json;

bool IsDiskNameChar(const char c) {
	return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '-';
}

} // namespace

std::string DrivePayload(const std::string_view disk) { return json{{"disk", disk}}.dump(); }

std::optional<std::string> ParseDrive(const std::string_view payload) {
	const json parsed = json::parse(payload, nullptr, false);
	if (!parsed.is_object() || parsed.size() != 1 || !parsed.contains("disk") || !parsed.at("disk").is_string()) {
		return std::nullopt;
	}
	auto disk = parsed.at("disk").get<std::string>();
	if (disk.empty() || !std::ranges::all_of(disk, IsDiskNameChar)) {
		return std::nullopt;
	}
	return disk;
}

std::vector<std::string> ShippedDisks(const std::filesystem::path& directory) {
	std::vector<std::string> disks;
	std::error_code error;
	for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
		if (entry.is_regular_file() && entry.path().extension() == ".bin") {
			disks.push_back(entry.path().stem().string());
		}
	}
	std::ranges::sort(disks);
	return disks;
}

std::string NextDisk(const std::span<const std::string> shipped, const std::string_view current) {
	if (shipped.empty()) {
		return {};
	}
	const auto found = std::ranges::find(shipped, current);
	if (found == shipped.end() || found + 1 == shipped.end()) {
		return shipped.front();
	}
	return *(found + 1);
}

const std::vector<std::string>& ShippedDisksOf(const flecs::world& world) {
	static const std::vector<std::string> kNone;
	static std::mutex mutex;
	static std::map<std::string, std::vector<std::string>> byDirectory;
	const auto* platform = world.try_get<engine::platform::PlatformRef>();
	if (platform == nullptr || platform->ptr == nullptr) {
		return kNone;
	}
	const std::string directory = engine::assets::ResolveAsset(world, "disks");
	const std::scoped_lock lock{mutex};
	auto found = byDirectory.find(directory);
	if (found == byDirectory.end()) {
		found = byDirectory.emplace(directory, ShippedDisks(directory)).first;
	}
	return found->second;
}

std::expected<void, std::string> CheckSetDriveDisk(const flecs::entity user, const SetDriveDisk& command) {
	const flecs::world world = WorldOf(user.world());
	const flecs::entity structure = FindStructure(world, command.structure);
	if (!structure) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", command.structure.value));
	}
	const flecs::entity part = FindPart(structure, command.anchor);
	if (!part) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(command.anchor)));
	}
	if (part.get<PartType>().state != kDriveState) {
		return std::unexpected(std::format("{}/{} isn't a Drive", structure.name().c_str(), part.name().c_str()));
	}
	const auto& shipped = ShippedDisksOf(world);
	if (!std::ranges::contains(shipped, command.disk)) {
		return std::unexpected(std::format("no Disk '{}' ships", command.disk));
	}
	const auto box = PartBoxOf(part);
	if (!box) {
		return std::unexpected(std::format("{}/{} has no box", structure.name().c_str(), part.name().c_str()));
	}
	return CheckRange(user, *box);
}

std::optional<DriveUse> DriveUseFor(const flecs::entity aimedPart, const flecs::entity user) {
	const auto entry = EntryOf(aimedPart);
	const auto* type = entry ? aimedPart.try_get<PartType>() : nullptr;
	if (type == nullptr || type->state != kDriveState) {
		return std::nullopt;
	}
	const flecs::entity structure = aimedPart.parent();
	const auto* id = structure.try_get<netcode::NetworkId>();
	const auto state = FindPartState(structure, entry->anchor);
	auto current = state ? ParseDrive(state->payload) : std::nullopt;
	if (id == nullptr || !current) {
		return std::nullopt;
	}
	const auto& shipped = ShippedDisksOf(WorldOf(user.world()));
	const bool missing = !std::ranges::contains(shipped, *current);
	DriveUse use{
		.command = {.structure = *id, .anchor = entry->anchor, .disk = NextDisk(shipped, *current)},
		.current = std::move(*current),
		.missing = missing,
	};
	use.next = use.command.disk;
	if (use.next.empty() || !CheckSetDriveDisk(user, use.command).has_value()) {
		return std::nullopt;
	}
	return use;
}

std::string DriveHint(const DriveUse& use) {
	return std::format("({}{})\nE: next ({})", use.current, use.missing ? ", missing" : "", use.next);
}

PartStateKind DriveStateKind(std::function<void(flecs::entity part, std::string_view payload)> apply) {
	return {
		.parse = [](const std::string_view payload) { return ParseDrive(payload).has_value(); },
		.defaultPayload = DrivePayload(kDefaultDisk),
		.apply = std::move(apply),
	};
}

void RegisterDrives(flecs::world& world) {
	RegisterPartStateKind(world, std::string(kDriveState), DriveStateKind([](flecs::entity, std::string_view) {}));

	world.component<SetDriveDisk>()
		.member("structure", &SetDriveDisk::structure)
		.member("anchor", &SetDriveDisk::anchor)
		.member("disk", &SetDriveDisk::disk);
	netcode::RegisterCommand<SetDriveDisk>(world, "set_drive_disk", netcode::CommandKind::Action);
}

} // namespace trillek::building
