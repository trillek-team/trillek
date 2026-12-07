#include "building/drive.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

#include <nlohmann/json.hpp>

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

PartStateKind DriveStateKind(std::function<void(flecs::entity part, std::string_view payload)> apply) {
	return {
		.parse = [](const std::string_view payload) { return ParseDrive(payload).has_value(); },
		.defaultPayload = DrivePayload(kDefaultDisk),
		.apply = std::move(apply),
	};
}

void RegisterDrives(flecs::world& world) {
	RegisterPartStateKind(world, std::string(kDriveState), DriveStateKind([](flecs::entity, std::string_view) {}));
}

} // namespace trillek::building
