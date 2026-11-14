#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

#include "netcode/messages.hpp"

namespace trillek::netcode {

// The Server's queue of one Player's Commands: the one place that decides which Command a Tick applies. Neither the
// wire nor the Client depends on this policy, so a jitter buffer or time dilation later changes only this class.
//
// Input Commands: each Tick applies the lowest-numbered one queued. Duplicates and anything at or below the last
// applied are dropped as they arrive, and past `capacity` the oldest goes, which bounds input latency. A Tick with
// nothing queued repeats the last one applied, so a late Command doesn't stop the Avatar.
//
// Action Commands keep their arrival order and are due just before the Input Command with the same number: once
// that is the next to apply, or at once if it was already applied (a retransmit arriving late).
//
// Numbering and the queue reset per connection: a new connection gets a new queue.
class CommandQueue {
public:
	explicit CommandQueue(std::size_t capacity = 4);

	void ReceiveInput(StampedCommand command);
	void ReceiveAction(StampedCommand command);

	// The Action Commands due before this Tick's Input Command, in arrival order. Call it at the start of every Tick,
	// and at the start of a Frame so one arriving while the world is paused (Resume) still applies.
	[[nodiscard]] std::vector<StampedCommand> TakeDueActions();

	// The Input Command this Tick applies: the lowest queued, or the last applied again. None before the first.
	[[nodiscard]] std::optional<StampedCommand> NextInput();

	// The number of the last Input Command applied, which the Snapshot header reports to the Player's Client.
	[[nodiscard]] std::optional<std::uint64_t> LastApplied() const;

private:
	// The number of the Input Command the next Tick applies, or none when nothing has ever been queued.
	[[nodiscard]] std::optional<std::uint64_t> NextNumber() const;

	std::size_t capacity;
	std::map<std::uint64_t, StampedCommand> inputs;
	std::deque<StampedCommand> actions;
	std::optional<StampedCommand> lastApplied;
};

} // namespace trillek::netcode
