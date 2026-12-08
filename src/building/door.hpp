#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>

#include "building/cell.hpp"
#include "engine/engine.hpp"
#include "netcode/netcode_module.hpp"

// Doors as both worlds run them: the `door` Part state kind, whose payload says open or closed, the collider each state
// gives a Door, and the Command that asks the Server for one.
namespace trillek::building {

// The state kind a Door's Part type names (`"state": "door"`).
inline constexpr std::string_view kDoorState = "door";

// On a child of a Door's prefab that is one of its sliding panels, which the Client's DoorSlideModule moves: how far it
// slides from where the prefab puts it, closed, to open, in the Door's frame. Level data's "door_panel", on the child:
//   {"open_offset": [x, y, z]}
struct DoorPanel {
	glm::vec3 openOffset{0.0F};
};

// What a Door Part type adds to its prefab: the collider it has open. Closed, it has its prefab's own
// `collision_shape`, which is what a Ghost and a freshly spawned Door start with. Level data's "door", on a Part
// prefab:
//   {"open_collider": [{"position": [x, y, z], "box_half_extents": [x, y, z]}, ...]}
// a compound of boxes in the Part's own frame. Shared by every instance of the prefab.
struct DoorType {
	engine::physics::CollisionShape open;
};

// On a Door Part: the state its kind last applied, set in both worlds. The Client's DoorSlideModule reads it to slide
// the panel; nothing on the Server does.
struct DoorOpen {
	bool open{false};
};

// A Door's payload: `{"open":true}` or `{"open":false}`.
[[nodiscard]] std::string DoorPayload(bool open);

// Whether the Door payload `payload` says open, or none when it isn't a Door payload.
[[nodiscard]] std::optional<bool> ParseDoor(std::string_view payload);

// The Action Command that asks for a Door to be open or closed: the Door, by its Structure's Network Id and its anchor
// Cell, and the state wanted, not a toggle, so two Players asking at once agree. Registered as "set_door".
struct SetDoor {
	netcode::NetworkId structure;
	Cell anchor;
	bool open{false};
};

// Why CheckSetDoor refuses a Door a Computer runs, and what the hint says on one.
inline constexpr std::string_view kRunByComputer = "Run by a Computer";

// Whether the Avatar `user` may set the Door `command` names, or why not, checked in order: the Structure and the Part
// exist, the Part is a Door, no Wire joins it to a Computer (IsRunByComputer), and its box is within `user`'s Interaction Range (CheckRange). Asking for the state the
// Door already has passes.
[[nodiscard]] std::expected<void, std::string> CheckSetDoor(flecs::entity user, const SetDoor& command);

// The SetDoor `user` would send for the aimed Part `aimedPart` (a null entity for none): when it is a Door Part whose
// state has arrived and CheckSetDoor passes for the opposite of that state, the command asking for it. None otherwise.
[[nodiscard]] std::optional<SetDoor> DoorUseFor(flecs::entity aimedPart, flecs::entity user);

// Whether `aimedPart` is a Door that is Run by a Computer, which no Player can Use, and within `user`'s Interaction
// Range, like a Door's own hint: the Client's hint says so.
[[nodiscard]] bool IsRunByComputerPart(flecs::entity aimedPart, flecs::entity user);

// Registers DoorType and DoorPanel and their "door" and "door_panel" level loaders, the `door` state kind and SetDoor. Called by BuildingModule, before
// any Part prefab is defined.
void RegisterDoors(flecs::world& world);

} // namespace trillek::building
