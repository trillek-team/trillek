// The transport contract suite: what every transport behind the seam promises, proven the same way for each. A new
// transport is trusted once it joins the list at the bottom.

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <ostream>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "netcode/gns_transport.hpp"
#include "netcode/in_memory_transport.hpp"
#include "netcode/server/replication.hpp"
#include "netcode/transport.hpp"

namespace trillek::netcode {
namespace {

struct TransportKind {
	std::string name;
	std::function<TransportPair()> makePair;
	// What the connecting end connects to. The pairs ignore it.
	std::function<std::string()> address;
	// How long a transport may take to deliver: the in-memory one delivers on the next poll, GNS on its own thread.
	int pollAttempts;
	std::chrono::milliseconds betweenPolls;
};

// The port the newest GNS UDP pair listens on.
std::uint16_t g_udpPort = 0;

// GNS over UDP on localhost. Each pair listens on a random port, and tries another if that one is taken, so pairs open
// at once never meet, in this process or in the others ctest runs beside it.
TransportPair MakeGnsUdpPair() {
	// Above the Games' ports and below the ones systems hand out themselves.
	std::uniform_int_distribution<int> ports(28000, 32000);
	std::random_device random;
	std::expected<std::unique_ptr<Transport>, std::string> listening;
	for (int attempt = 0; attempt < 10 && (attempt == 0 || !listening); ++attempt) {
		g_udpPort = static_cast<std::uint16_t>(ports(random));
		listening = MakeGnsListener(g_udpPort);
	}
	EXPECT_TRUE(listening.has_value()) << listening.error();
	auto connecting = MakeGnsClient();
	EXPECT_TRUE(connecting.has_value()) << connecting.error();
	if (!listening || !connecting) {
		return {};
	}
	return {.connecting = std::move(*connecting), .listening = std::move(*listening)};
}

// So a failing test names the transport rather than dumping its bytes.
void PrintTo(const TransportKind& kind, std::ostream* out) {
	*out << kind.name;
}

std::vector<std::byte> Bytes(const std::string_view text) {
	const auto* first = reinterpret_cast<const std::byte*>(text.data());
	return {first, first + text.size()};
}

std::string Text(const std::vector<std::byte>& bytes) {
	return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

class TransportContract : public testing::TestWithParam<TransportKind> {
protected:
	void SetUp() override {
		pair = GetParam().makePair();
		ASSERT_NE(pair.connecting, nullptr);
		ASSERT_NE(pair.listening, nullptr);
	}

	// Polls both ends, keeping their events, until `done` holds or the transport has had its time.
	bool PollUntil(const std::function<bool()>& done) {
		for (int attempt = 0; attempt < GetParam().pollAttempts; ++attempt) {
			for (auto& event : pair.connecting->Poll()) {
				connectingEvents.push_back(std::move(event));
			}
			for (auto& event : pair.listening->Poll()) {
				listeningEvents.push_back(std::move(event));
			}
			if (done()) {
				return true;
			}
			std::this_thread::sleep_for(GetParam().betweenPolls);
		}
		return done();
	}

	template <typename Event>
	static std::vector<Event> Only(const std::vector<TransportEvent>& events) {
		std::vector<Event> found;
		for (const auto& event : events) {
			if (const auto* match = std::get_if<Event>(&event)) {
				found.push_back(*match);
			}
		}
		return found;
	}

	// Connects and waits until both ends have seen it, returning each end's id for the connection.
	std::pair<ConnectionId, ConnectionId> Join() {
		const auto connecting = pair.connecting->Connect(GetParam().address());
		EXPECT_TRUE(connecting.has_value());
		EXPECT_TRUE(PollUntil([&] {
			return !Only<Connected>(connectingEvents).empty() && !Only<Accepted>(listeningEvents).empty();
		}));
		connectingEvents.clear();
		const auto accepted = Only<Accepted>(listeningEvents);
		listeningEvents.clear();
		return {*connecting, accepted.empty() ? ConnectionId{} : accepted.front().connection};
	}

	TransportPair pair;
	std::vector<TransportEvent> connectingEvents;
	std::vector<TransportEvent> listeningEvents;
};

TEST_P(TransportContract, ConnectingIsSeenAsConnectedAtOneEndAndAcceptedAtTheOther) {
	const auto connecting = pair.connecting->Connect(GetParam().address());
	ASSERT_TRUE(connecting.has_value());

	ASSERT_TRUE(PollUntil([&] { return !Only<Accepted>(listeningEvents).empty(); }));
	ASSERT_TRUE(PollUntil([&] { return !Only<Connected>(connectingEvents).empty(); }));
	EXPECT_EQ(Only<Connected>(connectingEvents).front().connection, *connecting);
	EXPECT_EQ(Only<Accepted>(listeningEvents).size(), 1U);
}

TEST_P(TransportContract, BothLanesDeliverWholeMessagesBothWays) {
	const auto [client, server] = Join();

	pair.connecting->Send(client, Lane::Reliable, Bytes("EnterFocus"));
	pair.connecting->Send(client, Lane::Unreliable, Bytes("InputCommand 42"));
	pair.listening->Send(server, Lane::Reliable, Bytes("Welcome"));
	pair.listening->Send(server, Lane::Unreliable, Bytes("Snapshot 7"));

	ASSERT_TRUE(PollUntil([&] {
		return Only<Received>(listeningEvents).size() == 2 && Only<Received>(connectingEvents).size() == 2;
	}));
	for (const auto& message : Only<Received>(listeningEvents)) {
		EXPECT_EQ(message.connection, server);
		EXPECT_EQ(Text(message.payload), message.lane == Lane::Reliable ? "EnterFocus" : "InputCommand 42");
	}
	for (const auto& message : Only<Received>(connectingEvents)) {
		EXPECT_EQ(message.connection, client);
		EXPECT_EQ(Text(message.payload), message.lane == Lane::Reliable ? "Welcome" : "Snapshot 7");
	}
}

TEST_P(TransportContract, TheReliableLaneKeepsOrder) {
	const auto [client, server] = Join();
	constexpr int kMessages = 200;

	for (int i = 0; i < kMessages; ++i) {
		pair.connecting->Send(client, Lane::Reliable, Bytes("keystroke " + std::to_string(i)));
	}

	ASSERT_TRUE(PollUntil([&] { return Only<Received>(listeningEvents).size() == kMessages; }));
	const auto received = Only<Received>(listeningEvents);
	for (int i = 0; i < kMessages; ++i) {
		EXPECT_EQ(received[i].lane, Lane::Reliable);
		EXPECT_EQ(Text(received[i].payload), "keystroke " + std::to_string(i));
	}
}

TEST_P(TransportContract, TheLargestUnreliableMessageArrivesWhole) {
	const auto [client, server] = Join();
	const std::size_t largest = pair.connecting->LargestUnreliableMessage();
	// A Snapshot needs room to be useful; 1,000 bytes is about what a UDP datagram carries after its headers.
	ASSERT_GE(largest, 1000U);

	std::vector<std::byte> message(largest);
	for (std::size_t i = 0; i < message.size(); ++i) {
		message[i] = static_cast<std::byte>(i % 251);
	}
	pair.connecting->Send(client, Lane::Unreliable, message);

	ASSERT_TRUE(PollUntil([&] { return !Only<Received>(listeningEvents).empty(); }));
	const auto received = Only<Received>(listeningEvents).front();
	EXPECT_EQ(received.lane, Lane::Unreliable);
	EXPECT_EQ(received.payload, message);
}

TEST_P(TransportContract, TheLargestReliableMessageArrivesWholeAndTheStreamCapFitsUnderIt) {
	const auto [client, server] = Join();
	const std::size_t largest = pair.listening->LargestReliableMessage();
	// The Server splits every Stream send under its cap, which must be one the transport carries whole.
	EXPECT_LE(ReplicationConfig{}.streamMessageCap, largest);

	std::vector<std::byte> message(largest);
	for (std::size_t i = 0; i < message.size(); ++i) {
		message[i] = static_cast<std::byte>(i % 251);
	}
	pair.listening->Send(server, Lane::Reliable, message);

	ASSERT_TRUE(PollUntil([&] { return !Only<Received>(connectingEvents).empty(); }));
	const auto received = Only<Received>(connectingEvents).front();
	EXPECT_EQ(received.lane, Lane::Reliable);
	EXPECT_EQ(received.payload, message);
}

TEST_P(TransportContract, AReliableBurstOfAWholeWorldArrivesWholeAndInOrder) {
	const auto [client, server] = Join();
	// As the Server sends a joining Client its world: every Stream message in one go, far more than a transport puts on
	// the wire at once, before the Client polls.
	constexpr std::size_t kMessages = 24;
	const std::size_t size = ReplicationConfig{}.streamMessageCap;

	for (std::size_t i = 0; i < kMessages; ++i) {
		pair.listening->Send(server, Lane::Reliable, std::vector<std::byte>(size, static_cast<std::byte>(i)));
	}

	// A real network takes seconds over this much, so it has its time again whenever more arrives.
	std::size_t arrived = 0;
	const auto moreArrived = [&] { return Only<Received>(connectingEvents).size() > arrived; };
	while (arrived < kMessages && PollUntil(moreArrived)) {
		arrived = Only<Received>(connectingEvents).size();
	}
	const auto received = Only<Received>(connectingEvents);
	ASSERT_EQ(received.size(), kMessages);
	for (std::size_t i = 0; i < kMessages; ++i) {
		EXPECT_EQ(received[i].payload, std::vector<std::byte>(size, static_cast<std::byte>(i))) << "message " << i;
	}
}

TEST_P(TransportContract, ThePeerSeesADisconnectWithItsReason) {
	const auto [client, server] = Join();

	pair.listening->Disconnect(server, "server full");

	ASSERT_TRUE(PollUntil([&] { return !Only<Disconnected>(connectingEvents).empty(); }));
	const auto disconnected = Only<Disconnected>(connectingEvents).front();
	EXPECT_EQ(disconnected.connection, client);
	EXPECT_EQ(disconnected.reason, "server full");
	EXPECT_TRUE(Only<Disconnected>(listeningEvents).empty());
}

TEST_P(TransportContract, AReliableMessageSentJustBeforeADisconnectArrivesAheadOfIt) {
	const auto [client, server] = Join();

	// As the Server refuses a Client: a Reject, and the close straight after.
	pair.listening->Send(server, Lane::Reliable, Bytes("Reject: server full"));
	pair.listening->Disconnect(server, "server full");

	ASSERT_TRUE(PollUntil([&] { return !Only<Disconnected>(connectingEvents).empty(); }));
	ASSERT_EQ(connectingEvents.size(), 2U);
	const auto* reject = std::get_if<Received>(&connectingEvents.front());
	ASSERT_NE(reject, nullptr) << "the Reject arrives first";
	EXPECT_EQ(Text(reject->payload), "Reject: server full");
	EXPECT_TRUE(std::holds_alternative<Disconnected>(connectingEvents.back()));
}

TEST_P(TransportContract, NothingArrivesAfterADisconnect) {
	const auto [client, server] = Join();

	pair.connecting->Disconnect(client, "quit");
	pair.connecting->Send(client, Lane::Reliable, Bytes("too late"));

	ASSERT_TRUE(PollUntil([&] { return !Only<Disconnected>(listeningEvents).empty(); }));
	EXPECT_EQ(Only<Disconnected>(listeningEvents).front().connection, server);
	EXPECT_TRUE(Only<Received>(listeningEvents).empty());
}

TEST_P(TransportContract, ConnectionIdsAreUniqueAcrossTransports) {
	const auto [client, server] = Join();
	TransportPair other = GetParam().makePair();

	const auto otherClient = other.connecting->Connect(GetParam().address());

	ASSERT_TRUE(otherClient.has_value());
	EXPECT_NE(client, server);
	EXPECT_NE(*otherClient, client);
	EXPECT_NE(*otherClient, server);
}

TEST_P(TransportContract, TheListeningEndOnlyAccepts) {
	EXPECT_FALSE(pair.listening->Connect(GetParam().address()).has_value());
}

// Only GNS over UDP has a queue to fill: the other two hand a message straight to the peer.
TEST(GnsUdpTransport, AConnectionThatCannotQueueAReliableMessageEndsAtBothEnds) {
	TransportPair pair = MakeGnsUdpPair();
	ASSERT_NE(pair.connecting, nullptr);
	ASSERT_NE(pair.listening, nullptr);
	ASSERT_TRUE(pair.connecting->Connect("localhost:" + std::to_string(g_udpPort)).has_value());

	ConnectionId server{};
	std::string serverReason;
	std::string clientReason;
	const auto pollUntil = [&](const std::function<bool()>& done) {
		for (int attempt = 0; attempt < 5000 && !done(); ++attempt) {
			for (const auto& event : pair.listening->Poll()) {
				if (const auto* accepted = std::get_if<Accepted>(&event)) {
					server = accepted->connection;
				}
				if (const auto* gone = std::get_if<Disconnected>(&event)) {
					serverReason = gone->reason;
				}
			}
			for (const auto& event : pair.connecting->Poll()) {
				if (const auto* gone = std::get_if<Disconnected>(&event)) {
					clientReason = gone->reason;
				}
			}
			std::this_thread::sleep_for(std::chrono::milliseconds{1});
		}
		return done();
	};
	ASSERT_TRUE(pollUntil([&] { return server != ConnectionId{}; }));

	// 100 MB, more than the transport queues on one connection.
	const std::vector<std::byte> message(pair.listening->LargestReliableMessage());
	for (int i = 0; i < 200; ++i) {
		pair.listening->Send(server, Lane::Reliable, message);
	}

	EXPECT_TRUE(pollUntil([&] { return !serverReason.empty() && !clientReason.empty(); }));
	EXPECT_EQ(serverReason, "too much was waiting to be sent");
	EXPECT_EQ(clientReason, serverReason);
}

INSTANTIATE_TEST_SUITE_P(
	Transports,
	TransportContract,
	testing::Values(
		TransportKind{
			.name = "InMemory",
			.makePair = [] { return MakeInMemoryPair(); },
			.address = [] { return std::string("loopback"); },
			.pollAttempts = 2,
			.betweenPolls = std::chrono::milliseconds{0}
		},
		TransportKind{
			.name = "GnsSocketPair",
			.makePair =
				[] {
					auto pair = MakeGnsSocketPair();
					EXPECT_TRUE(pair.has_value()) << pair.error();
					return pair ? std::move(*pair) : TransportPair{};
				},
			.address = [] { return std::string("loopback"); },
			.pollAttempts = 2000,
			.betweenPolls = std::chrono::milliseconds{1}
		},
		TransportKind{
			.name = "GnsUdp",
			.makePair = MakeGnsUdpPair,
			// The newest pair is the test's own.
			.address = [] { return "localhost:" + std::to_string(g_udpPort); },
			.pollAttempts = 5000,
			.betweenPolls = std::chrono::milliseconds{1}
		}
	),
	[](const testing::TestParamInfo<TransportKind>& info) { return info.param.name; }
);

} // namespace
} // namespace trillek::netcode
