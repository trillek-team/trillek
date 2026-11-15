#include "avatar/client/avatar_body.hpp"

#include "avatar/avatar_module.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/interpolation.hpp"

namespace trillek::avatar {

AvatarBodyModule::AvatarBodyModule(flecs::world& world) {
	world.import<AvatarModule>();
	// First, so InterpolateRemoteEntities registers ahead of TiltAvatarBody and writes the pitch it reads.
	world.import<netcode::InterpolationModule>();
	world.module<AvatarBodyModule>();

	world.component<AvatarBody>();
	// A no-op in a world without the Framework's LevelModule.
	engine::level::RegisterTag<AvatarBody>(world, "avatar_body");

	// Per Frame, before TransformPropagation (PreStore). The own Avatar's body is disabled, so it never matches.
	world.system<engine::spatial::Transform, const movement::ViewAngles>("TiltAvatarBody")
		.with<AvatarBody>()
		.term_at(1)
		.parent()
		.kind(flecs::PostUpdate)
		.each([](engine::spatial::Transform& body, const movement::ViewAngles& angles) {
			body.rotation.x = angles.pitch;
		});
}

std::expected<flecs::entity, std::string> DefineClientAvatarPrefab(flecs::world& world) {
	const auto prefab = DefineAvatarPrefab(world);
	if (!prefab) {
		return prefab;
	}
	if (const auto extended = levels::ExtendEntity(world, *prefab, kAvatarBodyPath); !extended) {
		return std::unexpected(extended.error());
	}
	return prefab;
}

flecs::entity FindAvatarBody(const flecs::entity avatar) {
	flecs::entity body;
	avatar.children([&body](const flecs::entity child) {
		if (child.has<AvatarBody>()) {
			body = child;
		}
	});
	return body;
}

} // namespace trillek::avatar
