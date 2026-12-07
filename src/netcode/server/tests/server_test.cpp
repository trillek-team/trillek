#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>
#include <nlohmann/json.hpp>

#include "building/door.hpp"
#include "building/drive.hpp"
#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/server/building_server_module.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/computer_module.hpp"
#include "computers/drive.hpp"
#include "computers/screen.hpp"
#include "avatar/avatar_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "computers/server/drive_device.hpp"
#include "engine/engine.hpp"
#include "netcode/server/server.hpp"

using trillek::computers::ComputerFault;
using trillek::computers::ComputerRuntime;
using trillek::computers::ScreenOutput;
using trillek::netcode::Server;

namespace {

constexpr float kTick = 1.0F / 60.0F;

void StepForASecond(Server& server) {
	for (int frame = 0; frame < 60; ++frame) {
		server.Step(kTick);
	}
}

// Where a Structure's root Part stands, to tell one hand-made world from another.
std::vector<float> StructureOriginsX(flecs::world& world) {
	std::vector<float> origins;
	world.query_builder<const trillek::building::StructurePose>().build().each(
		[&](const trillek::building::StructurePose& pose) { origins.push_back(pose.origin.x); }
	);
	std::ranges::sort(origins);
	return origins;
}

std::string ReadFile(const std::filesystem::path& path) {
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A scratch directory for the Seed and the save, emptied at both ends.
class ServerSeed : public testing::Test {
protected:
	void SetUp() override {
		directory = std::filesystem::temp_directory_path() / "trillek_server_seed_test";
		std::filesystem::remove_all(directory);
		std::filesystem::create_directories(directory);
		save = directory / "save.json";
		seed = directory / "seed.json";
	}
	void TearDown() override { std::filesystem::remove_all(directory); }

	// Writes a save document at `path` holding one Structure whose root Part stands at x = `x`, by saving a Server that
	// holds just that.
	void WriteWorldAt(const std::filesystem::path& path, const float x) {
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, path);
		trillek::building::PartList parts;
		parts.parts.push_back({.type = std::string(trillek::building::kRootPartType), .anchor = {0, 0, 0}});
		trillek::building::StartStructure(maker.World(), {.origin = {x, 5.0F, 0.0F}}, std::move(parts), {});
		maker.Save();
		ASSERT_TRUE(std::filesystem::exists(path));
	}

	void WriteText(const std::filesystem::path& path, const std::string& text) {
		std::ofstream(path, std::ios::binary) << text;
	}

	std::filesystem::path directory, save, seed;
};

} // namespace

TEST_F(ServerSeed, a_missing_save_loads_the_seed) {
	WriteWorldAt(seed, 11.0F);

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save, seed);

	EXPECT_FALSE(server.LoadError());
	EXPECT_EQ(StructureOriginsX(server.World()), std::vector<float>{11.0F});
}

TEST_F(ServerSeed, a_present_save_wins_over_the_seed) {
	WriteWorldAt(seed, 11.0F);
	WriteWorldAt(save, 22.0F);

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save, seed);

	EXPECT_FALSE(server.LoadError());
	EXPECT_EQ(StructureOriginsX(server.World()), std::vector<float>{22.0F});
}

TEST_F(ServerSeed, an_autosave_leaves_the_seed_unchanged_and_the_next_server_loads_the_save) {
	WriteWorldAt(seed, 11.0F);
	const std::string seedBefore = ReadFile(seed);
	{
		Server server(TRILLEK_ASSET_DIR, std::nullopt, save, seed);
		ASSERT_FALSE(std::filesystem::exists(save)) << "loading the Seed wrote a save";
		for (std::uint64_t frame = 0; frame <= Server::kAutosaveTicks; ++frame) {
			server.Step(kTick);
		}
		ASSERT_TRUE(std::filesystem::exists(save)) << "the autosave never came";
	}
	EXPECT_EQ(ReadFile(seed), seedBefore);

	std::filesystem::remove(seed);
	WriteWorldAt(directory / "other.json", 33.0F);
	Server next(TRILLEK_ASSET_DIR, std::nullopt, save, directory / "other.json");

	EXPECT_FALSE(next.LoadError());
	EXPECT_EQ(StructureOriginsX(next.World()), std::vector<float>{11.0F}) << "the next Server didn't load the save";
}

