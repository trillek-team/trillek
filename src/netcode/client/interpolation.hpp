#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include <flecs.h>

#include "netcode/messages.hpp"

// Interpolation and Extrapolation of remote entities (ADR 0005's remote-entity rules), Presentation only. A Client
// never simulates a remote entity: it shows it, a Snapshot delay behind the Server, by blending the states it received
// for its interpolated components (the interpolated trait, netcode_module.hpp) at the Playback Clock's time
// (playback_clock.hpp). Its other Snapshot components take each state as it arrives.
namespace trillek::netcode {

// Interpolation's tuning, a Client-local singleton. Configuration.
struct InterpolationConfig {
	// How far the Playback Clock trails the newest Snapshot send received, in Snapshot intervals. It absorbs jitter
	// and lost sends, which are counted in sends: at 2 a single lost send starves Interpolation.
	float delaySnapshots{3.0F};
	// The Server's Snapshot interval in Ticks, as its ReplicationConfig::sendIntervalTicks says: 3 intervals of 2 Ticks
	// is 100 ms at 60 Hz. The Client isn't told it, so the two are kept in step by hand.
	std::uint32_t snapshotIntervalTicks{2};
	// The most the Playback Clock runs fast or slow to close on its target, as a fraction of the Tick rate.
	float maxDrift{0.05F};
	// Two consecutive states of an entity farther apart than this, in meters, are a teleport: shown as a jump, never a
	// slide.
	float teleportDistance{2.0F};
	// How long, in seconds, an entity's position is carried on from its newest state by its AvatarVelocity once the
	// Playback Clock passes that state. Past it the entity snaps back to the newest state.
	float extrapolationLimit{0.25F};
};

// One interpolated component's value, as the bytes of its type.
struct ComponentBytes {
	flecs::id_t component{0};
	std::vector<std::byte> value;
};

// One received state of an entity's interpolated components.
struct InterpolationSample {
	std::uint64_t serverTick{0};
	std::vector<ComponentBytes> values;
};

// What the last Frame showed of a remote entity.
enum class Shown {
	// A state it received, or a blend of two.
	Received,
	// Its newest state, its position carried on by its AvatarVelocity.
	Extrapolated,
	// Its newest state, once Extrapolation passed its limit.
	SnappedBack,
};

// Client-local, on a remote entity with an interpolated component: the states received for it, oldest first, from
// the one the Playback Clock last passed.
struct InterpolationBuffer {
	std::deque<InterpolationSample> samples;
	Shown shown{Shown::Received};
};

// Client Module: shows remote entities by Interpolation. Its InterpolateRemoteEntities system runs per Frame, before
// TransformPropagation, and is Presentation:
// - It advances the Playback Clock toward the newest Snapshot send received minus InterpolationConfig's delay.
// - It writes each remote entity's interpolated components at the clock's time: held at its first state until a
//   second arrives, blended between the two states either side, and jumping, not sliding, between two states farther
//   apart than the teleport distance.
// - Past its newest state, the entity's position is carried on by its AvatarVelocity, its other interpolated values
//   held, for up to the Extrapolation limit, then it snaps back to that state at once. When states arrive again, the
//   jump back from where Extrapolation carried it goes through its Visual Offset (movement/client/prediction.hpp).
// Imports NetcodeClientModule and PredictionModule.
class InterpolationModule {
public:
	explicit InterpolationModule(flecs::world& world);
};

// Takes the interpolated components of `components`, `entity`'s state as of the send of Server Tick `serverTick`,
// into its InterpolationBuffer, and returns the others, which are written as they arrive. In a world without
// InterpolationModule it takes none. `entity` is a remote entity: never the own Avatar.
[[nodiscard]] std::vector<ComponentState> BufferInterpolatedState(
	flecs::world& world, flecs::entity entity, std::uint64_t serverTick, const std::vector<ComponentState>& components
);

} // namespace trillek::netcode
