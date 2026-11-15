#pragma once

#include <flecs.h>
#include <glm/glm.hpp>

namespace trillek::movement {

// What an Avatar's Player wants to do with its feet, as last sampled, each axis in -1..1: x strafes (+ right), y walks
// (+ forward). Float axes so a gamepad fits later. With ViewAngles it is what an Input Command carries.
struct MoveIntent {
	glm::vec2 axes{0.0F};
};

// Where an Avatar's Player is looking, in radians: yaw about world up, pitch about the resulting right. Keep it within
// ClampViewAngles' range. Yaw 0 faces -Z, π/2 faces -X and -π/2 faces +X. A Replicated Component (Snapshot).
struct ViewAngles {
	float yaw{0.0F};
	float pitch{0.0F};
};

// Walk speeds in m/s. Configuration from level data; a Client never writes it.
struct MoveSpeeds {
	float forward{7.5F};
	float backward{7.5F};
	float strafe{5.0F};
};

// How fast an Avatar is moving, in m/s, as the Server's character last moved it. A Replicated Component (Snapshot):
// the Server copies it from the Framework's CharacterState each Tick, so Prediction can take the Server's velocity
// along with its position, and a Client can carry a remote Avatar on through a gap in Snapshots. The Client never
// writes it for its own Avatar. Level data's "avatar_velocity" ({}).
struct AvatarVelocity {
	glm::vec3 velocity{0.0F};
};

// Pitch is clamped to ±89° so the view never flips, and yaw wraps to [-π, π). The Client's input sampler and the
// ApplyMoveIntent system both call it, so either can be the one that last touched the angles.
[[nodiscard]] ViewAngles ClampViewAngles(ViewAngles angles);

// The CharacterMove velocity `intent` asks for facing `yaw`, walking at `speeds`: yaw 0 plus forward is -Z, matching
// Transform.rotation.y. ApplyMoveIntent and Prediction's replay both use it, so a replayed Tick moves as a Tick does.
[[nodiscard]] glm::vec3 MoveVelocity(const MoveIntent& intent, float yaw, const MoveSpeeds& speeds);

// Flecs module for both worlds whose ApplyMoveIntent system turns MoveIntent + ViewAngles + MoveSpeeds into the
// Framework's CharacterMove velocity and the entity's facing (Transform.rotation.y). It runs on the Tick (FixedStep),
// in PreUpdate, so each Tick applies the intent current when it starts before PhysicsStep (OnUpdate) moves the
// character.
// Both worlds run it: the Client on what it samples for its own Avatar, the Server on what each Input Command says.
// It registers the Input Command (input_command.hpp) in the Command registry.
// Imports the Framework modules whose components it reads and writes (core, spatial, physics) and NetcodeModule, whose
// marker it puts on ViewAngles and the Framework's Transform, which makes it usable in a bare world.
class MovementModule {
public:
	explicit MovementModule(flecs::world& world);
};

} // namespace trillek::movement
