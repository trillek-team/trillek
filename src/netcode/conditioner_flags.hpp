#pragma once

#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "netcode/network_conditioner.hpp"

namespace trillek::netcode {

// Reads `--net-lag <ms> --net-jitter <ms> --net-loss <%>` from a Game's command line, in any order, each optional.
// Arguments that aren't one of these are left for the Game's other flags. Lag and jitter are whole milliseconds, at
// least 0; loss is a percentage from 0 to 100. The error names the flag and its bad value.
std::expected<ConditionerSettings, std::string> ParseConditionerFlags(std::span<const std::string_view> arguments);

} // namespace trillek::netcode
