#pragma once

#include <chrono>

namespace trillek::logging {

// The wall time since it was made. The log keeps how long each slow one-off step took (loading a save, a Full Sync,
// joining), so a slowdown shows in any run's log, with no profiler attached.
class Stopwatch {
public:
	[[nodiscard]] double Milliseconds() const {
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	}

private:
	std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};

} // namespace trillek::logging
