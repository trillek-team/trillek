#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <variant>

#include "engine/engine.hpp"
#include "netcode/transport.hpp"

namespace trillek::netcode {

// How bad a network the Network Conditioner makes. Lag and jitter apply each way, so a round trip takes twice the lag.
struct ConditionerSettings {
	std::chrono::milliseconds lag{0};
	// Each message's delay is the lag plus or minus up to this, evenly spread, never below zero.
	std::chrono::milliseconds jitter{0};
	// The share of unreliable messages lost each way, 0 to 100.
	float lossPercent = 0.0F;

	[[nodiscard]] bool IsOff() const { return lag.count() == 0 && jitter.count() == 0 && lossPercent <= 0.0F; }
};

// The time the Network Conditioner holds messages against. The Games pass the steady clock; tests pass their own.
using ConditionerClock = std::function<std::chrono::microseconds()>;

// A transport that makes any other transport a worse network, for tests and for seeing how the game plays over a bad
// connection. It holds each message, both the ones this end sends and the ones it receives, until a delivery time drawn
// from the lag and jitter. On the unreliable lane it also loses messages, and jitter reorders them; on the reliable
// lane it only delays, keeping order and losing nothing. Connect, accept and disconnect events wait behind the
// reliable messages before them, so a reason sent just before a disconnect still arrives first.
//
// Held messages move only when Poll() runs, so delivery is as late as the caller's next poll after a message is due.
// Given the same seed, clock readings and calls, it holds, drops and delivers exactly the same way, so a lossy test run
// repeats.
class NetworkConditioner final : public Transport {
public:
	NetworkConditioner(std::unique_ptr<Transport> inner, ConditionerSettings settings, ConditionerClock clock,
			std::uint64_t seed);

	std::expected<ConnectionId, std::string> Connect(std::string_view address) override;
	void Send(ConnectionId connection, Lane lane, std::span<const std::byte> payload) override;
	// Closes after the reliable messages already held for the connection go out, so the peer gets them first.
	void Disconnect(ConnectionId connection, std::string_view reason) override;
	[[nodiscard]] std::size_t LargestUnreliableMessage() const override;
	[[nodiscard]] std::size_t LargestReliableMessage() const override;
	std::vector<TransportEvent> Poll() override;

private:
	// An outgoing send or close waiting for its time.
	using Outgoing = std::variant<Received, Disconnected>;
	// Ordered by delivery time, then by when it was held, so equal times keep their order.
	using HoldKey = std::pair<std::chrono::microseconds, std::uint64_t>;

	[[nodiscard]] std::chrono::microseconds DeliveryTime(std::chrono::microseconds now);
	[[nodiscard]] bool Loses();
	void Hold(const TransportEvent& event, std::chrono::microseconds now);
	void Release(std::chrono::microseconds now);

	std::unique_ptr<Transport> inner;
	ConditionerSettings settings;
	ConditionerClock clock;
	// The Framework's RNG, but its own seeded copy rather than the world's singleton: the network isn't simulation, and
	// drawing from the world's RNG would make a Server's simulation depend on its Clients' network.
	engine::ecs::RngState rng;
	std::uint64_t held = 0;
	std::map<HoldKey, Outgoing> outgoing;
	std::map<HoldKey, TransportEvent> incoming;
	// The latest delivery time on each connection's reliable lane, each way, which later reliable messages and
	// connection events can't go before.
	std::map<ConnectionId, std::chrono::microseconds> reliableOut;
	std::map<ConnectionId, std::chrono::microseconds> reliableIn;
	// Connections this end has closed, whose close may still be held. Nothing more is sent or delivered on them.
	std::set<ConnectionId> closed;
};

// `transport` behind a Network Conditioner on the steady clock, as a Game runs one, or `transport` itself when
// `settings` is off.
[[nodiscard]] std::unique_ptr<Transport>
ConditionOnSteadyClock(std::unique_ptr<Transport> transport, ConditionerSettings settings, std::uint64_t seed);

} // namespace trillek::netcode
