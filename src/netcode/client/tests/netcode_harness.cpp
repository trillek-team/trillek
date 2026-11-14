#include "netcode_harness.hpp"

#include <algorithm>
#include <utility>

#include "avatar/avatar_module.hpp"
#include "computers/computer_module.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::netcode {

namespace {

constexpr float kFrameSeconds = 1.0F / 60.0F;

// Passes everything through, noting the largest unreliable message that arrives.
class SizeRecorder final : public Transport {
public:
	SizeRecorder(std::unique_ptr<Transport> inner, std::shared_ptr<std::size_t> largest) :
			inner(std::move(inner)), largest(std::move(largest)) {}

	std::expected<ConnectionId, std::string> Connect(const std::string_view address) override {
		return inner->Connect(address);
	}
	void Send(const ConnectionId connection, const Lane lane, const std::span<const std::byte> payload) override {
		inner->Send(connection, lane, payload);
	}
	void Disconnect(const ConnectionId connection, const std::string_view reason) override {
		inner->Disconnect(connection, reason);
	}
	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return inner->LargestUnreliableMessage(); }
	std::vector<TransportEvent> Poll() override {
		auto events = inner->Poll();
		for (const auto& event : events) {
			const auto* received = std::get_if<Received>(&event);
			if (received != nullptr && received->lane == Lane::Unreliable) {
				*largest = std::max(*largest, received->payload.size());
			}
		}
		return events;
	}

private:
	std::unique_ptr<Transport> inner;
	std::shared_ptr<std::size_t> largest;
};

// A Client's world as the Client's main builds it, minus the window and the Modules that render or run Computers.
std::unique_ptr<engine::EngineContext> MakeClientWorld() {
	auto context = std::make_unique<engine::EngineContext>(
		std::make_unique<engine::platform::HeadlessPlatform>(TRILLEK_ASSET_DIR)
	);
	flecs::world& world = *context->GetWorld();
	engine::ecs::SetWorldLogger(world, "client");
	context->GetModuleRegistry().Import(world, {"physics"});
	world.import<movement::MovementModule>();
	world.import<avatar::AvatarModule>();
	world.import<computers::ComputerModule>();
	world.import<movement::AvatarInputModule>();
	world.import<NetcodeClientModule>();
	EXPECT_TRUE(avatar::DefineAvatarPrefab(world).has_value());

	world.component<hangar::HangarSceneTag>();
	engine::scene::RegisterScene<hangar::HangarSceneTag>(world, std::make_shared<hangar::HangarScene>());
	engine::scene::ActivateScene<hangar::HangarSceneTag>(world);
	return context;
}

} // namespace

NetcodeHarness::NetcodeHarness() : server(std::make_unique<Server>(TRILLEK_ASSET_DIR)) {}

NetcodeHarness::~NetcodeHarness() = default;

HarnessClient& NetcodeHarness::AddClient(HarnessClientOptions options) {
	auto client = std::make_unique<HarnessClient>();
	client->context = MakeClientWorld();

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
		std::make_unique<SizeRecorder>(std::move(conditioned), client->largestUnreliableReceived),
		std::move(options.join)
	);
	clients.push_back(std::move(client));
	return *clients.back();
}

void NetcodeHarness::Step(const int frames) {
	for (int frame = 0; frame < frames; ++frame) {
		now += kFrame;
		server->Step(kFrameSeconds);
		for (const auto& client : clients) {
			client->connection->Poll();
			engine::fixed_step::RunFrame(client->World(), kFrameSeconds);
			client->context->GetDeferredTaskQueue().ProcessTasks();
		}
	}
}

void NetcodeHarness::StepUntilAnswered(HarnessClient& client) {
	constexpr int kPatience = 600;
	for (int frame = 0; frame < kPatience && client.Connection().State() == JoinState::Joining; ++frame) {
		Step();
	}
	ASSERT_NE(client.Connection().State(), JoinState::Joining) << "the Server never answered the Client's Hello";
	Step(10);
}

} // namespace trillek::netcode
