#pragma once

#include <functional>

#include <flecs.h>

#include "building/cell.hpp"
#include "building/placing.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::building {

// The anchor of the Vidstand PlaceTerminal puts on its Root Part: the Cell above the Root Part's.
inline constexpr Cell kTerminalAnchor{0, 1, 0};

// Builds a working terminal through Commands, as a Player does: `client`'s own Avatar places a Root Part at `root`,
// then a Vidstand on its top. `step(frames)` advances the harness (a fixture passes `[this](int n) { Step(n); }`).
// Returns the new Structure's Network Id. The Avatar must be within reach of `root`.
[[nodiscard]] netcode::NetworkId PlaceTerminal(
	netcode::HarnessClient& client,
	const PlaceRoot& root,
	const std::function<void(int)>& step
);

// The Device entity `kind` ("screen", "keyboard" or "computer") of the Vidstand PlaceTerminal built on the Structure
// `structure` in `world`, or a null entity.
[[nodiscard]] flecs::entity TerminalDevice(const flecs::world& world, netcode::NetworkId structure, const char* kind);

} // namespace trillek::building
