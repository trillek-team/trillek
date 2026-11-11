#include "client/focus_module.hpp"

#include <limits>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "client/key_translation.hpp"
#include "engine/input/input_components.hpp"
#include "engine/level/level_module.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "engine/ui/ui_components.hpp"
#include "shared/keyboard.hpp"

namespace trillek::client {

namespace {

using engine::input::InputState;
using engine::spatial::WorldTransform;
namespace KeyCode = engine::input::KeyCode;

using KeyboardQuery = flecs::query<const WorldTransform>;

// Distance across the floor, ignoring height, as Interaction Range measures it.
float PlanarDistance(const glm::vec3 a, const glm::vec3 b) {
	return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

bool WithinRange(const InteractionRange& range, const glm::vec3 avatar, const glm::vec3 keyboard) {
	return PlanarDistance(avatar, keyboard) <= range.radius;
}

bool UiHasKeyboardFocus(const flecs::world& world) {
	const auto* focus = world.try_get<engine::ui::UIFocus>();
	return focus != nullptr && focus->focused && focus->focused.is_alive();
}

// The nearest Keyboard within `range` of `position`, or a null entity.
flecs::entity NearestKeyboard(
	const flecs::world& world, const KeyboardQuery& keyboards, const glm::vec3 position, const InteractionRange& range
) {
	flecs::entity nearest;
	float best = std::numeric_limits<float>::max();
	keyboards.iter(world).each([&](const flecs::entity keyboard, const WorldTransform& transform) {
		const float distance = PlanarDistance(position, transform.position);
		if (WithinRange(range, position, transform.position) && distance < best) {
			best = distance;
			nearest = keyboard;
		}
	});
	return nearest;
}

void UpdateAvatarFocus(
	const flecs::world& world,
	const KeyboardQuery& keyboards,
	const flecs::entity avatar,
	const InteractionRange& range,
	const WorldTransform& transform
) {
	auto& input = world.get_mut<InputState>();
	const flecs::entity keyboard = avatar.target<Focus>();
	if (!keyboard) {
		if (input.WasKeyPressed(KeyCode::E) && !UiHasKeyboardFocus(world)) {
			if (const auto nearest = NearestKeyboard(world, keyboards, transform.position, range)) {
				avatar.add<Focus>(nearest);
			}
		}
		return;
	}

	const auto* keyboardTransform = keyboard.try_get<WorldTransform>();
	if (keyboardTransform == nullptr || !WithinRange(range, transform.position, keyboardTransform->position)) {
		avatar.remove<Focus>(keyboard);
		return;
	}
	if (UiHasKeyboardFocus(world)) {
		return;
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		input.keys[KeyCode::Escape].pressed = false;
		avatar.remove<Focus>(keyboard);
		return;
	}
	if (auto* keyboardInput = keyboard.try_get_mut<shared::KeyboardInput>()) {
		keyboardInput->pending.append_range(TranslateKeys(input, world.get<engine::input::TypedText>().text));
	}
}

} // namespace

FocusModule::FocusModule(flecs::world& world) {
	world.module<FocusModule>();

	world.component<Focus>().add(flecs::Relationship).add(flecs::Exclusive);
	world.component<InteractionRange>().member("radius", &InteractionRange::radius);
	// Registered here too (a no-op once the Framework's UIModule has), so UpdateFocus never registers it lazily.
	world.component<engine::ui::UIFocus>();

	engine::level::RegisterComponentLoader(world, "interaction_range", [](const flecs::entity e, const nlohmann::json& j) {
		InteractionRange range{};
		range.radius = j.value("radius", range.radius);
		e.set<InteractionRange>(range);
	});

	const KeyboardQuery keyboards =
		world.query_builder<const WorldTransform>().with<shared::Keyboard>().with<shared::KeyboardInput>().build();
	world.system<const InteractionRange, const WorldTransform>("UpdateFocus")
		.kind(flecs::PostLoad)
		.write<Focus>(flecs::Wildcard)
		.write<InputState>()
		.write<shared::KeyboardInput>()
		.each([keyboards](
				  flecs::iter& it, const size_t i, const InteractionRange& range, const WorldTransform& transform
			  ) { UpdateAvatarFocus(it.world(), keyboards, it.entity(i), range, transform); });
}

} // namespace trillek::client
