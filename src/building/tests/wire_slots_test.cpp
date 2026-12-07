// Wire plugging's slot choice: a Device plugs into the lowest free slot of its Computer, and unplugging frees it.

#include <cstdint>
#include <optional>
#include <set>
#include <vector>

#include <gtest/gtest.h>

#include "building/wiring.hpp"

namespace trillek::building {
namespace {

TEST(WireSlots, an_empty_computer_gives_slot_zero) { EXPECT_EQ(LowestFreeSlot({}), 0U); }

TEST(WireSlots, the_lowest_gap_is_taken_and_a_freed_slot_is_taken_next) {
	std::set<std::uint32_t> taken{0, 1, 3};
	EXPECT_EQ(LowestFreeSlot(taken), 2U);
	taken.insert(2);
	EXPECT_EQ(LowestFreeSlot(taken), 4U);
	taken.erase(1);
	EXPECT_EQ(LowestFreeSlot(taken), 1U);
}

TEST(WireSlots, a_computer_with_all_32_slots_taken_gives_none) {
	std::set<std::uint32_t> taken;
	for (std::uint32_t slot = 0; slot < kComputerSlots; ++slot) {
		taken.insert(slot);
	}
	EXPECT_FALSE(LowestFreeSlot(taken).has_value());
}

// A Structure of two Computers at x = 0 and x = 10, Devices at y = 1, 2, 3..., Wires of a Computer to a Device each, and the
// first Computer's Slot 5 held by a bundled Device. Anything else (a Device to a Device) is no Computer–Device Wire.
const ComputerWireOf kOf = [](const WireEntry& wire) -> std::optional<ComputerWire> {
	for (const Cell& end : {wire.a, wire.b}) {
		if (end.y == 0) {
			const Cell& other = end == wire.a ? wire.b : wire.a;
			if (other.y == 0) {
				return std::nullopt;
			}
			return ComputerWire{.computer = end, .device = other, .bundled = end.x == 0 ? std::set<std::uint32_t>{5} : std::set<std::uint32_t>{}};
		}
	}
	return std::nullopt;
};

constexpr Cell kComputer{0, 0, 0};
constexpr Cell kOtherComputer{10, 0, 0};

WireEntry Wired(const Cell& computer, const int device, const std::optional<std::uint8_t> slot = std::nullopt) {
	WireEntry wire = MakeWire(computer, Cell{computer.x, device, 0});
	wire.slot = slot;
	return wire;
}

TEST(WireSlots, a_slot_must_be_in_range_and_not_a_bundled_devices) {
	EXPECT_TRUE(CheckSlot(0, {5}));
	EXPECT_TRUE(CheckSlot(31, {5}));
	EXPECT_FALSE(CheckSlot(32, {5}));
	EXPECT_FALSE(CheckSlot(5, {5}));
}

TEST(WireSlots, slotless_wires_take_the_lowest_free_slots_in_list_order_skipping_taken_and_bundled_ones) {
	std::vector<WireEntry> wires{
		Wired(kComputer, 1), Wired(kComputer, 2, 1), Wired(kComputer, 3), Wired(kComputer, 4), Wired(kComputer, 5),
		Wired(kComputer, 6), Wired(kOtherComputer, 1), MakeWire({0, 1, 0}, {0, 2, 0}),
	};
	EXPECT_TRUE(AssignSlots(wires, kOf));
	EXPECT_EQ(wires[0].slot, 0U);
	EXPECT_EQ(wires[1].slot, 1U) << "a Wire that has a Slot keeps it";
	EXPECT_EQ(wires[2].slot, 2U);
	EXPECT_EQ(wires[3].slot, 3U);
	EXPECT_EQ(wires[4].slot, 4U);
	EXPECT_EQ(wires[5].slot, 6U) << "Slot 5 is a bundled Device's";
	EXPECT_EQ(wires[6].slot, 0U) << "each Computer has its own Slots";
	EXPECT_FALSE(wires[7].slot) << "a Device to a Device Wire has none";
	EXPECT_FALSE(AssignSlots(wires, kOf)) << "nothing left to give";
}

TEST(WireSlots, a_wire_placed_into_a_taken_slot_replaces_the_wire_there_and_goes_last) {
	const std::vector<WireEntry> wires{Wired(kComputer, 1, 0), Wired(kComputer, 2, 1), Wired(kOtherComputer, 1, 1)};
	const auto placed = WiresWithPlaced(wires, Wired(kComputer, 3, 1), kOf);
	ASSERT_EQ(placed.size(), 3U);
	EXPECT_EQ(placed[0], wires[0]);
	EXPECT_EQ(placed[1], wires[2]) << "another Computer's Slot 1 stays";
	EXPECT_EQ(placed[2], Wired(kComputer, 3, 1));
	EXPECT_EQ(WiresWithPlaced(wires, Wired(kComputer, 3, 2), kOf).size(), 4U) << "a free Slot replaces nothing";
}

TEST(WireSlots, moving_a_device_to_a_free_slot_changes_one_wire_and_to_a_taken_one_swaps_two) {
	const std::vector<WireEntry> wires{Wired(kComputer, 1, 0), Wired(kComputer, 2, 1), Wired(kOtherComputer, 1, 3)};
	const auto freed = WiresWithMoved(wires, Cell{0, 1, 0}, 4, kOf);
	ASSERT_TRUE(freed);
	EXPECT_EQ(*freed, (std::vector<WireEntry>{wires[1], wires[2], Wired(kComputer, 1, 4)}));

	const auto swapped = WiresWithMoved(wires, Cell{0, 1, 0}, 1, kOf);
	ASSERT_TRUE(swapped);
	EXPECT_EQ(*swapped, (std::vector<WireEntry>{wires[2], Wired(kComputer, 1, 1), Wired(kComputer, 2, 0)}));

	EXPECT_FALSE(WiresWithMoved(wires, Cell{0, 9, 0}, 1, kOf)) << "a Part with no Wire";
	EXPECT_EQ(WiresWithMoved(wires, Cell{10, 1, 0}, 0, kOf)->size(), 3U) << "another Computer's Slot 0 is free";
}

} // namespace
} // namespace trillek::building
