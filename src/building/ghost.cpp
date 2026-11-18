#include "building/ghost.hpp"

#include "netcode/commands.hpp"

namespace trillek::building {

void RegisterGhost(flecs::world& world) {
	world.component<GhostKind>().constant("Part", GhostKind::Part).constant("Root", GhostKind::Root);
	world.component<Ghost>().member("kind", &Ghost::kind).member("part", &Ghost::part).member("root", &Ghost::root);
	world.component<SetGhost>().member("shown", &SetGhost::shown).member("ghost", &SetGhost::ghost);
	netcode::MarkReplicated<Ghost, netcode::Stream>(world);
	netcode::RegisterCommand<SetGhost>(world, "set_ghost", netcode::CommandKind::Action);
}

} // namespace trillek::building
