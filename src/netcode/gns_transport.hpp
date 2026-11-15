#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>

#include "netcode/transport.hpp"

// GameNetworkingSockets behind the seam. Its headers stay in gns_transport.cpp, the one file that includes them.
namespace trillek::netcode {

// The Integrated Server's loopback: GNS's socket pair, two ends in one process joined by GNS's own messaging and lanes
// (but no network and no encryption). Each connect opens a fresh pair. GNS runs its own thread, so a message shows up
// a poll or two after it's sent rather than on the very next one. The error says why GNS couldn't start.
std::expected<TransportPair, std::string> MakeGnsSocketPair();

// GNS over UDP, the end a Server opens to outside connections: it listens on `port` on every local interface and
// accepts any number of connections, never opening one. Connections are encrypted but unauthenticated. The error says
// why it can't listen, such as the port being taken.
std::expected<std::unique_ptr<Transport>, std::string> MakeGnsListener(std::uint16_t port);

// GNS over UDP, the end a Client joins a Server from. Connect() takes a numeric IP address with its port
// (`192.168.1.20:27800`, `[::1]:27800`), or `localhost:<port>`.
std::expected<std::unique_ptr<Transport>, std::string> MakeGnsClient();

} // namespace trillek::netcode
