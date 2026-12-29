// The encoding seam: every Replicated Component, every Command and every message survives a trip through it.

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <flecs.h>
#include <gtest/gtest.h>

#include "building/ghost.hpp"
#include "building/part_state.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/focus.hpp"
#include "computers/screen.hpp"
#include "engine/engine.hpp"
#include "movement/input_command.hpp"
#include "movement/movement_module.hpp"
#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/server.hpp"
#include "netcode/stream.hpp"

namespace trillek::netcode {
namespace {

using engine::spatial::Transform;
using movement::ViewAngles;

std::vector<std::uint8_t> Bytes(const std::string& text) { return {text.begin(), text.end()}; }

// A value for each Replicated Component that differs from its default in every field, set on `entity`. A component
// that joins the replicated set needs a sample here, which the sweep below insists on.
const std::map<std::string, std::function<void(flecs::entity)>>& Samples() {
	static const std::map<std::string, std::function<void(flecs::entity)>> samples{
		{"engine.spatial.SpatialModule.Transform",
		 [](const flecs::entity entity) {
			 entity.set<Transform>({
				 .position = {-8.25F, 0.125F, 1234.5F},
				 .rotation = {0.1F, -1.5708F, 3.0F},
				 .scale = {2.0F, 0.5F, 1.5F},
			 });
		 }},
		{"trillek.movement.MovementModule.AvatarVelocity",
		 [](const flecs::entity entity) {
			 entity.set<movement::AvatarVelocity>({.velocity = {-7.5F, -0.125F, 4.25F}});
		 }},
		{"trillek.movement.MovementModule.ViewAngles",
		 [](const flecs::entity entity) { entity.set<ViewAngles>({.yaw = -1.5708F, .pitch = 0.3F}); }},
		{"trillek.building.BuildingModule.StructurePose",
		 [](const flecs::entity entity) {
			 entity.set<building::StructurePose>({.origin = {-6.5F, 0.75F, -3.25F}, .yaw = 0.2617994F});
		 }},
		{"trillek.building.BuildingModule.Ghost",
		 [](const flecs::entity entity) {
			 entity.set<building::Ghost>({
				 .kind = building::GhostKind::Root,
				 .part = {.structure = {4}, .anchor = {1, -2, 3}, .face = building::Face::Back, .type = "wedge", .orientation = 13, .connectionPoint = 1},
				 .root = {.position = {-6.5F, 0.25F, -3.0F}, .yaw = 0.2617994F},
			 });
		 }},
		{"trillek.building.BuildingModule.PartList",
		 [](const flecs::entity entity) {
			 entity.set<building::PartList>({.parts = {
				 {.type = "root", .anchor = {0, 0, 0}},
				 {.type = "cube", .anchor = {-1, 2, 3}},
			 }});
		 }},
		{"trillek.building.BuildingModule.PartStates",
		 [](const flecs::entity entity) {
			 entity.set<building::PartStates>({.entries = {
				 {.anchor = {0, 1, 0}, .payload = R"({"open":true})"},
				 {.anchor = {-1, 2, 3}, .payload = R"({"open":false})"},
			 }});
		 }},
		{"trillek.building.BuildingModule.WireList",
		 [](const flecs::entity entity) {
			 entity.set<building::WireList>({.wires = {{.a = {0, 0, 1}, .b = {1, 0, 0}}, {.a = {-1, 2, 3}, .b = {0, 1, 0}}}});
		 }},
		{"trillek.computers.ComputerModule.ServerFocus",
		 [](const flecs::entity entity) {
			 entity.set<computers::ServerFocus>({.keyboard = {17}, .command = 123456789012ULL});
		 }},
		{"trillek.computers.ComputerModule.ScreenOutput",
		 [](const flecs::entity entity) {
			 computers::ScreenOutput output;
			 for (std::size_t i = 0; i < output.text.size(); ++i) {
				 output.text[i] = static_cast<std::uint16_t>(0xF000U + i);
			 }
			 for (std::size_t i = 0; i < output.font.size(); ++i) {
				 output.font[i] = static_cast<std::uint8_t>(i * 7U);
			 }
			 output.userFont = true;
			 output.cursor = true;
			 output.cursorBlink = true;
			 output.cursorColumn = 39;
			 output.cursorRow = 29;
			 output.cursorColor = 14;
			 output.cursorStart = 2;
			 output.cursorEnd = 7;
			 output.cursorShown = true;
			 output.driven = true;
			 output.revision = 4242;
			 entity.set<computers::ScreenOutput>(output);
		 }},
	};
	return samples;
}

std::vector<ReplicatedComponent> AllReplicatedComponents(const flecs::world& world) {
	auto components = FindReplicatedComponents<Snapshot>(world);
	const auto streamed = FindReplicatedComponents<Stream>(world);
	components.insert(components.end(), streamed.begin(), streamed.end());
	return components;
}

// A component's full value as it goes on the wire: whole through the encoding seam for a Snapshot component, and as
// a Stream Full Sync for a Stream one, which may be its own delta.
std::string EncodeFull(const flecs::world& world, const flecs::id_t component, const void* value) {
	if (!world.entity(component).has<Replicated, Stream>()) {
		return EncodeValue(world, component, value);
	}
	std::optional<StreamHeld> none;
	return EncodeStreamChange(world, component, value, none).value_or("");
}

std::expected<void, std::string>
DecodeFull(const flecs::world& world, const flecs::id_t component, void* value, const std::string& encoded) {
	if (!world.entity(component).has<Replicated, Stream>()) {
		return DecodeValue(world, component, value, encoded);
	}
	return ApplyStreamChange(world, component, value, encoded);
}

// The Server's world has every Module that marks a Replicated Component, so its set is the game's.
TEST(Encoding, every_replicated_component_round_trips) {
	Server server(TRILLEK_ASSET_DIR);
	flecs::world& world = server.World();
	const auto components = AllReplicatedComponents(world);
	ASSERT_FALSE(components.empty());

	for (const auto& [id, name] : components) {
		const auto sample = Samples().find(name);
		ASSERT_NE(sample, Samples().end()) << name << " is a Replicated Component with no sample in this test";
		const flecs::entity source = world.entity();
		sample->second(source);
		const std::string encoded = EncodeFull(world, id, source.try_get(id));

		const flecs::entity target = world.entity();
		const auto decoded = DecodeFull(world, id, target.ensure(id), encoded);

		ASSERT_TRUE(decoded.has_value()) << name << ": " << decoded.error();
		EXPECT_EQ(EncodeFull(world, id, target.try_get(id)), encoded) << name;
	}
}

TEST(Encoding, the_replicated_set_is_the_avatars_transform_view_angles_velocity_and_focus_the_structures_wires_and_part_states_and_the_screens) {
	Server server(TRILLEK_ASSET_DIR);

	std::vector<std::string> names;
	for (const auto& component : AllReplicatedComponents(server.World())) {
		names.push_back(component.name);
	}

	EXPECT_EQ(
		names,
		(std::vector<std::string>{
			"engine.spatial.SpatialModule.Transform",
			"trillek.movement.MovementModule.AvatarVelocity",
			"trillek.movement.MovementModule.ViewAngles",
			"trillek.building.BuildingModule.Ghost",
			"trillek.building.BuildingModule.PartList",
			"trillek.building.BuildingModule.PartStates",
			"trillek.building.BuildingModule.StructurePose",
			"trillek.building.BuildingModule.WireList",
			"trillek.computers.ComputerModule.ScreenOutput",
			"trillek.computers.ComputerModule.ServerFocus",
		})
	);
}

// A value for each Command that differs from its default in every field. An empty Command needs none. A Command that
// joins the registry needs a sample here, which the sweep below insists on.
const std::map<std::string, std::string>& CommandSamples() {
	static const std::map<std::string, std::string> samples{
		{"input", R"({"axes":{"x":-1, "y":0.5}, "yaw":-1.5708, "pitch":0.3})"},
		{"enter_focus", R"({"structure":{"value":17}, "anchor":{"x":0, "y":1, "z":0}})"},
		{"place_root", R"({"position":{"x":-6.5, "y":0.25, "z":-3}, "yaw":0.2617994})"},
		{"place_part",
		 R"({"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}, "face":"Back", "type":"wedge", "orientation":13, "connectionPoint":1})"},
		{"remove_part", R"({"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}})"},
		{"place_wire",
		 R"({"a":{"structure":{"value":4}, "anchor":{"x":1, "y":0, "z":0}}, "b":{"structure":{"value":4}, "anchor":{"x":0, "y":0, "z":1}}})"},
		{"remove_wire",
		 R"({"a":{"structure":{"value":4}, "anchor":{"x":1, "y":0, "z":0}}, "b":{"structure":{"value":4}, "anchor":{"x":0, "y":0, "z":1}}})"},
		{"press_button", R"({"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}})"},
		{"move_device_slot", R"({"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}, "slot":5})"},
		{"set_door", R"({"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}, "open":true})"},
		{"set_drive_disk", R"({"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}, "disk":"airlock"})"},
		{"set_ghost",
		 R"({"shown":true, "ghost":{"kind":"Root", "part":{"structure":{"value":4}, "anchor":{"x":1, "y":-2, "z":3}, "face":"Back", "type":"wedge", "orientation":13, "connectionPoint":1}, "root":{"position":{"x":-6.5, "y":0.25, "z":-3}, "yaw":0.2617994}}})"},
		{"type",
		 R"({"keystrokes":[{"scancode":65, "keycode":97, "modifiers":0}, {"scancode":257, "keycode":13, "modifiers":1}]})"},
	};
	return samples;
}

