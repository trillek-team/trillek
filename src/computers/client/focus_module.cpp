#include "computers/client/focus_module.hpp"

#include <limits>
#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "computers/client/key_translation.hpp"
#include "computers/keyboard.hpp"
#include "engine/ecs/pipelines.hpp"
#include "engine/input/input_components.hpp"
#include "engine/level/level_module.hpp"
#include "engine/platform/platform.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "engine/ui/ui_components.hpp"
#include "movement/movement_module.hpp"

namespace trillek::computers {

namespace {

using engine::input::InputState;
using engine::spatial::WorldTransform;
namespace KeyCode = engine::input::KeyCode;

using KeyboardQuery = flecs::query<const WorldTransform>;
using AvatarQuery = flecs::query<const InteractionRange, const WorldTransform>;

// Gap between the hint label and the bottom of the window, in pixels.
constexpr float kHintBottomMargin = 48.0F;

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
				avatar.set<Focus>(nearest, {});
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
	if (auto* keyboardInput = keyboard.try_get_mut<KeyboardInput>()) {
		keyboardInput->pending.append_range(TranslateKeys(input, world.get<engine::input::TypedText>().text));
	}
}

// The hint for the first Avatar with an Interaction Range, or an empty string for none.
std::string HintText(const flecs::world& world, const AvatarQuery& avatars, const KeyboardQuery& keyboards) {
	std::string text;
	avatars.iter(world).each(
		[&](const flecs::entity avatar, const InteractionRange& range, const WorldTransform& transform) {
			if (!text.empty()) {
				return;
			}
			if (avatar.has<Focus>(flecs::Wildcard)) {
				text = "Esc: leave";
			} else if (NearestKeyboard(world, keyboards, transform.position, range)) {
				text = "E: use";
			}
		}
	);
	return text;
}

void PlaceAtBottomCenter(engine::ui::UIRect& rect, const engine::platform::Platform& platform) {
	rect.rect.x = (static_cast<float>(platform.Width()) - rect.rect.w) / 2.0F;
	rect.rect.y = static_cast<float>(platform.Height()) - rect.rect.h - kHintBottomMargin;
}

} // namespace

FocusModule::FocusModule(flecs::world& world) {
	world.module<FocusModule>();

	world.component<Focus>().member("yawOffset", &Focus::yawOffset).add(flecs::Relationship).add(flecs::Exclusive);
	world.component<FocusHint>();
	world.component<InteractionRange>().member("radius", &InteractionRange::radius);
	// Registered here too (a no-op once the Framework's UIModule has), so UpdateFocus never registers it lazily.
	world.component<engine::ui::UIFocus>();

	engine::level::RegisterComponentLoader(world, "interaction_range", [](const flecs::entity e, const nlohmann::json& j) {
		InteractionRange range{};
		range.radius = j.value("radius", range.radius);
		e.set<InteractionRange>(range);
	});
	engine::level::RegisterComponentLoader(world, "focus_hint", [](const flecs::entity e, const nlohmann::json&) {
		e.add<FocusHint>();
	});

	// Every way out of Focus removes the pair (Esc, leaving range, or Flecs cleaning up after the Keyboard), so the
	// hand-over lives here rather than at each removal.
	world.observer<const Focus, movement::ViewAngles>("HandFocusYawToAvatar")
		.term_at(0)
		.second(flecs::Wildcard)
		.term_at(1)
		.filter()
		.event(flecs::OnRemove)
		.each([](const Focus& focus, movement::ViewAngles& angles) {
			angles.yaw += focus.yawOffset;
			angles = movement::ClampViewAngles(angles);
		});

	const KeyboardQuery keyboards =
		world.query_builder<const WorldTransform>().with<Keyboard>().with<KeyboardInput>().build();
	world.system<const InteractionRange, const WorldTransform>("UpdateFocus")
		.kind(flecs::PostLoad)
		.write<Focus>(flecs::Wildcard)
		.write<InputState>()
		.write<KeyboardInput>()
		.each([keyboards](
				  flecs::iter& it, const size_t i, const InteractionRange& range, const WorldTransform& transform
			  ) { UpdateAvatarFocus(it.world(), keyboards, it.entity(i), range, transform); })
		// In the Frame sample beside SampleAvatarInput, which reads the Focus pair it adds or removes.
		.add<engine::ecs::FrameSample>();

	const AvatarQuery avatars = world.query<const InteractionRange, const WorldTransform>();
	world.system<engine::ui::Label, engine::ui::UIElement, engine::ui::UIRect>("UpdateFocusHint")
		.kind(flecs::PostLoad)
		.with<FocusHint>()
		// Reads the Focus pair UpdateFocus adds or removes this Frame, so Flecs merges those commands first.
		.read<Focus>(flecs::Wildcard)
		.each([avatars, keyboards](
				  flecs::iter& it,
				  size_t,
				  engine::ui::Label& label,
				  engine::ui::UIElement& element,
				  engine::ui::UIRect& rect
			  ) {
			const auto world = it.world();
			label.text = HintText(world, avatars, keyboards);
			element.visible = !label.text.empty();
			PlaceAtBottomCenter(rect, *world.get<engine::platform::PlatformRef>().ptr);
		});
}

} // namespace trillek::computers
