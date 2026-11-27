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
#include "building/client/remove_mode_module.hpp"
#include "building/client/tests/structures_match.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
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

	// Which of `type`'s Connection Points faces `direction` from `position` in the type's own frame, as its Part type file
	// orders them.
	static std::uint32_t PointAt(const flecs::world& world, const char* type, const glm::vec3 position, const glm::vec3 direction) {
		const flecs::entity prefab = FindPartPrefab(world, type);
		EXPECT_TRUE(prefab) << type << " has no Part prefab";
		const auto points = prefab ? prefab.get<PartType>().connectionPoints : std::vector<ConnectionPoint>{};
		const auto found = std::ranges::find_if(points, [&](const ConnectionPoint& point) {
			return glm::length(point.position - position) < 1e-4F && glm::length(point.direction - direction) < 1e-4F;
		});
		EXPECT_TRUE(found != points.end()) << type << " has no such Connection Point";
		return static_cast<std::uint32_t>(found - points.begin());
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

TEST_F(PlacePartTest, commands_set_on_the_own_avatar_are_sent_in_order_and_taken_off) {
	auto [alice, bob] = JoinBesideARoot();
	const flecs::entity avatar = alice.Connection().OwnAvatar();
	const glm::vec3 origin = RootCellCenter(kRoot);

	// The second goes on the first, which the Client doesn't hold yet: only the Server checks them.
	avatar.set<PlacePart>(On(alice, origin, {}, Face::Top, "cube", Facing(kDown, Face::Top), kCubeBottom));
	avatar.set<PlacePart>(On(alice, origin, {0, 1, 0}, Face::Top, "cube", Facing(kDown, Face::Top), kCubeBottom));
	EXPECT_FALSE(avatar.has<PlacePart>());
	Step(60);
	EXPECT_TRUE(FindPart(StructureAt(bob.World(), origin), {0, 2, 0}));

	avatar.set<RemovePart>({.structure = StructureAt(alice.World(), origin).get<netcode::NetworkId>(), .anchor = {0, 2, 0}});
	Step(60);
	EXPECT_FALSE(FindPart(StructureAt(bob.World(), origin), {0, 2, 0}));
	EXPECT_TRUE(FindPart(StructureAt(bob.World(), origin), {0, 1, 0}));
}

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

TEST_F(PlacePartTest, a_hub_block_joins_by_any_of_its_six_faces) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity own = alice.Connection().OwnAvatar();

	for (const char* type : {"hub_floor", "hub_floor_marked", "hub_wall", "hub_ceiling"}) {
		for (const glm::vec3 out : {kDown, -kDown, kLeft, -kLeft, kFront, kBack}) {
			const std::uint32_t point = PointAt(alice.World(), type, out * 0.5F, out);
			const PlacePart command = On(alice, origin, {}, Face::Top, type, Facing(out, Face::Top), point);
			const auto placed = CheckPlacePart(own, command);
			ASSERT_TRUE(placed.has_value()) << type << ": " << placed.error();
			EXPECT_EQ(placed->anchor, (Cell{0, 1, 0})) << type;
		}
	}
}

