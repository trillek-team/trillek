#pragma once

#include <expected>
#include <string>

#include "netcode/transport.hpp"

// GameNetworkingSockets behind the seam. Its headers stay in gns_transport.cpp, the one file that includes them.
namespace trillek::netcode {

// The Integrated Server's loopback: GNS's socket pair, two ends in one process joined by GNS's own messaging and lanes
// (but no network and no encryption). Each connect opens a fresh pair. GNS runs its own thread, so a message shows up
// a poll or two after it's sent rather than on the very next one. The error says why GNS couldn't start.
std::expected<TransportPair, std::string> MakeGnsSocketPair();

} // namespace trillek::netcode
