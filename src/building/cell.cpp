#include "building/cell.hpp"

namespace trillek::building {

void RegisterCell(flecs::world& world) {
	flecs::component<Cell> cell = world.component<Cell>();
	if (!cell.has<flecs::Struct>()) {
		cell.member(&Cell::x, "x").member(&Cell::y, "y").member(&Cell::z, "z");
	}
}

} // namespace trillek::building
