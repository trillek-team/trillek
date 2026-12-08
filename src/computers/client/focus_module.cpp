#include "computers/client/focus_module.hpp"

#include <optional>
#include <string>
#include <variant>

#include <nlohmann/json.hpp>

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/button.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/door.hpp"
#include "building/drive.hpp"
#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/structure.hpp"
#include "computers/client/focus_camera.hpp"
#include "computers/client/key_translation.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::computers {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

using OwnAvatarQuery = flecs::query<>;

// Distance from the top of the hint label to the bottom of the window, in pixels. The Label draws from its top, so a hint
// of two lines grows downward from here and never reaches the HUD's hints line, which sits just above.
constexpr float kHintTopFromBottom = 80.0F;

// The tint on what the Aim is on when E would act on it (enter Focus on its Keyboard, set its Door, press its Button or
// swap its Drive's Disk).
constexpr engine::core::Rgba kUsableTint{.r = 120, .g = 200, .b = 255, .a = 255};

// The Keyboard E would enter Focus on: the one the Aim is on, or inside it (a Device inside a body), once the Server
// has bound it, since EnterFocus names it by its Network Id. A null entity when there's none.
flecs::entity AimedKeyboard(const flecs::world& world) {
	const flecs::entity aimed = aim::AimedEntity(world);
	if (!aimed) {
		return {};
	}
	if (aimed.has<Keyboard>()) {
		return aimed.has<netcode::NetworkId>() ? aimed : flecs::entity{};
	}
	flecs::entity keyboard;
	aimed.children([&keyboard](const flecs::entity child) {
		if (!keyboard && child.has<Keyboard>() && child.has<netcode::NetworkId>()) {
			keyboard = child;
		}
	});
	return keyboard;
}

// The Client Tick a Command issued now belongs to: before the Frame's Ticks, the number of the next one.
std::uint64_t CommandTick(const flecs::world& world) { return world.get<engine::fixed_step::FixedStepState>().tick; }

// Whether a Focus Command may go now. At most one goes per Client Tick: the Client tells the Server's answers apart
// by the Tick they carry, so two in one Tick (E and Esc in two Frames before it runs) would read as one.
bool FocusCommandFree(const flecs::world& world) { return world.get<LastFocusCommand>().tick != CommandTick(world); }

// The aimed Part is a Door a Computer runs: E does nothing, and the hint says why.
struct RunByComputer {};

// What E would do to the aimed Part: nothing, enter Focus on a Keyboard, or ask the Server to set a Door, press a
// Button or swap a Drive's Disk; or RunByComputer, which is shown but does nothing.
using Use = std::variant<
	std::monostate,
	flecs::entity,
	building::SetDoor,
	building::PressButton,
	RunByComputer,
	building::DriveUse>;

// For a lambda per alternative of a Use, which is how E and the hint read one.
template<typename... Ts>
struct Overloaded : Ts... {
	using Ts::operator()...;
};

// What E would do for `avatar` now, while it is out of Focus and the Input gate is open (no Pause menu, no pause): on
// the aimed Door, set it to the opposite of its state (building::DoorUseFor); on the aimed Button, press it
// (building::ButtonUseFor); on the aimed Drive, swap in the next Disk (building::DriveUseFor); on the aimed Keyboard, enter Focus on it
// once a Focus Command may go. E, the hint and the tint all ask this, so what the Player is shown always matches what
// E does.
Use AimedUse(const flecs::world& world, const flecs::entity avatar) {
	if (avatar.has<Focus>(flecs::Wildcard) || movement::GameplayInputClosed(world)) {
		return std::monostate{};
	}
	if (const auto door = building::DoorUseFor(aim::AimedEntity(world), avatar)) {
		return *door;
	}
	if (building::IsRunByComputerPart(aim::AimedEntity(world), avatar)) {
		return RunByComputer{};
	}
	if (const auto button = building::ButtonUseFor(aim::AimedEntity(world), avatar)) {
		return *button;
	}
	if (auto drive = building::DriveUseFor(aim::AimedEntity(world), avatar)) {
		return std::move(*drive);
	}
	if (FocusCommandFree(world)) {
		if (const flecs::entity keyboard = AimedKeyboard(world)) {
			return keyboard;
		}
	}
	return std::monostate{};
}

