// The Playback Clock as pure logic: it advances at the Tick rate, corrects drift toward its target by running at most
// 5% fast or slow, and jumps to the target only when it is off by more than the Snapshot ring.

#include <optional>

#include <gtest/gtest.h>

#include "netcode/client/playback_clock.hpp"

namespace trillek::netcode {
namespace {

// The spec's numbers: ±5% drift correction, a ring of 32 sends at every 2 Ticks.
constexpr double kMaxDrift = 0.05;
constexpr double kRingTicks = 64.0;
// One Frame at 60 FPS on a 60 Hz Tick advances one Tick.
constexpr double kFrameTicks = 1.0;

TEST(PlaybackClock, starts_at_its_target) {
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(std::nullopt, 94.0, kFrameTicks, kMaxDrift, kRingTicks), 94.0);
}

TEST(PlaybackClock, on_target_it_advances_at_the_tick_rate) {
	// The target moved on by a Frame's worth too, so nothing needs correcting.
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 101.0, kFrameTicks, kMaxDrift, kRingTicks), 101.0);
}

TEST(PlaybackClock, behind_its_target_it_runs_five_percent_fast) {
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 110.0, kFrameTicks, kMaxDrift, kRingTicks), 101.05);
}

TEST(PlaybackClock, ahead_of_its_target_it_runs_five_percent_slow) {
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 90.0, kFrameTicks, kMaxDrift, kRingTicks), 100.95);
}

TEST(PlaybackClock, a_small_drift_is_closed_without_overshooting) {
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 101.02, kFrameTicks, kMaxDrift, kRingTicks), 101.02);
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 100.98, kFrameTicks, kMaxDrift, kRingTicks), 100.98);
}

TEST(PlaybackClock, a_drift_within_the_ring_is_corrected_gradually) {
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 100.0 + kFrameTicks + kRingTicks, kFrameTicks, kMaxDrift, kRingTicks),
					 101.05);
}

TEST(PlaybackClock, off_by_more_than_the_ring_it_jumps_to_its_target) {
	// A stall: the newest send is far ahead of where the clock got to.
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 200.0, kFrameTicks, kMaxDrift, kRingTicks), 200.0);
	// A Full Sync after the Server's Tick went back, say a restarted Server.
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(500.0, 20.0, kFrameTicks, kMaxDrift, kRingTicks), 20.0);
}

TEST(PlaybackClock, the_correction_scales_with_the_frame) {
	// A 30 FPS Frame advances two Ticks, and may correct by 5% of those.
	EXPECT_DOUBLE_EQ(AdvancePlaybackClock(100.0, 110.0, 2.0, kMaxDrift, kRingTicks), 102.1);
}

} // namespace
} // namespace trillek::netcode
