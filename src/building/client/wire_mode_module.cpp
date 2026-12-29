#include "building/client/wire_mode_module.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/slots_panel.hpp"
#include "building/building_module.hpp"
#include "building/structure.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::building {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

// The first end picked, the second end when a click would wire or unwire it, and when it wouldn't.
constexpr engine::core::Rgba kPickedTint{.r = 255, .g = 220, .b = 0, .a = 255};
constexpr engine::core::Rgba kAcceptedTint{.r = 60, .g = 200, .b = 60, .a = 255};
constexpr engine::core::Rgba kRefusedTint{.r = 200, .g = 50, .b = 50, .a = 255};

flecs::entity PartOf(const flecs::world& world, const WireEnd& end) {
	const flecs::entity structure = FindStructure(world, end.structure);
	return structure ? FindPart(structure, end.anchor) : flecs::entity{};
}

// The Device wired into Slot `slot` of the Computer at `computer` in `structure`, from the Wire list alone, or none. A bundled
// Device has no Wire, so it is never found.
std::optional<Cell> DeviceInSlot(const flecs::entity structure, const Cell& computer, const std::uint8_t slot) {
	const auto of = ComputerWiresOf(structure);
	for (const WireEntry& wire : structure.get<WireList>().wires) {
		if (const auto info = of(wire); info && info->computer == computer && wire.slot == slot) {
			return info->device;
		}
	}
	return std::nullopt;
}

void Pick(const flecs::entity avatar, WireMode& mode) {
	const flecs::world world = avatar.world();
	const auto aimed = AimedWireEnd(world);
	if (!aimed) {
		return;
	}
	if (!mode.first) {
		if (WireKindOf(PartOf(world, *aimed)) != WireKind::None) {
			mode.first = *aimed;
		}
		return;
	}
	if (*aimed == *mode.first) {
		return;
	}
	if (CompleteWire(avatar, *mode.first, *aimed, true)) {
		mode.first.reset();
	}
}

constexpr std::array<int, kPanelSlots> kSlotKeys{
	KeyCode::Key0, KeyCode::Key1, KeyCode::Key2, KeyCode::Key3, KeyCode::Key4,
	KeyCode::Key5, KeyCode::Key6, KeyCode::Key7, KeyCode::Key8, KeyCode::Key9,
};

// The Slot of the number key pressed this Frame, the lowest when several were.
std::optional<std::uint8_t> PressedSlot(const InputState& input) {
	for (std::size_t i = 0; i < kSlotKeys.size(); ++i) {
		if (input.WasKeyPressed(kSlotKeys[i])) {
			return static_cast<std::uint8_t>(i);
		}
	}
	return std::nullopt;
}


void UpdateWireMode(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	if (avatar.has<computers::Focus>(flecs::Wildcard) || movement::GameplayInputClosed(world)) {
		return;
	}
	auto& input = world.get_mut<InputState>();
	auto& mode = world.get_mut<WireMode>();
	if (input.WasKeyPressed(KeyCode::V)) {
		SetWireMode(world, !mode.active);
		return;
	}
	if (!mode.active) {
		return;
	}
	if (input.WasKeyPressed(KeyCode::B)) {
		// Eaten, so Build mode doesn't take it up in the same Frame.
		input.keys[KeyCode::B].pressed = false;
		mode.active = false;
		mode.first.reset();
		return;
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		input.keys[KeyCode::Escape].pressed = false;
		if (mode.first) {
			mode.first.reset();
		}
		else {
			mode.active = false;
		}
		return;
	}
	if (const auto slot = PressedSlot(input)) {
		PressWireSlot(avatar, mode, *slot, AimedWireEnd(world));
		return;
	}
	if (input.mouse.left.pressed) {
		Pick(avatar, mode);
	}
}

void HighlightWiring(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	const auto& mode = world.get<WireMode>();
	if (!mode.active || !mode.first || avatar.has<computers::Focus>(flecs::Wildcard)) {
		return;
	}
	for (const flecs::entity mesh : PartMeshes(PartOf(world, *mode.first))) {
		aim::Highlight(world, mesh, kPickedTint);
	}
	const auto aimed = AimedWireEnd(world);
	if (!aimed || *aimed == *mode.first) {
		return;
	}
	const auto tint = CompleteWire(avatar, *mode.first, *aimed, false) ? kAcceptedTint : kRefusedTint;
	for (const flecs::entity mesh : PartMeshes(aim::AimedEntity(world))) {
		aim::Highlight(world, mesh, tint);
	}
}