// The Server's world registers every Command, so its registry is the game's.
TEST(Encoding, every_command_round_trips) {
	Server server(TRILLEK_ASSET_DIR);
	flecs::world& world = server.World();
	const auto& commands = world.get<CommandRegistry>().byName;
	ASSERT_FALSE(commands.empty());

	for (const auto& [name, type] : commands) {
		// An empty Command is a tag to Flecs: it has no type info and no value to ensure (Debug asserts on trying).
		if (ecs_get_type_info(world, type.type) == nullptr) {
			EXPECT_FALSE(CommandSamples().contains(name)) << name << " is empty, so its sample is never used";
			continue;
		}
		void* value = world.entity().ensure(type.type);
		const auto sample = CommandSamples().find(name);
		ASSERT_NE(sample, CommandSamples().end()) << name << " is a Command with no sample in this test";
		ASSERT_TRUE(DecodeValue(world, type.type, value, sample->second).has_value()) << name;
		const std::string encoded = EncodeValue(world, type.type, value);

		const flecs::entity target = world.entity();
		const auto decoded = DecodeValue(world, type.type, target.ensure(type.type), encoded);

		ASSERT_TRUE(decoded.has_value()) << name << ": " << decoded.error();
		EXPECT_EQ(EncodeValue(world, type.type, target.try_get(type.type)), encoded) << name;
		EXPECT_NE(encoded, EncodeValue(world, type.type, world.entity().ensure(type.type)))
			<< name << "'s sample is its default";
	}
}

