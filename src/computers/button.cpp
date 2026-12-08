#include "computers/button.hpp"

#include "engine/engine.hpp"

namespace trillek::computers {

void RegisterButton(flecs::world& world) {
	world.component<Button>();
	engine::level::RegisterTag<Button>(world, "button");
}

} // namespace trillek::computers
