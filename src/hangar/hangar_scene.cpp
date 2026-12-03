#include "hangar/hangar_scene.hpp"

#include "levels/level.hpp"

namespace trillek::hangar {

void HangarScene::Load(flecs::world& world) {
	sceneRoot_ = world.entity("HangarSceneRoot");
	if (const auto loaded = levels::LoadLevel(world, "levels/hangar.level.json", sceneRoot_); !loaded) {
		engine::ecs::Log(world).error("[Hangar] {}", loaded.error());
	}
}

void HangarScene::Unload(flecs::world& world) {
	if (sceneRoot_) {
		sceneRoot_.destruct();
		sceneRoot_ = flecs::entity{};
	}
	// The level's ambient_light is a world singleton, so the root's destruct doesn't reach it.
	if (world.has<engine::render::AmbientLight>()) {
		world.remove<engine::render::AmbientLight>();
	}
}

} // namespace trillek::hangar
