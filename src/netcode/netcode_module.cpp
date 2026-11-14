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

std::vector<ReplicatedComponent> FindReplicatedComponents(const flecs::world& world, const flecs::id_t mode) {
	std::vector<ReplicatedComponent> components;
	world.query_builder().with<Replicated>(mode).build().each([&](const flecs::entity component) {
		components.push_back({.id = component.id(), .name = std::string(component.path(".", "").c_str())});
	});
	std::ranges::sort(components, {}, &ReplicatedComponent::name);
	return components;
}

} // namespace trillek::netcode
