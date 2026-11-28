#include "start_screen/client/session_runner.hpp"

#include <format>
#include <string_view>
#include <utility>

#include "engine/engine.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::start_screen {

namespace {

// `lead` then `detail` as one sentence, whether or not `detail` ends in a period already.
std::string Sentence(const std::string_view lead, std::string_view detail) {
	if (detail.ends_with('.')) {
		detail.remove_suffix(1);
	}
	return std::format("{}: {}.", lead, detail);
}

} // namespace

SessionRunner::SessionRunner(flecs::world& world, netcode::SessionSetup setup, netcode::ClientFlags launch) :
		world(world), setup(std::move(setup)), launch(std::move(launch)) {}

std::expected<void, std::string> SessionRunner::StartFromFlags() {
	const logging::Stopwatch stopwatch;
	auto started = netcode::StartSession(world, setup, launch);
	if (!started) {
		return std::unexpected(started.error());
	}
	session = std::move(*started);
	fromStartScreen = false;
	joining = stopwatch;
	return {};
}

void SessionRunner::ShowStartScreen() { engine::scene::ActivateScene<StartSceneTag>(world); }

void SessionRunner::BeforeFrame(const float dt) {
	if (world.has<netcode::StartScreenRequested>()) {
		world.remove<netcode::StartScreenRequested>();
		ReturnToStartScreen({});
		return;
	}
	if (const auto* requested = world.try_get<SessionRequested>()) {
		const netcode::PlayMode mode = requested->mode;
		world.remove<SessionRequested>();
		if (!session) {
			StartRequested(mode);
		}
	}
	if (!session) {
		return;
	}
	session->BeforeFrame(dt);
	ReturnIfJoinFailed();
}

void SessionRunner::AfterFrame() {
	if (!session) {
		return;
	}
	session->AfterFrame();
	// This Frame's Ticks applied what came with Welcome, so the Player can play from here.
	if (joining && session->Connection().State() == netcode::JoinState::Joined) {
		engine::ecs::Log(world).info("[Session] Joined in {:.0f} ms", joining->Milliseconds());
		joining.reset();
	}
}

void SessionRunner::End() {
	if (session) {
		netcode::EndSession(world, std::move(*session));
		session.reset();
	}
	joining.reset();
}

void SessionRunner::StartRequested(const netcode::PlayMode mode) {
	auto& fields = world.get_mut<StartScreenFields>();
	netcode::ClientFlags flags = launch;
	flags.mode = mode;
	flags.username = fields.username;
	if (mode == netcode::PlayMode::Connecting) {
		const auto address = netcode::AddressWithPort(fields.address.empty() ? "localhost" : fields.address);
		if (!address) {
			fields.reason = Sentence(std::format("Can't join '{}'", fields.address), address.error());
			return;
		}
		flags.address = *address;
	}
	// A Session that can't start changes nothing, so the Start screen stays as it was.
	const logging::Stopwatch stopwatch;
	auto started = netcode::StartSession(world, setup, flags);
	if (!started) {
		world.get_mut<StartScreenFields>().reason = Sentence("Can't start", started.error());
		return;
	}
	world.get_mut<StartScreenFields>().reason.clear();
	session = std::move(*started);
	fromStartScreen = true;
	joining = stopwatch;
}

void SessionRunner::ReturnIfJoinFailed() {
	if (!fromStartScreen) {
		return;
	}
	const netcode::ServerConnection& connection = session->Connection();
	if (connection.State() == netcode::JoinState::Rejected) {
		ReturnToStartScreen(Sentence("The Server refused to let you join", connection.Reason()));
	}
	// A connection lost after Welcome is a lost Session, which the Disconnected overlay tells of.
	else if (connection.State() == netcode::JoinState::Disconnected && !world.has<netcode::Welcome>()) {
		ReturnToStartScreen(Sentence("Couldn't reach the Server", connection.Reason()));
	}
}

void SessionRunner::ReturnToStartScreen(std::string reason) {
	End();
	world.get_mut<StartScreenFields>().reason = std::move(reason);
	ShowStartScreen();
}

} // namespace trillek::start_screen
