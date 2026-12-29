#include "netcode_harness.hpp"

#include <algorithm>
#include <utility>

#include "avatar/avatar_module.hpp"
#include "avatar/client/avatar_body.hpp"
#include "building/building_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/ghost_module.hpp"
#include "computers/computer_module.hpp"
#include "hangar/hangar_scene.hpp"
#include "hud/client/hud_module.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/encoding.hpp"
#include "netcode/server/netcode_server_module.hpp"
#include "pause_menu/client/pause_menu.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::netcode {

namespace {

constexpr float kFrameSeconds = 1.0F / 60.0F;

// Passes everything through, noting what the Server's unreliable messages say and how large the Client's are, and
// drops what the Client sends on the unreliable lane while the harness asks. While the harness asks, it also holds back
// every reliable message after the Welcome, delivering them in order once it stops, so Snapshot messages arrive ahead
// of them.
class Recorder final : public Transport {
public:
	Recorder(std::unique_ptr<Transport> inner, std::shared_ptr<HarnessClient::Record> record) :
			inner(std::move(inner)), record(std::move(record)) {}

	std::expected<ConnectionId, std::string> Connect(const std::string_view address) override {
		return inner->Connect(address);
	}
	void Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) override {
		if (lane == Lane::Unreliable && record->blockUnreliableSends) {
			return;
		}
		if (lane == Lane::Unreliable) {
			record->largestUnreliableSent = std::max(record->largestUnreliableSent, payload.size());
		}
		inner->Send(connection, lane, payload);
	}
	void Disconnect(const ConnectionId connection, const std::string_view reason) override {
		inner->Disconnect(connection, reason);
	}
	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return inner->LargestUnreliableMessage(); }
	[[nodiscard]] std::size_t LargestReliableMessage() const override { return inner->LargestReliableMessage(); }
	std::vector<TransportEvent> Poll() override {
		std::vector<TransportEvent> events;
		if (!record->holdReliableAfterWelcome) {
			events = std::exchange(heldReliable, {});
		}
		for (auto& event : inner->Poll()) {
			const auto* reliable = std::get_if<Received>(&event);
			if (reliable != nullptr && reliable->lane == Lane::Reliable && record->holdReliableAfterWelcome) {
				const auto message = DecodeMessage(reliable->payload);
				if (!message || !std::holds_alternative<Welcome>(*message)) {
					heldReliable.push_back(std::move(event));
					continue;
				}
			}
			events.push_back(std::move(event));
		}
		for (const auto& event : events) {
			const auto* received = std::get_if<Received>(&event);
			if (received == nullptr || received->lane != Lane::Unreliable) {
				continue;
			}
			record->largestUnreliable = std::max(record->largestUnreliable, received->payload.size());
			const auto message = DecodeMessage(received->payload);
			if (const auto* update = message ? std::get_if<SnapshotUpdate>(&*message) : nullptr) {
				record->snapshots.push_back({.serverTick = update->serverTick, .fullSync = !update->baselineTick});
			}
		}
		return events;
	}

private:
	std::unique_ptr<Transport> inner;
	std::shared_ptr<HarnessClient::Record> record;
	std::vector<TransportEvent> heldReliable;
};

} // namespace

engine::window::WindowPoll
ScriptedWindow::Poll(const engine::input::CursorLock& cursorLock, engine::debug::IDebugUiBackend& debugUi) {
	auto poll = Window::Poll(cursorLock, debugUi);
	auto& input = poll.input;
	for (const int key : keysDown) {
		input.keys_down.set(static_cast<std::size_t>(key));
	}
	input.left_down = buttonsDown[0];
	input.right_down = buttonsDown[1];
	input.middle_down = buttonsDown[2];
	input.position = {.x = mousePosition.x, .y = mousePosition.y};
	input.delta = {.x = mouseDelta.x, .y = mouseDelta.y};
	// The same motion unscaled: a headless window is never scaled.
	input.raw_delta = input.delta;
	input.wheel = {.x = wheel.x, .y = wheel.y};
	input.text = std::exchange(textTyped, {});
	input.cursor_locked = cursorLock.wanted;
	return poll;
}

