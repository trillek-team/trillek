#include "netcode/in_memory_transport.hpp"

#include <array>
#include <cassert>
#include <utility>

namespace trillek::netcode {
namespace {

enum End : std::size_t { kConnecting = 0, kListening = 1 };

constexpr End PeerOf(const End end) { return end == kConnecting ? kListening : kConnecting; }

// What both ends share: the queue into each end, and the one connection between them, as each end names it.
struct Link {
	std::size_t largestUnreliableMessage;
	std::array<std::vector<TransportEvent>, 2> inbox;
	std::array<ConnectionId, 2> ids{};
	bool open = false;
};

class InMemoryEnd final : public Transport {
public:
	InMemoryEnd(std::shared_ptr<Link> link, const End end) : link(std::move(link)), end(end) {}

	~InMemoryEnd() override {
		if (link->open) {
			Disconnect(link->ids[end], "transport closed");
		}
	}

	InMemoryEnd(const InMemoryEnd&) = delete;
	InMemoryEnd& operator=(const InMemoryEnd&) = delete;

	std::expected<ConnectionId, std::string> Connect(std::string_view /*address*/) override {
		if (end == kListening) {
			return std::unexpected("the listening end of a pair only accepts");
		}
		if (link->open) {
			return std::unexpected("already connected");
		}
		link->ids = {NextConnectionId(), NextConnectionId()};
		link->open = true;
		link->inbox[kConnecting].emplace_back(Connected{link->ids[kConnecting]});
		link->inbox[kListening].emplace_back(Accepted{link->ids[kListening]});
		return link->ids[kConnecting];
	}

	void Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) override {
		assert(
			payload.size()
			<= (lane == Lane::Reliable ? kInMemoryLargestReliableMessage : link->largestUnreliableMessage)
		);
		if (!IsOpen(connection)) {
			return;
		}
		const End peer = PeerOf(end);
		link->inbox[peer].emplace_back(
				Received{link->ids[peer], lane, std::vector<std::byte>(payload.begin(), payload.end())});
	}

	void Disconnect(const ConnectionId connection, const std::string_view reason) override {
		if (!IsOpen(connection)) {
			return;
		}
		link->open = false;
		// This end closed it, so nothing more about it reaches this end. What it already sent still reaches the peer,
		// ahead of the disconnect.
		link->inbox[end].clear();
		const End peer = PeerOf(end);
		link->inbox[peer].emplace_back(Disconnected{link->ids[peer], std::string(reason)});
	}

	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return link->largestUnreliableMessage; }
	[[nodiscard]] std::size_t LargestReliableMessage() const override { return kInMemoryLargestReliableMessage; }

	std::vector<TransportEvent> Poll() override { return std::exchange(link->inbox[end], {}); }

private:
	[[nodiscard]] bool IsOpen(const ConnectionId connection) const {
		return link->open && connection == link->ids[end];
	}

	std::shared_ptr<Link> link;
	End end;
};

} // namespace

TransportPair MakeInMemoryPair(const std::size_t largestUnreliableMessage) {
	auto link = std::make_shared<Link>(Link{.largestUnreliableMessage = largestUnreliableMessage});
	return {.connecting = std::make_unique<InMemoryEnd>(link, kConnecting),
			.listening = std::make_unique<InMemoryEnd>(link, kListening)};
}

} // namespace trillek::netcode
