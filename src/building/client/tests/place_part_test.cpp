// Placing cubes and wedges over the wire, on the Netcode Harness: PlacePart Commands the Server accepts grow a
// Structure every Client builds alike, each new Part snapped where its Connection Point meets the aimed face, and a
// refused one changes nothing anywhere.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/client/tests/structures_match.hpp"
#include "building/orientation.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::building {
namespace {

using netcode::ConditionerSettings;
using netcode::HarnessClient;
using std::chrono_literals::operator""ms;

const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Beside alice's Spawn Point, (-8, 0, -3), within reach of her and of bob's, (-8, 0, -1). Its grid runs along the
// world's axes, so Cell (x, y, z) is centered at (-6.5 + x, 0.5 + y, -3 + z).
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};
// Right beside it along +X, touching: the Cell (1, 0, 0) of kRoot's Structure is inside it.
constexpr PlaceRoot kNeighbor{.position = {-5.5F, 0.0F, -3.0F}, .yaw = 0.0F};

// A wedge's Connection Points, by index in its Part type file: its bottom, then its back.
constexpr std::uint32_t kWedgeBottom = 0;
constexpr std::uint32_t kWedgeBack = 1;
// A cube's, in its file's order: top, bottom, left, right, front, back.
constexpr std::uint32_t kCubeBottom = 1;
constexpr std::uint32_t kCubeLeft = 2;
constexpr std::uint32_t kCubeFront = 4;

constexpr glm::vec3 kDown{0.0F, -1.0F, 0.0F};
constexpr glm::vec3 kLeft{-1.0F, 0.0F, 0.0F};
constexpr glm::vec3 kFront{0.0F, 0.0F, -1.0F};
constexpr glm::vec3 kBack{0.0F, 0.0F, 1.0F};

using Parts = std::vector<std::tuple<std::string, Cell, std::uint32_t>>;

class PlacePartTest : public netcode::NetcodeHarness {
protected:
	// The Structure whose Root Part's Cell is centered at `origin` in `world`.
	static flecs::entity StructureAt(const flecs::world& world, const glm::vec3 origin) {
		flecs::entity found;
		world.each(world.id<Structure>(), [&](const flecs::entity structure) {
			const auto* pose = structure.try_get<StructurePose>();
			if (pose != nullptr && glm::length(pose->origin - origin) < 1e-4F && !structure.has(flecs::Prefab)) {
				found = structure;
			}
		});
		return found;
	}

	static Parts PartsOf(const flecs::entity structure) {
		Parts parts;
		for (const auto& [type, anchor, orientation] : structure.get<PartList>().parts) {
			parts.emplace_back(type, anchor, orientation);
		}
		std::ranges::sort(parts);
		return parts;
	}

	static std::uint32_t Facing(const glm::vec3 attachDirection, const Face face, const std::uint32_t spin = 0) {
		const auto orientation = OrientationFacing(attachDirection, face, spin);
		EXPECT_TRUE(orientation.has_value());
		return orientation.value_or(0);
	}

	// `client`'s PlacePart for `type` on `face` of the Part at `anchor` of the Structure at `origin`.
	static PlacePart On(
		HarnessClient& client,
		const glm::vec3 origin,
		const Cell anchor,
		const Face face,
		std::string type,
		const std::uint32_t orientation,
		const std::uint32_t connectionPoint
	) {
		const flecs::entity structure = StructureAt(client.World(), origin);
		EXPECT_TRUE(structure) << "the Client holds no Structure at that origin";
		return {
			.structure = structure ? structure.get<netcode::NetworkId>() : netcode::NetworkId{},
			.anchor = anchor,
			.face = face,
			.type = std::move(type),
			.orientation = orientation,
			.connectionPoint = connectionPoint,
		};
	}

	static void SendUnchecked(HarnessClient& client, const PlacePart& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}

	// alice and bob in, with kRoot placed by alice and arrived everywhere.
	std::tuple<HarnessClient&, HarnessClient&> JoinBesideARoot(const ConditionerSettings& conditioner = {}) {
		HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = conditioner});
		HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = conditioner});
		StepUntilAnswered(alice);
		StepUntilAnswered(bob);
		Step(30);
		EXPECT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kRoot));
		Step(60);
		return {alice, bob};
	}
};

