#pragma once

#include <flecs.h>

namespace trillek::movement {

// Server Module: handles the Input Command (input_command.hpp). It writes the command's MoveIntent and ViewAngles
// onto the Player's Avatar at the start of the Tick the Player's queue applies it in, before ApplyMoveIntent acts on
// them. Validation guards against bugs, not cheaters: each axis is clamped to -1..1, then the angles go through
// ClampViewAngles.
// Its CopyAvatarVelocity system copies each Avatar's CharacterState velocity into its AvatarVelocity every Tick, after
// the step. Imports MovementModule and the netcode Server Module that runs the queue.
class MovementServerModule {
public:
	explicit MovementServerModule(flecs::world& world);
};

} // namespace trillek::movement
