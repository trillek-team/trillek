#include <algorithm>
#include <chrono>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "netcode/in_memory_transport.hpp"
#include "netcode/network_conditioner.hpp"

namespace trillek::netcode {
namespace {

using std::chrono::microseconds;
using std::chrono::milliseconds;

std::vector<std::byte> Bytes(const std::string_view text) {
	const auto* first = reinterpret_cast<const std::byte*>(text.data());
	return {first, first + text.size()};
}

std::string Text(const std::vector<std::byte>& bytes) {
	return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// One message as the far end saw it: what was sent, on which lane, and how long it took.
struct Arrival {
	Lane lane;
	int sequence;
	milliseconds delay;

	bool operator==(const Arrival&) const = default;
};

// An in-memory pair whose connecting end goes through a Network Conditioner, on a clock the test steps 1 ms at a time.
// Messages it sends are stamped with a sequence number and the time they left, so the far end can tell how long each
// took.
class ConditionedLink {
public:
	ConditionedLink(const ConditionerSettings settings, const std::uint64_t seed) {
		auto pair = MakeInMemoryPair();
		listening = std::move(pair.listening);
		conditioned = std::make_unique<NetworkConditioner>(
				std::move(pair.connecting), settings, [this] { return microseconds(now); }, seed);
		client = *conditioned->Connect("loopback");
		while (!server) {
			Step();
		}
		serverEvents.clear();
	}

	void Step() {
		now += milliseconds(1);
		for (auto& event : conditioned->Poll()) {
			clientEvents.push_back(std::move(event));
		}
		for (auto& event : listening->Poll()) {
			if (const auto* accepted = std::get_if<Accepted>(&event)) {
				server = accepted->connection;
			}
			if (const auto* message = std::get_if<Received>(&event)) {
				std::istringstream stamp(Text(message->payload));
				int sequence = 0;
				long long sentAt = 0;
				if (stamp >> sequence >> sentAt) {
					arrivals.push_back({message->lane, sequence, now - milliseconds(sentAt)});
				}
			}
			serverEvents.push_back(std::move(event));
		}
	}

	void SendStamped(const Lane lane, const int sequence) {
		conditioned->Send(client, lane, Bytes(std::to_string(sequence) + " " + std::to_string(now.count())));
	}

	milliseconds now{0};
	std::unique_ptr<NetworkConditioner> conditioned;
	std::unique_ptr<Transport> listening;
	ConnectionId client{};
	std::optional<ConnectionId> server;
	std::vector<TransportEvent> clientEvents;
	std::vector<TransportEvent> serverEvents;
	std::vector<Arrival> arrivals;
};

constexpr ConditionerSettings kBadNetwork{.lag = milliseconds(100), .jitter = milliseconds(20), .lossPercent = 10.0F};
constexpr int kMessagesPerLane = 1000;

// Sends one message on each lane every 10 ms, then waits long enough for everything still held to arrive.
std::vector<Arrival> RunLossyClientToServer(const std::uint64_t seed) {
	ConditionedLink link(kBadNetwork, seed);
	for (int sequence = 0; sequence < kMessagesPerLane; ++sequence) {
		link.SendStamped(Lane::Reliable, sequence);
		link.SendStamped(Lane::Unreliable, sequence);
		for (int i = 0; i < 10; ++i) {
			link.Step();
		}
	}
	for (int i = 0; i < 1000; ++i) {
		link.Step();
	}
	return link.arrivals;
}

std::vector<Arrival> OnLane(const std::vector<Arrival>& arrivals, const Lane lane) {
	std::vector<Arrival> found;
	std::ranges::copy_if(arrivals, std::back_inserter(found), [&](const Arrival& a) { return a.lane == lane; });
	return found;
}

TEST(NetworkConditioner, ASeededLossyRunRepeatsExactly) {
	const auto first = RunLossyClientToServer(1234);
	const auto second = RunLossyClientToServer(1234);

	EXPECT_EQ(first, second);
	EXPECT_NE(first, RunLossyClientToServer(99));
}

TEST(NetworkConditioner, LosesAboutTheSetShareOfUnreliableMessages) {
	const auto unreliable = OnLane(RunLossyClientToServer(1234), Lane::Unreliable);

	const double lostPercent = 100.0 * (kMessagesPerLane - static_cast<int>(unreliable.size())) / kMessagesPerLane;
	EXPECT_NEAR(lostPercent, 10.0, 3.0);
}

TEST(NetworkConditioner, DelaysByAboutTheLagWithinTheJitter) {
	const auto arrivals = RunLossyClientToServer(1234);

	double total = 0.0;
	for (const auto& arrival : arrivals) {
		// 100 ms ± 20 ms, plus up to the 1 ms between polls; the reliable lane waits behind earlier messages, but no
		// later than the latest of them.
		EXPECT_GE(arrival.delay, milliseconds(80));
		EXPECT_LE(arrival.delay, milliseconds(121));
		total += static_cast<double>(arrival.delay.count());
	}
	EXPECT_NEAR(total / static_cast<double>(arrivals.size()), 100.0, 5.0);
}

TEST(NetworkConditioner, TheUnreliableLaneReorders) {
	const auto unreliable = OnLane(RunLossyClientToServer(1234), Lane::Unreliable);

	EXPECT_FALSE(std::ranges::is_sorted(unreliable, {}, &Arrival::sequence));
}

TEST(NetworkConditioner, TheReliableLaneLosesNothingAndKeepsOrder) {
	const auto reliable = OnLane(RunLossyClientToServer(1234), Lane::Reliable);

	ASSERT_EQ(reliable.size(), static_cast<std::size_t>(kMessagesPerLane));
	for (int sequence = 0; sequence < kMessagesPerLane; ++sequence) {
		EXPECT_EQ(reliable[sequence].sequence, sequence);
	}
}

TEST(NetworkConditioner, DelaysWhatThisEndReceivesToo) {
	ConditionedLink link({.lag = milliseconds(50)}, 7);
	link.listening->Send(*link.server, Lane::Reliable, Bytes("Welcome"));

	for (int i = 0; i < 49; ++i) {
		link.Step();
	}
	EXPECT_TRUE(std::ranges::none_of(link.clientEvents, [](const auto& e) { return std::holds_alternative<Received>(e); }));
	link.Step();
	link.Step();
	EXPECT_TRUE(std::ranges::any_of(link.clientEvents, [](const auto& e) { return std::holds_alternative<Received>(e); }));
}

TEST(NetworkConditioner, AReasonSentJustBeforeADisconnectArrivesFirst) {
	ConditionedLink link({.lag = milliseconds(100), .jitter = milliseconds(20)}, 7);

	link.conditioned->Send(link.client, Lane::Reliable, Bytes("leaving: quit"));
	link.conditioned->Disconnect(link.client, "quit");
	for (int i = 0; i < 200; ++i) {
		link.Step();
	}

	ASSERT_EQ(link.serverEvents.size(), 2U);
	ASSERT_TRUE(std::holds_alternative<Received>(link.serverEvents[0]));
	EXPECT_EQ(Text(std::get<Received>(link.serverEvents[0]).payload), "leaving: quit");
	ASSERT_TRUE(std::holds_alternative<Disconnected>(link.serverEvents[1]));
	EXPECT_EQ(std::get<Disconnected>(link.serverEvents[1]).reason, "quit");
}

} // namespace
} // namespace trillek::netcode
