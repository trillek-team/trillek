#pragma once

#include <cstddef>
#include <expected>
#include <string>

#include <flecs.h>

namespace trillek::avatar {

// Puts new Avatars into a Server's world, taking the level's Spawn Points in turn (round-robin, in the order the
// level lists them). Avatars don't collide, so two at one Spawn Point is harmless.
class AvatarSpawner {
public:
	// `world` needs AvatarModule and LevelsModule imported and the `avatar` prefab defined, and must outlive this.
	explicit AvatarSpawner(flecs::world& world);

	// Spawns an Avatar from the `avatar` prefab at the next Spawn Point, facing the way the Spawn Point faces. The
	// error says why it couldn't: the level has no Spawn Point, or the prefab isn't defined.
	std::expected<flecs::entity, std::string> Spawn();

	// Spawns an Avatar from the `avatar` prefab where the prefab puts it, for a caller that places it itself, as a
	// Player Record does. It takes no Spawn Point. The error says the prefab isn't defined.
	std::expected<flecs::entity, std::string> Instantiate();

private:
	flecs::world& world;
	std::size_t next = 0;
};

} // namespace trillek::avatar