void UpdateAvatarFocus(const flecs::world& world, const flecs::entity avatar) {
	// Behind the Pause menu or under a pause, nothing reaches the Keyboard: no E, no Esc, no typing.
	if (movement::GameplayInputClosed(world)) {
		return;
	}
	auto& input = world.get_mut<InputState>();
	if (!avatar.has<Focus>(flecs::Wildcard)) {
		if (input.WasKeyPressed(KeyCode::E)) {
			std::visit(
				Overloaded{
					[](std::monostate) {},
					[&](const flecs::entity keyboard) { PredictEnterFocus(avatar, keyboard); },
					[&](const building::SetDoor& door) {
						netcode::QueueActionCommand(world, CommandTick(world), door);
					},
					[&](const building::PressButton& button) {
						netcode::QueueActionCommand(world, CommandTick(world), button);
					},
					[](RunByComputer) {},
					[&](const building::DriveUse& drive) {
						netcode::QueueActionCommand(world, CommandTick(world), drive.command);
					},
				},
				AimedUse(world, avatar)
			);
		}
		return;
	}

	if (input.WasKeyPressed(KeyCode::Escape)) {
		// Consumed even when it can't go this Tick, so nothing else acts on it; the Player presses it again.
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
	const flecs::entity keyboard =
		serverFocus.keyboard.value != 0 ? netcode::FindReplicated(world, serverFocus.keyboard) : flecs::entity{};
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
std::string HintText(const flecs::world& world, const OwnAvatarQuery& avatars) {
	const flecs::entity avatar = avatars.iter(world).first();
	// Neither key does anything behind the Pause menu or under a pause, so neither is offered.
	if (!avatar || movement::GameplayInputClosed(world)) {
		return {};
	}
	if (avatar.has<Focus>(flecs::Wildcard)) {
		return "Esc: leave";
	}
	return std::visit(
		Overloaded{
			[](std::monostate) -> std::string { return {}; },
			[](flecs::entity) -> std::string { return "E: use"; },
			[](const building::SetDoor& door) -> std::string { return door.open ? "E: open" : "E: close"; },
			[](const building::PressButton&) -> std::string { return "E: press"; },
			[](RunByComputer) -> std::string { return std::string(building::kRunByComputer); },
			[](const building::DriveUse& drive) -> std::string { return building::DriveHint(drive); },
		},
		AimedUse(world, avatar)
	);
}

void PlaceAtBottomCenter(engine::ui::UIRect& rect, const engine::platform::Platform& platform) {
	rect.rect.x = (static_cast<float>(platform.Width()) - rect.rect.w) / 2.0F;
	rect.rect.y = static_cast<float>(platform.Height()) - kHintTopFromBottom;
}

// Seconds the camera takes to ease to the framing, and back.
constexpr float kFramingSeconds = 0.4F;

// Holds the own Avatar's FocusFraming up to date: engaged, with the pose that frames the Screen, from the Frame the
// Avatar enters Focus on a Keyboard that has one, until Focus ends; `amount` eases toward it.
void UpdateFraming(const flecs::entity avatar, const float deltaSeconds) {
	auto* found = avatar.try_get_mut<FocusFraming>();
	if (found == nullptr) {
		// A system's structural change lands after it; the state is read from the next Frame.
		avatar.set<FocusFraming>({});
		return;
	}
	auto& framing = *found;
	const flecs::entity keyboard = avatar.target<Focus>();
	if (!keyboard) {
		framing.engaged = false;
	}
	else if (!framing.engaged) {
		const flecs::entity screen = FindFocusScreen(keyboard);
		const auto* screenWorld = screen ? screen.try_get<engine::spatial::WorldTransform>() : nullptr;
		const auto* avatarWorld = avatar.try_get<engine::spatial::WorldTransform>();
		if (screenWorld != nullptr && avatarWorld != nullptr) {
			float fov = 60.0F;
			avatar.children([&fov](const flecs::entity child) {
				if (const auto* camera = child.try_get<engine::render::Camera>()) {
					fov = camera->fov;
				}
			});
			constexpr float kAspect = 16.0F / 9.0F;
			const CameraPose pose = FrameScreen(screenWorld->matrix, screen.get<Screen>(), fov, kAspect);
			framing.position = glm::vec3(glm::inverse(avatarWorld->matrix) * glm::vec4(pose.position, 1.0F));
			// The Avatar's yaw, from where its +Z points: Euler angles read back from a quaternion fold past a quarter turn.
			const float avatarYaw = glm::atan(avatarWorld->matrix[2].x, avatarWorld->matrix[2].z);
			// Relative to the Avatar's facing, wrapped so the camera turns the short way round.
			framing.yaw = glm::atan(glm::sin(pose.yaw - avatarYaw), glm::cos(pose.yaw - avatarYaw));
			framing.pitch = pose.pitch;
			framing.engaged = true;
		}
	}
	const float step = deltaSeconds / kFramingSeconds;
	framing.amount = framing.engaged ? glm::min(1.0F, framing.amount + step) : glm::max(0.0F, framing.amount - step);
}

} // namespace

void PredictEnterFocus(const flecs::entity avatar, const flecs::entity keyboard) {
	const flecs::world world = avatar.world();
	const std::uint64_t tick = CommandTick(world);
	// The Command names the Part the Keyboard is in; the Server finds the Keyboard inside it. A Keyboard in no Part the
	// Server knows can't be entered, so no Focus is predicted for it either.
	const flecs::entity part = keyboard.parent();
	const auto entry = building::EntryOf(part);
	const auto* structure = entry ? part.parent().try_get<netcode::NetworkId>() : nullptr;
	if (structure == nullptr) {
		engine::ecs::Log(world).warn(
			"[Focus] Not entering Focus on {}: it is in no Part of a bound Structure",
			EntityPath(keyboard)
		);
		return;
	}
	avatar.set<Focus>(keyboard, {});
	netcode::QueueActionCommand(world, tick, EnterFocus{.structure = *structure, .anchor = entry->anchor});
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
	world.import<aim::AimClientModule>();
	world.module<FocusModule>();

	world.component<FocusHint>();
	world.component<LastFocusCommand>();
	world.component<FocusFraming>();
	world.set<LastFocusCommand>({});

	engine::level::RegisterComponentLoader(world, "focus_hint", [](const flecs::entity e, const nlohmann::json&) {
		e.add<FocusHint>();
	});

	// Every way out of Focus removes the pair (Esc, the Server ending it, or Flecs cleaning up after the Keyboard), so
	// the hand-over lives here rather than at each removal.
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

	world.system("UpdateFocus")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.write<Focus>(flecs::Wildcard)
		.write<InputState>()
		.write<netcode::OutgoingCommands>()
		.write<LastFocusCommand>()
		.each([](flecs::iter& it, const size_t i) { UpdateAvatarFocus(it.world(), it.entity(i)); })
		// In the Frame sample beside SampleAvatarInput, which reads the Focus pair it adds or removes.
		.add<engine::ecs::FrameSample>();

	// On the Tick, after NetcodeClientModule's ApplyReceivedReplication (OnLoad) has written what arrived.
	world.system<const ServerFocus>("AdoptServerFocus")
		.kind(flecs::PreUpdate)
		.with<movement::OwnAvatar>()
		.write<Focus>(flecs::Wildcard)
		.each([](const flecs::entity avatar, const ServerFocus& serverFocus) { AdoptServerFocus(avatar, serverFocus); })
		.add<engine::ecs::FixedStep>();

	// After UpdateFocus has put the Avatar in or out of Focus, and before SampleAvatarInput, which poses the camera from it.
	world.system("FrameFocusCamera")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<Focus>(flecs::Wildcard)
		.write<FocusFraming>()
		.each([](flecs::iter& it, const size_t i) { UpdateFraming(it.entity(i), it.delta_time()); })
		.add<engine::ecs::FrameSample>();

	// What the Aim is on is tinted while E would act on it (enter Focus on its Keyboard, set its Door, press its Button or
	// swap its Drive's Disk; a Door a Computer runs isn't tinted), before ApplyHighlights (PreStore).
	world.system("HighlightUsablePart")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<Focus>(flecs::Wildcard)
		.write<aim::Highlights>()
		.each([](flecs::iter& it, const size_t i) {
			const flecs::world world = it.world();
			const Use use = AimedUse(world, it.entity(i));
			if (!std::holds_alternative<std::monostate>(use) && !std::holds_alternative<RunByComputer>(use)) {
				for (const flecs::entity mesh : building::PartMeshes(aim::AimedEntity(world))) {
					aim::Highlight(world, mesh, kUsableTint);
				}
			}
		});

	const OwnAvatarQuery avatars = world.query_builder<>().with<movement::OwnAvatar>().build();
	world.system<engine::ui::Label, engine::ui::UIElement, engine::ui::UIRect>("UpdateFocusHint")
		.kind(flecs::PostLoad)
		.with<FocusHint>()
		// Reads the Focus pair UpdateFocus adds or removes this Frame, so Flecs merges those commands first.
		.read<Focus>(flecs::Wildcard)
		.each([avatars](
				  flecs::iter& it,
				  size_t,
				  engine::ui::Label& label,
				  engine::ui::UIElement& element,
				  engine::ui::UIRect& rect
			  ) {
			const auto world = it.world();
			label.text = HintText(world, avatars);
			element.visible = !label.text.empty();
			PlaceAtBottomCenter(rect, *world.get<engine::platform::PlatformRef>().ptr);
		});
}

} // namespace trillek::computers
