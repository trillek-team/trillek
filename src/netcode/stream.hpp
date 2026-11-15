#pragma once

#include <cstddef>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>

#include "netcode/netcode_module.hpp"

// Stream Replication's values as both ends treat them: a Stream component travels as its own delta when it has the
// stream_delta trait (StreamDelta), and whole through the encoding seam otherwise.
namespace trillek::netcode {

// What the Server holds of one Stream component value it last sent a Client: the value's bytes for one with its own
// delta, which needs the old value to compare against, and its encoding for one sent whole.
using StreamHeld = std::vector<std::byte>;

// Stream Replication's Baseline for one Client: what it was last sent of each entity's Stream components, by name.
// It advances on every send, since the reliable lane delivers everything sent.
using StreamBaseline = std::map<NetworkId, std::map<std::string, StreamHeld>>;

// What to send a Client of the Stream component `component` whose value is at `current`, given what it holds of it
// (none for nothing, which sends the full value), or none when it already has it. `held` becomes what the Client
// holds once this arrives.
[[nodiscard]] std::optional<std::string> EncodeStreamChange(
	const flecs::world& world, flecs::id_t component, const void* current, std::optional<StreamHeld>& held
);

// Applies what EncodeStreamChange wrote for `component` to the value at `value`, which must already be a constructed
// `component`. An error for text that doesn't decode; the value may then be partly written.
std::expected<void, std::string>
ApplyStreamChange(const flecs::world& world, flecs::id_t component, void* value, const std::string& encoded);

} // namespace trillek::netcode
