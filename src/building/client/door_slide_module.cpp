#include "building/client/door_slide_module.hpp"

#include "building/building_module.hpp"
#include "building/door.hpp"
#include "engine/engine.hpp"

namespace trillek::building {

namespace {

using engine::spatial::Transform;
using engine::timer::EasingType;
using engine::timer::Tween;

// Poses `part`'s panel for its Door state: a new Tween from the offset it has to the open or closed one, or a snap when
// the panel is first seen.
void SlidePanel(const flecs::entity part, const bool open) {
	const flecs::entity panel = part.lookup(kDoorPanelName);
	if (!panel || !panel.has<Transform>()) {
		return;
	}
	const auto& transform = panel.get<Transform>();
	// The prefab's panel is closed in place, and slides by its own width.
	const float closedX = 0.0F;
	const float target = open ? closedX + transform.scale.x : closedX;

	const auto* slide = panel.try_get<DoorPanelSlide>();
	if (slide == nullptr) {
		panel.set<DoorPanelSlide>({open});
		panel.get_mut<Transform>().position.x = target;
		panel.modified<Transform>();
		return;
	}
	if (slide->open != open) {
		panel.set<DoorPanelSlide>({open});
		const float from = transform.position.x;
		panel.set<Tween>({
			.duration = kDoorSlideSeconds,
			.from = from,
			.to = target,
			.easing = EasingType::EaseInOutQuad,
			.value = from,
		});
	}
	if (const auto* tween = panel.try_get<Tween>()) {
		panel.get_mut<Transform>().position.x = tween->value;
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

	world.component<DoorPanelSlide>().member("open", &DoorPanelSlide::open);

	// After TweenAdvance (registered first, in the same phase) so the offset set is this Tick's.
	world.system<const DoorOpen>("SlideDoorPanels")
		.kind(flecs::OnUpdate)
		.each([](flecs::iter& it, const size_t i, const DoorOpen& door) { SlidePanel(it.entity(i), door.open); });
}

} // namespace trillek::building
