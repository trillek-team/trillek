// Interpolation of a remote Avatar from synthetic Snapshot messages, delivered straight to a Client world as if from a
// Server sending every 2 Ticks: it moves smoothly a Snapshot delay behind, jumps on a teleport, carries on through a
// gap for the Extrapolation limit and then snaps back, and eases back onto the states when they resume.

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "movement/client/prediction.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/encoding.hpp"
#include "netcode_harness.hpp"

namespace trillek::netcode {
namespace {

using engine::spatial::Transform;
using movement::AvatarVelocity;
using movement::ViewAngles;

constexpr NetworkId kRemote{5};
// The spec's numbers: a Snapshot every 2 Ticks, 3 of them behind, at 60 Hz with one Tick per Frame.
constexpr std::uint64_t kSendInterval = 2;
constexpr float kDelayTicks = 6.0F;
constexpr float kTickSeconds = 1.0F / 60.0F;
constexpr float kExtrapolationLimit = 0.25F;
// The remote Avatar walks along +X at 6 m/s: 0.1 m a Tick, 0.2 m between Snapshots.
constexpr float kStepPerTick = 0.1F;
constexpr glm::vec3 kWalk{kStepPerTick / kTickSeconds, 0.0F, 0.0F};

class Interpolation : public testing::Test {
protected:
	Interpolation() : context(MakeClientWorld()) {
		auto& components = World().get_mut<ReplicatedEntities>().components;
		for (const auto& [id, name] : FindReplicatedComponents<Snapshot>(World())) {
			components[name] = id;
		}
		Deliver(LevelBindings{});
		Deliver(Spawn{.id = kRemote, .prefab = "avatar"});
	}

	flecs::world& World() { return *context->GetWorld(); }

	void Deliver(Message message) { World().get_mut<ReceivedReplication>().pending.push_back(std::move(message)); }

	template<typename Component>
	ComponentState Encode(const Component& value) {
		const flecs::entity component = World().component<Component>();
		return {.component = WireName(component), .value = EncodeValue(World(), component.id(), &value)};
	}

	// The Server's state of the remote Avatar as of `tick`, as a Full Sync.
	void Send(const std::uint64_t tick, const glm::vec3 position, const glm::vec3 velocity = {}) {
		Deliver(SnapshotUpdate{
			.serverTick = tick,
			.baselineTick = std::nullopt,
			.part = 0,
			.parts = 1,
			.lastInputCommand = std::nullopt,
			.entities = {{
				.id = kRemote,
				.components =
					{Encode(Transform{.position = position}),
					 Encode(ViewAngles{}),
					 Encode(AvatarVelocity{.velocity = velocity})},
				.removed = {},
				.destroyed = false,
			}},
		});
	}

	// Where the walking Avatar is at `serverTick`.
	static glm::vec3 WalkedTo(const std::uint64_t serverTick) {
		return {kStepPerTick * static_cast<float>(serverTick), 0.0F, 0.0F};
	}

	// One Frame, a Tick long, in which a send of this Server Tick arrives if it is one the Server sends.
	void Frame(const bool send = true) {
		if (send && serverTick % kSendInterval == 0) {
			Send(serverTick, WalkedTo(serverTick), kWalk);
		}
		engine::fixed_step::RunFrame(World(), kTickSeconds);
		++serverTick;
	}

	void Frames(const int count, const bool send = true) {
		for (int i = 0; i < count; ++i) {
			Frame(send);
		}
	}

	flecs::entity Remote() { return FindReplicated(World(), kRemote); }
	float ShownX() { return Remote().get<Transform>().position.x; }
	// The newest Server Tick sent so far.
	[[nodiscard]] std::uint64_t NewestSent() const { return (serverTick - 1) / kSendInterval * kSendInterval; }

