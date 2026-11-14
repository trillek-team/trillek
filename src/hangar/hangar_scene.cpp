#include "hangar/hangar_scene.hpp"

#include "levels/level.hpp"

namespace trillek::hangar {

void HangarScene::InitializePipeline(const flecs::world& world) {
	// A gameplay scene, as the Framework's SceneBase describes. The hangar never pauses yet, but the paused pipeline
	// keeps the Framework's GameScene and Pausable systems behaving correctly if something adds Paused.
	pipeline_ = engine::ecs::FramePipeline(world).without<engine::scene::MenuScene>().build();
	pausedPipeline_ =
		engine::ecs::FramePipeline(world).without<engine::scene::MenuScene>().without<engine::ecs::Pausable>().build();
	fixedStepPipeline_ = engine::ecs::FixedStepPipeline(world).without<engine::scene::MenuScene>().build();
}

void HangarScene::Load(flecs::world& world) {
	sceneRoot_ = world.entity("HangarSceneRoot");
	if (const auto loaded = levels::LoadLevel(world, "levels/hangar.level.json", sceneRoot_); !loaded) {
		engine::ecs::WorldLog(world).error("[Hangar] {}", loaded.error());
	}
	// The level has no Camera: a Client's comes with its own Avatar, and a Server has none.
	levels::AddPlaceholderCamera(world);
}

void HangarScene::Unload(flecs::world& world) {
	levels::RemovePlaceholderCamera(world);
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
