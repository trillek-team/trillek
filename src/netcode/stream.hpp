#pragma once

#include <cstddef>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>

#include "netcode/netcode_module.hpp"

// Stream Replication's values as both ends treat them: a Stream component travels as its own delta when it has the
// stream_delta trait (StreamDelta), as a List Delta when it has the stream_list trait (StreamList), and whole through
// the encoding seam otherwise.
namespace trillek::netcode {

// What the Server holds of one Stream component value it last sent a Client.
struct StreamHeld {
	// The value's bytes for one with its own delta, which needs the old value to compare against, and its encoding for
	// one sent whole.
	std::vector<std::byte> bytes;
	// A copy of a list as last sent, and each of its entries' encoding, in the same order: an unchanged list is told
	// apart by comparing entries, and an unchanged entry keeps its encoding, so a send costs what changed, not the
	// list's size, in encoding.
	std::shared_ptr<const void> list;
	std::vector<std::string> encoded;
};

// Stream Replication's Baseline for one Client: what it was last sent of each entity's Stream components, by name.
// It advances on every send, since the reliable lane delivers everything sent.
using StreamBaseline = std::map<NetworkId, std::map<std::string, StreamHeld>>;

// What to send a Client of the Stream component `component` whose value is at `current`, given what it holds of it
// (none for nothing, which sends the full value), or none when it already has it. `held` becomes what the Client
// holds once this arrives.
[[nodiscard]] std::optional<std::string> EncodeStreamChange(
	const flecs::world& world, flecs::id_t component, const void* current, std::optional<StreamHeld>& held
);

// Applies what EncodeStreamChange wrote for `component`, or one piece of it SplitStreamChange cut, to the value at
// `value`, which must already be a constructed `component`. An error for text that doesn't decode; the value may then
// be partly written.
std::expected<void, std::string>
ApplyStreamChange(const flecs::world& world, flecs::id_t component, void* value, const std::string& encoded);

// One piece SplitStreamChange cut: its text, and at most how many bytes it takes as a message writes it, when known.
struct StreamPiece {
	std::string text;
	std::optional<std::size_t> size;
};

// Splits what EncodeStreamChange wrote for `component` into pieces that, applied in order, do the same, each no
// larger than `largest` bytes as a message writes it. Only a List Delta splits, at entry boundaries, its removals
// first, and only its pieces know their size; any other change comes back whole, as does a piece holding one entry
// larger than `largest` alone.
[[nodiscard]] std::vector<StreamPiece>
SplitStreamChange(const flecs::world& world, flecs::id_t component, const std::string& encoded, std::size_t largest);

} // namespace trillek::netcode
