#include "building/ghost.hpp"

#include "netcode/commands.hpp"

namespace trillek::building {

void RegisterGhost(flecs::world& world) {
	world.component<GhostKind>().constant("Part", GhostKind::Part).constant("Root", GhostKind::Root);
	world.component<Ghost>().member(&Ghost::kind, "kind").member(&Ghost::part, "part").member(&Ghost::root, "root");
	world.component<SetGhost>().member(&SetGhost::shown, "shown").member(&SetGhost::ghost, "ghost");
	netcode::MarkReplicated<Ghost, netcode::Stream>(world);
	netcode::RegisterCommand<SetGhost>(world, "set_ghost", netcode::CommandKind::Action);
}

} // namespace trillek::building
