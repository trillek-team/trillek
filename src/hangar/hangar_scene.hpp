#pragma once

#include <string_view>

#include <flecs.h>

#include "engine/engine.hpp"

namespace trillek::hangar {

// The shipped Seed, under the asset directory: the hub, which both Games give their Server (tools/hub/README.md).
inline constexpr std::string_view kSeedPath = "seeds/hub.json";

// Identity tag for the hangar scene, used to register, find and activate it (also by name over the REST API).
struct HangarSceneTag {};

// The hangar, which a Client's world and a Server's both start in. It only loads levels/hangar.level.json under its
// scene root (through levels::LoadLevel, so the world needs LevelsModule imported); everything in the hangar lives in
// that level, so Unload removes its entities with one destruct of the root, plus the level's ambient_light singleton.
// Avatars aren't in the level: the Server spawns them at its Spawn Points. Its pipelines are the Framework's default
// for a gameplay scene: no MenuScene systems, and pausable.
class HangarScene : public engine::scene::SceneBase {
public:
	void Load(flecs::world& world) override;
	void Unload(flecs::world& world) override;

private:
	flecs::entity sceneRoot_;
};

} // namespace trillek::hangar
