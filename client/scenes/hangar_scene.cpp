#include "client/scenes/hangar_scene.hpp"

namespace trillek::client {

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
	engine::level::LoadLevel(world, engine::assets::ResolveAsset(world, "levels/hangar.level.json"), sceneRoot_);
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

} // namespace trillek::client
