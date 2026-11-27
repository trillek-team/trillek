#pragma once

#include <glm/glm.hpp>

#include <flecs.h>

#include "computers/screen.hpp"

namespace trillek::computers {

// Client-local state on the own Avatar for the Focus camera: the camera easing to frame a Screen while the Avatar is in
// Focus, and back to its look when Focus ends. Added by the FrameFocusCamera system (focus_module.hpp) and never
// removed. Poses are relative to the Avatar, in the camera child's own terms (see Focus::yawOffset).
struct FocusFraming {
	// Whether the camera is being held on a Screen: in Focus on a Keyboard whose Computer has one plugged in. Mouse look
	// is off while it is.
	bool engaged{false};
	// How far the camera is from its look (0) to the framing (1), eased from here with a smoothstep.
	float amount{0.0F};
	// Where the framing puts the camera child, relative to the Avatar, and the yaw and pitch it turns to (radians).
	glm::vec3 position{0.0F};
	float yaw{0.0F};
	float pitch{0.0F};
};

// A camera's pose in the world: where it is, and the yaw and pitch (radians) it looks along, in the Transform
// convention (yaw turns left about +Y, positive pitch looks up).
struct CameraPose {
	glm::vec3 position{0.0F};
	float yaw{0.0F};
	float pitch{0.0F};
};

// The Screen a Player in Focus on `keyboard` sees: the lowest-slot Screen plugged into the Keyboard's Computer, or a
// null entity when it has no Computer or the Computer no Screen.
// The Client has no Device slots for Devices a Wire plugs in (the Server derives them), so it works them out the way
// the Server does: a Device authored on the Computer's own Part holds the slot its prefab names, and each Wire to a
// Device Part, in the Structure's Wire list order, takes the lowest free slot. Wires don't replicate in the Server's
// plugging order, so after a removed Wire the guess can differ from the Server's.
[[nodiscard]] flecs::entity FindFocusScreen(flecs::entity keyboard);

// Where a camera with vertical field of view `fovDegrees` and width over height `aspect` frames the Screen entity whose
// world matrix is `screenWorld` and whose face is `face`: in front of its face along its normal, looking straight at its
// middle, far enough back that the face fills most of the view.
[[nodiscard]] CameraPose FrameScreen(const glm::mat4& screenWorld, const Screen& face, float fovDegrees, float aspect);

} // namespace trillek::computers
