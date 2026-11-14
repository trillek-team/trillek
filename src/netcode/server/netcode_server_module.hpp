#pragma once

#include <flecs.h>

#include "netcode/server/command_queue.hpp"

namespace trillek::netcode {

// Server-local component on each Player's Avatar: the Player's Command queue. The Server fills it from the Player's
// connection; nothing else writes it.
struct PlayerCommands {
	CommandQueue queue;
};

// Server Module for the netcode: ReplicationConfig, PlayerCommands, and the ApplyPlayerCommands system, which runs
// first in every Tick and applies each Player's due Action Commands and then the Input Command the queue gives that
// Tick, through their handlers in the Command registry. It also handles the session's Action Commands: Pause pauses
// the Server's world (scene::Paused) and Resume resumes it.
class NetcodeServerModule {
public:
	explicit NetcodeServerModule(flecs::world& world);
};

// Applies every Player's due Action Commands now. The Server calls it at the start of each Frame, before the Ticks,
// so a Resume reaches a paused world, which runs no Tick to apply it.
void ApplyDueActions(flecs::world& world);

} // namespace trillek::netcode
