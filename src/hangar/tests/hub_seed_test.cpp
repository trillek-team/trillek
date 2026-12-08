// The shipped Seed, loaded as a Server with no save loads it, with the real Part types and level: a hub a Player can
// spawn in, walk into and change.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "aim/aim.hpp"
#include "building/clearance.hpp"
#include "building/connectivity.hpp"
#include "building/door.hpp"
#include "building/drive.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "levels/level.hpp"
#include "netcode/server/server.hpp"

namespace trillek::hangar {
namespace {

using building::Cell;
using building::PartEntry;
using building::PartType;

class HubSeed : public testing::Test {
protected:
	// One Server for the suite: no test changes it.
	static void SetUpTestSuite() {
		server = std::make_unique<netcode::Server>(
			TRILLEK_ASSET_DIR,
			std::nullopt,
			std::nullopt,
			std::filesystem::path(TRILLEK_ASSET_DIR) / kSeedPath
		);
	}
	static void TearDownTestSuite() { server.reset(); }

	void SetUp() override {
		ASSERT_FALSE(server->LoadError()) << *server->LoadError();
		std::vector<flecs::entity> structures;
		server->World().query_builder().with<building::Structure>().with<building::PartList>().build().each(
			[&](const flecs::entity found) { structures.push_back(found); }
		);
		ASSERT_EQ(structures.size(), 1U) << "the Seed holds the hub alone";
		hub = structures.front();
		for (const PartEntry& entry : Parts()) {
			const PartType* type = TypeOf(entry.type);
			ASSERT_NE(type, nullptr) << entry.type << " has no Part prefab";
			building::ForEachCell(
				entry.anchor,
				building::OrientedFootprint(type->footprint, entry.orientation),
				[&](const Cell& cell) { cells[cell].push_back(entry); }
			);
		}
	}

	static const std::vector<PartEntry>& Parts() { return hub.get<building::PartList>().parts; }

	static const PartType* TypeOf(const std::string_view type) {
		const flecs::entity prefab = building::FindPartPrefab(server->World(), type);
		return prefab ? &prefab.get<PartType>() : nullptr;
	}

	// The type of the Part filling `cell`, or empty when none does.
	[[nodiscard]] std::string_view TypeAt(const Cell& cell) const {
		const auto found = cells.find(cell);
		return found == cells.end() ? std::string_view{} : std::string_view{found->second.front().type};
	}

	// How many of the hub's Wires have an end at `part`.
	[[nodiscard]] static std::ptrdiff_t WiresAt(const Cell& part) {
		return std::ranges::count_if(hub.get<building::WireList>().wires, [&](const building::WireEntry& wire) {
			return wire.a == part || wire.b == part;
		});
	}

	// Whether a floor block fills `cell`.
	[[nodiscard]] bool IsFloor(const Cell& cell) const {
		const auto found = cells.find(cell);
		return found != cells.end() && found->second.front().type.starts_with("hub_floor");
	}