TEST_F(ServerSeed, a_seed_that_is_missing_wont_parse_or_has_an_unknown_version_is_a_load_error_and_nothing_is_written) {
	const std::vector<std::pair<std::string, std::optional<std::string>>> seeds{
		{"missing", std::nullopt},
		{"not JSON", "this is not json"},
		{"no version", R"({"structures": []})"},
		{"unknown version", R"({"version": 999, "structures": []})"},
	};
	for (const auto& [name, text] : seeds) {
		SCOPED_TRACE(name);
		std::filesystem::remove(seed);
		if (text) {
			WriteText(seed, *text);
		}
		Server server(TRILLEK_ASSET_DIR, std::nullopt, save, seed);
		EXPECT_TRUE(server.LoadError());
		for (std::uint64_t frame = 0; frame <= Server::kAutosaveTicks; ++frame) {
			server.Step(kTick);
		}
		server.Save();
		EXPECT_FALSE(std::filesystem::exists(save)) << "a Server that couldn't load its Seed wrote a save";
		if (text) {
			EXPECT_EQ(ReadFile(seed), *text);
		}
	}
}

TEST_F(ServerSeed, no_seed_path_and_no_save_starts_empty) {
	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);

	EXPECT_FALSE(server.LoadError());
	EXPECT_TRUE(StructureOriginsX(server.World()).empty());
}

namespace {

// The state of the first Part with one in the only Structure of `world`, or none: a Door's or a Drive's, whichever the
// test built.
std::optional<std::string> PartPayloadIn(flecs::world& world) {
	std::optional<std::string> payload;
	world.query_builder<const trillek::building::PartStates>().build().each(
		[&](const trillek::building::PartStates& states) {
			if (!states.entries.empty()) {
				payload = states.entries.front().payload;
			}
		}
	);
	return payload;
}

} // namespace

// A Structure of a Root Part and a Door on its top, started on `world` with `states`.
static void StartADoorStructure(flecs::world& world, trillek::building::PartStates states) {
	trillek::building::PartList parts;
	parts.parts.push_back({.type = std::string(trillek::building::kRootPartType), .anchor = {0, 0, 0}});
	parts.parts.push_back({.type = "door_2x3", .anchor = {0, 1, 0}});
	trillek::building::StartStructure(world, {.origin = {1.0F, 5.0F, 0.0F}}, std::move(parts), {}, std::nullopt, std::move(states));
}

TEST_F(ServerSeed, a_door_opened_then_saved_and_restarted_is_open) {
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		StartADoorStructure(
			maker.World(),
			{.entries = {{.anchor = {0, 1, 0}, .payload = trillek::building::DoorPayload(true)}}}
		);
		maker.Save();
	}
	EXPECT_NE(ReadFile(save).find(R"("state": {)"), std::string::npos) << "the state isn't a nested object in the save";

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);

	EXPECT_FALSE(server.LoadError());
	EXPECT_EQ(PartPayloadIn(server.World()), trillek::building::DoorPayload(true));
}

TEST_F(ServerSeed, a_save_with_no_part_states_loads_every_door_closed) {
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		StartADoorStructure(maker.World(), {});
		maker.Save();
	}
	auto document = nlohmann::json::parse(ReadFile(save));
	for (auto& structure : document["structures"]) {
		structure.erase("part_states");
	}
	WriteText(save, document.dump());

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);

	EXPECT_FALSE(server.LoadError());
	EXPECT_EQ(PartPayloadIn(server.World()), trillek::building::DoorPayload(false));
}

