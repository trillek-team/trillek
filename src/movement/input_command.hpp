#pragma once

#include <glm/glm.hpp>

namespace trillek::movement {

// The Input Command: what the Player's own Avatar was told to do in one Client Tick, its MoveIntent (axes, fly, rise,
// jump) and ViewAngles taken as the Tick starts. The Client sends one per Tick; the Server's handler writes them onto
// the Player's Avatar at the start of the Tick that applies it, before ApplyMoveIntent. Registered as "input".
struct InputCommand {
	glm::vec2 axes{0.0F};
	float yaw{0.0F};
	float pitch{0.0F};
	bool fly{false};
	float rise{0.0F};
	bool jump{false};
};

} // namespace trillek::movement
