#pragma once

#include <flecs.h>

namespace trillek::avatar {

// Makes `avatar` one this Client shows but doesn't control, as every Avatar but its own is: it loses its character
// body and MoveIntent, so the Client never simulates it and Replication alone places it, and it gains a Visual Offset
// for Interpolation to ease it with (netcode/client/interpolation.hpp). Call it once, as the Avatar is spawned.
void MakeRemoteAvatar(flecs::entity avatar);

} // namespace trillek::avatar
