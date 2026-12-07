#include "building/client/wire_mode_module.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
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

// What a click on `second` does with `first` picked: the removal of their Wire when that goes, else their wiring when
// that goes. Sent when `send` is set.
bool Complete(const flecs::entity avatar, const WireEnd& first, const WireEnd& second, const bool send) {
	const RemoveWire removal{.a = first, .b = second};
	if (CheckRemoveWire(avatar, removal)) {
		return !send || SendRemoveWire(avatar, removal);
	}
	const PlaceWire wiring{.a = first, .b = second};
	if (CheckPlaceWire(avatar, wiring)) {
		return !send || SendPlaceWire(avatar, wiring);
	}
	return false;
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
	if (Complete(avatar, *mode.first, *aimed, true)) {
		mode.first.reset();
	}
}

constexpr std::array<int, 10> kSlotKeys{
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

// A number key with an end in hand finishes the Wire into that Slot of the aimed end; with nothing in hand it moves the aimed
// wired Device there. Sent only when the check passes, so a refused pair does nothing.
void PressSlot(const flecs::entity avatar, WireMode& mode, const std::uint8_t slot) {
	const auto aimed = AimedWireEnd(avatar.world());
	if (!aimed) {
		return;
	}
	if (mode.first) {
		if (*aimed != *mode.first && SendPlaceWire(avatar, PlaceWire{.a = *mode.first, .b = *aimed, .slot = slot})) {
			mode.first.reset();
		}
		return;
	}
	SendMoveDeviceSlot(avatar, MoveDeviceSlot{.structure = aimed->structure, .anchor = aimed->anchor, .slot = slot});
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
		PressSlot(avatar, mode, *slot);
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
	const auto tint = Complete(avatar, *mode.first, *aimed, false) ? kAcceptedTint : kRefusedTint;
	for (const flecs::entity mesh : PartMeshes(aim::AimedEntity(world))) {
		aim::Highlight(world, mesh, tint);
	}
}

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
	world.component<WireMode>().member("active", &WireMode::active);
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

	// Before the render phase, which clears the LineQueue after drawing it.
	world.system("DrawWireLines")
		.kind(flecs::PostLoad)
		.read<WireMode>()
		.read<aim::Aim>()
		.write<engine::render::LineQueue>()
		.run([](flecs::iter& it) {
			// No query terms: next() yields once, and must be called to finish the iteration.
			while (it.next()) {
			}
			auto& queue = it.world().get_mut<engine::render::LineQueue>().lines;
			for (const auto& line : WireLines(it.world())) {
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
