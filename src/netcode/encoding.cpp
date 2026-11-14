#include "netcode/encoding.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace trillek::netcode {

namespace {

using json = nlohmann::json;

constexpr std::string_view kBase64Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// The value of a base64 character, or -1.
int Base64Value(const char character) {
	const auto index = kBase64Alphabet.find(character);
	return index == std::string_view::npos ? -1 : static_cast<int>(index);
}

// A component value sits in a message as JSON, not as a string of JSON, so a message reads as one document.
json ToJson(const EntityState& entity) {
	json components = json::object();
	for (const auto& [component, value] : entity.components) {
		components[component] = json::parse(value);
	}
	return {{"id", entity.id.value}, {"components", std::move(components)}};
}

EntityState EntityFromJson(const json& document) {
	EntityState entity{.id = {document.at("id").get<std::uint32_t>()}, .components = {}};
	for (const auto& [component, value] : document.at("components").items()) {
		entity.components.push_back({.component = component, .value = value.dump()});
	}
	return entity;
}

json ToJson(const Hello& hello) {
	return {{"type", "hello"}, {"username", hello.username}, {"protocol_version", hello.protocolVersion}};
}

json ToJson(const Welcome& welcome) {
	return {
		{"type", "welcome"},
		{"username", welcome.username},
		{"avatar", welcome.avatar.value},
		{"server_tick", welcome.serverTick},
	};
}

json ToJson(const Reject& reject) { return {{"type", "reject"}, {"reason", reject.reason}}; }

json ToJson(const LevelBindings& message) {
	json bindings = json::array();
	for (const auto& [path, id] : message.bindings) {
		bindings.push_back({{"path", path}, {"id", id.value}});
	}
	return {{"type", "level_bindings"}, {"bindings", std::move(bindings)}};
}

json ToJson(const Spawn& spawn) { return {{"type", "spawn"}, {"id", spawn.id.value}, {"prefab", spawn.prefab}}; }

json ToJson(const SnapshotUpdate& snapshot) {
	json entities = json::array();
	for (const auto& entity : snapshot.entities) {
		entities.push_back(ToJson(entity));
	}
	return {{"type", "snapshot"}, {"server_tick", snapshot.serverTick}, {"entities", std::move(entities)}};
}

Message MessageFromJson(const json& document) {
	const auto type = document.at("type").get<std::string>();
	if (type == "hello") {
		return Hello{
			.username = document.at("username").get<std::string>(),
			.protocolVersion = document.at("protocol_version").get<std::uint32_t>(),
		};
	}
	if (type == "welcome") {
		return Welcome{
			.username = document.at("username").get<std::string>(),
			.avatar = {document.at("avatar").get<std::uint32_t>()},
			.serverTick = document.at("server_tick").get<std::uint64_t>(),
		};
	}
	if (type == "reject") {
		return Reject{.reason = document.at("reason").get<std::string>()};
	}
	if (type == "level_bindings") {
		LevelBindings message;
		for (const auto& binding : document.at("bindings")) {
			message.bindings.push_back(
				{.path = binding.at("path").get<std::string>(), .id = {binding.at("id").get<std::uint32_t>()}}
			);
		}
		return message;
	}
	if (type == "spawn") {
		return Spawn{
			.id = {document.at("id").get<std::uint32_t>()},
			.prefab = document.at("prefab").get<std::string>(),
		};
	}
	if (type == "snapshot") {
		SnapshotUpdate snapshot{.serverTick = document.at("server_tick").get<std::uint64_t>(), .entities = {}};
		for (const auto& entity : document.at("entities")) {
			snapshot.entities.push_back(EntityFromJson(entity));
		}
		return snapshot;
	}
	throw std::runtime_error(std::format("unknown message type '{}'", type));
}

} // namespace

std::string EncodeValue(const flecs::world& world, const flecs::id_t type, const void* value) {
	char* text = ecs_ptr_to_json(world, type, value);
	std::string encoded = text != nullptr ? text : "";
	ecs_os_free(text);
	return encoded;
}

std::expected<void, std::string>
DecodeValue(const flecs::world& world, const flecs::id_t type, void* value, const std::string& encoded) {
	if (ecs_ptr_from_json(world, type, value, encoded.c_str(), nullptr) == nullptr) {
		return std::unexpected(
			std::format("'{}' isn't a valid {}", encoded, flecs::entity(world, type).path(".", "").c_str())
		);
	}
	return {};
}

std::vector<std::byte> EncodeMessage(const Message& message) {
	const std::string text = std::visit([](const auto& body) { return ToJson(body); }, message).dump();
	const auto* first = reinterpret_cast<const std::byte*>(text.data());
	return {first, first + text.size()};
}

std::expected<Message, std::string> DecodeMessage(const std::span<const std::byte> bytes) {
	const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	try {
		return MessageFromJson(json::parse(text));
	}
	catch (const std::exception& error) {
		return std::unexpected(std::format("not a message: {}", error.what()));
	}
}

std::string Base64Encode(const std::span<const std::uint8_t> bytes) {
	std::string text;
	text.reserve((bytes.size() + 2) / 3 * 4);
	for (std::size_t i = 0; i < bytes.size(); i += 3) {
		const std::size_t count = std::min<std::size_t>(3, bytes.size() - i);
		std::uint32_t group = 0;
		for (std::size_t j = 0; j < 3; ++j) {
			group = (group << 8) | (j < count ? bytes[i + j] : 0U);
		}
		for (std::size_t j = 0; j < 4; ++j) {
			text.push_back(j <= count ? kBase64Alphabet[(group >> (18 - 6 * j)) & 0x3FU] : '=');
		}
	}
	return text;
}

std::expected<ByteBuffer, std::string> Base64Decode(const std::string_view text) {
	if (text.size() % 4 != 0) {
		return std::unexpected("base64 text must come in groups of four characters");
	}
	ByteBuffer bytes;
	bytes.reserve(text.size() / 4 * 3);
	for (std::size_t i = 0; i < text.size(); i += 4) {
		// Padding is only the last one or two characters of the last group.
		std::size_t padding = 0;
		if (i + 4 == text.size() && text[i + 3] == '=') {
			padding = text[i + 2] == '=' ? 2 : 1;
		}
		std::uint32_t group = 0;
		for (std::size_t j = 0; j < 4; ++j) {
			const int value = j >= 4 - padding ? 0 : Base64Value(text[i + j]);
			if (value < 0) {
				return std::unexpected(std::format("'{}' isn't a base64 character", text[i + j]));
			}
			group = (group << 6) | static_cast<std::uint32_t>(value);
		}
		for (std::size_t j = 0; j < 3 - padding; ++j) {
			bytes.push_back(static_cast<std::uint8_t>((group >> (16 - 8 * j)) & 0xFFU));
		}
	}
	return bytes;
}

void RegisterByteBuffer(flecs::world& world) {
	world.component<ByteBuffer>("ByteBuffer")
		.opaque(flecs::String)
		.serialize([](const flecs::serializer* serializer, const ByteBuffer* bytes) {
			const std::string text = Base64Encode(*bytes);
			const char* characters = text.c_str();
			return serializer->value(flecs::String, &characters);
		})
		.assign_string([](ByteBuffer* bytes, const char* text) {
			// Text that isn't base64 leaves the buffer empty: an opaque type has no way to fail an assignment.
			*bytes = Base64Decode(text).value_or(ByteBuffer{});
		});
}

} // namespace trillek::netcode