TEST(Encoding, the_command_registry_is_input_pause_resume_focus_placing_wiring_and_doors) {
	Server server(TRILLEK_ASSET_DIR);

	std::map<std::string, CommandKind> kinds;
	for (const auto& [name, type] : server.World().get<CommandRegistry>().byName) {
		kinds[name] = type.kind;
	}

	EXPECT_EQ(
		kinds,
		(std::map<std::string, CommandKind>{
			{"enter_focus", CommandKind::Action},
			{"input", CommandKind::Input},
			{"leave_focus", CommandKind::Action},
			{"move_device_slot", CommandKind::Action},
			{"pause", CommandKind::Action},
			{"place_part", CommandKind::Action},
			{"place_root", CommandKind::Action},
			{"place_wire", CommandKind::Action},
			{"press_button", CommandKind::Action},
			{"remove_part", CommandKind::Action},
			{"remove_wire", CommandKind::Action},
			{"resume", CommandKind::Action},
			{"set_door", CommandKind::Action},
			{"set_drive_disk", CommandKind::Action},
			{"set_ghost", CommandKind::Action},
			{"type", CommandKind::Action},
		})
	);
}

TEST(Encoding, a_stamped_input_command_decodes_to_what_was_sent) {
	flecs::world world;
	world.import<movement::MovementModule>();
	const movement::InputCommand sent{.axes = {1.0F, -0.5F}, .yaw = 2.0F, .pitch = -0.75F};

	const StampedCommand stamped = Stamp(world, 77, sent);
	movement::InputCommand received;
	const auto decoded = DecodeValue(world, world.component<movement::InputCommand>().id(), &received, stamped.value);

	EXPECT_EQ(stamped.tick, 77U);
	EXPECT_EQ(stamped.command, "input");
	ASSERT_TRUE(decoded.has_value()) << decoded.error();
	EXPECT_EQ(received.axes, sent.axes);
	EXPECT_EQ(received.yaw, sent.yaw);
	EXPECT_EQ(received.pitch, sent.pitch);
}

