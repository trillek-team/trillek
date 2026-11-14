#include "netcode/transport.hpp"

#include <atomic>

namespace trillek::netcode {

ConnectionId NextConnectionId() {
	// Atomic so transports on different threads (a Server and a test, say) never share an id.
	static std::atomic<std::uint32_t> next{1};
	return ConnectionId{next.fetch_add(1)};
}

} // namespace trillek::netcode
