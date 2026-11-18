#include "building/placing.hpp"

#include <format>
#include <optional>

#include <glm/gtc/quaternion.hpp>

#include "avatar/avatar_module.hpp"
#include "building/overlap.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

using engine::spatial::Transform;

// The world itself rather than a stage: iterating a component's tables reads world storage.
flecs::world WorldOf(const flecs::entity entity) {
	return flecs::world(const_cast<ecs_world_t*>(ecs_get_world(entity.world().c_ptr())));
}

// The first Part of any Structure, or Avatar, `box` overlaps, described for a refusal.
std::optional<std::string> FindOverlap(const flecs::world& world, const aim::Box& box) {
	std::optional<std::string> found;
	world.each(world.id<Structure>(), [&](const flecs::entity structure) {
		if (found || structure.has(flecs::Prefab)) {
			return;
		}
		structure.children([&](const flecs::entity part) {
			const auto partBox = !found && part.has<PartType>() ? aim::CollisionBox(part) : std::nullopt;
			if (partBox && BoxesOverlap(box, *partBox)) {
				found = std::format("it overlaps Part {}", part.path().c_str());
			}
		});
	});
	world.each(world.id<avatar::Avatar>(), [&](const flecs::entity avatar) {
		if (found || avatar.has(flecs::Prefab)) {
			return;
		}
		if (const auto capsule = aim::CapsuleOf(avatar); capsule && BoxOverlapsCapsule(box, *capsule)) {
			found = std::format("it overlaps Avatar {}", avatar.name().c_str());
		}
	});
	return found;
}

} // namespace

glm::vec3 RootCellCenter(const PlaceRoot& command) { return command.position + glm::vec3{0.0F, 0.5F, 0.0F}; }

aim::Box RootBox(const PlaceRoot& command) {
	return {
		.center = RootCellCenter(command),
		.halfExtents = glm::vec3{0.5F},
		.rotation = glm::angleAxis(command.yaw, glm::vec3{0.0F, 1.0F, 0.0F}),
	};
}

std::expected<void, std::string> CheckPlaceRoot(const flecs::entity placer, const PlaceRoot& command) {
	const flecs::world world = WorldOf(placer);
	const auto* range = placer.try_get<aim::InteractionRange>();
	const auto* standing = placer.try_get<Transform>();
	const aim::Box box = RootBox(command);
	if (range == nullptr || standing == nullptr
		|| !aim::WithinInteractionRange(*range, aim::EyePosition(*range, standing->position), box)) {
		return std::unexpected("it is out of the placer's Interaction Range");
	}
	if (!FindPartPrefab(world, kRootPartType)) {
		return std::unexpected(std::format("Part type '{}' has no Part prefab", kRootPartType));
	}
	if (auto overlap = FindOverlap(world, box)) {
		return std::unexpected(std::move(*overlap));
	}
	return {};
}

void RegisterPlacing(flecs::world& world) {
	world.component<PlaceRoot>().member("position", &PlaceRoot::position).member("yaw", &PlaceRoot::yaw);
	netcode::RegisterCommand<PlaceRoot>(world, "place_root", netcode::CommandKind::Action);
}

} // namespace trillek::building