TEST(Encoding, a_decoded_component_holds_the_values_that_were_encoded) {
	flecs::world world;
	world.import<movement::MovementModule>();
	const Transform sent{.position = {-8.25F, 0.125F, 1234.5F}, .rotation = {0.1F, -1.5708F, 3.0F}};
	const flecs::id_t type = world.component<Transform>().id();

	Transform received;
	const auto decoded = DecodeValue(world, type, &received, EncodeValue(world, type, &sent));

	ASSERT_TRUE(decoded.has_value()) << decoded.error();
	EXPECT_EQ(received.position, sent.position);
	EXPECT_EQ(received.rotation, sent.rotation);
	EXPECT_EQ(received.scale, sent.scale);
}

TEST(Encoding, a_value_that_is_not_the_component_is_an_error) {
	flecs::world world;
	world.import<movement::MovementModule>();
	ViewAngles angles;

	const auto decoded = DecodeValue(world, world.component<ViewAngles>().id(), &angles, "{\"yaw\": \"north\"}");

	EXPECT_FALSE(decoded.has_value());
}

struct Recording {
	std::uint32_t revision{0};
	ByteBuffer samples;
};

TEST(Encoding, a_byte_buffer_travels_as_base64) {
	flecs::world world;
	world.import<NetcodeModule>();
	const flecs::id_t type = world.component<Recording>()
								 .member(&Recording::revision, "revision")
								 .member(&Recording::samples, "samples")
								 .id();
	const Recording sent{.revision = 7, .samples = Bytes("foobar")};

	const std::string encoded = EncodeValue(world, type, &sent);
	Recording received;
	const auto decoded = DecodeValue(world, type, &received, encoded);

	EXPECT_NE(encoded.find("\"Zm9vYmFy\""), std::string::npos) << encoded;
	ASSERT_TRUE(decoded.has_value()) << decoded.error();
	EXPECT_EQ(received.revision, 7U);
	EXPECT_EQ(received.samples, sent.samples);
}

// RFC 4648's test vectors.
TEST(Encoding, base64_matches_the_rfc_vectors_both_ways) {
	const std::map<std::string, std::string> vectors{
		{"", ""},
		{"f", "Zg=="},
		{"fo", "Zm8="},
		{"foo", "Zm9v"},
		{"foob", "Zm9vYg=="},
		{"fooba", "Zm9vYmE="},
		{"foobar", "Zm9vYmFy"},
	};
	for (const auto& [plain, encoded] : vectors) {
		EXPECT_EQ(Base64Encode(Bytes(plain)), encoded) << plain;
		const auto decoded = Base64Decode(encoded);
		ASSERT_TRUE(decoded.has_value()) << encoded;
		EXPECT_EQ(*decoded, Bytes(plain)) << encoded;
	}
	EXPECT_EQ(Base64Encode(std::vector<std::uint8_t>{0xFB, 0xFF}), "+/8=");
	EXPECT_FALSE(Base64Decode("Zm9").has_value());
	EXPECT_FALSE(Base64Decode("Zm9*").has_value());
}

template<typename Body>
Body RoundTrip(const Body& body) {
	const auto decoded = DecodeMessage(EncodeMessage(Message{body}));
	EXPECT_TRUE(decoded.has_value()) << (decoded ? "" : decoded.error());
	if (!decoded || !std::holds_alternative<Body>(*decoded)) {
		ADD_FAILURE() << "the message came back as another kind";
		return {};
	}
	return std::get<Body>(*decoded);
}

TEST(Encoding, the_handshake_messages_round_trip) {
	const Hello hello = RoundTrip(Hello{.username = "alice", .protocolVersion = 7});
	EXPECT_EQ(hello.username, "alice");
	EXPECT_EQ(hello.protocolVersion, 7U);

	const Welcome welcome = RoundTrip(Welcome{.username = "Player 1", .avatar = {22}, .serverTick = 123456789012ULL});
	EXPECT_EQ(welcome.username, "Player 1");
	EXPECT_EQ(welcome.avatar, NetworkId{22});
	EXPECT_EQ(welcome.serverTick, 123456789012ULL);

	EXPECT_EQ(RoundTrip(Reject{.reason = "server full"}).reason, "server full");
}