TEST_F(ServerSeed, a_door_state_its_kind_cant_parse_stops_the_load_and_nothing_is_written) {
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		StartADoorStructure(maker.World(), {});
		maker.Save();
	}
	auto document = nlohmann::json::parse(ReadFile(save));
	document["structures"][0]["part_states"][0]["state"] = nlohmann::json{{"ajar", 3}};
	const std::string text = document.dump();
	WriteText(save, text);

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);
	EXPECT_TRUE(server.LoadError());
	server.Save();

	EXPECT_EQ(ReadFile(save), text);
}

TEST_F(ServerSeed, two_part_states_with_the_same_anchor_stop_the_load_and_nothing_is_written) {
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		StartADoorStructure(maker.World(), {});
		maker.Save();
	}
	auto document = nlohmann::json::parse(ReadFile(save));
	auto& states = document["structures"][0]["part_states"];
	states.push_back(states[0]);
	const std::string text = document.dump();
	WriteText(save, text);

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);
	EXPECT_TRUE(server.LoadError());
	server.Save();

	EXPECT_EQ(ReadFile(save), text);
}

TEST(ServerHangar, a_server_stepped_for_a_second_has_no_terminal_running) {
	Server server(TRILLEK_ASSET_DIR);

	StepForASecond(server);

	const flecs::world& world = server.World();
	EXPECT_EQ(world.get<engine::fixed_step::FixedStepState>().tick, 60U);
	EXPECT_FALSE(world.query_builder().with<ComputerRuntime>().build().is_true()) << "the hangar starts empty";
	EXPECT_FALSE(world.query_builder().with<ScreenOutput>().build().is_true());
}

// The floor and bob. A character dropped into the hangar lands on one of them, which it couldn't if the bodies were only authored and never built.
TEST(ServerHangar, the_hangars_static_colliders_are_built_headless) {
	Server server(TRILLEK_ASSET_DIR);
	flecs::world& world = server.World();
	const auto dropped = world.entity()
							 .set<engine::spatial::Transform>({.position = {-8.0F, 1.0F, 0.0F}})
							 .set<engine::physics::CollisionShape>({
								 .type = engine::physics::ShapeType::Capsule,
								 .capsule_radius = 0.3F,
								 .capsule_height = 1.2F,
								 .offset = {0.0F, 0.9F, 0.0F},
							 })
							 .set<engine::physics::CharacterBody>({});

	StepForASecond(server);

	std::set<flecs::entity_t> colliders;
	for (const std::string name : {"floor", "bob"}) {
		const auto entity = world.lookup(("HangarSceneRoot::" + name).c_str());
		ASSERT_TRUE(entity) << name;
		ASSERT_TRUE(entity.has<engine::physics::RigidBody>()) << name;
		EXPECT_EQ(entity.get<engine::physics::RigidBody>().motion_type, engine::physics::MotionType::Static) << name;
		EXPECT_TRUE(entity.has<engine::physics::CollisionShape>()) << name;
		colliders.insert(entity.id());
	}
	const auto& state = dropped.get<engine::physics::CharacterState>();
	EXPECT_TRUE(state.grounded);
	EXPECT_TRUE(colliders.contains(state.ground_entity)) << "it stands on entity " << state.ground_entity;
	EXPECT_LT(dropped.get<engine::spatial::Transform>().position.y, 0.5F);
	EXPECT_GT(dropped.get<engine::spatial::Transform>().position.y, -0.5F);
}

// Two Servers in one process, as a Client's Integrated Server beside another world with physics will be.
TEST(ServerHangar, two_servers_in_one_process_step_independently) {
	Server first(TRILLEK_ASSET_DIR);
	Server second(TRILLEK_ASSET_DIR);

	StepForASecond(first);
	first.Step(kTick);
	StepForASecond(second);

	EXPECT_EQ(first.World().get<engine::fixed_step::FixedStepState>().tick, 61U);
	EXPECT_EQ(second.World().get<engine::fixed_step::FixedStepState>().tick, 60U);
}

