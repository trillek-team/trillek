#include "building/part.hpp"
#include "engine/ecs/opaque_containers.hpp"

#include <format>
#include <map>
#include <optional>

#include <nlohmann/json.hpp>

#include "building/orientation.hpp"
#include "building/part_state.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "netcode/encoding.hpp"

namespace trillek::building {

namespace {

using json = nlohmann::json;

std::string PrefabName(const std::string_view type) { return std::format("{}::{}", kPartsScope, type); }

// The six faces' outward directions, by the names Part type files use.
const std::map<std::string, glm::vec3, std::less<>>& Faces() {
	static const std::map<std::string, glm::vec3, std::less<>> faces = [] {
		std::map<std::string, glm::vec3, std::less<>> all;
		for (const Face face : kFaces) {
			all.emplace(FaceName(face), FaceNormal(face));
		}
		return all;
	}();
	return faces;
}

// The center of the side of a `footprint` box that faces `direction`, from the box's center.
ConnectionPoint FacePoint(const Cell& footprint, const glm::vec3 direction) {
	return {.position = direction * CellCenter(footprint) * 0.5F, .direction = direction};
}

glm::vec3 ReadVec3(const json& j) { return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>()}; }

// One "connection_points" entry, or none for one that names no face or has no position and direction.
std::optional<ConnectionPoint> ReadConnectionPoint(const json& entry, const Cell& footprint) {
	if (entry.is_string()) {
		const auto face = Faces().find(entry.get<std::string>());
		return face == Faces().end() ? std::nullopt : std::optional(FacePoint(footprint, face->second));
	}
	if (!entry.is_object() || !entry.contains("position") || !entry.contains("direction")) {
		return std::nullopt;
	}
	const glm::vec3 direction = ReadVec3(entry.at("direction"));
	if (glm::length(direction) == 0.0F) {
		return std::nullopt;
	}
	return ConnectionPoint{.position = ReadVec3(entry.at("position")), .direction = glm::normalize(direction)};
}

void LoadPartType(const flecs::entity e, const json& j) {
	PartType type;
	if (j.contains("footprint")) {
		const auto& size = j.at("footprint");
		type.footprint = {size.at(0).get<std::int32_t>(), size.at(1).get<std::int32_t>(), size.at(2).get<std::int32_t>()};
	}
	if (!j.contains("connection_points")) {
		for (const auto& [name, direction] : Faces()) {
			type.connectionPoints.push_back(FacePoint(type.footprint, direction));
		}
	}
	else {
		for (const auto& entry : j.at("connection_points")) {
			if (const auto point = ReadConnectionPoint(entry, type.footprint)) {
				type.connectionPoints.push_back(*point);
				continue;
			}
			engine::ecs::Log(e.world()).warn(
				"[Building] Part type '{}' skips connection point {}: give a face name (top, bottom, left, right, "
				"front, back) or a position and a nonzero direction",
				e.path().c_str(),
				entry.dump()
			);
		}
	}
	type.state = j.value("state", std::string{});
	e.set<PartType>(std::move(type));
}

} // namespace

flecs::entity FindPartPrefab(const flecs::world& world, const std::string_view type) {
	const flecs::entity prefab = world.lookup(PrefabName(type).c_str());
	return prefab && prefab.has(flecs::Prefab) && prefab.has<PartType>() ? prefab : flecs::entity{};
}

void RegisterPartTypes(flecs::world& world) {
	RegisterCell(world);
	world.component<ConnectionPoint>()
		.member("position", &ConnectionPoint::position)
		.member("direction", &ConnectionPoint::direction);
	engine::ecs::RegisterVector<ConnectionPoint>(world);
	// Shared through the prefab: a Part type's data is the same for every Part of it.
	world.component<PartType>()
		.member("footprint", &PartType::footprint)
		.member("connectionPoints", &PartType::connectionPoints)
		.member("state", &PartType::state)
		.add(flecs::OnInstantiate, flecs::Inherit);
	// A no-op in a world without the Framework's LevelModule.
	engine::level::RegisterComponentLoader(world, "part", LoadPartType);
}

std::expected<void, std::string> DefinePartPrefabs(flecs::world& world) {
	std::string errors;
	for (const std::string_view type : kPartTypes) {
		const auto defined = levels::DefinePrefab(world, PrefabName(type), std::format("prefabs/parts/{}.json", type));
		if (!defined) {
			errors += errors.empty() ? defined.error() : "; " + defined.error();
		}
		else if (!defined->has<PartType>()) {
			errors += std::format("{}Part type '{}' has no \"part\" component", errors.empty() ? "" : "; ", type);
		}
		else if (const std::string& kind = defined->get<PartType>().state;
				 !kind.empty() && FindPartStateKind(world, kind) == nullptr) {
			errors += std::format(
				"{}Part type '{}' names state kind '{}', which isn't registered", errors.empty() ? "" : "; ", type, kind
			);
		}
	}
	if (!errors.empty()) {
		return std::unexpected(errors);
	}
	return {};
}

} // namespace trillek::building