// How far the Slots panel sits from the left edge of the window.
constexpr float kPanelMargin = 24.0F;

// A Wire's color, brighter when the aimed Part is at either end of it.
constexpr engine::core::Rgba kWireColor{.r = 90, .g = 160, .b = 255, .a = 255};
constexpr engine::core::Rgba kAimedWireColor{.r = 200, .g = 230, .b = 255, .a = 255};
// How far ahead of the eye, along the view, the picked-end line starts; from the eye itself it would draw as a point.
constexpr float kPickedLineEyeOffset = 0.5F;

std::optional<glm::vec3> CenterOf(const flecs::world& world, const netcode::NetworkId id, const Cell& anchor) {
	const flecs::entity structure = FindStructure(world, id);
	const auto box = structure ? PartBoxOf(FindPart(structure, anchor)) : std::nullopt;
	return box ? std::optional<glm::vec3>{box->center} : std::nullopt;
}

} // namespace

bool CompleteWire(const flecs::entity avatar, const WireEnd& first, const WireEnd& second, const bool send) {
	const RemoveWire removal{.a = first, .b = second};
	if (CheckRemoveWire(avatar, removal)) {
		// A Computer-Device Wire comes off by a number key on its Computer, never by picking both ends.
		const flecs::entity structure = FindStructure(avatar.world(), first.structure);
		const auto info = ComputerWiresOf(structure)(MakeWire(first.anchor, second.anchor));
		if (info) {
			return false;
		}
		return !send || SendRemoveWire(avatar, removal);
	}
	const PlaceWire wiring{.a = first, .b = second};
	if (CheckPlaceWire(avatar, wiring)) {
		return !send || SendPlaceWire(avatar, wiring);
	}
	return false;
}

void PressWireSlot(const flecs::entity avatar, WireMode& mode, const std::uint8_t slot, const std::optional<WireEnd>& aimed) {
	const flecs::world world = avatar.world();
	if (!aimed) {
		return;
	}
	const flecs::entity structure = FindStructure(world, aimed->structure);
	if (!structure) {
		return;
	}
	if (mode.first) {
		if (*aimed == *mode.first) {
			return;
		}
		// Whoever sits in that Slot now is unplugged by the Wire, and ends up in hand.
		std::optional<WireEnd> displaced;
		if (mode.first->structure == aimed->structure) {
			const WireKind kind = WireKindOf(FindPart(structure, aimed->anchor));
			const Cell computer = kind == WireKind::Computer ? aimed->anchor : mode.first->anchor;
			if (const auto device = DeviceInSlot(structure, computer, slot)) {
				displaced = WireEnd{.structure = aimed->structure, .anchor = *device};
			}
		}
		if (SendPlaceWire(avatar, PlaceWire{.a = *mode.first, .b = *aimed, .slot = slot})) {
			mode.first = displaced;
		}
		return;
	}
	if (WireKindOf(FindPart(structure, aimed->anchor)) == WireKind::Computer) {
		// Pick the Wire up: its Device comes off and stays in hand. An empty or bundled Slot has no Wire.
		if (const auto device = DeviceInSlot(structure, aimed->anchor, slot)) {
			const WireEnd end{.structure = aimed->structure, .anchor = *device};
			// The Computer is the second end: CheckRemoveWire's range check is on it, the Part the Player aims at.
			if (SendRemoveWire(avatar, RemoveWire{.a = end, .b = *aimed})) {
				mode.first = end;
			}
		}
		return;
	}
	SendMoveDeviceSlot(avatar, MoveDeviceSlot{.structure = aimed->structure, .anchor = aimed->anchor, .slot = slot});
}

void SetWireMode(const flecs::world& world, const bool active) {
	auto& mode = world.get_mut<WireMode>();
	mode.active = active;
	mode.first.reset();
	if (active) {
		world.get_mut<BuildMode>().active = false;
		world.get_mut<RemoveMode>().active = false;
	}
}

std::optional<WireEnd> AimedWireEnd(const flecs::world& world) {
	const flecs::entity aimed = aim::AimedEntity(world);
	const auto entry = EntryOf(aimed);
	const flecs::entity structure = entry ? aimed.parent() : flecs::entity{};
	const auto* id = structure ? structure.try_get<netcode::NetworkId>() : nullptr;
	if (id == nullptr) {
		return std::nullopt;
	}
	return WireEnd{.structure = *id, .anchor = entry->anchor};
}

