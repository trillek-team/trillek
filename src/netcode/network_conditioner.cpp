#include "netcode/network_conditioner.hpp"

#include <algorithm>
#include <cassert>
#include <utility>

namespace trillek::netcode {

using std::chrono::microseconds;

NetworkConditioner::NetworkConditioner(std::unique_ptr<Transport> inner, const ConditionerSettings settings,
		ConditionerClock clock, const std::uint64_t seed) :
	inner(std::move(inner)), settings(settings), clock(std::move(clock)), rng{.seed = seed} {}

std::expected<ConnectionId, std::string> NetworkConditioner::Connect(const std::string_view address) {
	return inner->Connect(address);
}

void NetworkConditioner::Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) {
	assert(payload.size() <= (lane == Lane::Reliable ? LargestReliableMessage() : LargestUnreliableMessage()));
	if (closed.contains(connection) || (lane == Lane::Unreliable && Loses())) {
		return;
	}
	microseconds due = DeliveryTime(clock());
	if (lane == Lane::Reliable) {
		due = std::max(due, reliableOut[connection]);
		reliableOut[connection] = due;
	}
	outgoing.emplace(HoldKey{due, held++},
			Received{connection, lane, std::vector<std::byte>(payload.begin(), payload.end())});
}

void NetworkConditioner::Disconnect(const ConnectionId connection, const std::string_view reason) {
	if (!closed.insert(connection).second) {
		return;
	}
	const microseconds due = std::max(clock(), reliableOut[connection]);
	outgoing.emplace(HoldKey{due, held++}, Disconnected{connection, std::string(reason)});
	std::erase_if(incoming, [&](const auto& entry) {
		return std::visit([&](const auto& event) { return event.connection == connection; }, entry.second);
	});
}

std::size_t NetworkConditioner::LargestReliableMessage() const { return inner->LargestReliableMessage(); }

std::size_t NetworkConditioner::LargestUnreliableMessage() const {
	return inner->LargestUnreliableMessage();
}

std::vector<TransportEvent> NetworkConditioner::Poll() {
	const microseconds now = clock();
	Release(now);
	for (const auto& event : inner->Poll()) {
		Hold(event, now);
	}

	std::vector<TransportEvent> delivered;
	while (!incoming.empty() && incoming.begin()->first.first <= now) {
		delivered.push_back(std::move(incoming.begin()->second));
		incoming.erase(incoming.begin());
	}
	return delivered;
}

microseconds NetworkConditioner::DeliveryTime(const microseconds now) {
	const auto jitter = static_cast<float>(microseconds(settings.jitter).count());
	const auto delay = static_cast<float>(microseconds(settings.lag).count()) + rng.NextFloatRange(-jitter, jitter);
	return now + microseconds(static_cast<microseconds::rep>(std::max(delay, 0.0F)));
}

bool NetworkConditioner::Loses() {
	return rng.Chance(settings.lossPercent / 100.0F);
}

void NetworkConditioner::Hold(const TransportEvent& event, const microseconds now) {
	const ConnectionId connection = std::visit([](const auto& e) { return e.connection; }, event);
	if (closed.contains(connection)) {
		return;
	}
	microseconds due = now;
	if (const auto* message = std::get_if<Received>(&event)) {
		if (message->lane == Lane::Unreliable && Loses()) {
			return;
		}
		due = DeliveryTime(now);
	}
	if (!std::holds_alternative<Received>(event) || std::get<Received>(event).lane == Lane::Reliable) {
		due = std::max(due, reliableIn[connection]);
		reliableIn[connection] = due;
	}
	incoming.emplace(HoldKey{due, held++}, event);
}

void NetworkConditioner::Release(const microseconds now) {
	while (!outgoing.empty() && outgoing.begin()->first.first <= now) {
		auto entry = outgoing.extract(outgoing.begin());
		if (auto* message = std::get_if<Received>(&entry.mapped())) {
			inner->Send(message->connection, message->lane, message->payload);
		} else {
			const auto& close = std::get<Disconnected>(entry.mapped());
			inner->Disconnect(close.connection, close.reason);
		}
	}
}

std::unique_ptr<Transport> ConditionOnSteadyClock(
		std::unique_ptr<Transport> transport, const ConditionerSettings settings, const std::uint64_t seed) {
	if (settings.IsOff()) {
		return transport;
	}
	return std::make_unique<NetworkConditioner>(
			std::move(transport),
			settings,
			[] {
				return std::chrono::duration_cast<microseconds>(std::chrono::steady_clock::now().time_since_epoch());
			},
			seed);
}

} // namespace trillek::netcode