ScriptedWindow& ScriptedWindowOf(engine::EngineContext& context) {
	return static_cast<ScriptedWindow&>(*context.GetWindow());
}

std::unique_ptr<engine::EngineContext> MakeClientWorld() {
	auto context = std::make_unique<engine::EngineContext>(std::make_unique<ScriptedWindow>(TRILLEK_ASSET_DIR));
	flecs::world& world = *context->GetWorld();
	engine::ecs::SetWorldLogger(world, "client");
	context->GetModuleRegistry().Import(world, {"physics", "settings"});
	world.import<movement::MovementModule>();
	world.import<avatar::AvatarModule>();
	world.import<computers::ComputerModule>();
	world.import<building::BuildingModule>();
	world.import<movement::AvatarInputModule>();
	world.import<NetcodeClientModule>();
	world.import<DisconnectedOverlayModule>();
	world.import<avatar::AvatarBodyModule>();
	world.import<building::BuildModeModule>();
	world.import<building::GhostModule>();
	world.import<hud::HudModule>();
	world.import<pause_menu::PauseMenuModule>();
	world.import<start_screen::StartScreenModule>();
	EXPECT_TRUE(avatar::DefineClientAvatarPrefab(world).has_value());
	const auto prefabs = building::DefineBuildingPrefabs(world);
	EXPECT_TRUE(prefabs.has_value()) << prefabs.error();

	world.component<hangar::HangarSceneTag>();
	engine::scene::RegisterScene<hangar::HangarSceneTag>(world, std::make_shared<hangar::HangarScene>());
	engine::scene::ActivateScene<hangar::HangarSceneTag>(world);
	return context;
}

NetcodeHarness::NetcodeHarness() : server(std::make_unique<Server>(TRILLEK_ASSET_DIR)) {
	// The level's Spawn Points stand on the deck of the Seed's hub. This Server starts without it, so a Player appears on
	// the ground under them rather than falling to it.
	server->World().query_builder<engine::spatial::Transform>().with<levels::SpawnPoint>().build().each(
		[](engine::spatial::Transform& transform) { transform.position.y = 0.0F; }
	);
}

NetcodeHarness::~NetcodeHarness() = default;

HarnessClient& NetcodeHarness::AddClient(HarnessClientOptions options) {
	auto client = std::make_unique<HarnessClient>();
	client->context = MakeClientWorld();
	client->World().set<SessionPlayMode>({options.mode});

	auto pair = MakeInMemoryPair(options.largestUnreliableMessage);
	server->AddTransport(std::move(pair.listening));
	auto conditioned = std::make_unique<NetworkConditioner>(
		std::move(pair.connecting),
		options.conditioner,
		[this] { return now; },
		nextSeed++
	);
	client->connection = std::make_unique<ServerConnection>(
		client->World(),
		std::make_unique<Recorder>(std::move(conditioned), client->record),
		std::move(options.join)
	);
	clients.push_back(std::move(client));
	return *clients.back();
}

void NetcodeHarness::Step(const int frames) {
	for (int frame = 0; frame < frames; ++frame) {
		now += kFrame;
		if (server) {
			server->Step(kFrameSeconds);
		}
		for (const auto& client : clients) {
			if (!client->connection) {
				continue;
			}
			client->connection->Poll();
			engine::window::PollWindow(client->World());
			engine::fixed_step::RunFrame(client->World(), kFrameSeconds);
			client->context->GetDeferredTaskQueue().ProcessTasks();
			client->connection->Flush();
		}
	}
}

void NetcodeHarness::UseMaxPlayers(const int players) {
	server->World().get_mut<JoinConfig>().maxPlayers = players;
}

void NetcodeHarness::Leave(HarnessClient& client) { client.connection.reset(); }

void NetcodeHarness::StepUntilAnswered(HarnessClient& client) {
	constexpr int kPatience = 600;
	for (int frame = 0; frame < kPatience && client.Connection().State() == JoinState::Joining; ++frame) {
		Step();
	}
	ASSERT_NE(client.Connection().State(), JoinState::Joining) << "the Server never answered the Client's Hello";
	Step(10);
}

} // namespace trillek::netcode
