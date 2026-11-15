#include "movement/client/prediction.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "engine/engine.hpp"
// A backend, so never exported through engine/engine.hpp (CODING_STANDARDS.md): the Framework's replay restores a
// character through the JoltBackend singleton.
#include "engine/physics/jolt/jolt_backend.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::movement {

namespace {

using engine::spatial::Transform;
using engine::spatial::WorldTransform;

// Puts the character at `position` with `velocity`, as the Server had it, ready to step from there.
void RestoreCharacter(const flecs::entity avatar, const glm::vec3 position, const glm::vec3 velocity) {
	auto& backend = avatar.world().get_mut<engine::physics::JoltBackend>();
	const flecs::entity_t id = avatar.id();
	backend.SetCharacterPosition(id, position);
	backend.SetCharacterVelocity(id, velocity);
	// Single-threaded and before PhysicsStep in the Tick, so the step's temp allocator is free.
	backend.RefreshCharacterContacts(id);
	// Written back as a step would, so CharacterTeleport doesn't take the restore for a teleport.
	avatar.get_mut<Transform>().position = position;
	backend.SetCharacterWrittenPosition(id, position);
	if (auto* state = avatar.try_get_mut<engine::physics::CharacterState>()) {
		state->velocity = velocity;
	}
}

// One Tick of `command` for the character alone: ApplyMoveIntent's velocity, then the Framework's single step.
void StepCommand(const flecs::entity avatar, const InputCommand& command) {
	const ViewAngles angles = ClampViewAngles({.yaw = command.yaw, .pitch = command.pitch});
	avatar.set<engine::physics::CharacterMove>(
		{MoveVelocity(MoveIntent{.axes = command.axes}, angles.yaw, avatar.get<MoveSpeeds>())}
	);
	engine::physics::StepCharacterTick(avatar);
}

// The Server's state for the own Avatar after the command it last applied.
struct AcknowledgedState {
	std::uint64_t command;
	glm::vec3 position;
	glm::vec3 velocity;
};

// What the newest Snapshot send says of the own Avatar, if it is a send not yet compared and says it.
std::optional<AcknowledgedState> TakeNewState(const flecs::world& world, const flecs::entity avatar) {
	auto& history = avatar.get_mut<PredictionHistory>();
	const auto& snapshots = world.get<netcode::SnapshotHistory>();
	if (!snapshots.newestServerTick || history.comparedServerTick == snapshots.newestServerTick) {
		return std::nullopt;
	}
	history.comparedServerTick = snapshots.newestServerTick;
	const auto* id = avatar.try_get<netcode::NetworkId>();
	if (!snapshots.lastInputCommand || id == nullptr) {
		return std::nullopt;
	}
	const auto served = snapshots.applied.find(*id);
	if (served == snapshots.applied.end()) {
		return std::nullopt;
	}
	const auto transform = netcode::ReadReplicatedState<Transform>(world, served->second);
	if (!transform) {
		return std::nullopt;
	}
	const auto velocity = netcode::ReadReplicatedState<AvatarVelocity>(world, served->second);
	return AcknowledgedState{
		.command = *snapshots.lastInputCommand,
		.position = transform->position,
		.velocity = velocity.value_or(AvatarVelocity{}).velocity,
	};
}

// Reconciles the own Avatar against the newest Snapshot send, if it is one not yet compared.
void Reconcile(const flecs::world& world, const flecs::entity avatar, const std::uint64_t currentTick) {
	const auto server = TakeNewState(world, avatar);
	if (!server) {
		return;
	}
	const auto& config = world.get<PredictionConfig>();
	auto& ticks = avatar.get_mut<PredictionHistory>().ticks;
	const auto predicted = std::ranges::find(ticks, server->command, &PredictedTick::tick);
	if (predicted != ticks.end() && glm::distance(predicted->position, server->position) <= config.tolerance) {
		return;
	}

	++avatar.get_mut<PredictionStats>().mispredictions;
	const glm::vec3 before = avatar.get<Transform>().position;
	RestoreCharacter(avatar, server->position, server->velocity);
	// An acknowledgement older than the history takes the Server's state as it is. Otherwise every later command
	// already applied here is replayed, and its prediction rewritten.
	if (predicted != ticks.end()) {
		for (auto replayed = std::next(predicted); replayed != ticks.end() && replayed->tick < currentTick; ++replayed) {
			StepCommand(avatar, replayed->command);
			replayed->position = avatar.get<Transform>().position;
		}
	}

	AddVisualOffset(avatar, before - avatar.get<Transform>().position);
}

// Moves `entity`'s WorldTransform, and its descendants', by `offset`.
void ShiftDrawn(const flecs::entity entity, const glm::vec3 offset) {
	if (auto* drawn = entity.try_get_mut<WorldTransform>()) {
		drawn->position += offset;
		drawn->matrix[3] += glm::vec4(offset, 0.0F);
	}
	entity.children([offset](const flecs::entity child) { ShiftDrawn(child, offset); });
}

} // namespace

