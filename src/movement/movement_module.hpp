#pragma once

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/physics/physics_components.hpp"

namespace trillek::movement {

// What an Avatar's Player wants to do with its feet, as last sampled, each axis in -1..1: x strafes (+ right), y walks
// (+ forward). Float axes so a gamepad fits later. `fly` asks for Flying: no gravity, and forward goes where the
// Player looks, pitch included. `rise`, also -1..1, climbs (+) or sinks straight up or down while Flying, and is
// ignored walking. `jump`, while held, leaves the ground at MoveSpeeds' jump speed whenever the Avatar stands on it, so
// holding it hops again on each landing; ignored Flying. With ViewAngles it is what an Input Command carries.
struct MoveIntent {
	glm::vec2 axes{0.0F};
	bool fly{false};
	float rise{0.0F};
	bool jump{false};
};

// Where an Avatar's Player is looking, in radians: yaw about world up, pitch about the resulting right. Keep it within
// ClampViewAngles' range. Yaw 0 faces -Z, π/2 faces -X and -π/2 faces +X. A Replicated Component (Snapshot).
struct ViewAngles {
	float yaw{0.0F};
	float pitch{0.0F};
};

// Walk speeds in m/s, and `jump`, the speed up a jump leaves the ground at: 5 m/s rises about 1.3 m under the hub's
// gravity. Configuration from level data; a Client never writes it.
struct MoveSpeeds {
	float forward{7.5F};
	float backward{7.5F};
	float strafe{5.0F};
	float jump{5.0F};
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

// The CharacterMove velocity `intent` asks for looking along `angles`, moving at `speeds`: yaw 0 plus forward is -Z,
// matching Transform.rotation.y. Walking, forward stays level and pitch is ignored. Flying, forward tilts up or down
// with pitch at the same speed, strafing stays level, and `rise` adds a climb or sink along world up at the strafe
// speed. ApplyMoveIntent and Prediction's replay both use it, so a replayed Tick moves as a Tick does.
[[nodiscard]] glm::vec3 MoveVelocity(const MoveIntent& intent, ViewAngles angles, const MoveSpeeds& speeds);

// The CharacterMove `intent` asks for: MoveVelocity, and while `jump` is held and the Avatar isn't Flying, a jump at
// the jump speed, which the Framework's character applies only on the ground and drops otherwise. ApplyMoveIntent and
// Prediction's replay both use it.
[[nodiscard]] engine::physics::CharacterMove
CharacterMoveFor(const MoveIntent& intent, ViewAngles angles, const MoveSpeeds& speeds);

// Starts or ends Flying for `avatar` through its Gravity: zero while `fly`, which the Framework's character turns into
// free movement along every axis, and the world's (PhysicsWorldConfig) otherwise, so it falls again. The Avatar's
// Gravity belongs to Flying: one authored on it would be overwritten. ApplyMoveIntent and Prediction's replay both
// call it.
void SetFlying(flecs::entity avatar, bool fly);

// Flecs module for both worlds whose ApplyMoveIntent system turns MoveIntent + ViewAngles + MoveSpeeds into the
// Framework's CharacterMove (CharacterMoveFor), its Flying (SetFlying) and the entity's facing (Transform.rotation.y).
// It runs on the Tick (FixedStep), in PreUpdate, so each Tick applies the intent current when it starts before
// PhysicsStep (OnUpdate) moves the character.
// Both worlds run it: the Client on what it samples for its own Avatar, the Server on what each Input Command says.
// It registers the Input Command (input_command.hpp) in the Command registry.
// Imports the Framework modules whose components it reads and writes (core, spatial, physics, fixed step), with the
// scene Module they need, and NetcodeModule, whose marker it puts on ViewAngles and the Framework's Transform, which
// makes it usable in a bare world.
class MovementModule {
public:
	explicit MovementModule(flecs::world& world);
};

} // namespace trillek::movement
