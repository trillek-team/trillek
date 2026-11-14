#pragma once

#include <map>
#include <vector>

#include <flecs.h>

#include "netcode/messages.hpp"
#include "netcode/netcode_module.hpp"

// Snapshot Replication's state as both ends hold it: each replicated entity's Snapshot components, encoded. The
// Server keeps one per send in each Client's ring; the Client rebuilds the same one from each Delta Update it
// receives, so a later Delta Update against it lands on exactly what the Server compared against.
namespace trillek::netcode {

// Each replicated entity's Snapshot components, encoded, ordered by component name. An entity with none is still
// held, so leaving the map means it was destroyed.
using EntityStates = std::map<NetworkId, std::vector<ComponentState>>;

// `entity`'s values of `components` (the world's Snapshot components), encoded, for those it has.
[[nodiscard]] std::vector<ComponentState> CaptureEntity(
	const flecs::world& world, flecs::entity entity, const std::vector<ReplicatedComponent>& components
);

// The Delta Update that turns `baseline` into `current`: entities created, components added or changed (compared as
// bytes), components removed and entities destroyed. An entity with nothing to say is left out.
[[nodiscard]] std::vector<EntityState> ComputeDelta(const EntityStates& current, const EntityStates& baseline);

// `baseline` with the Delta Update `delta` applied: what the Server's state was when it computed it.
[[nodiscard]] EntityStates ApplyDelta(EntityStates baseline, const std::vector<EntityState>& delta);

} // namespace trillek::netcode