// Avatars pass through each other: the Framework blocks character against character unless a mask leaves the other's
// layer out, and every Avatar is a character on the Player layer.
TEST(AvatarPrefab, an_avatar_collides_with_the_world_but_not_another_avatar) {
	Server server(TRILLEK_ASSET_DIR);
	const flecs::entity prefab = server.World().lookup(std::string(trillek::avatar::kAvatarPrefab).c_str());
	ASSERT_TRUE(prefab);
	const auto& body = prefab.get<engine::physics::CharacterBody>();

	EXPECT_EQ(body.layer, engine::physics::CollisionLayer::Player);
	EXPECT_EQ(body.collision_mask & engine::physics::LayerBit(engine::physics::CollisionLayer::Player), 0U);
	EXPECT_NE(body.collision_mask & engine::physics::LayerBit(engine::physics::CollisionLayer::Default), 0U);
}
namespace {

// The library device of the first Drive Device in `world`, or none before it has one.
std::shared_ptr<trillek::computers::DriveDevice> DriveDeviceIn(flecs::world& world) {
	std::shared_ptr<trillek::computers::DriveDevice> found;
	world.query_builder<const trillek::computers::Drive, const trillek::computers::DeviceRuntime>().build().each(
		[&](const trillek::computers::Drive&, const trillek::computers::DeviceRuntime& runtime) {
			found = std::dynamic_pointer_cast<trillek::computers::DriveDevice>(runtime.device);
		}
	);
	return found;
}

bool AnyComputerRuns(flecs::world& world) {
	return world.query_builder<const ComputerRuntime>().build().count() > 0;
}

} // namespace

TEST_F(ServerSeed, a_drives_disk_survives_a_save_and_restart_and_its_working_copy_is_rewritten_on_load) {
	using trillek::building::DrivePayload;
	const std::filesystem::path copy = std::filesystem::path(save.string() + ".d") / "drives" / "1_0_1_0.vcd";
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		trillek::building::PartList parts;
		parts.parts.push_back({.type = std::string(trillek::building::kRootPartType), .anchor = {0, 0, 0}});
		parts.parts.push_back({.type = "drive", .anchor = {0, 1, 0}});
		parts.parts.push_back({.type = "computer", .anchor = {1, 0, 0}});
		trillek::building::StartStructure(
			maker.World(),
			{.origin = {1.0F, 5.0F, 0.0F}},
			std::move(parts),
			{.wires = {trillek::building::MakeWire({1, 0, 0}, {0, 1, 0})}},
			std::nullopt,
			{.entries = {{.anchor = {0, 1, 0}, .payload = DrivePayload("type1")}}}
		);
		// Past the Disk going in, which the program answers by setting its own message, then a message of the test's.
		StepForASecond(maker);
		const auto drive = DriveDeviceIn(maker.World());
		ASSERT_TRUE(drive);
		drive->SetMessage(7);
		ASSERT_EQ(drive->Message(), 7U) << "the Drive isn't plugged into the Computer";
		maker.Save();
		ASSERT_TRUE(std::filesystem::exists(copy)) << "placing the Drive wrote no working copy";
	}
	std::filesystem::remove(copy);

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);
	// Until the Computer is back, before its restored Drive gets its Disk and the program answers.
	for (int tick = 0; tick < 5 && !AnyComputerRuns(server.World()); ++tick) {
		server.Step(kTick);
	}

	EXPECT_FALSE(server.LoadError());
	ASSERT_TRUE(DriveDeviceIn(server.World()));
	EXPECT_EQ(DriveDeviceIn(server.World())->Message(), 7U) << "the Drive's interrupt message didn't survive";
	StepForASecond(server);
	EXPECT_EQ(PartPayloadIn(server.World()), DrivePayload("type1")) << "the Disk the Drive names didn't survive";
	ASSERT_TRUE(std::filesystem::exists(copy)) << "loading didn't rewrite the working copy";
	// A VCD image: the "VCD" magic, write-protect set (byte 5), and the Disk's binary from the first sector (0x20).
	const std::string image = ReadFile(copy);
	const std::string binary = ReadFile(std::filesystem::path(TRILLEK_ASSET_DIR) / "disks" / "type1.bin");
	ASSERT_GE(image.size(), 0x20 + binary.size());
	EXPECT_EQ(image.substr(0, 3), "VCD");
	EXPECT_EQ(image[5], 1) << "the working copy isn't write-protected";
	EXPECT_EQ(image.substr(0x20, binary.size()), binary);
}

