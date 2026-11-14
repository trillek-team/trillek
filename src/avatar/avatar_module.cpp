#include "avatar/avatar_module.hpp"

#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/movement_module.hpp"

namespace trillek::avatar {

AvatarModule::AvatarModule(flecs::world& world) {
	world.import<movement::MovementModule>();
	world.import<levels::LevelsModule>();
	world.module<AvatarModule>();

	world.component<Avatar>();
	// A no-op in a world without the Framework's LevelModule.
	engine::level::RegisterTag<Avatar>(world, "avatar");
}

std::expected<flecs::entity, std::string> DefineAvatarPrefab(flecs::world& world) {
	return levels::DefinePrefab(world, kAvatarPrefab, kAvatarPrefabPath);
}

} // namespace trillek::avatar
