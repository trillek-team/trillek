#include "netcode/client/interpolation.hpp"

#include <algorithm>
#include <cstring>
#include <optional>

#include "engine/engine.hpp"
#include "movement/client/prediction.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/playback_clock.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::netcode {

namespace {

using engine::spatial::Transform;

const std::vector<std::byte>* FindValue(const InterpolationSample& sample, const flecs::id_t component) {
	const auto found = std::ranges::find(sample.values, component, &ComponentBytes::component);
	return found == sample.values.end() ? nullptr : &found->value;
}

std::optional<Transform> TransformIn(const flecs::world& world, const InterpolationSample& sample) {
	const auto* value = FindValue(sample, world.component<Transform>().id());
	if (value == nullptr || value->size() != sizeof(Transform)) {
		return std::nullopt;
	}
	Transform transform;
	std::memcpy(&transform, value->data(), sizeof(Transform));
	return transform;
}

// Two consecutive states farther apart than the teleport distance are shown as a jump.
bool IsTeleport(const flecs::world& world, const InterpolationSample& from, const InterpolationSample& to) {
	const auto a = TransformIn(world, from);
	const auto b = TransformIn(world, to);
	return a && b && glm::distance(a->position, b->position) > world.get<InterpolationConfig>().teleportDistance;
}

// Writes `value` onto `entity`'s `component`, unless it already holds it. Every replicated Transform is interpolated, a
// Structure's too, and marking an unchanged one modified each Frame makes the Framework revisit all of its children.
void WriteBytes(const flecs::entity entity, const flecs::id_t component, const std::vector<std::byte>& value) {
	const void* current = entity.try_get(component);
	if (current != nullptr && std::memcmp(current, value.data(), value.size()) == 0) {
		return;
	}
	std::memcpy(entity.ensure(component), value.data(), value.size());
	entity.modified(component);
}

// Writes `sample`'s values onto `entity` as they are.
void WriteSample(const flecs::entity entity, const InterpolationSample& sample) {
	for (const auto& [component, value] : sample.values) {
		WriteBytes(entity, component, value);
	}
}

// Writes the values `t` of the way from `from` to `to` onto `entity`. A component `to` lacks holds `from`'s value.
void WriteBlend(
	const flecs::entity entity, const InterpolationSample& from, const InterpolationSample& to, const float t
) {
	const flecs::world world = entity.world();
	for (const auto& [component, value] : from.values) {
		const auto* next = FindValue(to, component);
		const auto* trait = world.entity(component).try_get<Interpolated>();
		// Equal states aren't blended: rounding could make the result differ from them each Frame.
		if (next == nullptr || *next == value || trait == nullptr || trait->blend == nullptr) {
			WriteBytes(entity, component, value);
			continue;
		}
		trait->blend(value.data(), next->data(), t, entity.ensure(component));
		entity.modified(component);
	}
}

// Writes `newest` onto `entity` with its position carried on `seconds` by the entity's AvatarVelocity.
void WriteExtrapolated(const flecs::entity entity, const InterpolationSample& newest, const float seconds) {
	WriteSample(entity, newest);
	const auto* velocity = entity.try_get<movement::AvatarVelocity>();
	if (velocity == nullptr || velocity->velocity == glm::vec3{0.0F} || !entity.has<Transform>()) {
		return;
	}
	entity.get_mut<Transform>().position += velocity->velocity * seconds;
	entity.modified<Transform>();
}

// Shows `entity` as of Server Tick `tick`, from its buffer.
void Show(const flecs::entity entity, InterpolationBuffer& buffer, const double tick, const double tickRate) {
	auto& samples = buffer.samples;
	if (samples.empty()) {
		return;
	}
	// The states the clock has passed are no longer needed, but the one it last passed is.
	while (samples.size() >= 2 && static_cast<double>(samples[1].serverTick) <= tick) {
		samples.pop_front();
	}
	const flecs::world world = entity.world();
	const InterpolationSample& from = samples.front();

	if (tick <= static_cast<double>(from.serverTick)) {
		WriteSample(entity, from);
		buffer.shown = Shown::Received;
		return;
	}
	if (samples.size() >= 2) {
		const InterpolationSample& to = samples[1];
		const std::optional<glm::vec3> before =
			entity.has<Transform>() ? std::optional(entity.get<Transform>().position) : std::nullopt;
		const bool teleport = IsTeleport(world, from, to);
		if (teleport) {
			WriteSample(entity, from);
		}
		else {
			const double span = static_cast<double>(to.serverTick - from.serverTick);
			WriteBlend(entity, from, to, static_cast<float>((tick - static_cast<double>(from.serverTick)) / span));
		}
		// Back from Extrapolation onto the states received: the view eases across the jump, unless it's a teleport.
		if (buffer.shown == Shown::Extrapolated && before && !teleport && entity.has<Transform>()) {
			movement::AddVisualOffset(entity, *before - entity.get<Transform>().position);
		}
		buffer.shown = Shown::Received;
		return;
	}

	const float seconds = static_cast<float>((tick - static_cast<double>(from.serverTick)) / tickRate);
	if (seconds <= world.get<InterpolationConfig>().extrapolationLimit) {
		WriteExtrapolated(entity, from, seconds);
		buffer.shown = Shown::Extrapolated;
		return;
	}
	// Stale data should look stale: the snap back is instant, so it drops any Visual Offset still easing in too.
	WriteSample(entity, from);
	if (auto* visual = entity.try_get_mut<movement::VisualOffset>()) {
		visual->offset = glm::vec3{0.0F};
	}
	buffer.shown = Shown::SnappedBack;
}

} // namespace

