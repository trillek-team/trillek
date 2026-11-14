#pragma once

#include <flecs.h>

#include "netcode/messages.hpp"

namespace trillek::netcode {

// Client-local tag on the own Avatar once it has taken its first Server state.
struct OwnAvatarStateTaken {};

// Where the Server's state for the Client's own Avatar goes, instead of being written over what the Client
// predicted. A stub until Prediction arrives: it takes the first state, which is where the Server spawned the
// Avatar, and ignores every later one, because the Client still moves its own Avatar locally and nothing reconciles
// the two yet.
void ReceiveOwnAvatarState(flecs::world& world, flecs::entity avatar, const EntityState& state);

} // namespace trillek::netcode
