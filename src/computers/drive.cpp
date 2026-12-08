#include "computers/drive.hpp"

#include "engine/engine.hpp"

namespace trillek::computers {

void RegisterDrive(flecs::world& world) {
	world.component<Drive>();
	engine::level::RegisterTag<Drive>(world, "drive");
}

} // namespace trillek::computers
