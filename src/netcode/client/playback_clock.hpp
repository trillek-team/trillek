#pragma once

#include <optional>

namespace trillek::netcode {

// Client-local singleton: the Playback Clock, the fractional Server Tick at which every remote entity is shown. It
// starts once the first Snapshot send arrives. Reset per connection.
struct PlaybackClock {
	bool started{false};
	double tick{0.0};
};

// Where the Playback Clock stands after a Frame of `frameTicks` Ticks (the Frame's dt times the Tick rate), from
// `clock`, given its `target`. The clock advances at the Tick rate and closes on the target by running at most
// `maxDrift` fast or slow, never overshooting it. It starts at the target, and jumps there when it would be off by
// more than `jumpTicks`.
[[nodiscard]] double
AdvancePlaybackClock(std::optional<double> clock, double target, double frameTicks, double maxDrift, double jumpTicks);

} // namespace trillek::netcode
