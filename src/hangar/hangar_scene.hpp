#pragma once

#include <flecs.h>

#include "engine/engine.hpp"

namespace trillek::hangar {

// Identity tag for the hangar scene, used to register, find and activate it (also by name over the REST API).
struct HangarSceneTag {};

// The hangar, which a Client's world and a Server's both start in. It only loads levels/hangar.level.json under its
// scene root; everything in the hangar lives in that level, so Unload removes its entities with one destruct of the
// root, plus the level's ambient_light singleton.
class HangarScene : public engine::scene::SceneBase {
public:
	void InitializePipeline(const flecs::world& world) override;
	void Load(flecs::world& world) override;
	void Unload(flecs::world& world) override;

private:
	flecs::entity sceneRoot_;
};

} // namespace trillek::hangar