	std::unique_ptr<engine::EngineContext> context;
	std::uint64_t serverTick = 100;
};

TEST_F(Interpolation, a_remote_avatar_has_no_physics_on_the_client) {
	Frames(4);
	ASSERT_TRUE(Remote());
	EXPECT_FALSE(Remote().has<engine::physics::CharacterBody>());
	EXPECT_FALSE(Remote().has<movement::MoveIntent>());
}

TEST_F(Interpolation, a_new_remote_avatar_appears_at_once_at_its_first_state_and_holds_there) {
	const glm::vec3 place{3.0F, 0.0F, -2.0F};
	Send(serverTick, place);
	Frame(false);
	EXPECT_EQ(Remote().get<Transform>().position, place);

	for (int i = 0; i < 40; ++i) {
		Frame(false);
		EXPECT_EQ(Remote().get<Transform>().position, place) << "frame " << i;
	}
}

TEST_F(Interpolation, a_walking_avatar_moves_every_frame_a_snapshot_delay_behind) {
	Frames(60);
	float last = ShownX();
	for (int i = 0; i < 20; ++i) {
		Frame();
		const float shown = ShownX();
		EXPECT_GT(shown, last) << "frame " << i << ": it moves on Frames with no new Snapshot too";
		last = shown;
		// Three Snapshot intervals behind the newest state, within half an interval.
		EXPECT_NEAR(shown, WalkedTo(NewestSent()).x - kDelayTicks * kStepPerTick, kStepPerTick * kSendInterval / 2.0F);
	}
}

TEST_F(Interpolation, an_entity_that_stands_still_is_not_marked_modified) {
	const glm::vec3 place{1.0F, 2.0F, 3.0F};
	Send(serverTick, place);
	Frames(2, false);
	ASSERT_EQ(Remote().get<Transform>().position, place);

	int sets = 0;
	World().observer<const Transform>().event(flecs::OnSet).each([&](const flecs::entity entity, const Transform&) {
		sets += entity == Remote() ? 1 : 0;
	});
	// Blended between equal states, then past the newest one, then snapped back to it.
	for (int i = 0; i < 60; ++i) {
		if (i < 20 && serverTick % kSendInterval == 0) {
			Send(serverTick, place);
		}
		Frame(false);
	}

	EXPECT_EQ(sets, 0);
}

TEST_F(Interpolation, a_teleport_jumps_rather_than_slides) {
	Frames(40);
	const float before = WalkedTo(serverTick).x;
	// A respawn: 10 m on, and standing there.
	const glm::vec3 spawnPoint{before + 10.0F, 0.0F, 0.0F};
	std::vector<float> shown;
	for (int i = 0; i < 30; ++i) {
		if (serverTick % kSendInterval == 0) {
			Send(serverTick, spawnPoint);
		}
		Frame(false);
		shown.push_back(ShownX());
	}
	for (const float x : shown) {
		EXPECT_TRUE(x <= before + 0.5F || x == spawnPoint.x) << "shown sliding across at x = " << x;
	}
	EXPECT_EQ(shown.back(), spawnPoint.x);
}

TEST_F(Interpolation, past_the_newest_state_it_carries_on_then_snaps_back_after_the_limit) {
	Frames(40);
	const float lastKnown = WalkedTo(NewestSent()).x;
	std::vector<float> shown;
	// Snapshots stop. The delay, the Extrapolation limit, and some.
	for (int i = 0; i < 40; ++i) {
		Frame(false);
		shown.push_back(ShownX());
	}

	const float farthest = *std::ranges::max_element(shown);
	EXPECT_GT(farthest, lastKnown + 1.0F) << "it walks on by its velocity";
	EXPECT_LE(farthest, lastKnown + kWalk.x * kExtrapolationLimit + 0.01F) << "for no longer than the limit";
	EXPECT_FLOAT_EQ(shown.back(), lastKnown) << "then it is back where it was last known";

	// The snap back is instant: from the farthest straight to the last known place.
	const auto snap = std::ranges::find_if(shown, [&](const float x) { return x == lastKnown; });
	ASSERT_NE(snap, shown.end());
	ASSERT_NE(snap, shown.begin());
	EXPECT_EQ(*std::prev(snap), farthest);
	EXPECT_EQ(Remote().get<movement::VisualOffset>().offset, glm::vec3{0.0F}) << "it bypasses the Visual Offset";
}

TEST_F(Interpolation, when_snapshots_resume_the_jump_back_eases_through_the_visual_offset) {
	Frames(40);
	const std::uint64_t stoppedAt = NewestSent();
	// A gap shorter than the Extrapolation limit, in which the Avatar actually stood still.
	Frames(12, false);
	ASSERT_GT(ShownX(), WalkedTo(stoppedAt).x) << "it is extrapolating";
	for (int i = 0; i < 4; ++i) {
		if (serverTick % kSendInterval == 0) {
			Send(serverTick, WalkedTo(stoppedAt));
		}
		Frame(false);
	}
	EXPECT_GT(Remote().get<movement::VisualOffset>().offset.x, 0.0F) << "drawn ahead, easing back";
	EXPECT_LE(ShownX(), WalkedTo(stoppedAt).x + 1e-4F) << "while its Transform is back on the states received";
}

} // namespace
} // namespace trillek::netcode
