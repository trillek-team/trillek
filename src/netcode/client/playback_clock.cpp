#include "netcode/client/playback_clock.hpp"

#include <algorithm>
#include <cmath>

namespace trillek::netcode {

double AdvancePlaybackClock(
	const std::optional<double> clock,
	const double target,
	const double frameTicks,
	const double maxDrift,
	const double jumpTicks
) {
	if (!clock) {
		return target;
	}
	const double advanced = *clock + frameTicks;
	const double drift = target - advanced;
	if (std::abs(drift) > jumpTicks) {
		return target;
	}
	const double correction = maxDrift * frameTicks;
	return advanced + std::clamp(drift, -correction, correction);
}

} // namespace trillek::netcode
