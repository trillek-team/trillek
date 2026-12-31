#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "netcode/client/client_flags.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/in_memory_transport.hpp"
#include "netcode/network_conditioner.hpp"
#include "netcode/server/server.hpp"

namespace trillek::netcode {

// A headless Window whose poll reports the keys, mouse buttons and mouse motion a test sets, as a Player's hands would,
// so input passes through the Framework's InputPoll and its UI capture as real input does (KeyOverride skips that
// capture). It grants the cursor lock whenever the Client asks for it. Whoever steps the world polls it first
// (engine::window::PollWindow), as the Client's main does.
class ScriptedWindow final : public engine::window::Window {
public:
	using Window::Window;

	// Key codes held down (engine::input::KeyCode).
	std::vector<int> keysDown;
	// Mouse buttons held down: left, right, middle.
	std::array<bool, 3> buttonsDown{};
	glm::vec2 mousePosition{0.0F};
	// The mouse motion every Frame reports until changed.
	glm::vec2 mouseDelta{0.0F};
	// The wheel motion every Frame reports until changed.
	glm::vec2 wheel{0.0F};
	// Printable text typed, which the next Frame's poll takes, once.
	std::string textTyped;

	[[nodiscard]] engine::window::WindowPoll
	Poll(const engine::input::CursorLock& cursorLock, engine::debug::IDebugUiBackend& debugUi) override;
};

// A Client's world as the Client's main builds it, minus the window and the Modules that render or run Computers, with
// the Start scene registered and the hangar loaded as a Session starts it, on a ScriptedWindow (ScriptedWindowOf).
// It has no connection: the harness gives it one, a test starts a Session in it, or a test delivers messages to its
// ReceivedReplication itself.
[[nodiscard]] std::unique_ptr<engine::EngineContext> MakeClientWorld();

// The ScriptedWindow of a world MakeClientWorld made.
[[nodiscard]] ScriptedWindow& ScriptedWindowOf(engine::EngineContext& context);

// How one harness Client joins and over what network.
struct HarnessClientOptions {
	JoinRequest join;
	// How the Client plays, as its world's SessionPlayMode says: Offline sends Pause and Resume, the Pause menu offers
	// Disconnect only Connecting. The harness's Server is the same whichever is chosen.
	PlayMode mode = PlayMode::Offline;
	// Off by default: every message arrives on the next poll.
	ConditionerSettings conditioner;
	std::size_t largestUnreliableMessage = kInMemoryLargestUnreliableMessage;
};

// One headless Client in the harness: a world with the hangar loaded and the Client Modules that don't render, and
// its connection to the harness's Server.
class HarnessClient {
public:
	// A Snapshot message as it arrived.
	struct SnapshotReceived {
		std::uint64_t serverTick;
		bool fullSync;
	};

	// What the harness noted on this Client's connection, and what it was told to do to it.
	struct Record {
		std::size_t largestUnreliable = 0;
		std::size_t largestUnreliableSent = 0;
		std::vector<SnapshotReceived> snapshots;
		bool blockUnreliableSends = false;
		bool holdReliableAfterWelcome = false;
	};

	[[nodiscard]] flecs::world& World() { return *context->GetWorld(); }
	[[nodiscard]] ScriptedWindow& Window() { return ScriptedWindowOf(*context); }
	// Locks or frees the cursor from the next Frame on, as if the Player had asked for it.
	void LockCursor(const bool locked) { World().get_mut<engine::input::CursorLock>().wanted = locked; }
	// Whether the Client holds the cursor locked as of its last Frame, which the window applies on the next.
	[[nodiscard]] bool CursorLocked() { return World().get<engine::input::CursorLock>().wanted; }
	// Valid until the Client leaves.
	[[nodiscard]] ServerConnection& Connection() { return *connection; }
	// The largest unreliable message the Server has sent this Client, in bytes.
	[[nodiscard]] std::size_t LargestUnreliableReceived() const { return record->largestUnreliable; }
	// The largest unreliable message this Client has sent, in bytes.
	[[nodiscard]] std::size_t LargestUnreliableSent() const { return record->largestUnreliableSent; }
	// Every Snapshot message the Server's sends delivered, in the order they arrived.
	[[nodiscard]] const std::vector<SnapshotReceived>& SnapshotsReceived() const { return record->snapshots; }
	// While set, nothing the Client sends on the unreliable lane reaches the Server: no Input Commands and no
	// acknowledgements.
	void BlockUnreliableSends(const bool blocked) { record->blockUnreliableSends = blocked; }
	// While set, the reliable messages the Server sends after its Welcome (the level's bindings, spawns) are held back
	// and then delivered in order, so the Snapshot messages sent after them arrive first, as an unreliable message may
	// overtake a reliable one on a real network.
	void HoldReliableAfterWelcome(const bool held) { record->holdReliableAfterWelcome = held; }

private:
	friend class NetcodeHarness;

	// Declared first so it is destroyed last: the connection goes before the world it delivers into.
	std::unique_ptr<engine::EngineContext> context;
	std::unique_ptr<ServerConnection> connection;
	std::shared_ptr<Record> record = std::make_shared<Record>();
};

// The Netcode Harness: one Server and any number of headless Client worlds in one process, joined over in-memory
// transports through Network Conditioners and stepped by a test clock, so a netcode test needs no socket and no wall
// clock and a lossy run repeats exactly. Derive a test fixture from it (TEST_F).
class NetcodeHarness : public testing::Test {
protected:
	// One Frame of the test clock: a Tick's worth, so each Step runs one Tick in every world.
	static constexpr std::chrono::microseconds kFrame{1'000'000 / 60};

	// The Server starts with no save and no Seed: the level alone, its Spawn Points lowered to the ground.
	NetcodeHarness();
	~NetcodeHarness() override;

	// Adds a Client and starts it joining. The Server sees it on the next Step. The reference stays valid for the
	// life of the fixture.
	HarnessClient& AddClient(HarnessClientOptions options = {});

	// Advances the test clock `frames` Frames. Each Frame steps the Server, then each Client in the order added.
	void Step(int frames = 1);

	// Steps until `client` is no longer Joining, then a few Frames more so the Replication behind a Welcome is
	// applied. Fails the test if the Server never answers.
	void StepUntilAnswered(HarnessClient& client);

	// Caps the Server at `players` connected Players, for the Clients that join from here on.
	void UseMaxPlayers(int players);

	// The Client leaves cleanly, as quitting does: its connection closes and its world stays for the test to read.
	static void Leave(HarnessClient& client);

	// Shuts the Server down, as a host closing the game does. The Clients go on stepping without it.
	void ShutDownServer() { server.reset(); }

	// Valid until the Server shuts down.
	[[nodiscard]] Server& TheServer() { return *server; }

private:
	std::chrono::microseconds now{0};
	// Declared before the Clients so it is destroyed after them: each Client leaves a Server that is still there.
	std::unique_ptr<Server> server;
	std::vector<std::unique_ptr<HarnessClient>> clients;
	std::uint64_t nextSeed = 1;
};

} // namespace trillek::netcode