	static inline std::unique_ptr<netcode::Server> server;
	static inline flecs::entity hub;
	// What fills each Cell.
	std::map<Cell, std::vector<PartEntry>> cells;
};

TEST_F(HubSeed, every_part_is_a_known_type_that_is_built) {
	for (const PartEntry& entry : Parts()) {
		EXPECT_TRUE(std::ranges::contains(building::kPartTypes, entry.type)) << entry.type;
		EXPECT_TRUE(building::FindPart(hub, entry.anchor)) << building::PartName(entry.anchor);
	}
}

TEST_F(HubSeed, no_two_parts_share_a_cell) {
	for (const auto& [cell, filling] : cells) {
		EXPECT_EQ(filling.size(), 1U) << building::PartName(cell);
	}
}

TEST_F(HubSeed, every_part_connects_to_the_root_part_in_the_lvl0_floor) {
	constexpr Cell kNowhere{1000, 1000, 1000};
	EXPECT_TRUE(building::StaysConnected(Parts(), kNowhere, &HubSeed::TypeOf));

	ASSERT_TRUE(cells.contains(building::kRootAnchor));
	EXPECT_EQ(cells.at(building::kRootAnchor).front().type, building::kRootPartType);
	for (const Cell& beside : {Cell{1, 0, 0}, Cell{-1, 0, 0}, Cell{0, 0, 1}, Cell{0, 0, -1}}) {
		EXPECT_TRUE(IsFloor(beside)) << building::PartName(beside);
	}
	EXPECT_FALSE(cells.contains(Cell{0, 1, 0})) << "the Root Part shows in the floor";
}

TEST_F(HubSeed, ramps_on_the_four_lvl0_rims_rise_from_the_room_to_the_deck) {
	// The ramps that rise each way, along x and z.
	std::map<std::pair<int, int>, int> rims;
	for (const PartEntry& entry : Parts()) {
		// The room's, not the build platforms' far outside the hub.
		if (entry.type != "hub_ramp" || std::abs(entry.anchor.x) > 6 || std::abs(entry.anchor.z) > 6) {
			continue;
		}
		// A ramp rises toward its own +Z, over two Cells.
		const Cell rise = building::NearestCell(building::OrientationMatrix(entry.orientation) * glm::vec3{0.0F, 0.0F, 1.0F});
		const bool towardLow = rise.x + rise.z < 0;
		const Cell high = towardLow ? entry.anchor : entry.anchor + rise;
		const Cell low = towardLow ? entry.anchor + Cell{-rise.x, 0, -rise.z} : entry.anchor;
		EXPECT_TRUE(IsFloor(low + Cell{0, -1, 0})) << "the room's floor is under its low end";
		EXPECT_FALSE(cells.contains(low + Cell{-rise.x, 0, -rise.z})) << "a Player walks onto its low end";
		EXPECT_TRUE(IsFloor(low + Cell{-rise.x, -1, -rise.z})) << "from the room's floor";
		EXPECT_TRUE(IsFloor(high + rise)) << "its high end meets the deck";
		EXPECT_FALSE(cells.contains(high + rise + Cell{0, 1, 0})) << "which a Player steps off onto";
		++rims[{rise.x, rise.z}];
	}
	const std::map<std::pair<int, int>, int> expected{{{0, -1}, 6}, {{0, 1}, 6}, {{-1, 0}, 4}, {{1, 0}, 4}};
	EXPECT_EQ(rims, expected);
}

TEST_F(HubSeed, each_spawn_point_stands_clear_on_a_floor_facing_the_lvl0_room) {
	const flecs::world& world = server->World();
	const auto& pose = hub.get<building::StructurePose>();
	int points = 0;
	world.query_builder<const engine::spatial::Transform>().with<levels::SpawnPoint>().build().each(
		[&](const flecs::entity point, const engine::spatial::Transform& place) {
			++points;
			// An Avatar's body there: a 1.8 m capsule, 0.6 m across.
			const aim::Capsule body{
				.a = place.position + glm::vec3{0.0F, 0.3F, 0.0F},
				.b = place.position + glm::vec3{0.0F, 1.5F, 0.0F},
				.radius = 0.3F,
			};
			EXPECT_FALSE(building::OverlapsAnyPart(world, body)) << point.name();
			const glm::vec3 under = building::WorldToGrid(pose, place.position - glm::vec3{0.0F, 0.5F, 0.0F});
			EXPECT_TRUE(IsFloor(building::NearestCell(under))) << point.name();
			EXPECT_NEAR(under.y, std::round(under.y), 1e-3F) << point.name() << " stands on it";
			// Yaw 0 faces -Z, and the room's center is the grid's origin.
			const glm::vec3 facing{-std::sin(place.rotation.y), 0.0F, -std::cos(place.rotation.y)};
			EXPECT_GT(glm::dot(facing, glm::normalize(pose.origin - place.position) * glm::vec3{1.0F, 0.0F, 1.0F}), 0.8F);
		}
	);
	EXPECT_EQ(points, 2);
}

TEST_F(HubSeed, the_supercomputer_stands_on_a_floor_level_with_the_stairwells) {
	for (const Cell& cell : {Cell{-9, -6, -9}, Cell{10, -6, 10}, Cell{0, -6, 0}, Cell{-10, -6, -6}, Cell{11, -6, -6}}) {
		EXPECT_TRUE(IsFloor(cell)) << building::PartName(cell);
	}
}

TEST_F(HubSeed, its_lowest_part_stands_on_the_ground) {
	const auto& pose = hub.get<building::StructurePose>();
	float lowest = std::numeric_limits<float>::max();
	for (const auto& [cell, filling] : cells) {
		lowest = std::min(lowest, building::GridToWorld(pose, building::CellCenter(cell)).y - 0.5F);
	}
	EXPECT_NEAR(lowest, 0.0F, 1e-4F);
	EXPECT_EQ(pose.yaw, 0.0F);
}

TEST_F(HubSeed, a_wide_screen_hangs_over_the_upper_balcony_wired_with_a_keyboard_to_a_computer_in_the_wall) {
	constexpr Cell kScreen{-2, 6, 6};
	constexpr Cell kComputer{-1, 8, 11};
	constexpr Cell kKeyboard{-2, 8, 10};
	EXPECT_EQ(TypeAt(kScreen), "wide_screen");
	EXPECT_EQ(TypeAt(kComputer), "computer");
	EXPECT_EQ(TypeAt(kKeyboard), "keyboard");
	EXPECT_EQ(TypeAt(kComputer + Cell{1, 0, 0}), "hub_wall") << "the wall goes on beside the Computer";
	EXPECT_EQ(TypeAt(kKeyboard + Cell{0, 0, 1}), "hub_wall") << "the Keyboard stands against the wall, not in it";
	EXPECT_EQ(TypeAt(kKeyboard + Cell{0, -1, 0}), "hub_floor") << "on the balcony's floor";

	const auto& wires = hub.get<building::WireList>();
	EXPECT_EQ(WiresAt(kComputer), 2);
	EXPECT_TRUE(building::HasWire(wires, building::MakeWire(kScreen, kComputer)));
	EXPECT_TRUE(building::HasWire(wires, building::MakeWire(kKeyboard, kComputer)));
}

// What each hub Part type taken from the hub's decor is: its footprint and the Devices it holds.
TEST_F(HubSeed, the_decor_part_types_have_their_footprints_and_devices) {
	struct Expected {
		std::string_view type;
		Cell footprint;
		bool screen;
		bool keyboard;
		bool computer;
	};
	const Expected expected[]{
		{"wide_screen", {6, 2, 1}, true, false, false},
		{"small_screen", {1, 1, 1}, true, false, false},
		{"tiny_screen", {1, 1, 1}, true, false, false},
		{"computer_small", {1, 1, 1}, true, false, true},
		{"console", {1, 2, 1}, true, false, false},
		{"console_controls", {1, 1, 1}, false, true, false},
		{"supercomputer", {20, 5, 20}, false, false, true},
	};
	for (const Expected& want : expected) {
		const flecs::entity prefab = building::FindPartPrefab(server->World(), want.type);
		ASSERT_TRUE(prefab) << want.type;
		EXPECT_EQ(prefab.get<PartType>().footprint, want.footprint) << want.type;
		bool screen = false;
		bool keyboard = false;
		bool computer = false;
		prefab.children([&](const flecs::entity child) {
			screen = screen || child.has<computers::Screen>();
			keyboard = keyboard || child.has<computers::Keyboard>();
			computer = computer || child.has<computers::Computer>();
		});
		EXPECT_EQ(screen, want.screen) << want.type;
		EXPECT_EQ(keyboard, want.keyboard) << want.type;
		EXPECT_EQ(computer, want.computer) << want.type;
	}
}

// The supercomputer fills the basement hall, where the shell's floor was.
TEST_F(HubSeed, the_supercomputer_fills_the_basement_hall) {
	constexpr Cell kAnchor{-9, -5, -9};
	ASSERT_TRUE(cells.contains(kAnchor));
	EXPECT_EQ(cells.at(kAnchor).front().type, "supercomputer");
	EXPECT_EQ(cells.at(Cell{10, -1, 10}).front().type, "supercomputer") << "its far corner";
	EXPECT_FALSE(cells.contains(Cell{11, -5, 0})) << "the east shaft's floor is left alone";
}

// The hub's lights are lamp Parts, each a point light that reaches past its own Cell and joins the shell by a face.
TEST_F(HubSeed, the_hub_is_lit_by_lamp_parts_each_with_a_point_light) {
	int lamps = 0;
	for (const PartEntry& entry : Parts()) {
		if (entry.type != "lamp") continue;
		++lamps;
		const flecs::entity lamp = building::FindPart(hub, entry.anchor);
		ASSERT_TRUE(lamp) << building::PartName(entry.anchor);
		ASSERT_TRUE(lamp.has<engine::render::PointLight>()) << building::PartName(entry.anchor);
		EXPECT_GT(lamp.get<engine::render::PointLight>().range, 1.0F) << building::PartName(entry.anchor);
	}
	EXPECT_GE(lamps, 40) << "enough to light the hub's rooms";
}

// Each of the hub's 14 openings holds a closed Door of its size, in its wall's hole, and no lamp is in a Door's Cells.
TEST_F(HubSeed, each_of_the_14_openings_holds_a_closed_door_with_no_lamp_in_it) {
	struct Opening {
		Cell anchor;
		std::string_view type;
		std::uint32_t orientation;
	};
	const Opening openings[]{
		// The far-west room's two side doors, and its end.
		{{-19, 2, -3}, "door_2x3", 0},
		{{-19, 2, 4}, "door_2x3", 0},
		{{-22, 2, -1}, "door_4x3", 1},
		// The hall's west and east walls: a lower and an upper 2x3, and the 4x3 between the corridors.
		{{-10, 2, -6}, "door_2x3", 1},
		{{-10, 7, -4}, "door_2x3", 1},
		{{-10, 2, -1}, "door_4x3", 1},
		{{11, 2, -6}, "door_2x3", 1},
		{{11, 7, -4}, "door_2x3", 1},
		{{11, 2, -1}, "door_4x3", 1},
		// The hall's north and south walls, and the one at x = 7.
		{{-2, 2, -10}, "door_6x4", 0},
		{{-2, 2, 11}, "door_6x4", 0},
		{{7, 2, -22}, "door_6x4", 1},
		// The sleeping room's two.
		{{16, 2, 3}, "door_2x3", 0},
		{{18, 2, 0}, "door_2x3", 1},
	};
	std::set<Cell> doorCells;
	for (const auto& [anchor, type, orientation] : openings) {
		const auto found = cells.find(anchor);
		ASSERT_NE(found, cells.end()) << building::PartName(anchor);
		const PartEntry& door = found->second.front();
		EXPECT_EQ(door.type, type) << building::PartName(anchor);
		EXPECT_EQ(door.anchor, anchor) << building::PartName(anchor);
		EXPECT_EQ(door.orientation, orientation) << building::PartName(anchor);
		const auto state = building::FindPartState(hub, anchor);
		ASSERT_TRUE(state) << building::PartName(anchor);
		EXPECT_EQ(state->payload, building::DoorPayload(false)) << building::PartName(anchor) << " is closed";
		const PartType* partType = TypeOf(type);
		ASSERT_NE(partType, nullptr);
		building::ForEachCell(
			anchor,
			building::OrientedFootprint(partType->footprint, orientation),
			[&](const Cell& cell) { doorCells.insert(cell); }
		);
	}
	int doors = 0;
	for (const PartEntry& entry : Parts()) {
		doors += entry.type.starts_with("door_") && entry.type != "door_3x3" ? 1 : 0;
	}
	EXPECT_EQ(doors, 14) << "no Door but the openings', besides the Airlocks' door_3x3s";
	for (const PartEntry& entry : Parts()) {
		if (entry.type == "lamp") {
			EXPECT_FALSE(doorCells.contains(entry.anchor)) << building::PartName(entry.anchor) << " is in a Door";
		}
	}
	// Every Door's wall is whole around it: the Cells beside, above and below it in its wall, where the art's door frames
	// were, are blocks (the x = 7 hole's, and the far-west and sleeping rooms', are filled).
	for (const PartEntry& entry : Parts()) {
		if (!entry.type.starts_with("door_")) {
			continue;
		}
		const Cell size = building::OrientedFootprint(TypeOf(entry.type)->footprint, entry.orientation);
		const bool alongX = size.z == 1;
		const int wide = alongX ? size.x : size.z;
		for (int across = -1; across <= wide; ++across) {
			for (int y = -1; y <= size.y; ++y) {
				if (across >= 0 && across < wide && y >= 0 && y < size.y) {
					continue;
				}
				const Cell cell = entry.anchor + (alongX ? Cell{across, y, 0} : Cell{0, y, across});
				EXPECT_FALSE(TypeAt(cell).empty())
					<< building::PartName(cell) << " beside the Door at " << building::PartName(entry.anchor);
			}
		}
	}
}

// Each of the hub's three Airlocks: two closed octagonal Doors with a 4 Cell chamber between them, a Button beside
// each Door on each side, a Computer by the inner Door on the hub side with a Drive holding the airlock Disk against
// it, each wired in the Slot the airlock program expects, and two Lamps in the chamber's ceiling corner across from
// the Buttons. West and east are the cross corridor's last Cells, their Buttons on its side wall at z = 36 and their
// Computer in that wall; east is west mirrored about x = 0.5. South is a walled tube out of the south corridor, its
// Buttons on the tube's x = -1 wall, its Computer in the wall that closes the corridor's end.
TEST_F(HubSeed, each_airlock_is_two_closed_doors_four_buttons_a_computer_and_a_drive_wired_in_slot_order) {
	struct Layout {
		std::string_view name;
		Cell outer;
		Cell inner;
		std::uint32_t orientation;
		Cell computer;
		Cell drive;
		// Outside the outer Door, on its wall's end face above the walkway's railing; the chamber side of the outer
		// Door; the chamber side of the inner Door; the hub side of the inner Door.
		std::array<Cell, 4> buttons;
		Cell chamberLow;
		Cell chamberHigh;
		std::array<Cell, 2> lamps;
	};
	const auto east = [](const Cell& west) { return Cell{1 - west.x, west.y, west.z}; };
	const Layout west{
		"west", {-14, 2, 37}, {-9, 2, 37}, 1, {-8, 2, 36}, {-8, 2, 37},
		{{{-15, 3, 36}, {-13, 3, 37}, {-10, 3, 37}, {-8, 3, 37}}},
		{-13, 2, 37}, {-10, 4, 39}, {{{-13, 4, 39}, {-10, 4, 39}}},
	};
	const Layout layouts[]{
		west,
		{
			"east", east(west.outer), east(west.inner), 1, east(west.computer), east(west.drive),
			{{east(west.buttons[0]), east(west.buttons[1]), east(west.buttons[2]), east(west.buttons[3])}},
			{11, 2, 37}, {14, 4, 39}, {{east(west.lamps[0]), east(west.lamps[1])}},
		},
		{
			"south", {0, 2, 46}, {0, 2, 41}, 0, {-1, 2, 41}, {-1, 2, 40},
			{{{-1, 3, 47}, {0, 3, 45}, {0, 3, 42}, {-1, 3, 40}}}, {0, 2, 42}, {2, 4, 45}, {{{2, 4, 45}, {2, 4, 42}}},
		},
	};
	int airlockDoors = 0;
	for (const PartEntry& entry : Parts()) {
		airlockDoors += entry.type == "door_3x3" ? 1 : 0;
	}
	EXPECT_EQ(airlockDoors, 6) << "three Airlocks of two Doors";
	const auto& wires = hub.get<building::WireList>();
	for (const Layout& airlock : layouts) {
		SCOPED_TRACE(airlock.name);
		std::set<Cell> doorCells;
		for (const Cell& door : {airlock.outer, airlock.inner}) {
			ASSERT_TRUE(cells.contains(door)) << building::PartName(door);
			const PartEntry& entry = cells.at(door).front();
			EXPECT_EQ(entry.type, "door_3x3") << building::PartName(door);
			EXPECT_EQ(entry.anchor, door) << building::PartName(door);
			EXPECT_EQ(entry.orientation, airlock.orientation)
				<< building::PartName(door) << " so its way through runs out";
			const auto state = building::FindPartState(hub, door);
			ASSERT_TRUE(state) << building::PartName(door);
			EXPECT_EQ(state->payload, building::DoorPayload(false)) << building::PartName(door) << " is closed";
			building::ForEachCell(
				door,
				building::OrientedFootprint(TypeOf("door_3x3")->footprint, airlock.orientation),
				[&](const Cell& cell) { doorCells.insert(cell); }
			);
		}
		for (const auto& [cell, filling] : cells) {
			for (const PartEntry& entry : filling) {
				EXPECT_FALSE(entry.type == "lamp" && doorCells.contains(cell))
					<< building::PartName(cell) << " is in a Door";
			}
		}

		// The chamber, 4 Cells long, holds only the Buttons and the two Lamps under its ceiling.
		std::set<Cell> chamberLamps;
		const Cell& low = airlock.chamberLow;
		const Cell& high = airlock.chamberHigh;
		const Cell size{high.x - low.x + 1, high.y - low.y + 1, high.z - low.z + 1};
		EXPECT_EQ(std::max(size.x, size.z), 4) << "the chamber's length";
		building::ForEachCell(low, size, [&](const Cell& cell) {
			const std::string_view type = TypeAt(cell);
			if (type == "lamp") {
				chamberLamps.insert(cell);
			}
			EXPECT_TRUE(type.empty() || type == "lamp" || type == "button")
				<< building::PartName(cell) << " holds " << type;
		});
		EXPECT_EQ(chamberLamps, (std::set<Cell>{airlock.lamps[0], airlock.lamps[1]}));

		for (const Cell& button : airlock.buttons) {
			ASSERT_EQ(TypeAt(button), "button") << building::PartName(button);
			// Its plate is on its back face, against a wall block.
			const std::uint32_t orientation = cells.at(button).front().orientation;
			const glm::vec3 back = building::OrientationMatrix(orientation) * glm::vec3(0, 0, 1);
			const Cell behind =
				button + Cell{static_cast<int>(back.x), static_cast<int>(back.y), static_cast<int>(back.z)};
			EXPECT_EQ(TypeAt(behind), "hub_wall") << building::PartName(button) << " is on a wall";
		}
		EXPECT_EQ(TypeAt(airlock.computer), "computer");
		EXPECT_EQ(TypeAt(airlock.drive), "drive");
		EXPECT_TRUE(IsFloor(airlock.drive + Cell{0, -1, 0}) || TypeAt(airlock.drive + Cell{0, -1, 0}) == "hub_wall")
			<< "the Drive stands on the floor";
		EXPECT_EQ(TypeAt(airlock.drive + Cell{0, 1, 0}), "button") << "the hub-side Button is above the Drive";
		const auto driveState = building::FindPartState(hub, airlock.drive);
		ASSERT_TRUE(driveState);
		EXPECT_EQ(driveState->payload, building::DrivePayload("airlock"));

		const Cell devices[]{airlock.drive, airlock.outer, airlock.inner, airlock.buttons[0], airlock.buttons[1],
		                     airlock.buttons[2], airlock.buttons[3]};
		for (std::uint8_t slot = 0; slot < std::size(devices); ++slot) {
			const building::WireEntry want = building::MakeWire(devices[slot], airlock.computer);
			const auto wire = std::ranges::find_if(wires.wires, [&](const auto& found) {
				return found.a == want.a && found.b == want.b;
			});
			ASSERT_NE(wire, wires.wires.end()) << building::PartName(devices[slot]) << " is wired to the Computer";
			EXPECT_EQ(wire->slot, slot) << building::PartName(devices[slot]);
		}
		EXPECT_EQ(WiresAt(airlock.computer), std::ssize(devices)) << "and nothing else is";
	}
}

// The south Airlock's inner Door stands in a wall that closes the south corridor's end, and a walled, ceiled tube of
// hub_walls leads from it to the outer Door. The corridor's raised walk runs up to the wall.
TEST_F(HubSeed, the_south_airlock_is_a_walled_tube_out_of_a_wall_across_the_south_corridor) {
	// The wall across the corridor's 6 x 5 end, but the 3 x 3 hole the inner Door fills and the Computer.
	for (int x = -2; x <= 3; ++x) {
		for (int y = 1; y <= 5; ++y) {
			const Cell cell{x, y, 41};
			const bool hole = x >= 0 && x <= 2 && y >= 2 && y <= 4;
			if (hole || cell == Cell{-1, 2, 41}) continue;
			EXPECT_EQ(TypeAt(cell), "hub_wall") << building::PartName(cell);
		}
	}
	for (int x = -1; x <= 2; ++x) {
		EXPECT_TRUE(IsFloor(Cell{x, 1, 40})) << "the raised walk reaches the wall at " << x;
	}
	// The tube: walls at x = -1 and 3, floor at y = 1 and ceiling at y = 5, out to the outer Door's Cell.
	for (int z = 42; z <= 46; ++z) {
		for (int x = -1; x <= 3; ++x) {
			for (int y = 1; y <= 5; ++y) {
				if (x != -1 && x != 3 && y != 1 && y != 5) continue;
				EXPECT_EQ(TypeAt(Cell{x, y, z}), "hub_wall") << building::PartName(Cell{x, y, z});
			}
		}
	}
}

// Each shaft has wedge flights between its landings, from the basement floor to the doorway at the balcony's level.
TEST_F(HubSeed, each_stairwell_climbs_from_the_basement_floor_to_the_doorway_by_wedges) {
	for (const int side : {1, -1}) {
		const auto x = [side](const int west) { return side == 1 ? west : 1 - west; };
		int wedges = 0;
		for (const PartEntry& entry : Parts()) {
			wedges += entry.type == "wedge" && (side == 1 ? entry.anchor.x < 0 : entry.anchor.x > 0) ? 1 : 0;
		}
		EXPECT_EQ(wedges, 24) << "four flights of 4, 3, 3 and 2 wedges across two lanes";
		// The first and last wedges of the climb: on the basement floor, and meeting the doorway's floor.
		EXPECT_EQ(cells.at(Cell{x(-10), -5, -6}).front().type, "wedge");
		EXPECT_TRUE(IsFloor(Cell{x(-10), -6, -6})) << "the first one stands on the basement floor";
		EXPECT_EQ(cells.at(Cell{x(-11), 6, -4}).front().type, "wedge");
		EXPECT_TRUE(IsFloor(Cell{x(-10), 6, -4})) << "and the last one meets the doorway's floor";
	}
}

// Outside each of the hub's three Airlocks' outer Doors, a walkway runs out level with its floor, two ramps go down,
// and a 50 x 50 platform spreads, railed all around but where the ramps come in. Lamps lie on the floor against the
// railings, on the inside, about every 4 m.
TEST_F(HubSeed, each_south_wing_airlock_opens_onto_a_walkway_down_to_a_railed_lit_platform) {
	struct Airlock {
		std::string_view name;
		int opening;   // the airlock's Cell along the way out
		Cell out;      // the way out
		int frameLow;  // the walkway's Cells across, edge rows included
		int frameHigh;
		int floorY;
	};
	const Airlock airlocks[]{
		{"west", -14, {-1, 0, 0}, 36, 40, 1},
		{"east", 15, {1, 0, 0}, 36, 40, 1},
		{"south", 46, {0, 0, 1}, -1, 3, 1},
	};
	constexpr int kWalkway = 14;
	constexpr int kSize = 50;
	for (const Airlock& airlock : airlocks) {
		const int sign = airlock.out.x + airlock.out.z;
		const auto at = [&](const int out, const int across, const int y) {
			const int along = airlock.opening + sign * out;
			return airlock.out.x != 0 ? Cell{along, y, across} : Cell{across, y, along};
		};
		const int platformY = airlock.floorY - 2;
		SCOPED_TRACE(airlock.name);
		// Each lane: the walkway, a ramp down a Cell and another, then the platform, clear to walk onto.
		for (int lane = airlock.frameLow + 1; lane < airlock.frameHigh; ++lane) {
			EXPECT_EQ(TypeAt(at(0, lane, airlock.floorY + 2)), "door_3x3") << "the airlock's outer Door";
			const bool besideRailing = lane == airlock.frameLow + 1 || lane == airlock.frameHigh - 1;
			for (int out = 1; out <= kWalkway; ++out) {
				EXPECT_TRUE(IsFloor(at(out, lane, airlock.floorY))) << building::PartName(at(out, lane, airlock.floorY));
				const std::string_view on = TypeAt(at(out, lane, airlock.floorY + 1));
				EXPECT_TRUE(on.empty() || (besideRailing && on == "lamp")) << on << " on the walkway";
			}
			for (const int out : {kWalkway + 1, kWalkway + 2}) {
				EXPECT_EQ(TypeAt(at(out, lane, airlock.floorY)), "hub_ramp");
				EXPECT_TRUE(IsFloor(at(out, lane, airlock.floorY - 1))) << "it stands on blocks";
			}
			for (const int out : {kWalkway + 3, kWalkway + 4}) {
				EXPECT_EQ(TypeAt(at(out, lane, airlock.floorY - 1)), "hub_ramp");
				EXPECT_TRUE(IsFloor(at(out, lane, platformY))) << "on the platform";
			}
			EXPECT_TRUE(IsFloor(at(kWalkway + 5, lane, platformY)));
			EXPECT_FALSE(cells.contains(at(kWalkway + 5, lane, platformY + 1))) << "a Player steps off onto it";
		}
		// The walkway's edges are railed.
		for (int out = 1; out <= kWalkway; ++out) {
			for (const int edge : {airlock.frameLow, airlock.frameHigh}) {
				EXPECT_TRUE(TypeAt(at(out, edge, airlock.floorY + 1)).starts_with("railing_"));
			}
		}
		// The platform, centered across on the walkway, railed around its edge but for the ramps' blocks.
		const int acrossLow = (airlock.frameLow + airlock.frameHigh + 1) / 2 - kSize / 2;
		int railed = 0;
		int lamps = 0;
		for (int out = kWalkway + 1; out <= kWalkway + kSize; ++out) {
			for (int across = acrossLow; across < acrossLow + kSize; ++across) {
				ASSERT_TRUE(IsFloor(at(out, across, platformY))) << building::PartName(at(out, across, platformY));
				const bool edge = out == kWalkway + 1 || out == kWalkway + kSize || across == acrossLow ||
				                  across == acrossLow + kSize - 1;
				if (!edge) continue;
				const Cell above = at(out, across, platformY + 1);
				if (TypeAt(above).starts_with("railing_")) {
					++railed;
					// Inside the railing: toward the platform's middle, along whichever edge it is on.
					const int inOut = out == kWalkway + 1 ? 1 : out == kWalkway + kSize ? -1 : 0;
					const int inAcross = inOut != 0 ? 0 : across == acrossLow ? 1 : -1;
					lamps += TypeAt(at(out + inOut, across + inAcross, platformY + 1)) == "lamp" ? 1 : 0;
				} else {
					const bool lane = out == kWalkway + 1 && across > airlock.frameLow && across < airlock.frameHigh;
					EXPECT_TRUE(lane) << building::PartName(above) << " is a gap in the railing";
				}
			}
		}
		const int lanes = airlock.frameHigh - airlock.frameLow - 1;
		EXPECT_EQ(railed, 4 * (kSize - 1) - lanes);
		EXPECT_GE(lamps, railed / 4) << "a lamp on the railing every 4 m";
	}
}

} // namespace
} // namespace trillek::hangar
