#include "building/client/door_slide_module.hpp"

#include "building/building_module.hpp"
#include "building/door.hpp"
#include "engine/engine.hpp"

namespace trillek::building {

namespace {

using engine::spatial::Transform;
using engine::timer::EasingType;
using engine::timer::Tween;

// Poses one of a Door's panels for its Door state: a new Tween of how far open it is, from where it is to fully open or
// closed, or a snap when the panel is first seen.
void SlidePanel(const flecs::entity panel, const DoorPanel& door, const bool open) {
	if (!panel.has<Transform>()) {
		return;
	}
	const float target = open ? 1.0F : 0.0F;

	const auto* slide = panel.try_get<DoorPanelSlide>();
	if (slide == nullptr) {
		// First seen, so still where the prefab put it: closed.
		const glm::vec3 closed = panel.get<Transform>().position;
		panel.set<DoorPanelSlide>({.open = open, .closed = closed, .openness = target});
		panel.get_mut<Transform>().position = closed + door.openOffset * target;
		panel.modified<Transform>();
		return;
	}
	// Worked on as a copy and set once, since the system defers what it sets.
	DoorPanelSlide state = *slide;
	if (state.open != open) {
		state.open = open;
		panel.set<Tween>({
			.duration = kDoorSlideSeconds,
			.from = state.openness,
			.to = target,
			.easing = EasingType::EaseInOutQuad,
			.value = state.openness,
		});
		panel.set<DoorPanelSlide>(state);
		return;
	}
	if (const auto* tween = panel.try_get<Tween>()) {
		state.openness = tween->value;
		panel.set<DoorPanelSlide>(state);
		panel.get_mut<Transform>().position = state.closed + door.openOffset * state.openness;
		panel.modified<Transform>();
		if (tween->done) {
			panel.remove<Tween>();
		}
	}
}

} // namespace

DoorSlideModule::DoorSlideModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.module<DoorSlideModule>();

	world.component<DoorPanelSlide>()
		.member("open", &DoorPanelSlide::open)
		.member("closed", &DoorPanelSlide::closed)
		.member("openness", &DoorPanelSlide::openness);

	// After TweenAdvance (registered first, in the same phase) so the openness set is this Tick's.
	world.system<const DoorOpen>("SlideDoorPanels")
		.kind(flecs::OnUpdate)
		.each([](flecs::iter& it, const size_t i, const DoorOpen& door) {
			it.entity(i).children([&](const flecs::entity child) {
				if (const auto* panel = child.try_get<DoorPanel>()) {
					SlidePanel(child, *panel, door.open);
				}
			});
		});
}

} // namespace trillek::building