bool SendPlaceWire(const flecs::entity avatar, const PlaceWire& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckPlaceWire(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not wiring: {}", checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

bool SendMoveDeviceSlot(const flecs::entity avatar, const MoveDeviceSlot& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckMoveDeviceSlot(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not moving: {}", checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

bool SendRemoveWire(const flecs::entity avatar, const RemoveWire& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckRemoveWire(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not unwiring: {}", checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

std::vector<engine::render::Line3D> WireLines(const flecs::world& world) {
	std::vector<engine::render::Line3D> lines;
	const auto& mode = world.get<WireMode>();
	if (!mode.active) {
		return lines;
	}
	const auto aimed = AimedWireEnd(world);
	world.query<const WireList, const netcode::NetworkId>().each(
		[&](const WireList& list, const netcode::NetworkId& id) {
			for (const WireEntry& wire : list.wires) {
				const auto from = CenterOf(world, id, wire.a);
				const auto to = CenterOf(world, id, wire.b);
				if (!from || !to) {
					continue;
				}
				const bool isAimed =
					aimed && aimed->structure == id && (aimed->anchor == wire.a || aimed->anchor == wire.b);
				lines.push_back({.from = *from, .to = *to, .color = isAimed ? kAimedWireColor : kWireColor});
			}
		});
	if (mode.first) {
		const auto& aim = world.get<aim::Aim>();
		if (const auto to = CenterOf(world, mode.first->structure, mode.first->anchor)) {
			lines.push_back({.from = aim.origin + aim.direction * kPickedLineEyeOffset, .to = *to, .color = kPickedTint});
		}
	}
	return lines;
}

WireModeModule::WireModeModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<movement::AvatarInputModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<aim::AimClientModule>();
	world.module<WireModeModule>();

	// BuildMode is BuildModeModule's, registered before it imports this module.
	world.component<WireMode>().member(&WireMode::active, "active");
	world.set<WireMode>({});

	world.system("UpdateWireMode")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<BuildMode>()
		.write<WireMode>()
		.write<netcode::OutgoingCommands>()
		.each([](flecs::iter& it, const size_t i) { UpdateWireMode(it.entity(i)); })
		.add<engine::ecs::FrameSample>();

	world.component<SlotsPanelLabel>();
	engine::level::RegisterComponentLoader(world, "slots_panel", [](const flecs::entity e, const nlohmann::json&) {
		e.add<SlotsPanelLabel>();
	});

	// The panel sits at the left edge, centered up and down, and shows while SlotsPanelTargetFor names a Computer.
	const flecs::query<> avatars = world.query_builder<>().with<movement::OwnAvatar>().build();
	world.system<engine::ui::Label, engine::ui::UIElement, engine::ui::UIRect>("UpdateSlotsPanel")
		.kind(flecs::PostLoad)
		.with<SlotsPanelLabel>()
		.read<WireMode>()
		.read<computers::Focus>(flecs::Wildcard)
		.each([avatars](
				  flecs::iter& it,
				  size_t,
				  engine::ui::Label& label,
				  engine::ui::UIElement& element,
				  engine::ui::UIRect& rect
			  ) {
			const flecs::world world = it.stage();
			const flecs::entity avatar = avatars.iter(world).first();
			std::optional<SlotsPanelTarget> target;
			if (avatar && !avatar.has<computers::Focus>(flecs::Wildcard) && !movement::GameplayInputClosed(world)) {
				target = SlotsPanelTargetFor(avatar);
			}
			element.visible = target.has_value();
			if (target) {
				label.text = SlotsPanelText(SlotsPanelOf(target->structure, target->computer, target->device));
			}
			rect.rect.x = kPanelMargin;
			rect.rect.y = (static_cast<float>(world.get<engine::window::Canvas>().height) - rect.rect.h) / 2.0F;
		});

	// Before the render phase, where extraction moves the LineQueue into the RenderFrame.
	world.system("DrawWireLines")
		.kind(flecs::PostLoad)
		.read<WireMode>()
		.read<aim::Aim>()
		.write<engine::render::LineQueue>()
		.run([](flecs::iter& it) {
			// No query terms: next() yields once, and must be called to finish the iteration.
			while (it.next()) {
			}
			auto& queue = it.stage().get_mut<engine::render::LineQueue>().lines;
			for (const auto& line : WireLines(it.stage())) {
				queue.push_back(line);
			}
		});

	// Before ApplyHighlights (PreStore).
	world.system("HighlightWiring")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<WireMode>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<aim::Highlights>()
		.each([](flecs::iter& it, const size_t i) { HighlightWiring(it.entity(i)); });
}

} // namespace trillek::building
