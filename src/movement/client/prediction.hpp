#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <span>

#include <flecs.h>
#include <glm/glm.hpp>

#include "movement/input_command.hpp"

// Prediction and Reconciliation of the Client's own Avatar (ADR 0005). The Client moves its Avatar on its own Input
// Commands at once, keeps what it predicted for each, and when a Snapshot message says which command the Server last
// applied, compares the Server's state after it with the prediction for it. On a Misprediction it takes the Server's
// position and velocity and replays the commands since, stepping only its own character. Only position and velocity
// are reconciled: ViewAngles and the facing come from the Client's own commands and the Server's copies are for other
// Clients. The simulation takes the reconciled state at once; the Visual Offset eases the view across.
namespace trillek::movement {

// Prediction's tuning, a Client-local singleton.
struct PredictionConfig {
	// How many Ticks of predictions are kept: 64 is about a second at 60 Hz. An acknowledgement older than that takes
	// the Server's state without a replay.
	std::uint32_t historySize{64};
	// The farthest, in meters, the Server's position after a command may be from the prediction for it before it is a
	// Misprediction.
	float tolerance{0.01F};
	// The Visual Offset halves every this many seconds.
	float offsetHalfLife{0.1F};
	// A Visual Offset longer than this, in meters, is dropped, so the view jumps rather than drifting across the room.
	float snapDistance{1.0F};
};

// What the Client predicted for one of its Ticks: the Input Command it sent for it, and where the Tick left the own
// Avatar. Only the position is compared: a velocity the Server disagrees with shows up as a position one a Tick later.
struct PredictedTick {
	std::uint64_t tick{0};
	InputCommand command;
	glm::vec3 position{0.0F};
};

// Client-local, on the own Avatar: the recent predictions, oldest first, at most PredictionConfig::historySize. A
// new connection's Avatar starts with an empty one, so it resets with the command numbering.
struct PredictionHistory {
	std::deque<PredictedTick> ticks;
	// The Server Tick of the Snapshot send last compared, so each send is compared once.
	std::optional<std::uint64_t> comparedServerTick;
};

// Client-local, on the own Avatar: how many Mispredictions it has had, for tests and the REST API.
struct PredictionStats {
	std::uint64_t mispredictions{0};
};

// The Visual Offset: Presentation only, on an entity the Client draws away from where it simulates it. Its
// WorldTransform and its descendants' are moved by `offset` (meters, world space) each Frame, after
// TransformPropagation and before rendering, and the offset decays by PredictionConfig::offsetHalfLife. Its
// Transform, which the simulation and gameplay read, never moves. Reconciliation adds the jump it makes, so the view
// eases from the old prediction to the new, and so does Interpolation when a remote entity goes back from
// Extrapolation onto the states received (netcode/client/interpolation.hpp). Both add it through AddVisualOffset.
struct VisualOffset {
	glm::vec3 offset{0.0F};
};

// Adds `jump`, how far `entity` just moved in the simulation, to its Visual Offset, so the view eases across it rather
// than jumping. An offset past PredictionConfig::snapDistance is dropped and the view jumps. An entity without a
// VisualOffset jumps.
void AddVisualOffset(flecs::entity entity, glm::vec3 jump);

// Client Module: Prediction of the own Avatar (the entity tagged OwnAvatar, given PredictionHistory, PredictionStats
// and VisualOffset by avatar::MakeOwnAvatar).
// - Its ReconcileOwnAvatar system runs on the Tick as it starts, straight after ApplyReceivedReplication, and
//   compares a newly applied send's state for the own Avatar with the prediction for the command the send says the
//   Server applied last. A Misprediction restores the Server's state and replays the history's later commands.
// - Its RecordPrediction system runs on the Tick after the character's step and notes where it left the Avatar, for
//   the command RecordPredictedCommand noted as the Tick started.
// - Its ApplyVisualOffset system runs per Frame and is Presentation.
// Imports MovementModule and NetcodeClientModule.
class PredictionModule {
public:
	explicit PredictionModule(flecs::world& world);
};

// Notes the Input Command the own Avatar applies in Client Tick `tick`, as it is sent, so its prediction can be
// compared with the Server's once acknowledged.
void RecordPredictedCommand(flecs::entity avatar, std::uint64_t tick, const InputCommand& command);

// The narrow replay: sets the own Avatar's character to `position` and `velocity` and steps that character alone once
// per command, each as a Tick of ApplyMoveIntent and the Framework's PhysicsStep would, without stepping the world or
// moving the Tick counter. Its Transform and CharacterState take the result. The Avatar needs a character, a Transform
// and MoveSpeeds. Call it outside a deferred context: from an immediate system with deferral suspended, or outside
// progress().
void ReplayOwnAvatar(
	flecs::entity avatar, glm::vec3 position, glm::vec3 velocity, std::span<const InputCommand> commands
);

} // namespace trillek::movement
