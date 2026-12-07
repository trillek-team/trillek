#include "building/door.hpp"

#include <cassert>
#include <format>

#include <nlohmann/json.hpp>

#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

using engine::physics::ChildShape;
using engine::physics::CollisionShape;
using engine::physics::ShapeType;
using json = nlohmann::json;

glm::vec3 ReadVec3(const json& j, const char* key, const glm::vec3 fallback) {
	if (!j.contains(key)) {
		return fallback;
	}
	const auto& v = j.at(key);
	return {v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>()};
}

void LoadDoorType(const flecs::entity e, const json& j) {
	DoorType door{.open = {.type = ShapeType::Compound}};
	for (const auto& box : j.value("open_collider", json::array())) {
		door.open.compound_children.push_back({
			.type = ShapeType::Box,
			.position = ReadVec3(box, "position", glm::vec3{0.0F}),
			.box_half_extents = ReadVec3(box, "box_half_extents", glm::vec3{0.5F}),
		});
	}
	if (door.open.compound_children.empty()) {
		engine::ecs::Log(e.world()).warn("[Building] Door type '{}' has no open_collider boxes", e.path().c_str());
	}
	e.set<DoorType>(std::move(door));
}

void LoadDoorPanel(const flecs::entity e, const json& j) {
	e.set<DoorPanel>({.openOffset = ReadVec3(j, "open_offset", glm::vec3{0.0F})});
}

// The Door kind's apply: the open compound or the prefab's own closed box, set on the Part, which the Framework turns
// into a new body in place.
void ApplyDoor(const flecs::entity part, const std::string_view payload) {
	const flecs::entity prefab = part.target(flecs::IsA);
	const auto* door = part.try_get<DoorType>();
	const auto* closed = prefab ? prefab.try_get<CollisionShape>() : nullptr;
	if (door == nullptr || closed == nullptr) {
		engine::ecs::Log(part.world()).error("[Building] {} is no Door with both colliders", part.path().c_str());
		return;
	}
	const auto parsed = ParseDoor(payload);
	assert(parsed.has_value() && "the payload was validated on entry");
	const bool open = parsed.value_or(false);
	part.set<CollisionShape>(open ? door->open : *closed);
	part.set<DoorOpen>({open});
}

} // namespace

std::string DoorPayload(const bool open) { return json{{"open", open}}.dump(); }

std::optional<bool> ParseDoor(const std::string_view payload) {
	const json parsed = json::parse(payload, nullptr, false);
	if (!parsed.is_object() || parsed.size() != 1 || !parsed.contains("open") || !parsed.at("open").is_boolean()) {
		return std::nullopt;
	}
	return parsed.at("open").get<bool>();
}

std::expected<void, std::string> CheckSetDoor(const flecs::entity user, const SetDoor& command) {
	const flecs::world world = WorldOf(user.world());
	const flecs::entity structure = FindStructure(world, command.structure);
	if (!structure) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", command.structure.value));
	}
	const flecs::entity part = FindPart(structure, command.anchor);
	if (!part) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(command.anchor)));
	}
	if (part.get<PartType>().state != kDoorState) {
		return std::unexpected(std::format("{}/{} isn't a Door", structure.name().c_str(), part.name().c_str()));
	}
	const auto box = PartBoxOf(part);
	if (!box) {
		return std::unexpected(std::format("{}/{} has no box", structure.name().c_str(), part.name().c_str()));
	}
	if (IsRunByComputer(structure, command.anchor)) {
		return std::unexpected(std::string(kRunByComputer));
	}
	return CheckRange(user, *box);
}

bool IsRunByComputerPart(const flecs::entity aimedPart) {
	const auto entry = EntryOf(aimedPart);
	const auto* type = entry ? aimedPart.try_get<PartType>() : nullptr;
	return type != nullptr && type->state == kDoorState && IsRunByComputer(aimedPart.parent(), entry->anchor);
}

std::optional<SetDoor> DoorUseFor(const flecs::entity aimedPart, const flecs::entity user) {
	const auto entry = EntryOf(aimedPart);
	const auto* type = entry ? aimedPart.try_get<PartType>() : nullptr;
	if (type == nullptr || type->state != kDoorState) {
		return std::nullopt;
	}
	const flecs::entity structure = aimedPart.parent();
	const auto* id = structure.try_get<netcode::NetworkId>();
	const auto state = FindPartState(structure, entry->anchor);
	const auto open = state ? ParseDoor(state->payload) : std::nullopt;
	if (id == nullptr || !open) {
		return std::nullopt;
	}
	const SetDoor command{.structure = *id, .anchor = entry->anchor, .open = !*open};
	return CheckSetDoor(user, command).has_value() ? std::optional{command} : std::nullopt;
}

void RegisterDoors(flecs::world& world) {
	// Shared through the prefab, as PartType is.
	world.component<DoorType>().member("open", &DoorType::open).add(flecs::OnInstantiate, flecs::Inherit);
	world.component<DoorOpen>().member("open", &DoorOpen::open);
	world.component<DoorPanel>().member("open_offset", &DoorPanel::openOffset);
	// A no-op in a world without the Framework's LevelModule.
	engine::level::RegisterComponentLoader(world, "door", LoadDoorType);
	engine::level::RegisterComponentLoader(world, "door_panel", LoadDoorPanel);
	RegisterPartStateKind(
		world,
		std::string(kDoorState),
		{
			.parse = [](const std::string_view payload) { return ParseDoor(payload).has_value(); },
			.defaultPayload = DoorPayload(false),
			.apply = ApplyDoor,
		}
	);

	world.component<SetDoor>()
		.member("structure", &SetDoor::structure)
		.member("anchor", &SetDoor::anchor)
		.member("open", &SetDoor::open);
	netcode::RegisterCommand<SetDoor>(world, "set_door", netcode::CommandKind::Action);
}

} // namespace trillek::building
