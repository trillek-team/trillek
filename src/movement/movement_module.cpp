#include "movement/movement_module.hpp"

#include <cmath>

#include <glm/gtc/constants.hpp>
#include <nlohmann/json.hpp>

#include "engine/engine.hpp"
#include "movement/input_command.hpp"
#include "netcode/commands.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::movement {

namespace {

using json = nlohmann::json;

constexpr float kMaxPitch = glm::radians(89.0F);

void RegisterLevelLoaders(const flecs::world& world) {
	engine::level::RegisterComponentLoader(world, "move_intent", [](const flecs::entity e, const json& j) {
		MoveIntent intent{};
		intent.axes = engine::core::JVec2(j, "axes", intent.axes);
		e.set<MoveIntent>(intent);
	});
	engine::level::RegisterComponentLoader(world, "view_angles", [](const flecs::entity e, const json& j) {
		ViewAngles angles{};
		angles.yaw = j.value("yaw", angles.yaw);
		angles.pitch = j.value("pitch", angles.pitch);
		e.set<ViewAngles>(angles);
	});
	engine::level::RegisterComponentLoader(world, "avatar_velocity", [](const flecs::entity e, const json&) {
		e.set<AvatarVelocity>({});
	});
	engine::level::RegisterComponentLoader(world, "move_speeds", [](const flecs::entity e, const json& j) {
		MoveSpeeds speeds{};
		speeds.forward = j.value("forward", speeds.forward);
		speeds.backward = j.value("backward", speeds.backward);
		speeds.strafe = j.value("strafe", speeds.strafe);
		speeds.jump = j.value("jump", speeds.jump);
		e.set<MoveSpeeds>(speeds);
	});
}

// The angle `t` of the way from `from` to `to`, in radians, turning the short way round.
float BlendAngle(const float from, const float to, const float t) {
	constexpr float pi = glm::pi<float>();
	float turn = std::fmod(to - from + pi, glm::two_pi<float>());
	if (turn < 0.0F) {
		turn += glm::two_pi<float>();
	}
	return from + (turn - pi) * t;
}

// Interpolation's blends: an Avatar facing either side of yaw ±π turns through it rather than spinning the long way.
engine::spatial::Transform
BlendTransform(const engine::spatial::Transform& from, const engine::spatial::Transform& to, const float t) {
	return {
		.position = glm::mix(from.position, to.position, t),
		.rotation =
			{BlendAngle(from.rotation.x, to.rotation.x, t),
			 BlendAngle(from.rotation.y, to.rotation.y, t),
			 BlendAngle(from.rotation.z, to.rotation.z, t)},
		.scale = glm::mix(from.scale, to.scale, t),
	};
}

ViewAngles BlendViewAngles(const ViewAngles& from, const ViewAngles& to, const float t) {
	return ClampViewAngles({.yaw = BlendAngle(from.yaw, to.yaw, t), .pitch = glm::mix(from.pitch, to.pitch, t)});
}

} // namespace

glm::vec3 MoveVelocity(const MoveIntent& intent, const ViewAngles angles, const MoveSpeeds& speeds) {
	glm::vec2 axes = intent.axes;
	if (glm::length(axes) > 1.0F) {
		axes = glm::normalize(axes);
	}
	const float lx = axes.x * speeds.strafe;
	const float lz = -axes.y * (axes.y >= 0.0F ? speeds.forward : speeds.backward);
	const float c = std::cos(angles.yaw);
	const float s = std::sin(angles.yaw);
	// Flying, the forward part tilts with pitch: positive pitch looks up.
	const float level = intent.fly ? std::cos(angles.pitch) : 1.0F;
	const float rise =
		intent.fly ? -lz * std::sin(angles.pitch) + glm::clamp(intent.rise, -1.0F, 1.0F) * speeds.strafe : 0.0F;
	return {lx * c + lz * level * s, rise, -lx * s + lz * level * c};
}

engine::physics::CharacterMove
CharacterMoveFor(const MoveIntent& intent, const ViewAngles angles, const MoveSpeeds& speeds) {
	return {
		.velocity = MoveVelocity(intent, angles, speeds),
		.jump_speed = intent.jump && !intent.fly ? speeds.jump : 0.0F,
	};
}

