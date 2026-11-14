// The Server's queue of one Player's Commands, which decides what each Tick applies.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "netcode/server/command_queue.hpp"

namespace trillek::netcode {
namespace {

StampedCommand Input(const std::uint64_t tick) { return {.tick = tick, .command = "input", .value = "{}"}; }

StampedCommand Action(const std::uint64_t tick, std::string name = "type") {
	return {.tick = tick, .command = std::move(name), .value = "{}"};
}

// What one Tick applies: its due Action Commands' names, then its Input Command's number.
struct TickApplied {
	std::vector<std::string> actions;
	std::optional<std::uint64_t> input;
};

TickApplied RunTick(CommandQueue& queue) {
	TickApplied applied;
	for (const auto& action : queue.TakeDueActions()) {
		applied.actions.push_back(action.command);
	}
	if (const auto input = queue.NextInput()) {
		applied.input = input->tick;
	}
	return applied;
}

TEST(CommandQueue, each_tick_applies_the_lowest_numbered_input_command) {
	CommandQueue queue;
	queue.ReceiveInput(Input(11));
	queue.ReceiveInput(Input(10));

	EXPECT_EQ(RunTick(queue).input, 10U);
	EXPECT_EQ(RunTick(queue).input, 11U);
	EXPECT_EQ(queue.LastApplied(), 11U);
}

TEST(CommandQueue, a_tick_before_any_input_command_applies_none) {
	CommandQueue queue;

	EXPECT_EQ(RunTick(queue).input, std::nullopt);
	EXPECT_EQ(queue.LastApplied(), std::nullopt);
}

TEST(CommandQueue, duplicates_and_already_applied_numbers_are_dropped) {
	CommandQueue queue;
	queue.ReceiveInput(Input(5));
	queue.ReceiveInput(Input(6));
	EXPECT_EQ(RunTick(queue).input, 5U);

	// The redundant message repeats 5 and 6, and an old 4 arrives late.
	queue.ReceiveInput(Input(5));
	queue.ReceiveInput(Input(6));
	queue.ReceiveInput(Input(4));
	queue.ReceiveInput(Input(7));

	EXPECT_EQ(RunTick(queue).input, 6U);
	EXPECT_EQ(RunTick(queue).input, 7U);
	EXPECT_EQ(queue.LastApplied(), 7U) << "nothing but 5, 6 and 7 was applied, once each";
}

TEST(CommandQueue, an_empty_tick_repeats_the_last_input_command) {
	CommandQueue queue;
	queue.ReceiveInput(Input(3));
	EXPECT_EQ(RunTick(queue).input, 3U);

	EXPECT_EQ(RunTick(queue).input, 3U);
	EXPECT_EQ(RunTick(queue).input, 3U);

	// The late one is still applied when it comes.
	queue.ReceiveInput(Input(4));
	EXPECT_EQ(RunTick(queue).input, 4U);
}

TEST(CommandQueue, past_its_capacity_the_oldest_input_command_is_dropped) {
	CommandQueue queue(4);
	for (std::uint64_t tick = 1; tick <= 6; ++tick) {
		queue.ReceiveInput(Input(tick));
	}

	EXPECT_EQ(RunTick(queue).input, 3U);
	EXPECT_EQ(RunTick(queue).input, 4U);
	EXPECT_EQ(RunTick(queue).input, 5U);
	EXPECT_EQ(RunTick(queue).input, 6U);
}

TEST(CommandQueue, an_action_command_is_applied_just_before_the_input_command_with_its_number) {
	CommandQueue queue;
	queue.ReceiveInput(Input(1));
	queue.ReceiveInput(Input(2));
	queue.ReceiveInput(Input(3));
	queue.ReceiveAction(Action(2, "enter_focus"));
	queue.ReceiveAction(Action(2, "type"));

	const TickApplied first = RunTick(queue);
	EXPECT_TRUE(first.actions.empty());
	EXPECT_EQ(first.input, 1U);

	const TickApplied second = RunTick(queue);
	EXPECT_EQ(second.actions, (std::vector<std::string>{"enter_focus", "type"})) << "in the order they arrived";
	EXPECT_EQ(second.input, 2U);

	EXPECT_TRUE(RunTick(queue).actions.empty());
}

TEST(CommandQueue, an_action_command_waits_for_its_number_even_through_an_empty_tick) {
	CommandQueue queue;
	queue.ReceiveInput(Input(1));
	queue.ReceiveAction(Action(3));

	EXPECT_TRUE(RunTick(queue).actions.empty()) << "Tick 1";
	EXPECT_TRUE(RunTick(queue).actions.empty()) << "Tick 2's Input Command is late, so the Tick repeats 1";
	queue.ReceiveInput(Input(2));
	EXPECT_TRUE(RunTick(queue).actions.empty()) << "Tick 2";

	const TickApplied third = RunTick(queue);
	EXPECT_EQ(third.actions, std::vector<std::string>{"type"});
	EXPECT_EQ(third.input, 2U) << "3 hasn't arrived, so 2 repeats, after the Action Command";
}

TEST(CommandQueue, a_late_retransmitted_action_command_lands_at_the_start_of_the_next_tick) {
	CommandQueue queue;
	queue.ReceiveInput(Input(1));
	queue.ReceiveInput(Input(2));
	EXPECT_EQ(RunTick(queue).input, 1U);
	EXPECT_EQ(RunTick(queue).input, 2U);

	queue.ReceiveAction(Action(1));
	queue.ReceiveInput(Input(3));

	const TickApplied next = RunTick(queue);
	EXPECT_EQ(next.actions, std::vector<std::string>{"type"});
	EXPECT_EQ(next.input, 3U);
}

} // namespace
} // namespace trillek::netcode
