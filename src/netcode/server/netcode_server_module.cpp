#include "netcode/server/netcode_server_module.hpp"

#include <vector>

#include "engine/engine.hpp"
#include "netcode/commands.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/replication.hpp"

namespace trillek::netcode {

namespace {

void Apply(const flecs::entity avatar, const StampedCommand& command) {
	if (const auto applied = DispatchCommand(avatar, command); !applied) {
		engine::ecs::WorldLog(avatar.world()).warn("[Commands] Dropping a Command: {}", applied.error());
	}
}

// Every Player's Avatar with its queue. Collected first, since a handler may change an Avatar's table.
std::vector<flecs::entity> Players(const flecs::world& world) {
	std::vector<flecs::entity> players;
	world.query_builder<PlayerCommands>().build().each([&](const flecs::entity avatar, PlayerCommands&) {
		players.push_back(avatar);
	});
	return players;
}

} // namespace

NetcodeServerModule::NetcodeServerModule(flecs::world& world) {
	world.import<NetcodeModule>();
	world.module<NetcodeServerModule>();

	world.component<JoinConfig>().member("maxPlayers", &JoinConfig::maxPlayers);
	world.set<JoinConfig>({});
	world.component<ReplicationConfig>()
		.member("sendIntervalTicks", &ReplicationConfig::sendIntervalTicks)
		.member("ringSize", &ReplicationConfig::ringSize)
		.member("fullSyncIntervalTicks", &ReplicationConfig::fullSyncIntervalTicks)
		.member("streamMessageCap", &ReplicationConfig::streamMessageCap);
	world.set<ReplicationConfig>({});
	world.component<PlayerCommands>();
	world.component<ReplicationRef>();

	// The world pauses from the next Frame: a Frame's Ticks have already been counted out when this runs.
	// Pause and Resume only reach a Server nobody else plays on.
	world.component<OpenToOutside>();
	HandleCommand<Pause>(world, [](const flecs::entity avatar, const Pause&) {
		if (!avatar.world().has<OpenToOutside>()) {
			avatar.world().add<engine::scene::Paused>();
		}
	});
	HandleCommand<Resume>(world, [](const flecs::entity avatar, const Resume&) {
		if (!avatar.world().has<OpenToOutside>()) {
			avatar.world().remove<engine::scene::Paused>();
		}
	});

	// Immediate, so a handler's writes are in place before the systems behind it in the Tick read them.
	world.system("ApplyPlayerCommands")
		.kind(flecs::OnLoad)
		.immediate()
		.run([](flecs::iter& it) {
			while (it.next()) {
			}
			const flecs::world world = it.world();
			for (const flecs::entity avatar : Players(world)) {
				auto& queue = avatar.get_mut<PlayerCommands>().queue;
				for (const auto& action : queue.TakeDueActions()) {
					Apply(avatar, action);
				}
				if (const auto input = queue.NextInput()) {
					Apply(avatar, *input);
				}
			}
		})
		.add<engine::ecs::FixedStep>();
}

void ApplyDueActions(flecs::world& world) {
	for (const flecs::entity avatar : Players(world)) {
		for (const auto& action : avatar.get_mut<PlayerCommands>().queue.TakeDueActions()) {
			Apply(avatar, action);
		}
	}
}

} // namespace trillek::netcode
