// Wire plugging's slot choice: a Device plugs into the lowest free slot of its Computer, and unplugging frees it.

#include <cstdint>
#include <set>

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

} // namespace
} // namespace trillek::building