void SetFlying(const flecs::entity avatar, const bool fly) {
	// Always set, never removed: a deferred set on a component the entity already has is written in place at once,
	// while adding or removing one waits for a merge the physics step doesn't ask for, a Tick late, and a Tick that a
	// replay, which isn't deferred, would not lose.
	const glm::vec3 acceleration =
		fly ? glm::vec3{0.0F} : avatar.world().get<engine::physics::PhysicsWorldConfig>().gravity;
	const auto* gravity = avatar.try_get<engine::physics::Gravity>();
	if (gravity == nullptr || gravity->acceleration != acceleration) {
		avatar.set<engine::physics::Gravity>({.acceleration = acceleration});
	}
}

ViewAngles ClampViewAngles(const ViewAngles angles) {
	constexpr float pi = glm::pi<float>();
	constexpr float twoPi = glm::two_pi<float>();
	float yaw = std::fmod(angles.yaw + pi, twoPi);
	if (yaw < 0.0F) {
		yaw += twoPi;
	}
	return {.yaw = yaw - pi, .pitch = glm::clamp(angles.pitch, -kMaxPitch, kMaxPitch)};
}

MovementModule::MovementModule(flecs::world& world) {
	// First: the fixed step and physics Modules name the scene types without importing their Module.
	world.import<engine::scene::SceneManagementModule>();
	world.import<engine::fixed_step::FixedStepModule>();
	world.import<engine::core::CoreModule>();
	world.import<engine::spatial::SpatialModule>();
	world.import<engine::physics::PhysicsModule>();
	world.import<netcode::NetcodeModule>();
	world.module<MovementModule>();

	world.component<MoveIntent>()
		.member("axes", &MoveIntent::axes)
		.member("fly", &MoveIntent::fly)
		.member("rise", &MoveIntent::rise)
		.member("jump", &MoveIntent::jump);
	world.component<ViewAngles>().member("yaw", &ViewAngles::yaw).member("pitch", &ViewAngles::pitch);
	world.component<AvatarVelocity>().member("velocity", &AvatarVelocity::velocity);
	world.component<MoveSpeeds>()
		.member("forward", &MoveSpeeds::forward)
		.member("backward", &MoveSpeeds::backward)
		.member("strafe", &MoveSpeeds::strafe)
		.member("jump", &MoveSpeeds::jump);

	// Where an Avatar is and where its Player looks change continuously, so both travel by Snapshot Replication.
	// Transform is the Framework's component, marked here because the Avatar's is the one that replicates. A level
	// entity's only travels if it moves away from where the level put it.
	netcode::MarkReplicated<engine::spatial::Transform, netcode::Snapshot>(world);
	netcode::MarkReplicated<ViewAngles, netcode::Snapshot>(world);
	netcode::MarkReplicated<AvatarVelocity, netcode::Snapshot>(world);
	// A Client shows another Avatar moving and looking smoothly between the Server's 30 Hz sends. AvatarVelocity takes
	// the latest: Extrapolation carries the position on by it.
	netcode::MarkInterpolated<engine::spatial::Transform, BlendTransform>(world);
	netcode::MarkInterpolated<ViewAngles, BlendViewAngles>(world);
	// And both are where a Player comes back to: a Player Record keeps them.
	netcode::MarkPlayerState<engine::spatial::Transform>(world);
	netcode::MarkPlayerState<ViewAngles>(world);

	world.component<InputCommand>()
		.member("axes", &InputCommand::axes)
		.member("yaw", &InputCommand::yaw)
		.member("pitch", &InputCommand::pitch)
		.member("fly", &InputCommand::fly)
		.member("rise", &InputCommand::rise)
		.member("jump", &InputCommand::jump);
	netcode::RegisterCommand<InputCommand>(world, "input", netcode::CommandKind::Input);

	// A no-op in a world without the Framework's LevelModule, so tests need no level setup.
	RegisterLevelLoaders(world);

	world.system<const MoveIntent, ViewAngles, const MoveSpeeds, engine::spatial::Transform>("ApplyMoveIntent")
		.kind(flecs::PreUpdate)
		.write<engine::physics::CharacterMove>()
		.write<engine::physics::Gravity>()
		.each([](const flecs::entity e,
				 const MoveIntent& intent,
				 ViewAngles& angles,
				 const MoveSpeeds& speeds,
				 engine::spatial::Transform& transform) {
			angles = ClampViewAngles(angles);
			SetFlying(e, intent.fly);
			e.set<engine::physics::CharacterMove>(CharacterMoveFor(intent, angles, speeds));
			transform.rotation.y = angles.yaw;
		})
		.add<engine::ecs::FixedStep>();
}

} // namespace trillek::movement
