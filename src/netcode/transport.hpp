#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// The transport seam: what the netcode needs from whatever moves bytes, and nothing a web transport (WebRTC data
// channels, WebTransport) couldn't also offer. Nothing past it names a GameNetworkingSockets type, handle or flag.
namespace trillek::netcode {

// Trillek's own name for a connection, as one end sees it. Ids are unique across every transport in the process, so a
// Server polling a list of transports can tell their connections apart without remapping. 0 is never issued.
enum class ConnectionId : std::uint32_t {};

// The two ways a message can travel. A transport may carry them however it likes, as long as it keeps these promises.
enum class Lane : std::uint8_t {
	// Every message arrives, once, in the order it was sent on this lane.
	Reliable,
	// A message arrives once or not at all, and possibly out of order.
	Unreliable,
};

// This end's Connect() reached its peer. Messages can flow from here on.
struct Connected {
	ConnectionId connection;
};

// A peer reached this end. Messages can flow from here on.
struct Accepted {
	ConnectionId connection;
};

// The peer closed the connection, or it was lost. Nothing more arrives on it, and its id is never reused. A connection
// this end closes with Disconnect() ends at once, without this event.
struct Disconnected {
	ConnectionId connection;
	std::string reason;
};

// One whole message, exactly as it was sent.
struct Received {
	ConnectionId connection;
	Lane lane;
	std::vector<std::byte> payload;
};

using TransportEvent = std::variant<Connected, Accepted, Disconnected, Received>;

// One end of a transport: the connections it opened or accepted, and the messages on them. Single-threaded: every
// call comes from the thread that drives Poll().
class Transport {
public:
	virtual ~Transport() = default;

	// Starts a connection to `address`, which the transport interprets. On success the id is live at once for Send()
	// and Disconnect(), and Connected (or Disconnected, if the peer can't be reached) follows from a later Poll().
	// The error says why the address can't be tried at all.
	virtual std::expected<ConnectionId, std::string> Connect(std::string_view address) = 0;

	// Queues a whole message to the peer. A message to a closed or unknown connection is dropped. A message must be no
	// larger than its lane's largest: LargestReliableMessage() or LargestUnreliableMessage(). Any number may be sent at
	// once, such as a whole world to a joining Client. A transport that can't queue a reliable one ends the connection,
	// with Disconnected at both ends, rather than leave it out.
	virtual void Send(ConnectionId connection, Lane lane, std::span<const std::byte> payload) = 0;

	// Closes a connection, telling the peer why. The peer sees Disconnected with this reason.
	virtual void Disconnect(ConnectionId connection, std::string_view reason) = 0;

	// The largest unreliable message, in bytes, this transport sends without splitting it. Snapshot messages fit to
	// it, because a web transport's datagrams can't be split.
	[[nodiscard]] virtual std::size_t LargestUnreliableMessage() const = 0;

	// The largest reliable message, in bytes, this transport carries. Stream messages are split under it, so no
	// transport has to carry a send of any size.
	[[nodiscard]] virtual std::size_t LargestReliableMessage() const = 0;

	// Everything that happened since the last Poll(), in the order it happened. The caller drives this once per
	// Frame; a transport does no work of its own between polls that the caller can see.
	virtual std::vector<TransportEvent> Poll() = 0;
};

// Two ends joined to each other in one process, such as the Integrated Server's loopback. The connecting end's
// Connect() reaches the listening end whatever the address, since it has only the one peer; the listening end only
// accepts.
struct TransportPair {
	std::unique_ptr<Transport> connecting;
	std::unique_ptr<Transport> listening;
};

// Issues the next process-wide connection id, for the adapters behind the seam.
ConnectionId NextConnectionId();

} // namespace trillek::netcode