InterpolationModule::InterpolationModule(flecs::world& world) {
	world.import<NetcodeClientModule>();
	world.import<movement::PredictionModule>();
	world.module<InterpolationModule>();

	world.component<InterpolationConfig>()
		.member("delaySnapshots", &InterpolationConfig::delaySnapshots)
		.member("snapshotIntervalTicks", &InterpolationConfig::snapshotIntervalTicks)
		.member("maxDrift", &InterpolationConfig::maxDrift)
		.member("teleportDistance", &InterpolationConfig::teleportDistance)
		.member("extrapolationLimit", &InterpolationConfig::extrapolationLimit);
	world.component<PlaybackClock>().member("started", &PlaybackClock::started).member("tick", &PlaybackClock::tick);
	world.component<Shown>()
		.constant("Received", Shown::Received)
		.constant("Extrapolated", Shown::Extrapolated)
		.constant("SnappedBack", Shown::SnappedBack);
	world.component<InterpolationBuffer>().member("shown", &InterpolationBuffer::shown);
	world.set<InterpolationConfig>({});
	world.set<PlaybackClock>({});

	// Per Frame, before TransformPropagation (PreStore). Pausable: a paused session's remote entities hold still
	// rather than running out of states and snapping back.
	world.system<InterpolationBuffer>("InterpolateRemoteEntities")
		.kind(flecs::PostUpdate)
		.run([](flecs::iter& it) {
			const flecs::world world = it.world();
			const auto& history = world.get<SnapshotHistory>();
			if (!history.newestServerTick) {
				while (it.next()) {
				}
				return;
			}
			const auto& config = world.get<InterpolationConfig>();
			const double tickRate = world.get<engine::fixed_step::FixedStepConfig>().tick_rate;
			const double interval = config.snapshotIntervalTicks;
			const double target =
				static_cast<double>(*history.newestServerTick) - static_cast<double>(config.delaySnapshots) * interval;
			auto& clock = world.get_mut<PlaybackClock>();
			clock.tick = AdvancePlaybackClock(
				clock.started ? std::optional(clock.tick) : std::nullopt,
				target,
				it.delta_time() * tickRate,
				config.maxDrift,
				static_cast<double>(history.capacity) * interval
			);
			clock.started = true;
			while (it.next()) {
				auto buffers = it.field<InterpolationBuffer>(0);
				for (const auto i : it) {
					Show(it.entity(i), buffers[i], clock.tick, tickRate);
				}
			}
		})
		.add<engine::ecs::Pausable>();
}

std::vector<ComponentState> BufferInterpolatedState(
	flecs::world& world,
	const flecs::entity entity,
	const std::uint64_t serverTick,
	const std::vector<ComponentState>& components
) {
	if (!world.has<PlaybackClock>()) {
		return components;
	}
	const auto& replicated = world.get<ReplicatedEntities>().components;
	InterpolationSample sample{.serverTick = serverTick, .values = {}};
	std::vector<ComponentState> others;
	for (const auto& state : components) {
		const auto component = replicated.find(state.component);
		const flecs::entity type = component == replicated.end() ? flecs::entity{} : world.entity(component->second);
		if (!type || !type.has<Interpolated>()) {
			others.push_back(state);
			continue;
		}
		const auto* info = type.try_get<flecs::Component>();
		std::vector<std::byte> value(info->size);
		// Constructed from the entity's current value, so a value that fails to decode is caught here, not shown.
		if (const void* current = entity.try_get(type.id()); current != nullptr) {
			std::memcpy(value.data(), current, value.size());
		}
		if (const auto decoded = DecodeValue(world, type.id(), value.data(), state.value); !decoded) {
			engine::ecs::Log(world).warn("[Interpolation] {}", decoded.error());
			continue;
		}
		sample.values.push_back({.component = type.id(), .value = std::move(value)});
	}
	if (sample.values.empty()) {
		return others;
	}
	auto& buffer = entity.ensure<InterpolationBuffer>();
	buffer.samples.push_back(std::move(sample));
	// However far behind the clock falls, a buffer never holds more than the sends the Client keeps.
	while (buffer.samples.size() > world.get<SnapshotHistory>().capacity) {
		buffer.samples.pop_front();
	}
	entity.modified<InterpolationBuffer>();
	return others;
}

} // namespace trillek::netcode
