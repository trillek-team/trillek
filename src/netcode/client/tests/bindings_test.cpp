// Bindings any time, on the Netcode Harness: an entity both worlds build at the same path after the level loaded (a
// Device inside a placed Part) is bound to a Network Id by that path, and its state follows.

#include <flecs.h>
#include <gtest/gtest.h>

#include "computers/screen.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::netcode {
namespace {

using computers::ScreenOutput;

// What both worlds build for a placed Part holding a Screen: `structure_test/p_0_0_0/screen` from the world's root.
flecs::entity BuildDevice(const flecs::world& world) {
	const flecs::entity structure = world.entity().set_name("structure_test");
	const flecs::entity part = world.entity().child_of(structure).set_name("p_0_0_0");
	return world.entity().child_of(part).set_name("screen");
}

ScreenOutput ShowingA() {
	ScreenOutput output{};
	output.text[0] = 'A';
	output.driven = true;
	output.revision = 1;
	return output;
}

class AnyTimeBindings : public NetcodeHarness {};

TEST_F(AnyTimeBindings, ABindingSentAfterLevelLoadReachesAClientAndNamesTheRightEntity) {
	HarnessClient& client = AddClient({.conditioner = {.lag = std::chrono::milliseconds{40}}});
	StepUntilAnswered(client);
	const flecs::entity onServer = BuildDevice(TheServer().World());
	const flecs::entity onClient = BuildDevice(client.World());

	onServer.set<ScreenOutput>(ShowingA());
	const NetworkId id = TheServer().TheReplication().Bind(onServer);
	Step(30);

	ASSERT_TRUE(onClient.has<NetworkId>());
	EXPECT_EQ(onClient.get<NetworkId>(), id);
	EXPECT_EQ(FindReplicated(client.World(), id), onClient);
	ASSERT_TRUE(onClient.has<ScreenOutput>()) << "the Screen's state follows its binding";
	EXPECT_EQ(onClient.get<ScreenOutput>().text[0], 'A');
}

TEST_F(AnyTimeBindings, ALateJoinerIsSentTheBindingsMadeBeforeIt) {
	const flecs::entity onServer = BuildDevice(TheServer().World());
	onServer.set<ScreenOutput>(ShowingA());
	const NetworkId id = TheServer().TheReplication().Bind(onServer);
	Step(5);

	HarnessClient& client = AddClient();
	const flecs::entity onClient = BuildDevice(client.World());
	StepUntilAnswered(client);

	EXPECT_EQ(FindReplicated(client.World(), id), onClient);
	ASSERT_TRUE(onClient.has<ScreenOutput>());
	EXPECT_EQ(onClient.get<ScreenOutput>().text[0], 'A');
}

TEST_F(AnyTimeBindings, ABindingForAPathTheClientDoesntHoldIsSkipped) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	const flecs::entity onServer = BuildDevice(TheServer().World());
	onServer.set<ScreenOutput>(ShowingA());

	const NetworkId id = TheServer().TheReplication().Bind(onServer);
	Step(10);

	EXPECT_FALSE(FindReplicated(client.World(), id));
	EXPECT_EQ(client.Connection().State(), JoinState::Joined);
}

TEST_F(AnyTimeBindings, AForgottenBindingIsNotSentToALateJoiner) {
	const flecs::entity onServer = BuildDevice(TheServer().World());
	const NetworkId id = TheServer().TheReplication().Bind(onServer);
	Step(5);

	// As removing a Part does to its Devices. A Client destroys its own copy as the Part leaves its list.
	TheServer().TheReplication().Forget(id);
	onServer.destruct();
	Step(5);
	HarnessClient& client = AddClient();
	BuildDevice(client.World());
	StepUntilAnswered(client);

	EXPECT_FALSE(FindReplicated(client.World(), id));
}

} // namespace
} // namespace trillek::netcode
