#pragma once

#include <cstdint>
#include <vector>

#include <flecs.h>

#include "building/cell.hpp"
#include "computers/keyboard.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::computers {

// Relationship from an Avatar to the Keyboard its Player has Focus on: an exclusive pair (Focus, keyboard). A Local
// Component in both worlds. Flecs removes the pair when the Keyboard entity is destroyed, which ends Focus.
//
// On the Server the pair has the final word: Type Commands reach the Keyboard it names, and ServerFocus tells the
// Client about it. On the Client it is entered and left at once, ahead of the Server (computers/client/focus_module.hpp).
//
// `yawOffset` is the Client's alone, Presentation the Server leaves at 0: in Focus, mouse look turns only the camera (and is off
// while a Screen is framed, focus_camera.hpp), and it is the camera child's yaw relative to the Avatar (radians, positive turns left like ViewAngles.yaw), while
// ViewAngles.yaw stays frozen. However Focus ends on the Client, the pair's removal adds the offset to ViewAngles.yaw
// (through ClampViewAngles), so the Avatar turns to where the camera looked.
struct Focus {
	float yawOffset{0.0F};
};

// The Server's word on an Avatar's Focus, which it keeps beside the Focus pair and replicates by Stream Replication:
// the Keyboard in Focus (none when out of Focus) and `command`, the Client Tick of the last Focus Command it handled
// for that Player. It changes on every one handled, a rejection too, so a rejection always reaches the Client, which
// adopts it only once `command` reaches the last Focus Command it sent.
struct ServerFocus {
	netcode::NetworkId keyboard;
	std::uint64_t command{0};
};

// The Focus Action Commands. EnterFocus names a Part: its Structure by Network Id and its anchor Cell, and the Server
// finds the Keyboard inside it; LeaveFocus needs nothing. Registered as "enter_focus" and "leave_focus".
struct EnterFocus {
	netcode::NetworkId structure;
	building::Cell anchor;
};
struct LeaveFocus {};

// One Frame's typing in Focus, as an Action Command: the keystrokes in order. The Client sends one per Frame it typed
// in, and the Server routes them to the Keyboard its Focus pair names. Registered as "type".
struct Type {
	std::vector<Keystroke> keystrokes;
};

// Registers the Focus components and the Focus Commands. Called by
// ComputerModule; the Server's handlers are FocusServerModule's.
void RegisterFocus(flecs::world& world);

} // namespace trillek::computers
