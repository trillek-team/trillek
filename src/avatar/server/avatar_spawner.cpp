#include "avatar/server/avatar_spawner.hpp"

#include <algorithm>
#include <vector>

#include "avatar/avatar_module.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/movement_module.hpp"

namespace trillek::avatar {

namespace {

using engine::spatial::Transform;

// The level's Spawn Points in the order the level lists them, which is the order their entities were created in.
std::vector<flecs::entity> SpawnPoints(const flecs::world& world) {
	std::vector<flecs::entity> points;
	world.query_builder().with<levels::SpawnPoint>().with<Transform>().build().each([&](const flecs::entity point) {
		points.push_back(point);
	});
	std::ranges::sort(points, {}, [](const flecs::entity point) { return point.id(); });
	return points;
}

} // namespace

AvatarSpawner::AvatarSpawner(flecs::world& world) : world(world) {}

std::expected<flecs::entity, std::string> AvatarSpawner::Instantiate() {
	const flecs::entity prefab = world.lookup(std::string(kAvatarPrefab).c_str());
	if (!prefab || !prefab.has(flecs::Prefab)) {
		return std::unexpected("the 'avatar' prefab isn't defined");
	}
	return world.entity().is_a(prefab);
}

std::expected<flecs::entity, std::string> AvatarSpawner::Spawn() {
	const auto points = SpawnPoints(world);
	if (points.empty()) {
		return std::unexpected("the level has no Spawn Point");
	}
	// A Spawn Point is a top-level entity of the level, so its Transform is its place in the world.
	const Transform place = points[next % points.size()].get<Transform>();
	++next;

	const auto spawned = Instantiate();
	if (!spawned) {
		return spawned;
	}
	spawned->set<Transform>({.position = place.position, .rotation = place.rotation});
	spawned->set<movement::ViewAngles>({.yaw = place.rotation.y});
	return spawned;
}

} // namespace trillek::avatar
