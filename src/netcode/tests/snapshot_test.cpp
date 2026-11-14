// Delta Updates: what the Server computes against a Baseline rebuilds exactly the state it compared, on the Client.

#include <string>

#include <gtest/gtest.h>

#include "netcode/snapshot.hpp"

namespace trillek::netcode {
namespace {

ComponentState Component(std::string name, std::string value) {
	return {.component = std::move(name), .value = std::move(value)};
}

TEST(DeltaUpdate, rebuilds_the_current_state_from_its_baseline) {
	const EntityStates baseline{
		{NetworkId{1}, {Component("a", "1"), Component("b", "2")}},
		{NetworkId{2}, {Component("a", "5")}},
		{NetworkId{3}, {Component("a", "7")}},
	};
	const EntityStates current{
		// b changed, a removed, c added.
		{NetworkId{1}, {Component("b", "3"), Component("c", "4")}},
		// Unchanged.
		{NetworkId{2}, {Component("a", "5")}},
		// 3 destroyed, 4 created.
		{NetworkId{4}, {Component("a", "9")}},
	};

	const auto delta = ComputeDelta(current, baseline);

	EXPECT_EQ(ApplyDelta(baseline, delta), current);
	EXPECT_EQ(delta.size(), 3U) << "entity 2 has nothing to say";
}

TEST(DeltaUpdate, against_an_identical_baseline_is_empty) {
	const EntityStates state{{NetworkId{1}, {Component("a", "1")}}};

	EXPECT_TRUE(ComputeDelta(state, state).empty());
}

TEST(DeltaUpdate, a_destroyed_entity_carries_only_the_destroy) {
	const EntityStates baseline{{NetworkId{1}, {Component("a", "1")}}};

	const auto delta = ComputeDelta({}, baseline);

	ASSERT_EQ(delta.size(), 1U);
	EXPECT_TRUE(delta[0].destroyed);
	EXPECT_TRUE(delta[0].components.empty());
	EXPECT_TRUE(ApplyDelta(baseline, delta).empty());
}

} // namespace
} // namespace trillek::netcode
