#include "netcode/server/command_queue.hpp"

#include <algorithm>
#include <utility>

namespace trillek::netcode {

CommandQueue::CommandQueue(const std::size_t capacity) : capacity(std::max<std::size_t>(capacity, 1)) {}

void CommandQueue::ReceiveInput(StampedCommand command) {
	if (lastApplied && command.tick <= lastApplied->tick) {
		return;
	}
	const std::uint64_t number = command.tick;
	inputs.try_emplace(number, std::move(command));
	while (inputs.size() > capacity) {
		inputs.erase(inputs.begin());
	}
}

void CommandQueue::ReceiveAction(StampedCommand command) { actions.push_back(std::move(command)); }

std::vector<StampedCommand> CommandQueue::TakeDueActions() {
	const auto next = NextNumber();
	std::vector<StampedCommand> due;
	// With no Input Command ever queued there is none to wait for.
	while (!actions.empty() && (!next || actions.front().tick <= *next)) {
		due.push_back(std::move(actions.front()));
		actions.pop_front();
	}
	return due;
}

std::optional<StampedCommand> CommandQueue::NextInput() {
	if (!inputs.empty()) {
		lastApplied = std::move(inputs.begin()->second);
		inputs.erase(inputs.begin());
	}
	return lastApplied;
}

std::optional<std::uint64_t> CommandQueue::LastApplied() const {
	return lastApplied ? std::optional{lastApplied->tick} : std::nullopt;
}

std::optional<std::uint64_t> CommandQueue::NextNumber() const {
	if (!inputs.empty()) {
		return inputs.begin()->first;
	}
	if (lastApplied) {
		return lastApplied->tick + 1;
	}
	return std::nullopt;
}

} // namespace trillek::netcode
