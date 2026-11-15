#include "computers/client/focus_module.hpp"

#include <limits>
#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "computers/client/key_translation.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::computers {

namespace {

using engine::input::InputState;
using engine::spatial::WorldTransform;
namespace KeyCode = engine::input::KeyCode;

using KeyboardQuery = flecs::query<const WorldTransform>;
using AvatarQuery = flecs::query<const InteractionRange, const WorldTransform>;

// Gap between the hint label and the bottom of the window, in pixels.
constexpr float kHintBottomMargin = 48.0F;

bool UiHasKeyboardFocus(const flecs::world& world) {
	const auto* focus = world.try_get<engine::ui::UIFocus>();
	return focus != nullptr && focus->focused && focus->focused.is_alive();
}

// The nearest Keyboard within `range` of `position`, or a null entity.
flecs::entity NearestKeyboard(
	const flecs::world& world,
	const KeyboardQuery& keyboards,
	const glm::vec3 position,
	const InteractionRange& range
) {
	flecs::entity nearest;
	float best = std::numeric_limits<float>::max();
	keyboards.iter(world).each([&](const flecs::entity keyboard, const WorldTransform& transform) {
		const float distance = PlanarDistance(position, transform.position);
		if (WithinInteractionRange(range, position, transform.position) && distance < best) {
			best = distance;
			nearest = keyboard;
		}
	});
	return nearest;
}

// The Client Tick a Command issued now belongs to: before the Frame's Ticks, the number of the next one.
std::uint64_t CommandTick(const flecs::world& world) { return world.get<engine::fixed_step::FixedStepState>().tick; }

// Whether a Focus Command may go now. At most one goes per Client Tick: the Client tells the Server's answers apart
// by the Tick they carry, so two in one Tick (E and Esc in two Frames before it runs) would read as one.
bool FocusCommandFree(const flecs::world& world) { return world.get<LastFocusCommand>().tick != CommandTick(world); }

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
		if (input.WasKeyPressed(KeyCode::E) && !UiHasKeyboardFocus(world) && FocusCommandFree(world)) {
			if (const auto nearest = NearestKeyboard(world, keyboards, transform.position, range)) {
				PredictEnterFocus(avatar, nearest);
			}
		}
		return;
	}

	const auto* keyboardTransform = keyboard.try_get<WorldTransform>();
	const bool outOfRange =
		keyboardTransform == nullptr || !WithinInteractionRange(range, transform.position, keyboardTransform->position);
	if (outOfRange && FocusCommandFree(world)) {
		PredictLeaveFocus(avatar);
		return;
	}
	if (UiHasKeyboardFocus(world)) {
		return;
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		// Consumed even when it can't go this Tick, so it never releases the cursor lock; the Player presses it again.
		input.keys[KeyCode::Escape].pressed = false;
		if (FocusCommandFree(world)) {
			PredictLeaveFocus(avatar);
		}
		return;
	}
	SendTyping(world, TranslateKeys(input, world.get<engine::input::TypedText>().text));
}

void NoteFocusCommand(const flecs::world& world, const std::uint64_t tick) {
	world.get_mut<LastFocusCommand>().tick = tick;
}

// Makes the own Avatar's Focus pair what the Server says, once it has handled the last Focus Command sent.
void AdoptServerFocus(const flecs::entity avatar, const ServerFocus& serverFocus) {
	const flecs::world world = avatar.world();
	const auto& sent = world.get<LastFocusCommand>().tick;
	if (sent && serverFocus.command < *sent) {
		return;
	}
	const flecs::entity keyboard = serverFocus.keyboard.value != 0 ? netcode::FindReplicated(world, serverFocus.keyboard)
																 : flecs::entity{};
	const flecs::entity current = avatar.target<Focus>();
	if (keyboard == current) {
		return;
	}
	if (keyboard) {
		avatar.set<Focus>(keyboard, {});
	}
	else {
		avatar.remove<Focus>(current);
	}
}

// The hint for the own Avatar, or an empty string for none.
std::string HintText(const flecs::world& world, const AvatarQuery& avatars, const KeyboardQuery& keyboards) {
	std::string text;
	avatars.iter(world).each(
		[&](const flecs::entity avatar, const InteractionRange& range, const WorldTransform& transform) {
			if (!text.empty()) {
				return;
			}
			if (avatar.has<Focus>(flecs::Wildcard)) {
				text = "Esc: leave";
			}
			else if (NearestKeyboard(world, keyboards, transform.position, range)) {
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

void PredictEnterFocus(const flecs::entity avatar, const flecs::entity keyboard) {
	const flecs::world world = avatar.world();
	const std::uint64_t tick = CommandTick(world);
	avatar.set<Focus>(keyboard, {});
	netcode::QueueActionCommand(world, tick, EnterFocus{keyboard.get<netcode::NetworkId>()});
	NoteFocusCommand(world, tick);
}

void PredictLeaveFocus(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	const std::uint64_t tick = CommandTick(world);
	avatar.remove<Focus>(flecs::Wildcard);
	netcode::QueueActionCommand(world, tick, LeaveFocus{});
	NoteFocusCommand(world, tick);
}

void SendTyping(const flecs::world& world, std::vector<Keystroke> keystrokes) {
	if (!keystrokes.empty()) {
		netcode::QueueActionCommand(world, CommandTick(world), Type{std::move(keystrokes)});
	}
}

FocusModule::FocusModule(flecs::world& world) {
	world.import<ComputerModule>();
	world.import<netcode::NetcodeClientModule>();
	world.module<FocusModule>();

	world.component<FocusHint>();
	world.component<LastFocusCommand>();
	world.set<LastFocusCommand>({});
	// Registered here too (a no-op once the Framework's UIModule has), so UpdateFocus never registers it lazily.
	world.component<engine::ui::UIFocus>();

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

	// Only a Keyboard the Server has bound: EnterFocus names it by its Network Id.
	const KeyboardQuery keyboards =
		world.query_builder<const WorldTransform>().with<Keyboard>().with<netcode::NetworkId>().build();
	world.system<const InteractionRange, const WorldTransform>("UpdateFocus")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.write<Focus>(flecs::Wildcard)
		.write<InputState>()
		.write<netcode::OutgoingCommands>()
		.write<LastFocusCommand>()
		.each([keyboards](
				  flecs::iter& it,
				  const size_t i,
				  const InteractionRange& range,
				  const WorldTransform& transform
			  ) { UpdateAvatarFocus(it.world(), keyboards, it.entity(i), range, transform); })
		// In the Frame sample beside SampleAvatarInput, which reads the Focus pair it adds or removes.
		.add<engine::ecs::FrameSample>();

	// On the Tick, after NetcodeClientModule's ApplyReceivedReplication (OnLoad) has written what arrived.
	world.system<const ServerFocus>("AdoptServerFocus")
		.kind(flecs::PreUpdate)
		.with<movement::OwnAvatar>()
		.write<Focus>(flecs::Wildcard)
		.each([](const flecs::entity avatar, const ServerFocus& serverFocus) {
			AdoptServerFocus(avatar, serverFocus);
		})
		.add<engine::ecs::FixedStep>();

	const AvatarQuery avatars =
		world.query_builder<const InteractionRange, const WorldTransform>().with<movement::OwnAvatar>().build();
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
