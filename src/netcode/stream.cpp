#include "netcode/stream.hpp"

#include <cstring>

#include "netcode/encoding.hpp"

namespace trillek::netcode {

namespace {

const StreamDelta* DeltaOf(const flecs::world& world, const flecs::id_t component) {
	return world.entity(component).try_get<StreamDelta>();
}

} // namespace

std::optional<std::string> EncodeStreamChange(
	const flecs::world& world, const flecs::id_t component, const void* current, std::optional<StreamHeld>& held
) {
	if (const StreamDelta* delta = DeltaOf(world, component)) {
		// The held value advances even when the delta says nothing changed: a component with its own delta promises
		// that whatever it leaves unsent (a Screen whose revision hasn't moved) is unchanged.
		auto encoded = delta->encode(held ? held->data() : nullptr, current);
		const auto size = static_cast<std::size_t>(ecs_get_type_info(world, component)->size);
		held = StreamHeld(size);
		std::memcpy(held->data(), current, size);
		return encoded;
	}
	std::string encoded = EncodeValue(world, component, current);
	const auto* bytes = reinterpret_cast<const std::byte*>(encoded.data());
	StreamHeld now(bytes, bytes + encoded.size());
	if (held && *held == now) {
		return std::nullopt;
	}
	held = std::move(now);
	return encoded;
}

std::expected<void, std::string> ApplyStreamChange(
	const flecs::world& world, const flecs::id_t component, void* value, const std::string& encoded
) {
	if (const StreamDelta* delta = DeltaOf(world, component)) {
		return delta->apply(value, encoded);
	}
	return DecodeValue(world, component, value, encoded);
}

} // namespace trillek::netcode
