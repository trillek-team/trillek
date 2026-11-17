#pragma once

#include <cstddef>

#include "netcode/transport.hpp"

namespace trillek::netcode {

// About what a UDP datagram carries after its headers, so code tested on the in-memory transport fits a real one.
inline constexpr std::size_t kInMemoryLargestUnreliableMessage = 1200;

// What GameNetworkingSockets carries, so a Stream send the in-memory transport takes would fit a real one too.
inline constexpr std::size_t kInMemoryLargestReliableMessage = 512 * 1024;

// Two ends joined by two queues, one each way, for tests. No threads and no clock: whatever one end sends, the other
// sees on its next Poll(), and nothing is ever lost or reordered. Wrap it in a NetworkConditioner for a worse network.
// One connection at a time; after a disconnect the connecting end can connect again, under new ids.
TransportPair MakeInMemoryPair(std::size_t largestUnreliableMessage = kInMemoryLargestUnreliableMessage);

} // namespace trillek::netcode
