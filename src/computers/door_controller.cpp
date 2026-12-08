#include "computers/door_controller.hpp"

#include "engine/engine.hpp"

namespace trillek::computers {

void RegisterDoorController(flecs::world& world) {
	world.component<DoorController>();
	engine::level::RegisterTag<DoorController>(world, "door_controller");
}

} // namespace trillek::computers
