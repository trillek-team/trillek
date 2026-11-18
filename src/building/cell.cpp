#include "building/cell.hpp"

namespace trillek::building {

void RegisterCell(flecs::world& world) {
	flecs::component<Cell> cell = world.component<Cell>();
	if (!cell.has<flecs::Struct>()) {
		cell.member("x", &Cell::x).member("y", &Cell::y).member("z", &Cell::z);
	}
}

} // namespace trillek::building