PredictionModule::PredictionModule(flecs::world& world) {
	world.import<MovementModule>();
	// First, so ApplyReceivedReplication registers ahead of ReconcileOwnAvatar and runs before it in the Tick.
	world.import<netcode::NetcodeClientModule>();
	world.module<PredictionModule>();

	world.component<PredictionConfig>()
		.member("historySize", &PredictionConfig::historySize)
		.member("tolerance", &PredictionConfig::tolerance)
		.member("offsetHalfLife", &PredictionConfig::offsetHalfLife)
		.member("snapDistance", &PredictionConfig::snapDistance);
	world.set<PredictionConfig>({});
	world.component<PredictionHistory>();
	world.component<PredictionStats>().member("mispredictions", &PredictionStats::mispredictions);
	world.component<VisualOffset>().member("offset", &VisualOffset::offset);

	// Immediate, with deferral suspended: the replay steps the character and reads back where it went at once.
	world.system<const PredictionHistory>("ReconcileOwnAvatar")
		.kind(flecs::OnLoad)
		.with<OwnAvatar>()
		.immediate()
		.run([](flecs::iter& it) {
			std::vector<flecs::entity> avatars;
			while (it.next()) {
				for (const auto i : it) {
					avatars.push_back(it.entity(i));
				}
			}
			flecs::world world = it.world();
			const std::uint64_t tick = world.get<engine::fixed_step::FixedStepState>().tick;
			const bool deferred = world.is_deferred();
			if (deferred) {
				world.defer_suspend();
			}
			for (const flecs::entity avatar : avatars) {
				Reconcile(world, avatar, tick);
			}
			if (deferred) {
				world.defer_resume();
			}
		})
		.add<engine::ecs::FixedStep>();

	// After CharacterSyncFromBackend (PostUpdate, registered with the physics Module before this one), so it reads
	// where this Tick's step left the Avatar.
	world.system<PredictionHistory, const Transform>("RecordPrediction")
		.kind(flecs::PostUpdate)
		.with<OwnAvatar>()
		.each([](flecs::iter& it, size_t, PredictionHistory& history, const Transform& transform) {
			const std::uint64_t tick = it.world().get<engine::fixed_step::FixedStepState>().tick;
			if (!history.ticks.empty() && history.ticks.back().tick == tick) {
				history.ticks.back().position = transform.position;
			}
		})
		.add<engine::ecs::FixedStep>();

	// After TransformPropagation (PreStore, registered with the spatial Module before this one) and before rendering
	// (OnStore). Pausable like TransformPropagation: while it doesn't recompute WorldTransform, nothing may shift it
	// again.
	world.system<VisualOffset>("ApplyVisualOffset")
		.kind(flecs::PreStore)
		.each([](flecs::iter& it, const size_t i, VisualOffset& visual) {
			const float halfLife = it.world().get<PredictionConfig>().offsetHalfLife;
			visual.offset *= halfLife > 0.0F ? std::exp2(-it.delta_time() / halfLife) : 0.0F;
			if (glm::length(visual.offset) < 1e-4F) {
				visual.offset = glm::vec3{0.0F};
				return;
			}
			ShiftDrawn(it.entity(i), visual.offset);
		})
		.add<engine::ecs::Pausable>();
}

void AddVisualOffset(const flecs::entity entity, const glm::vec3 jump) {
	auto* visual = entity.try_get_mut<VisualOffset>();
	if (visual == nullptr) {
		return;
	}
	visual->offset += jump;
	if (glm::length(visual->offset) > entity.world().get<PredictionConfig>().snapDistance) {
		visual->offset = glm::vec3{0.0F};
	}
}

void RecordPredictedCommand(const flecs::entity avatar, const std::uint64_t tick, const InputCommand& command) {
	auto* history = avatar.try_get_mut<PredictionHistory>();
	if (history == nullptr) {
		return;
	}
	history->ticks.push_back({.tick = tick, .command = command, .position = {}});
	const std::size_t capacity = avatar.world().get<PredictionConfig>().historySize;
	while (history->ticks.size() > capacity) {
		history->ticks.pop_front();
	}
}

void ReplayOwnAvatar(
	const flecs::entity avatar,
	const glm::vec3 position,
	const glm::vec3 velocity,
	const std::span<const InputCommand> commands
) {
	RestoreCharacter(avatar, position, velocity);
	for (const auto& command : commands) {
		StepCommand(avatar, command);
	}
}

} // namespace trillek::movement