TEST(Encoding, the_replication_messages_round_trip) {
	const LevelBindings bindings = RoundTrip(LevelBindings{{{.path = "bob/camera", .id = {3}}}});
	ASSERT_EQ(bindings.bindings.size(), 1U);
	EXPECT_EQ(bindings.bindings[0].path, "bob/camera");
	EXPECT_EQ(bindings.bindings[0].id, NetworkId{3});

	const Spawn spawn = RoundTrip(Spawn{.id = {22}, .prefab = "avatar"});
	EXPECT_EQ(spawn.id, NetworkId{22});
	EXPECT_EQ(spawn.prefab, "avatar");

	const EntityState entity{
		.id = {22},
		.components = {{.component = "trillek.movement.MovementModule.ViewAngles", .value = "{\"pitch\":0,\"yaw\":1}"}},
	};
	const EntityState changed{
		.id = {23},
		.components = {},
		.removed = {"trillek.movement.MovementModule.ViewAngles"},
		.destroyed = false,
	};
	const EntityState destroyed{.id = {24}, .components = {}, .removed = {}, .destroyed = true};
	const SnapshotUpdate update = RoundTrip(SnapshotUpdate{
		.serverTick = 42,
		.baselineTick = 40,
		.part = 1,
		.parts = 3,
		.lastInputCommand = 1234,
		.entities = {entity, changed, destroyed},
	});
	EXPECT_EQ(update.serverTick, 42U);
	EXPECT_EQ(update.baselineTick, 40U);
	EXPECT_EQ(update.part, 1U);
	EXPECT_EQ(update.parts, 3U);
	EXPECT_EQ(update.lastInputCommand, 1234U);
	EXPECT_EQ(update.entities, (std::vector{entity, changed, destroyed}));

	const SnapshotUpdate fullSync = RoundTrip(SnapshotUpdate{.serverTick = 2});
	EXPECT_EQ(fullSync.baselineTick, std::nullopt);
	EXPECT_EQ(fullSync.lastInputCommand, std::nullopt);
}

TEST(Encoding, a_component_in_a_message_keeps_values_written_in_exponent_form) {
	flecs::world world;
	world.import<movement::MovementModule>();
	// An Avatar at rest stands a few micrometres off the floor, and a message carries that in exponent form.
	const Transform sent{.position = {0.48F, 4.7088e-06F, -6.66F}, .rotation = {-3.5e-07F, 2.5e+12F, 0.0F}};
	const flecs::id_t type = world.component<Transform>().id();
	const SnapshotUpdate update = RoundTrip(SnapshotUpdate{
		.serverTick = 1,
		.entities = {{.id = {22}, .components = {{.component = "Transform", .value = EncodeValue(world, type, &sent)}}}},
	});
	ASSERT_EQ(update.entities.size(), 1U);
	ASSERT_EQ(update.entities[0].components.size(), 1U);
	const std::string& carried = update.entities[0].components[0].value;

	Transform received;
	const auto decoded = DecodeValue(world, type, &received, carried);

	ASSERT_TRUE(decoded.has_value()) << decoded.error();
	EXPECT_EQ(received.position, sent.position) << carried;
	EXPECT_EQ(received.rotation, sent.rotation) << carried;
}

TEST(Encoding, the_command_messages_round_trip) {
	const StampedCommand input{.tick = 9, .command = "input", .value = R"({"axes":{"x":1,"y":0},"pitch":0,"yaw":1})"};
	const InputCommands commands = RoundTrip(InputCommands{.acknowledged = 64, .commands = {input, input}});
	EXPECT_EQ(commands.acknowledged, 64U);
	EXPECT_EQ(commands.commands, (std::vector{input, input}));
	EXPECT_EQ(RoundTrip(InputCommands{}).acknowledged, std::nullopt);

	const StampedCommand pause{.tick = 10, .command = "pause", .value = "{}"};
	EXPECT_EQ(RoundTrip(ActionCommand{pause}).command, pause);
}

TEST(Encoding, text_that_is_not_utf8_travels_with_each_bad_byte_replaced) {
	// JSON can only carry UTF-8, so a bad byte becomes U+FFFD rather than failing the send.
	EXPECT_EQ(RoundTrip(Hello{.username = "bad\xff"}).username, "bad\xef\xbf\xbd");
}

TEST(Encoding, bytes_that_are_not_a_message_are_an_error) {
	const std::string noise = "{\"type\":\"teleport\"}";
	const auto* first = reinterpret_cast<const std::byte*>(noise.data());

	EXPECT_FALSE(DecodeMessage(std::vector<std::byte>(first, first + noise.size())).has_value());
	EXPECT_FALSE(DecodeMessage(std::vector<std::byte>(first, first + 5)).has_value());
}

} // namespace
} // namespace trillek::netcode
