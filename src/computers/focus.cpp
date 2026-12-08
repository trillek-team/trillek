#include "computers/focus.hpp"
#include "engine/ecs/opaque_containers.hpp"

#include "building/cell.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"

namespace trillek::computers {

void RegisterFocus(flecs::world& world) {
	world.component<Focus>().member("yawOffset", &Focus::yawOffset).add(flecs::Relationship).add(flecs::Exclusive);
	world.component<ServerFocus>()
		.member("keyboard", &ServerFocus::keyboard)
		.member("command", &ServerFocus::command);
	netcode::MarkReplicated<ServerFocus, netcode::Stream>(world);

	building::RegisterCell(world);
	world.component<EnterFocus>().member("structure", &EnterFocus::structure).member("anchor", &EnterFocus::anchor);
	engine::ecs::RegisterVector<Keystroke>(world);
	world.component<Type>().member("keystrokes", &Type::keystrokes);
	netcode::RegisterCommand<EnterFocus>(world, "enter_focus", netcode::CommandKind::Action);
	netcode::RegisterCommand<LeaveFocus>(world, "leave_focus", netcode::CommandKind::Action);
	netcode::RegisterCommand<Type>(world, "type", netcode::CommandKind::Action);
}

} // namespace trillek::computers