namespace {

// A Structure of a Root Part with a Computer, a Screen and a Keyboard on it, wired by `wires`.
void StartAComputerStructure(flecs::world& world, trillek::building::WireList wires) {
	trillek::building::PartList parts;
	parts.parts.push_back({.type = std::string(trillek::building::kRootPartType), .anchor = {0, 0, 0}});
	parts.parts.push_back({.type = "screen", .anchor = {0, 0, 1}});
	parts.parts.push_back({.type = "keyboard", .anchor = {0, 1, 0}});
	parts.parts.push_back({.type = "computer", .anchor = {1, 0, 0}});
	trillek::building::StartStructure(world, {.origin = {1.0F, 5.0F, 0.0F}}, std::move(parts), std::move(wires));
}

// The Wire joining the Parts at `a` and `b` in the only Structure of `world`, as loaded.
std::optional<trillek::building::WireEntry> WireIn(flecs::world& world, const trillek::building::Cell& a, const trillek::building::Cell& b) {
	std::optional<trillek::building::WireEntry> found;
	const auto wanted = trillek::building::MakeWire(a, b);
	world.query_builder<const trillek::building::WireList>().build().each([&](const trillek::building::WireList& list) {
		for (const auto& wire : list.wires) {
			if (wire.a == wanted.a && wire.b == wanted.b) {
				found = wire;
			}
		}
	});
	return found;
}

constexpr trillek::building::Cell kScreenAt{0, 0, 1};
constexpr trillek::building::Cell kKeyboardAt{0, 1, 0};
constexpr trillek::building::Cell kComputerAt{1, 0, 0};

} // namespace

TEST_F(ServerSeed, a_wires_slot_survives_a_save_and_restart) {
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		auto screen = trillek::building::MakeWire(kComputerAt, kScreenAt);
		auto keyboard = trillek::building::MakeWire(kComputerAt, kKeyboardAt);
		screen.slot = 7;
		keyboard.slot = 2;
		StartAComputerStructure(maker.World(), {.wires = {screen, keyboard}});
		maker.Step(kTick);
		maker.Save();
	}

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);
	server.Step(kTick);

	EXPECT_FALSE(server.LoadError());
	EXPECT_EQ(WireIn(server.World(), kComputerAt, kScreenAt)->slot, 7U);
	EXPECT_EQ(WireIn(server.World(), kComputerAt, kKeyboardAt)->slot, 2U);
}

TEST_F(ServerSeed, a_save_whose_wires_have_no_slot_loads_with_the_lowest_free_slots_in_list_order) {
	{
		Server maker(TRILLEK_ASSET_DIR, std::nullopt, save);
		StartAComputerStructure(
			maker.World(),
			{.wires = {trillek::building::MakeWire(kComputerAt, kKeyboardAt), trillek::building::MakeWire(kComputerAt, kScreenAt)}}
		);
		maker.Save();
	}
	// An old save has no "slot" in its Wires.
	auto document = nlohmann::json::parse(ReadFile(save));
	for (auto& structure : document["structures"]) {
		for (auto& wire : structure["wires"]["wires"]) {
			wire.erase("slot");
		}
	}
	WriteText(save, document.dump());

	Server server(TRILLEK_ASSET_DIR, std::nullopt, save);
	StepForASecond(server);

	EXPECT_FALSE(server.LoadError());
	EXPECT_EQ(WireIn(server.World(), kComputerAt, kKeyboardAt)->slot, 0U);
	EXPECT_EQ(WireIn(server.World(), kComputerAt, kScreenAt)->slot, 1U);
}
