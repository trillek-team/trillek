#pragma once

#include <flecs.h>

#include "netcode/messages.hpp"

namespace trillek::netcode {

// Client-local tag on the own Avatar once it has taken its first Server state.
struct OwnAvatarStateTaken {};

// Where the Server's state for the Client's own Avatar goes, instead of being written over what the Client
// predicted. It takes the first state whole, which is where the Server spawned the Avatar and where it faces, and
// writes no later one: Prediction (movement/client/prediction.hpp) reads those from SnapshotHistory::applied and
// reconciles position and velocity alone, since the Client's own Input Commands set its view.
void ReceiveOwnAvatarState(flecs::world& world, flecs::entity avatar, const EntityState& state);

} // namespace trillek::netcode