TEST_F(PlacePartTest, a_hub_ramp_fills_two_cells_and_joins_by_its_bottoms_its_tall_end_and_the_tall_cells_sides_until_removed) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity own = alice.Connection().OwnAvatar();
	const std::uint32_t tallEnd = PointAt(alice.World(), "hub_ramp", kBack, kBack);
	const std::uint32_t lowBottom = PointAt(alice.World(), "hub_ramp", {0.0F, -0.5F, -0.5F}, kDown);
	const std::uint32_t tallBottom = PointAt(alice.World(), "hub_ramp", {0.0F, -0.5F, 0.5F}, kDown);

	// Standing on the Root Part by either bottom: that Cell is over the Root Part, the other off its front or back.
	const auto onTall = CheckPlacePart(own, On(alice, origin, {}, Face::Top, "hub_ramp", 0, tallBottom));
	ASSERT_TRUE(onTall.has_value()) << onTall.error();
	EXPECT_EQ(onTall->anchor, (Cell{0, 1, -1}));
	const auto onLow = CheckPlacePart(own, On(alice, origin, {}, Face::Top, "hub_ramp", 0, lowBottom));
	ASSERT_TRUE(onLow.has_value()) << onLow.error();
	EXPECT_EQ(onLow->anchor, (Cell{0, 1, 0}));

	// By its tall end on the Root Part's front, it rises toward the Root Part from two Cells out.
	ASSERT_TRUE(
		SendPlacePart(own, On(alice, origin, {}, Face::Front, "hub_ramp", Facing(kBack, Face::Front), tallEnd))
	);
	Step(10);
	constexpr Cell kRamp{0, 0, -2};
	ASSERT_TRUE(FindPart(StructureAt(alice.World(), origin), kRamp));
	ExpectStructuresMatch(TheServer().World(), alice.World());
	ExpectStructuresMatch(TheServer().World(), bob.World());

	// What joins it lands beside the tall Cell, (0, 0, -1), or under it.
	const std::vector<std::tuple<Face, glm::vec3, Cell>> joins{
		{Face::Left, kLeft, {-1, 0, -1}}, {Face::Right, -kLeft, {1, 0, -1}}, {Face::Bottom, kDown, {0, -1, -1}}
	};
	for (const auto& [face, out, cell] : joins) {
		const std::uint32_t point = PointAt(alice.World(), "hub_wall", -out * 0.5F, -out);
		const auto joined = CheckPlacePart(own, On(alice, origin, kRamp, face, "hub_wall", 0, point));
		ASSERT_TRUE(joined.has_value()) << FaceName(face) << ": " << joined.error();
		EXPECT_EQ(joined->anchor, cell) << FaceName(face);
	}
	// Nothing joins its slope or its low end.
	for (const Face face : {Face::Top, Face::Front}) {
		const auto out = FaceNormal(face);
		const std::uint32_t point = PointAt(alice.World(), "hub_wall", -out * 0.5F, -out);
		EXPECT_FALSE(CheckPlacePart(own, On(alice, origin, kRamp, face, "hub_wall", 0, point)).has_value()) << FaceName(face);
	}

	const auto structureId = StructureAt(alice.World(), origin).get<netcode::NetworkId>();
	ASSERT_TRUE(SendRemovePart(own, {.structure = structureId, .anchor = kRamp}));
	Step(10);
	EXPECT_FALSE(FindPart(StructureAt(alice.World(), origin), kRamp));
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

TEST_F(PlacePartTest, a_refused_place_part_changes_nothing_anywhere) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity own = alice.Connection().OwnAvatar();
	// An upright wedge on the Root Part, its slope facing front and up, and a second Structure touching its right.
	ASSERT_TRUE(SendPlacePart(own, On(alice, origin, {}, Face::Top, "wedge", 0, kWedgeBottom)));
	ASSERT_TRUE(SendPlaceRoot(own, kNeighbor));
	// A tower of cubes on the Root Part's back, up to Cell (0, 12, 1), past alice's reach: from her eye, 1.65 m above
	// (-8, 0, -3), its box is 10.4 m away, and the one below it 9.4 m.
	ASSERT_TRUE(SendPlacePart(own, On(alice, origin, {}, Face::Back, "cube", Facing(kFront, Face::Back), kCubeFront)));
	for (std::int32_t y = 0; y < 12; ++y) {
		Step(10);
		ASSERT_TRUE(SendPlacePart(own, On(alice, origin, {0, y, 1}, Face::Top, "cube", 0, kCubeBottom))) << "cube " << y;
	}
	Step(30);
	const flecs::entity served = StructureAt(TheServer().World(), origin);
	ASSERT_TRUE(served);
	const Parts before = PartsOf(served);
	ASSERT_EQ(before.size(), 15U) << "the setup didn't build";

	PlacePart unknownStructure = On(alice, origin, {}, Face::Back, "cube", 0, kCubeBottom);
	unknownStructure.structure = {9999};
	const std::vector<PlacePart> refused{
		unknownStructure,
		// No Part there.
		On(alice, origin, {0, -3, 0}, Face::Top, "cube", 0, kCubeBottom),
		// Out of reach: the top of the tower.
		On(alice, origin, {0, 12, 1}, Face::Top, "cube", 0, kCubeBottom),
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

// A Part whose footprint is an even number of Cells wide has no Cell center at the middle of a face, so it needs
// Connection Points of its own on Cell centers to snap onto anything, or its Ghost never shows.
TEST_F(PlacePartTest, parts_with_an_even_footprint_snap_onto_a_part_by_connection_points_on_cell_centers) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	for (const char* type : {"wide_screen", "supercomputer"}) {
		const flecs::entity prefab = FindPartPrefab(alice.World(), type);
		ASSERT_TRUE(prefab) << type;
		const auto& points = prefab.get<PartType>().connectionPoints;
		int snaps = 0;
		for (std::uint32_t point = 0; point < points.size(); ++point) {
			const auto orientation = OrientationFacing(points[point].direction, Face::Top, 0);
			if (orientation && SnapPlacement(alice.World(), On(alice, origin, {}, Face::Top, type, *orientation, point))) {
				++snaps;
			}
		}
		EXPECT_GT(snaps, 0) << type << " snaps onto the Root Part's top by none of its Connection Points";
	}
}

} // namespace
} // namespace trillek::building
