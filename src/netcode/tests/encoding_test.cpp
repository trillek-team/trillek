// The encoding seam: every Replicated Component and every message survives a trip through it.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <variant>
#include <vector>

#include <flecs.h>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "movement/movement_module.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/server.hpp"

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
		{"trillek.movement.MovementModule.ViewAngles",
		 [](const flecs::entity entity) { entity.set<ViewAngles>({.yaw = -1.5708F, .pitch = 0.3F}); }},
	};
	return samples;
}

std::vector<ReplicatedComponent> AllReplicatedComponents(const flecs::world& world) {
	auto components = FindReplicatedComponents<Snapshot>(world);
	const auto streamed = FindReplicatedComponents<Stream>(world);
	components.insert(components.end(), streamed.begin(), streamed.end());
	return components;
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
		const std::string encoded = EncodeValue(world, id, source.try_get(id));

		const flecs::entity target = world.entity();
		const auto decoded = DecodeValue(world, id, target.ensure(id), encoded);

		ASSERT_TRUE(decoded.has_value()) << name << ": " << decoded.error();
		EXPECT_EQ(EncodeValue(world, id, target.try_get(id)), encoded) << name;
	}
}

TEST(Encoding, the_replicated_set_is_the_avatars_transform_and_view_angles) {
	Server server(TRILLEK_ASSET_DIR);

	std::vector<std::string> names;
	for (const auto& component : AllReplicatedComponents(server.World())) {
		names.push_back(component.name);
	}

	EXPECT_EQ(
		names,
		(std::vector<std::string>{
			"engine.spatial.SpatialModule.Transform",
			"trillek.movement.MovementModule.ViewAngles",
		})
	);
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
	const flecs::id_t type =
		world.component<Recording>().member("revision", &Recording::revision).member("samples", &Recording::samples).id();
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
	const LevelBindings bindings = RoundTrip(LevelBindings{{{.path = "vidstand_a/computer", .id = {3}}}});
	ASSERT_EQ(bindings.bindings.size(), 1U);
	EXPECT_EQ(bindings.bindings[0].path, "vidstand_a/computer");
	EXPECT_EQ(bindings.bindings[0].id, NetworkId{3});

	const Spawn spawn = RoundTrip(Spawn{.id = {22}, .prefab = "avatar"});
	EXPECT_EQ(spawn.id, NetworkId{22});
	EXPECT_EQ(spawn.prefab, "avatar");

	const EntityState entity{
		.id = {22},
		.components = {{.component = "trillek.movement.MovementModule.ViewAngles", .value = "{\"pitch\":0,\"yaw\":1}"}},
	};
	const SnapshotUpdate update = RoundTrip(SnapshotUpdate{.serverTick = 42, .entities = {entity}});
	EXPECT_EQ(update.serverTick, 42U);
	EXPECT_EQ(update.entities, std::vector{entity});
}

TEST(Encoding, bytes_that_are_not_a_message_are_an_error) {
	const std::string noise = "{\"type\":\"teleport\"}";
	const auto* first = reinterpret_cast<const std::byte*>(noise.data());

	EXPECT_FALSE(DecodeMessage(std::vector<std::byte>(first, first + noise.size())).has_value());
	EXPECT_FALSE(DecodeMessage(std::vector<std::byte>(first, first + 5)).has_value());
}

} // namespace
} // namespace trillek::netcode
