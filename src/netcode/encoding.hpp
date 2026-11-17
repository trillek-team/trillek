#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <nlohmann/json_fwd.hpp>

#include "netcode/messages.hpp"

// The encoding seam: the one place that knows how a message and a reflected value become bytes. It is JSON for now,
// written through Flecs reflection, with byte buffers as base64. Replication uses it and Commands will, so switching
// to a binary encoder later changes this file's implementation and nothing that calls it.
namespace trillek::netcode {

// Encodes the value at `value`, of the reflected type `type` (a Replicated Component, later a Command). Two equal
// values encode to the same bytes, so Replication compares encoded values rather than the components themselves.
[[nodiscard]] std::string EncodeValue(const flecs::world& world, flecs::id_t type, const void* value);

// Decodes `encoded` into the value at `value`, which must already be a constructed `type`. On an error the value may
// be partly written.
std::expected<void, std::string>
DecodeValue(const flecs::world& world, flecs::id_t type, void* value, const std::string& encoded);

// `value` as JSON text Flecs reads back as written (DecodeValue), with every number in plain digits, never exponent
// form, which Flecs misreads. For a value a message carried and nlohmann parsed.
[[nodiscard]] std::string PlainText(const nlohmann::json& value);

// Encodes a whole message for a Transport to send.
[[nodiscard]] std::vector<std::byte> EncodeMessage(const Message& message);

// Decodes what a Transport received. The error says what was wrong with the bytes; the netcode drops the message.
[[nodiscard]] std::expected<Message, std::string> DecodeMessage(std::span<const std::byte> bytes);

// A byte buffer in a reflected component: declare the member as this type and the seam sends it as base64 instead
// of a JSON array of numbers.
using ByteBuffer = std::vector<std::uint8_t>;

[[nodiscard]] std::string Base64Encode(std::span<const std::uint8_t> bytes);
// An error for text that isn't valid padded base64.
[[nodiscard]] std::expected<ByteBuffer, std::string> Base64Decode(std::string_view text);

// Registers ByteBuffer with Flecs reflection. NetcodeModule calls it.
void RegisterByteBuffer(flecs::world& world);

// Reflects std::vector<Element>, which is opaque to Flecs, as Flecs' own vector of Element, read and written element
// by element, so a component can have one as a member. Element must be reflected first.
template<typename Element>
void RegisterVector(flecs::world& world) {
	using Vector = std::vector<Element>;
	world.component<Vector>().opaque([](flecs::world& w) {
		return flecs::opaque<Vector, Element>()
			.as_type(w.vector<Element>())
			.serialize([](const flecs::serializer* s, const Vector* data) {
				for (const Element& element : *data) {
					s->value(element);
				}
				return 0;
			})
			.count([](const Vector* data) { return data->size(); })
			.resize([](Vector* data, const size_t size) { data->resize(size); })
			.ensure_element([](Vector* data, const size_t element) {
				if (data->size() <= element) {
					data->resize(element + 1);
				}
				return &(*data)[element];
			});
	});
}

} // namespace trillek::netcode
