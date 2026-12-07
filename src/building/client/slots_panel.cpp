#include "building/client/slots_panel.hpp"

#include <format>

#include "building/client/wire_mode_module.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/computer_module.hpp"

namespace trillek::building {

namespace {

std::string TypeOf(const flecs::entity part) {
	const auto entry = EntryOf(part);
	return entry ? entry->type : std::string{"?"};
}

} // namespace

SlotsPanel SlotsPanelOf(const flecs::entity structure, const Cell& computer, const std::optional<Cell>& aimedDevice) {
	SlotsPanel panel;
	std::array<bool, kPanelSlots> taken{};
	const auto place = [&](const std::uint32_t slot, const std::string& type, const bool fixed, const bool aimed) {
		if (slot >= kPanelSlots) {
			++panel.beyond;
			return;
		}
		taken[slot] = true;
		panel.lines[slot] = std::format("{}: {}{}", slot, type, fixed ? " (fixed)" : "");
		if (aimed) {
			panel.aimed = static_cast<std::uint8_t>(slot);
		}
	};
	if (const flecs::entity part = FindPart(structure, computer)) {
		part.children([&](const flecs::entity child) {
			const auto* slot = child.try_get<computers::DeviceSlot>();
			if (slot != nullptr && IsDeviceEntity(child)) {
				place(slot->slot, child.name().c_str(), true, false);
			}
		});
	}
	const auto of = ComputerWiresOf(structure);
	for (const WireEntry& wire : structure.get<WireList>().wires) {
		const auto info = of(wire);
		if (info && info->computer == computer && wire.slot) {
			place(*wire.slot, TypeOf(FindPart(structure, info->device)), false, aimedDevice == info->device);
		}
	}
	for (std::uint32_t slot = 0; slot < kPanelSlots; ++slot) {
		if (!taken[slot]) {
			panel.lines[slot] = std::format("{}: free", slot);
		}
	}
	return panel;
}

std::string SlotsPanelText(const SlotsPanel& panel) {
	std::string text;
	for (std::size_t i = 0; i < panel.lines.size(); ++i) {
		if (i > 0) {
			text += '\n';
		}
		text += (panel.aimed == i ? "> " : "") + panel.lines[i];
	}
	if (panel.beyond > 0) {
		text += std::format("\n+{} in Slots {}+", panel.beyond, kPanelSlots);
	}
	return text;
}

std::optional<SlotsPanelTarget> SlotsPanelTargetFor(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	const auto aimed = AimedWireEnd(world);
	const flecs::entity structure = aimed ? FindStructure(world, aimed->structure) : flecs::entity{};
	const flecs::entity part = structure ? FindPart(structure, aimed->anchor) : flecs::entity{};
	if (!part) {
		return std::nullopt;
	}
	const WireKind kind = WireKindOf(part);
	const auto& mode = world.get<WireMode>();
	if (!mode.active) {
		return std::nullopt;
	}
	if (mode.first && !(*mode.first == *aimed)) {
		// Placement: the pair must be a Computer and a Device of one Structure, which CheckPlaceWire accepts as a Wire.
		const flecs::entity other = mode.first->structure == aimed->structure ? FindPart(structure, mode.first->anchor)
																			  : flecs::entity{};
		const WireKind otherKind = other ? WireKindOf(other) : WireKind::None;
		const bool pair = (kind == WireKind::Computer && otherKind == WireKind::Device) ||
			(kind == WireKind::Device && otherKind == WireKind::Computer);
		if (pair && CheckPlaceWire(avatar, PlaceWire{.a = *mode.first, .b = *aimed})) {
			return SlotsPanelTarget{
				.structure = structure,
				.computer = kind == WireKind::Computer ? aimed->anchor : mode.first->anchor,
				.device = std::nullopt
			};
		}
	}
	if (kind == WireKind::Computer) {
		return SlotsPanelTarget{.structure = structure, .computer = aimed->anchor, .device = std::nullopt};
	}
	if (kind == WireKind::Device) {
		const auto of = ComputerWiresOf(structure);
		for (const WireEntry& wire : structure.get<WireList>().wires) {
			if (const auto info = of(wire); info && info->device == aimed->anchor) {
				return SlotsPanelTarget{.structure = structure, .computer = info->computer, .device = aimed->anchor};
			}
		}
	}
	return std::nullopt;
}

} // namespace trillek::building
