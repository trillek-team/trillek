#include "netcode/encoding.hpp"

#include <algorithm>
#include <array>
#include <charconv>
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

// Writes `value` as JSON text for Flecs to read, with every number in plain digits. nlohmann writes a very small or
// large number in exponent form (4.7088e-06), which Flecs 4.1's JSON reader misreads (as -6), so a value read back
// out of a message goes through this rather than dump().
void WritePlain(const json& value, std::string& out) {
	switch (value.type()) {
	case json::value_t::object: {
		out += '{';
		bool first = true;
		for (const auto& [key, member] : value.items()) {
			out += first ? "" : ",";
			first = false;
			out += json(key).dump();
			out += ':';
			WritePlain(member, out);
		}
		out += '}';
		return;
	}
	case json::value_t::array: {
		out += '[';
		bool first = true;
		for (const auto& element : value) {
			out += first ? "" : ",";
			first = false;
			WritePlain(element, out);
		}
		out += ']';
		return;
	}
	case json::value_t::number_float: {
		// The shortest digits that read back as the same double, never in exponent form.
		std::array<char, 400> digits{};
		const auto written =
			std::to_chars(digits.data(), digits.data() + digits.size(), value.get<double>(), std::chars_format::fixed);
		out.append(digits.data(), written.ptr);
		return;
	}
	default:
		out += value.dump(-1, ' ', false, json::error_handler_t::replace);
		return;
	}
}

// A component value sits in a message as JSON, not as a string of JSON, so a message reads as one document. Only
// what an entity's part of a Delta Update says is written: a destroy, removals and components when it has them.
json ToJson(const EntityState& entity) {
	json document{{"id", entity.id.value}};
	if (entity.destroyed) {
		document["destroyed"] = true;
		return document;
	}
	json components = json::object();
	for (const auto& [component, value] : entity.components) {
		components[component] = json::parse(value);
	}
	document["components"] = std::move(components);
	if (!entity.removed.empty()) {
		document["removed"] = entity.removed;
	}
	return document;
}

EntityState EntityFromJson(const json& document) {
	EntityState entity{
		.id = {document.at("id").get<std::uint32_t>()},
		.components = {},
		.removed = {},
		.destroyed = document.value("destroyed", false),
	};
	if (entity.destroyed) {
		return entity;
	}
	for (const auto& [component, value] : document.at("components").items()) {
		entity.components.push_back({.component = component, .value = PlainText(value)});
	}
	if (const auto removed = document.find("removed"); removed != document.end()) {
		entity.removed = removed->get<std::vector<std::string>>();
	}
	return entity;
}

// An absent optional travels as null.
json ToJson(const std::optional<std::uint64_t>& number) { return number ? json(*number) : json(nullptr); }

std::optional<std::uint64_t> OptionalFromJson(const json& document, const char* key) {
	const json& value = document.at(key);
	if (value.is_null()) {
		return std::nullopt;
	}
	return value.get<std::uint64_t>();
}

json ToJson(const StampedCommand& command) {
	return {{"tick", command.tick}, {"command", command.command}, {"value", json::parse(command.value)}};
}

StampedCommand CommandFromJson(const json& document) {
	return {
		.tick = document.at("tick").get<std::uint64_t>(),
		.command = document.at("command").get<std::string>(),
		.value = PlainText(document.at("value")),
	};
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

json ToJson(const std::vector<Binding>& bindings) {
	json document = json::array();
	for (const auto& [path, id] : bindings) {
		document.push_back({{"path", path}, {"id", id.value}});
	}
	return document;
}

std::vector<Binding> BindingsFromJson(const json& document) {
	std::vector<Binding> bindings;
	for (const auto& binding : document) {
		bindings.push_back(
			{.path = binding.at("path").get<std::string>(), .id = {binding.at("id").get<std::uint32_t>()}}
		);
	}
	return bindings;
}

json ToJson(const LevelBindings& message) {
	return {{"type", "level_bindings"}, {"bindings", ToJson(message.bindings)}};
}

json ToJson(const Bindings& message) { return {{"type", "bindings"}, {"bindings", ToJson(message.bindings)}}; }

json ToJson(const Spawn& spawn) { return {{"type", "spawn"}, {"id", spawn.id.value}, {"prefab", spawn.prefab}}; }

json ToJson(const SnapshotUpdate& snapshot) {
	json entities = json::array();
	for (const auto& entity : snapshot.entities) {
		entities.push_back(ToJson(entity));
	}
	return {
		{"type", "snapshot"},
		{"server_tick", snapshot.serverTick},
		{"baseline_tick", ToJson(snapshot.baselineTick)},
		{"part", snapshot.part},
		{"parts", snapshot.parts},
		{"last_input_command", ToJson(snapshot.lastInputCommand)},
		{"entities", std::move(entities)},
	};
}

json ToJson(const StreamUpdate& stream) {
	json entities = json::array();
	for (const auto& entity : stream.entities) {
		entities.push_back(ToJson(entity));
	}
	return {{"type", "stream"}, {"entities", std::move(entities)}};
}

json ToJson(const InputCommands& message) {
	json commands = json::array();
	for (const auto& command : message.commands) {
		commands.push_back(ToJson(command));
	}
	return {{"type", "input"}, {"acknowledged", ToJson(message.acknowledged)}, {"commands", std::move(commands)}};
}

json ToJson(const ActionCommand& message) { return {{"type", "action"}, {"command", ToJson(message.command)}}; }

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
		return LevelBindings{BindingsFromJson(document.at("bindings"))};
	}
	if (type == "bindings") {
		return Bindings{BindingsFromJson(document.at("bindings"))};
	}
	if (type == "spawn") {
		return Spawn{
			.id = {document.at("id").get<std::uint32_t>()},
			.prefab = document.at("prefab").get<std::string>(),
		};
	}
	if (type == "snapshot") {
		SnapshotUpdate snapshot{
			.serverTick = document.at("server_tick").get<std::uint64_t>(),
			.baselineTick = OptionalFromJson(document, "baseline_tick"),
			.part = document.at("part").get<std::uint32_t>(),
			.parts = document.at("parts").get<std::uint32_t>(),
			.lastInputCommand = OptionalFromJson(document, "last_input_command"),
			.entities = {},
		};
		for (const auto& entity : document.at("entities")) {
			snapshot.entities.push_back(EntityFromJson(entity));
		}
		return snapshot;
	}
	if (type == "stream") {
		StreamUpdate stream;
		for (const auto& entity : document.at("entities")) {
			stream.entities.push_back(EntityFromJson(entity));
		}
		return stream;
	}
	if (type == "input") {
		InputCommands message{.acknowledged = OptionalFromJson(document, "acknowledged"), .commands = {}};
		for (const auto& command : document.at("commands")) {
			message.commands.push_back(CommandFromJson(command));
		}
		return message;
	}
	if (type == "action") {
		return ActionCommand{CommandFromJson(document.at("command"))};
	}
	throw std::runtime_error(std::format("unknown message type '{}'", type));
}

} // namespace

std::string PlainText(const json& value) {
	std::string out;
	WritePlain(value, out);
	return out;
}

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
	// JSON carries only UTF-8: a string that isn't goes with each bad byte as U+FFFD, rather than failing the send.
	const std::string text = std::visit([](const auto& body) { return ToJson(body); }, message)
								 .dump(-1, ' ', false, json::error_handler_t::replace);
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
