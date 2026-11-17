#include "netcode/netcode_module.hpp"

#include <algorithm>

#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"

namespace trillek::netcode {

NetcodeModule::NetcodeModule(flecs::world& world) {
	world.module<NetcodeModule>();

	world.component<NetworkId>().member("value", &NetworkId::value);
	// Exclusive: a component travels one way.
	world.component<Replicated>().add(flecs::Exclusive);
	world.component<Snapshot>();
	world.component<Stream>();
	world.component<PlayerState>();
	world.component<Interpolated>();
	world.component<StreamDelta>();
	world.component<StreamList>();
	RegisterByteBuffer(world);

	world.component<CommandConfig>()
		.member("redundancy", &CommandConfig::redundancy)
		.member("queueCapacity", &CommandConfig::queueCapacity);
	world.set<CommandConfig>({});
	world.component<CommandRegistry>();
	world.set<CommandRegistry>({});
	RegisterCommand<Pause>(world, "pause", CommandKind::Action);
	RegisterCommand<Resume>(world, "resume", CommandKind::Action);
}

namespace {

std::vector<ReplicatedComponent> FindComponents(const flecs::world& world, const flecs::id_t with) {
	std::vector<ReplicatedComponent> components;
	world.query_builder().with(with).build().each([&](const flecs::entity component) {
		components.push_back({.id = component.id(), .name = WireName(component)});
	});
	std::ranges::sort(components, {}, &ReplicatedComponent::name);
	return components;
}

} // namespace

std::string WireName(const flecs::entity component) { return std::string(component.path(".", "").c_str()); }

std::vector<ReplicatedComponent> FindReplicatedComponents(const flecs::world& world, const flecs::id_t mode) {
	return FindComponents(world, world.pair(world.component<Replicated>().id(), mode));
}

std::vector<ReplicatedComponent> FindPlayerStateComponents(const flecs::world& world) {
	return FindComponents(world, world.component<PlayerState>().id());
}

} // namespace trillek::netcode