TEST_F(PlacePartTest, two_clients_place_cubes_and_wedges_under_loss_and_every_world_matches) {
	auto [alice, bob] = JoinBesideARoot(kBadNetwork);
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity aliceOwn = alice.Connection().OwnAvatar();
	const flecs::entity bobOwn = bob.Connection().OwnAvatar();

	// A cube on the Root Part's top and one on its back; a wedge standing on the back cube, by its bottom.
	EXPECT_TRUE(SendPlacePart(aliceOwn, On(alice, origin, {}, Face::Top, "cube", 0, kCubeBottom)));
	EXPECT_TRUE(SendPlacePart(bobOwn, On(bob, origin, {}, Face::Back, "cube", Facing(kFront, Face::Back), kCubeFront)));
	Step(40);
	EXPECT_TRUE(SendPlacePart(aliceOwn, On(alice, origin, {0, 0, 1}, Face::Top, "wedge", 0, kWedgeBottom)));
	// A wedge on the Root Part's front by its back, so its slope rises toward the Root Part: a ramp up to it.
	EXPECT_TRUE(SendPlacePart(aliceOwn, On(alice, origin, {}, Face::Front, "wedge", Facing(kBack, Face::Front), kWedgeBack)));
	// A cube on the Root Part's right, by its left, spun: a cube looks the same any way round.
	EXPECT_TRUE(SendPlacePart(bobOwn, On(bob, origin, {}, Face::Right, "cube", Facing(kLeft, Face::Right, 1), kCubeLeft)));
	Step(120);

	const flecs::entity served = StructureAt(TheServer().World(), origin);
	ASSERT_TRUE(served);
	EXPECT_EQ(
		PartsOf(served),
		(Parts{
			{"cube", {0, 0, 1}, Facing(kFront, Face::Back)},
			{"cube", {0, 1, 0}, 0},
			{"cube", {1, 0, 0}, Facing(kLeft, Face::Right, 1)},
			{"root", {0, 0, 0}, 0},
			{"wedge", {0, 0, -1}, Facing(kBack, Face::Front)},
			{"wedge", {0, 1, 1}, 0},
		})
	);
	ExpectStructuresMatch(TheServer().World(), alice.World());
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

TEST_F(PlacePartTest, a_wedge_attached_by_its_back_turns_its_slope_away_from_the_aimed_face) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	ASSERT_TRUE(SendPlacePart(
		alice.Connection().OwnAvatar(), On(alice, origin, {}, Face::Front, "wedge", Facing(kBack, Face::Front), kWedgeBack)
	));
	Step(10);

	// Its back faces the Root Part (+Z) and its bottom stays down, so its slope faces -Z and up.
	const flecs::entity wedge = FindPart(StructureAt(alice.World(), origin), {0, 0, -1});
	ASSERT_TRUE(wedge);
	const glm::mat3 turn(wedge.get<engine::spatial::WorldTransform>().matrix);
	EXPECT_LT(glm::length(turn * kBack - kBack), 1e-4F);
	EXPECT_LT(glm::length(turn * kDown - kDown), 1e-4F);
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

TEST_F(PlacePartTest, a_refused_place_part_changes_nothing_anywhere) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity own = alice.Connection().OwnAvatar();
	// An upright wedge on the Root Part, its slope facing front and up, and a second Structure touching its right.
	ASSERT_TRUE(SendPlacePart(own, On(alice, origin, {}, Face::Top, "wedge", 0, kWedgeBottom)));
	ASSERT_TRUE(SendPlaceRoot(own, kNeighbor));
	// A tower of cubes on the Root Part's back, up to Cell (0, 5, 1), past alice's reach: from her eye, 1.65 m above
	// (-8, 0, -3), its box is 3.5 m away, and the one below it 2.6 m.
	ASSERT_TRUE(SendPlacePart(own, On(alice, origin, {}, Face::Back, "cube", Facing(kFront, Face::Back), kCubeFront)));
	for (std::int32_t y = 0; y < 5; ++y) {
		Step(10);
		ASSERT_TRUE(SendPlacePart(own, On(alice, origin, {0, y, 1}, Face::Top, "cube", 0, kCubeBottom))) << "cube " << y;
	}
	Step(30);
	const flecs::entity served = StructureAt(TheServer().World(), origin);
	ASSERT_TRUE(served);
	const Parts before = PartsOf(served);
	ASSERT_EQ(before.size(), 8U) << "the setup didn't build";

	PlacePart unknownStructure = On(alice, origin, {}, Face::Back, "cube", 0, kCubeBottom);
	unknownStructure.structure = {9999};
	const std::vector<PlacePart> refused{
		unknownStructure,
		// No Part there.
		On(alice, origin, {0, -3, 0}, Face::Top, "cube", 0, kCubeBottom),
		// Out of reach: the top of the tower.
		On(alice, origin, {0, 5, 1}, Face::Top, "cube", 0, kCubeBottom),
		// No such Part type, orientation or Connection Point.
		On(alice, origin, {}, Face::Left, "girder", 0, kCubeBottom),
		On(alice, origin, {}, Face::Left, "cube", 24, kCubeBottom),
		On(alice, origin, {}, Face::Left, "wedge", 0, 2),
		// The wedge's slope and its top have no Connection Point.
		On(alice, origin, {0, 1, 0}, Face::Front, "cube", 0, kCubeBottom),
		On(alice, origin, {0, 1, 0}, Face::Top, "cube", 0, kCubeBottom),
		// The attaching Connection Point doesn't face the aimed face.
		On(alice, origin, {0, 1, 0}, Face::Back, "cube", 0, kCubeBottom),
		// An occupied Cell: the wedge already stands on the Root Part.
		On(alice, origin, {}, Face::Top, "cube", 0, kCubeBottom),
		// Into the other Structure's Root Part.
		On(alice, origin, {}, Face::Right, "cube", Facing(kLeft, Face::Right), kCubeLeft),
		// Into alice herself, beside the Root Part's left.
		On(alice, origin, {}, Face::Left, "cube", Facing(kDown, Face::Left), kCubeBottom),
	};
	// The Client's pre-check refuses each, so a Player never sends them; sent anyway, the Server refuses them too.
	for (const PlacePart& command : refused) {
		EXPECT_FALSE(CheckPlacePart(own, command).has_value()) << command.type << " on " << PartName(command.anchor);
		SendUnchecked(alice, command);
	}
	Step(60);

	EXPECT_EQ(PartsOf(served), before);
	EXPECT_EQ(PartsOf(StructureAt(TheServer().World(), RootCellCenter(kNeighbor))).size(), 1U);
	ExpectStructuresMatch(TheServer().World(), alice.World());
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

} // namespace
} // namespace trillek::building
